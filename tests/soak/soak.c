/* SPDX-License-Identifier: Apache-2.0 */
/* soak: mixed workload for T-SOAK-001 against a mounted steled (--backend fs)
 * or the in-process core (--backend core). See tests/soak/README.md. */
#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "soak.h"
#include "stele/journal.h"

#define MAXPUB 16
#define MAXOBJ 32
#define NATTR 8
#define NPATTR 7 /* attributes a0..a6 persist; a7 is written with [n] */

typedef struct cfg {
    const char *backend, *mount, *persist, *csv, *wlog, *summary, *anomalies, *proc_cmd;
    long pid;
    double duration, sample, compact_every;
    long wlog_cap_mb, rate, flood_rate, gauge_hz, churn_per_min;
    int pubs, objs, sync, verify_only;
    unsigned long long seed;
} cfg_t;

static cfg_t C;
static const sk_backend_t *BE;
static _Atomic int STOP;
static _Atomic uint64_t acked, werr, rerr, sub_events, lost, gauge_seen, churn_created, churn_deleted, reads_ok;
static _Atomic uint64_t acked_ctr[MAXPUB][MAXOBJ][NATTR];
static _Atomic uint64_t wlog_bytes;
static const char *stop_reason = "duration elapsed";

static FILE *WLOG, *ALOG;
static pthread_mutex_t LOGM = PTHREAD_MUTEX_INITIALIZER;
static long anomaly_lines, anomaly_total;
static int target_gone;

static double now_s(void)
{
    struct timespec ts;

    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}

static void msleep(long ms)
{
    struct timespec ts = { ms / 1000, (ms % 1000) * 1000000L };

    nanosleep(&ts, NULL);
}

static void anomaly(const char *fmt, ...)
{
    va_list ap;

    pthread_mutex_lock(&LOGM);
    anomaly_total++;
    if (ALOG && anomaly_lines < 200) {
        anomaly_lines++;
        fprintf(ALOG, "t=%.1f ", now_s());
        va_start(ap, fmt);
        vfprintf(ALOG, fmt, ap);
        va_end(ap);
        fputc('\n', ALOG);
        fflush(ALOG);
    }
    pthread_mutex_unlock(&LOGM);
}

/* Appends to buf[*len..cap); fails, leaving *len unchanged, if the text would not fit. */
static int appendf(char *buf, size_t cap, size_t *len, const char *fmt, ...)
{
    va_list ap;
    int n;

    va_start(ap, fmt);
    n = vsnprintf(buf + *len, cap - *len, fmt, ap);
    va_end(ap);
    if (n < 0 || (size_t)n >= cap - *len)
        return -1;
    *len += (size_t)n;
    return 0;
}

/* The log is capped: at the cap the workload stops and says so. */
static void wlog_put(const char *s)
{
    size_t n = strlen(s);

    pthread_mutex_lock(&LOGM);
    fputs(s, WLOG);
    pthread_mutex_unlock(&LOGM);
    if (atomic_fetch_add(&wlog_bytes, n) + n > (uint64_t)C.wlog_cap_mb << 20) {
        stop_reason = "write log reached its size cap";
        atomic_store(&STOP, 1);
    }
}

static unsigned long long rnd(unsigned long long *s)
{
    *s ^= *s << 13;
    *s ^= *s >> 7;
    *s ^= *s << 17;
    return *s;
}

/* ---- publishers ------------------------------------------------------------ */

typedef struct pubarg {
    int id;
    unsigned long long rs;
} pubarg_t;

static void obj_path(char *out, size_t cap, int pub, int obj)
{
    snprintf(out, cap, "/soak/pub%d/o%d", pub, obj);
}

static void *publisher(void *va)
{
    pubarg_t *a = va;
    static const long sync_every[4] = { 1, 10, 100, 0 };
    long every = sync_every[a->id % 4], nth = 0;
    uint64_t ctr = 1;
    long period_us = C.rate > 0 ? (long)(1000000.0 * C.pubs / (double)C.rate) : 100000;

    while (!atomic_load(&STOP)) {
        char path[SK_PATHMAX], text[512], logs[1024];
        int obj = (int)(rnd(&a->rs) % (unsigned)C.objs), first = (int)(rnd(&a->rs) % NATTR);
        int na = 1 + (int)(rnd(&a->rs) % 3), rc, built = 1;
        size_t tl = 0, ll = 0;
        uint64_t mine = ctr++;

        obj_path(path, sizeof path, a->id, obj);
        for (int k = 0; k < na; k++) {
            int at = (first + k) % NATTR;
            char val[64];

            snprintf(val, sizeof val, "p%d.%llu.%llx", a->id, (unsigned long long)mine, rnd(&a->rs) & 0xffffff);
            if (appendf(text, sizeof text, &tl, "%sa%d::%s\n", at >= NPATTR ? "[n]" : "", at, val) ||
                appendf(logs, sizeof logs, &ll, "W\t%s\t%c\ta%d\t%s\n", path, at >= NPATTR ? 'n' : 'p', at,
                        val)) {
                built = 0;
                break;
            }
        }
        if (!built) {
            anomaly("publisher %d: write batch for %s does not fit its buffer", a->id, path);
            sk_usleep(period_us);
            continue;
        }
        nth++;
        rc = BE->write(path, text, 0, every && nth % every == 0);
        if (rc) {
            atomic_fetch_add(&werr, 1);
            anomaly("publisher %d write %s failed: errno %d", a->id, path, rc);
        } else {
            atomic_fetch_add(&acked, 1);
            wlog_put(logs);
            for (int k = 0; k < na; k++)
                atomic_store(&acked_ctr[a->id][obj][(first + k) % NATTR], mine);
        }
        sk_usleep(period_us);
    }
    return NULL;
}

/* Reads whole objects and checks that no attribute is older than the last
 * write that was acknowledged before the read started. */
static void *reader(void *va)
{
    pubarg_t *a = va;

    while (!atomic_load(&STOP)) {
        char path[SK_PATHMAX], buf[SK_BUF], *p, *save;
        int obj = (int)(rnd(&a->rs) % (unsigned)C.objs);
        uint64_t floor_[NATTR];
        size_t n = 0;
        int rc;

        obj_path(path, sizeof path, a->id, obj);
        for (int k = 0; k < NATTR; k++)
            floor_[k] = atomic_load(&acked_ctr[a->id][obj][k]);
        rc = BE->read(path, buf, sizeof buf - 1, &n);
        if (rc) {
            atomic_fetch_add(&rerr, 1);
            anomaly("reader %d read %s failed: errno %d", a->id, path, rc);
        } else {
            buf[n] = 0;
            atomic_fetch_add(&reads_ok, 1);
            for (p = strtok_r(buf, "\n", &save); p; p = strtok_r(NULL, "\n", &save)) {
                int at, pub;
                unsigned long long v;
                const char *q = strchr(p, ']') && *p == '[' ? strchr(p, ']') + 1 : p;

                if (sscanf(q, "a%d::p%d.%llu", &at, &pub, &v) == 3 && at >= 0 && at < NATTR && v < floor_[at]) {
                    atomic_fetch_add(&rerr, 1);
                    anomaly("stale read %s attr a%d: saw %llu after %llu was acknowledged", path, at, v,
                            (unsigned long long)floor_[at]);
                }
            }
        }
        msleep(200);
    }
    return NULL;
}

/* ---- gauge, flood ----------------------------------------------------------- */

static uint64_t gauge_last, flood_last;

static void *gauge_pub(void *va)
{
    uint64_t k = 0;
    long us = 1000000 / (C.gauge_hz > 0 ? C.gauge_hz : 100);

    (void)va;
    while (!atomic_load(&STOP)) {
        char text[64];
        int rc;

        snprintf(text, sizeof text, "[n]speed:n:%llu\n", (unsigned long long)(k + 1));
        rc = BE->write("/soak/gauge/speed", text, 0, 0);
        if (rc) {
            atomic_fetch_add(&werr, 1);
            anomaly("gauge write failed: errno %d", rc);
        } else {
            k++;
            gauge_last = k;
            atomic_fetch_add(&acked, 1);
        }
        sk_usleep(us);
    }
    return NULL;
}

static void *flood_pub(void *va)
{
    uint64_t k = 0;
    long us = 1000000 / (C.flood_rate > 0 ? C.flood_rate : 200);

    (void)va;
    while (!atomic_load(&STOP)) {
        char text[160];
        int rc;

        snprintf(text, sizeof text, "[n]seq:n:%llu\n[n]payload::0123456789abcdef0123456789abcdef\n",
                 (unsigned long long)(k + 1));
        rc = BE->write("/soak/flood/bulk", text, 0, 0);
        if (rc) {
            atomic_fetch_add(&werr, 1);
            anomaly("flood write failed: errno %d", rc);
        } else {
            k++;
            flood_last = k;
            atomic_fetch_add(&acked, 1);
        }
        sk_usleep(us);
    }
    return NULL;
}

/* ---- subscribers ------------------------------------------------------------ */

typedef struct subarg {
    const char *path;
    int kind; /* 0 plain, 1 gauge (counts gaps), 2 never reads */
} subarg_t;

static void *subscriber(void *va)
{
    subarg_t *s = va;
    void *h = BE->sub_open(s->path, s->kind == 2);
    char buf[SK_BUF];
    uint64_t last = 0;

    if (!h) {
        atomic_fetch_add(&rerr, 1);
        anomaly("subscriber could not open %s", s->path);
        return NULL;
    }
    while (!atomic_load(&STOP)) {
        long n;

        if (s->kind == 2) {
            msleep(500);
            continue;
        }
        n = BE->sub_read(h, buf, sizeof buf - 1, 1000);
        if (n < 0) {
            atomic_fetch_add(&rerr, 1);
            anomaly("subscriber %s read failed: errno %ld", s->path, -n);
            msleep(1000);
            continue;
        }
        if (n == 0)
            continue;
        buf[n] = 0;
        atomic_fetch_add(&sub_events, 1);
        if (s->kind == 1) {
            char *p = buf;

            while ((p = strstr(p, "speed:n:")) != NULL) {
                unsigned long long v = strtoull(p + 8, &p, 10);

                atomic_fetch_add(&gauge_seen, 1);
                if (last && v > last + 1)
                    atomic_fetch_add(&lost, v - last - 1);
                if (v > last)
                    last = v;
            }
        }
    }
    BE->sub_close(h);
    return NULL;
}

/* ---- churn, compaction, persist tick ---------------------------------------- */

static void *churn(void *va)
{
    enum { LIVE = 20 };
    long live[LIVE], head = 0, nlive = 0, next = 0;
    long ms = 60000 / (C.churn_per_min > 0 ? C.churn_per_min : 100);

    (void)va;
    while (!atomic_load(&STOP)) {
        char path[SK_PATHMAX], text[96], logs[768];
        int rc;

        if (nlive == LIVE) {
            snprintf(path, sizeof path, "/soak/churn/c%ld", live[head]);
            rc = BE->unlink(path);
            if (rc) {
                atomic_fetch_add(&werr, 1);
                anomaly("churn unlink %s failed: errno %d", path, rc);
            } else {
                snprintf(logs, sizeof logs, "D\t%s\n", path);
                wlog_put(logs);
                atomic_fetch_add(&churn_deleted, 1);
                atomic_fetch_add(&acked, 1);
            }
            head = (head + 1) % LIVE;
            nlive--;
        }
        snprintf(path, sizeof path, "/soak/churn/c%ld", next);
        snprintf(text, sizeof text, "id::%ld\nstate::new\n", next);
        rc = BE->write(path, text, 1, 0);
        if (rc) {
            atomic_fetch_add(&werr, 1);
            anomaly("churn create %s failed: errno %d", path, rc);
        } else {
            snprintf(logs, sizeof logs, "C\t%s\nW\t%s\tp\tid\t%ld\nW\t%s\tp\tstate\tnew\n", path, path, next, path);
            wlog_put(logs);
            live[(head + nlive) % LIVE] = next;
            nlive++;
            atomic_fetch_add(&churn_created, 1);
            atomic_fetch_add(&acked, 1);
        }
        next++;
        msleep(ms);
    }
    return NULL;
}

static void *compactor(void *va)
{
    double next = now_s() + C.compact_every;

    (void)va;
    while (!atomic_load(&STOP)) {
        msleep(500);
        if (now_s() >= next) {
            int rc = sk_core_compact();

            if (rc) {
                atomic_fetch_add(&werr, 1);
                anomaly("explicit compaction failed: errno %d", rc);
            }
            next = now_s() + C.compact_every;
        }
    }
    return NULL;
}

static void *ticker(void *va)
{
    (void)va;
    while (!atomic_load(&STOP)) {
        int rc = sk_core_tick();

        if (rc) {
            atomic_fetch_add(&werr, 1);
            anomaly("persist tick failed: errno %d", rc);
        }
        msleep(10);
    }
    return NULL;
}

/* ---- sampler ---------------------------------------------------------------- */

static void sample(FILE *csv, double t0, long long *gens)
{
    sk_proc_t pr;
    long long j, s, tot, gen;
    uint64_t comp = 0;

    sk_proc_stats(C.proc_cmd, C.pid, &pr);
    if (C.pid && pr.threads < 0 && !target_gone) {
        target_gone = 1;
        anomaly("the process under test (pid %ld) is gone", C.pid);
    }
    sk_disk_stats(C.persist, &j, &s, &tot, &gen);
    if (gen >= 0 && *gens >= 0)
        comp = (uint64_t)(gen - *gens);
    else if (gen >= 0)
        *gens = gen;
    if (BE == &sk_core_backend)
        comp = sk_core_compactions();
    fprintf(csv, "%.0f,%ld,%ld,%ld,%lld,%lld,%lld,%llu,%llu,%llu,%llu,%llu,%llu,%llu,%llu,%ld,%ld\n", now_s() - t0,
            pr.rss_kb, pr.fds, pr.threads, j, s, tot, (unsigned long long)comp,
            (unsigned long long)atomic_load(&acked), (unsigned long long)atomic_load(&werr),
            (unsigned long long)atomic_load(&rerr), (unsigned long long)atomic_load(&lost),
            (unsigned long long)atomic_load(&sub_events), (unsigned long long)atomic_load(&reads_ok),
            (unsigned long long)atomic_load(&wlog_bytes), pr.vm_kb, pr.maps);
    fflush(csv);
}

/* ---- setup, main ------------------------------------------------------------ */

static int setup(void)
{
    char path[SK_PATHMAX], logs[256];
    static const char *dirs[] = { "/soak", "/soak/gauge", "/soak/flood", "/soak/churn" };

    for (size_t i = 0; i < sizeof dirs / sizeof *dirs; i++) {
        if (BE->mkdir(dirs[i]))
            return -1;
        snprintf(logs, sizeof logs, "M\t%s\n", dirs[i]);
        wlog_put(logs);
    }
    for (int p = 0; p < C.pubs; p++) {
        snprintf(path, sizeof path, "/soak/pub%d", p);
        if (BE->mkdir(path))
            return -1;
        snprintf(logs, sizeof logs, "M\t%s\n", path);
        wlog_put(logs);
        for (int o = 0; o < C.objs; o++) {
            char text[512], lg[1024];
            size_t tl = 0, ll = 0;

            obj_path(path, sizeof path, p, o);
            if (appendf(lg, sizeof lg, &ll, "C\t%s\n", path))
                return -1;
            for (int a = 0; a < NATTR; a++) {
                if (appendf(text, sizeof text, &tl, "%sa%d::p%d.0.0\n", a >= NPATTR ? "[n]" : "", a, p) ||
                    appendf(lg, sizeof lg, &ll, "W\t%s\t%c\ta%d\tp%d.0.0\n", path, a >= NPATTR ? 'n' : 'p', a, p))
                    return -1;
            }
            if (BE->write(path, text, 1, 0))
                return -1;
            wlog_put(lg);
        }
    }
    if (BE->write("/soak/gauge/speed", "[n]speed:n:0\n", 1, 0))
        return -1;
    wlog_put("C\t/soak/gauge/speed\n");
    if (BE->write("/soak/flood/bulk", "[n]seq:n:0\n[n]payload::0123456789abcdef0123456789abcdef\n", 1, 0))
        return -1;
    wlog_put("C\t/soak/flood/bulk\n");
    return 0;
}

/* Gauge and flood are logged once, at the end, with the last acknowledged value. */
static void log_final_bulk(void)
{
    char logs[512];

    snprintf(logs, sizeof logs, "W\t/soak/gauge/speed\tn\tspeed\t%llu\n", (unsigned long long)gauge_last);
    wlog_put(logs);
    snprintf(logs, sizeof logs,
             "W\t/soak/flood/bulk\tn\tseq\t%llu\nW\t/soak/flood/bulk\tn\tpayload\t0123456789abcdef0123456789abcdef\n",
             (unsigned long long)flood_last);
    wlog_put(logs);
}

static void usage(void)
{
    fputs("usage: soak --backend fs|core [--mount DIR] [--persist DIR] [--duration S] [--sample S]\n"
          "  [--csv F] [--wlog F] [--wlog-cap-mb N] [--summary F] [--anomalies F] [--rate N] [--flood-rate N]\n"
          "  [--gauge-hz N] [--churn-per-min N] [--pubs N] [--objs N] [--sync always|group|none]\n"
          "  [--compact-every S] [--proc-cmd CMD] [--pid N] [--seed N]\n",
          stderr);
}

static int parse(int argc, char **argv)
{
    C = (cfg_t){ "core", "/pps", NULL, "soak.csv", "soak-writes.log", "soak-summary.txt", "soak-anomalies.log", NULL,
                 0, 60, 30, 0, 300, 60, 200, 100, 100, 4, 8, STELE_SYNC_GROUP, 0, 1 };
    for (int i = 1; i < argc; i++) {
        const char *k = argv[i], *v = i + 1 < argc ? argv[i + 1] : NULL;

        if (!v || strncmp(k, "--", 2) != 0) {
            usage();
            return -1;
        }
        i++;
        if (!strcmp(k, "--backend")) C.backend = v;
        else if (!strcmp(k, "--mount")) C.mount = v;
        else if (!strcmp(k, "--persist")) C.persist = v;
        else if (!strcmp(k, "--duration")) C.duration = atof(v);
        else if (!strcmp(k, "--sample")) C.sample = atof(v);
        else if (!strcmp(k, "--csv")) C.csv = v;
        else if (!strcmp(k, "--wlog")) C.wlog = v;
        else if (!strcmp(k, "--summary")) C.summary = v;
        else if (!strcmp(k, "--anomalies")) C.anomalies = v;
        else if (!strcmp(k, "--wlog-cap-mb")) C.wlog_cap_mb = atol(v);
        else if (!strcmp(k, "--rate")) C.rate = atol(v);
        else if (!strcmp(k, "--flood-rate")) C.flood_rate = atol(v);
        else if (!strcmp(k, "--gauge-hz")) C.gauge_hz = atol(v);
        else if (!strcmp(k, "--churn-per-min")) C.churn_per_min = atol(v);
        else if (!strcmp(k, "--pubs")) C.pubs = atoi(v);
        else if (!strcmp(k, "--objs")) C.objs = atoi(v);
        else if (!strcmp(k, "--compact-every")) C.compact_every = atof(v);
        else if (!strcmp(k, "--proc-cmd")) C.proc_cmd = v;
        else if (!strcmp(k, "--pid")) C.pid = atol(v);
        else if (!strcmp(k, "--seed")) C.seed = strtoull(v, NULL, 10);
        else if (!strcmp(k, "--verify-only")) C.verify_only = 1;
        else if (!strcmp(k, "--sync")) C.sync = !strcmp(v, "always") ? STELE_SYNC_ALWAYS : !strcmp(v, "none") ? STELE_SYNC_NONE : STELE_SYNC_GROUP;
        else { usage(); return -1; }
    }
    if (C.pubs < 1 || C.pubs > MAXPUB || C.objs < 1 || C.objs > MAXOBJ || C.duration <= 0 || C.sample < 1) {
        usage();
        return -1;
    }
    return 0;
}

int main(int argc, char **argv)
{
    pthread_t th[64];
    int nth = 0, vrc, vrc2 = 0, restarted = 0;
    sk_verify_result_t vr, vr2;
    pubarg_t pa[MAXPUB], ra[MAXPUB];
    subarg_t sa[MAXPUB + 4];
    char subpath[MAXPUB + 4][SK_PATHMAX];
    FILE *csv;
    double t0, next;
    long long gens = -1;
    int nsub = 0;

    if (parse(argc, argv))
        return 2;
    BE = !strcmp(C.backend, "fs") ? &sk_fs_backend : &sk_core_backend;
    if (BE == &sk_fs_backend)
        sk_fs_set_mount(C.mount);
    else {
        sk_core_cfg_t cc = { C.persist, C.sync, 50 };

        if (!C.persist) {
            fputs("soak: --persist DIR is required for the core backend\n", stderr);
            return 2;
        }
        if (sk_core_start(&cc) != 0) {
            fputs("soak: cannot open the core tree\n", stderr);
            return 1;
        }
    }
    if (C.verify_only) {
        sk_verify_result_t r;
        int rc = sk_verify(BE, C.wlog, BE == &sk_core_backend, &r);

        printf("verify=%s objects=%ld attrs=%ld bad=%ld missing=%ld extra=%ld first_error=%s\n", rc == 0 ? "PASS" : "FAIL",
               r.objects, r.attrs, r.bad_objects + r.bad_attrs, r.missing, r.extra, r.first_error);
        if (BE == &sk_core_backend)
            sk_core_stop();
        return rc == 0 ? 0 : 1;
    }
    WLOG = fopen(C.wlog, "w");
    ALOG = fopen(C.anomalies, "w");
    csv = fopen(C.csv, "w");
    if (!WLOG || !ALOG || !csv) {
        perror("soak: output files");
        return 1;
    }
    fputs("elapsed_s,rss_kb,fds,threads,journal_bytes,snapshot_bytes,persist_dir_bytes,compactions,acked_writes,write_errors,read_errors,events_lost,sub_reads,object_reads,wlog_bytes,vm_kb,maps\n", csv);
    if (setup() != 0) {
        fputs("soak: setup failed\n", stderr);
        return 1;
    }
    t0 = now_s();
    for (int i = 0; i < C.pubs; i++) {
        pa[i] = (pubarg_t){ i, C.seed * 2654435761ull + (unsigned)i * 97 + 1 };
        ra[i] = (pubarg_t){ i, C.seed * 40503ull + (unsigned)i * 31 + 7 };
        pthread_create(&th[nth++], NULL, publisher, &pa[i]);
        pthread_create(&th[nth++], NULL, reader, &ra[i]);
        snprintf(subpath[nsub], SK_PATHMAX, "/soak/pub%d/.all", i);
        sa[nsub] = (subarg_t){ subpath[nsub], 0 };
        pthread_create(&th[nth++], NULL, subscriber, &sa[nsub]);
        nsub++;
    }
    snprintf(subpath[nsub], SK_PATHMAX, "/soak/churn/.all");
    sa[nsub] = (subarg_t){ subpath[nsub], 0 };
    pthread_create(&th[nth++], NULL, subscriber, &sa[nsub++]);
    snprintf(subpath[nsub], SK_PATHMAX, "/soak/gauge/speed");
    sa[nsub] = (subarg_t){ subpath[nsub], 1 };
    pthread_create(&th[nth++], NULL, subscriber, &sa[nsub++]);
    snprintf(subpath[nsub], SK_PATHMAX, "/soak/flood/bulk");
    sa[nsub] = (subarg_t){ subpath[nsub], 2 };
    pthread_create(&th[nth++], NULL, subscriber, &sa[nsub++]);
    pthread_create(&th[nth++], NULL, gauge_pub, NULL);
    pthread_create(&th[nth++], NULL, flood_pub, NULL);
    pthread_create(&th[nth++], NULL, churn, NULL);
    if (BE == &sk_core_backend) {
        pthread_create(&th[nth++], NULL, ticker, NULL);
        if (C.compact_every > 0)
            pthread_create(&th[nth++], NULL, compactor, NULL);
    }
    sample(csv, t0, &gens);
    next = t0 + C.sample;
    while (!atomic_load(&STOP) && now_s() - t0 < C.duration) {
        msleep(250);
        if (now_s() >= next) {
            sample(csv, t0, &gens);
            next += C.sample;
        }
    }
    atomic_store(&STOP, 1);
    for (int i = 0; i < nth; i++)
        pthread_join(th[i], NULL);
    log_final_bulk();
    fflush(WLOG);
    sample(csv, t0, &gens);
    fclose(csv);

    vrc = sk_verify(BE, C.wlog, 0, &vr);
    if (BE == &sk_core_backend) {
        if (sk_core_restart() == 0) {
            restarted = 1;
            vrc2 = sk_verify(BE, C.wlog, 1, &vr2);
        } else {
            vrc2 = -1;
            memset(&vr2, 0, sizeof vr2);
        }
        sk_core_stop();
    }
    fclose(WLOG);
    {
        FILE *s = fopen(C.summary, "w");
        FILE *o[2] = { s, stdout };

        for (int i = 0; i < 2; i++) {
            if (!o[i])
                continue;
            fprintf(o[i], "backend=%s\nstop_reason=%s\nduration_s=%.0f\nacked_writes=%llu\nwrite_errors=%llu\n"
                          "read_errors=%llu\nevents_lost=%llu\ngauge_updates_seen=%llu\nsub_reads=%llu\nobject_reads=%llu\n"
                          "churn_created=%llu\nchurn_deleted=%llu\nanomalies=%ld\n",
                    BE->name, stop_reason, now_s() - t0, (unsigned long long)acked, (unsigned long long)werr,
                    (unsigned long long)rerr, (unsigned long long)lost, (unsigned long long)gauge_seen,
                    (unsigned long long)sub_events, (unsigned long long)reads_ok, (unsigned long long)churn_created,
                    (unsigned long long)churn_deleted, anomaly_total);
            fprintf(o[i], "verify_live=%s\nverify_live_objects=%ld\nverify_live_attrs=%ld\nverify_live_bad=%ld\n"
                          "verify_live_missing=%ld\nverify_live_extra=%ld\nverify_live_first_error=%s\n",
                    vrc == 0 ? "PASS" : "FAIL", vr.objects, vr.attrs, vr.bad_objects + vr.bad_attrs, vr.missing, vr.extra,
                    vr.first_error);
            if (BE == &sk_core_backend)
                fprintf(o[i], "verify_restart=%s\nverify_restart_objects=%ld\nverify_restart_attrs=%ld\n"
                              "verify_restart_bad=%ld\nverify_restart_missing=%ld\nverify_restart_extra=%ld\n"
                              "verify_restart_first_error=%s\n",
                        restarted && vrc2 == 0 ? "PASS" : "FAIL", vr2.objects, vr2.attrs, vr2.bad_objects + vr2.bad_attrs,
                        vr2.missing, vr2.extra, vr2.first_error);
        }
        if (s)
            fclose(s);
    }
    fclose(ALOG);
    return (vrc == 0 && vrc2 == 0 && werr == 0 && rerr == 0 && anomaly_total == 0) ? 0 : 1;
}
