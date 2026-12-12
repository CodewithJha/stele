/* SPDX-License-Identifier: Apache-2.0 */
/* Host tests of stele-sim (tools/stele-sim). */
#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "../tap.h"
#include "rec.h"
#include "sim.h"

typedef struct mem_sink {
    char *data;
    size_t len, cap;
    unsigned lines, too_big;
} mem_sink_t;

static int sink_send(void *ctx, const char *data, size_t len)
{
    mem_sink_t *m = ctx;
    char *nb;

    if (m->len + len + 1 > m->cap) {
        m->cap = (m->len + len + 1) * 2;
        nb = realloc(m->data, m->cap);
        if (!nb)
            return 12;
        m->data = nb;
    }
    memcpy(m->data + m->len, data, len);
    m->len += len;
    m->data[m->len] = '\0';
    m->lines++;
    if (len > 1200)
        m->too_big++;
    return 0;
}

static void sink_of(mem_sink_t *m, stele_ev_sink_t *out)
{
    memset(m, 0, sizeof *m);
    out->ctx = m;
    out->send = sink_send;
    out->close = NULL;
}

static unsigned count(const mem_sink_t *m, const char *needle)
{
    unsigned n = 0;
    const char *p = m->data;

    while (p && (p = strstr(p, needle)) != NULL) {
        n++;
        p += strlen(needle);
    }
    return n;
}

static void sim_001(void)
{
    sim_opts_t o;
    sim_report_t r1, r2, r3;
    stele_ev_t *ev1 = NULL, *ev2 = NULL, *ev3 = NULL;
    mem_sink_t m1, m2, m3;
    stele_ev_sink_t s1, s2, s3;

    sim_opts_defaults(&o);
    o.seed = 42;
    o.duration_s = 8;
    sink_of(&m1, &s1);
    sink_of(&m2, &s2);
    sink_of(&m3, &s3);

    T_BEGIN("T-SIM-001", "hvac: deterministic per seed, honest mode, valid datagrams");
    CHECK_EQ(sim_run(&o, &s1, 1, &ev1, &r1), 0);
    CHECK_EQ(sim_run(&o, &s2, 1, &ev2, &r2), 0);
    CHECK(m1.len == m2.len && memcmp(m1.data, m2.data, m1.len) == 0);
    o.seed = 43;
    CHECK_EQ(sim_run(&o, &s3, 1, &ev3, &r3), 0);
    CHECK(m1.len != m3.len || memcmp(m1.data, m3.data, m1.len) != 0);
    CHECK(strstr(m1.data, "\"mode\":\"sim\"") != NULL);        /* hello says what it is */
    CHECK(strstr(m1.data, "\"src\":\"sim1\"") != NULL);
    CHECK_EQ(m1.too_big, 0);
    CHECK_EQ(m2.too_big, 0);
    /* the hvac trio shows up: objects, writes, a subscriber with waits */
    CHECK(strstr(m1.data, "/pps/demo/hvac/status") != NULL);
    CHECK(strstr(m1.data, "/pps/demo/hvac/control") != NULL);
    CHECK(count(&m1, "\"k\":\"hello\"") == 1);
    CHECK(count(&m1, "\"k\":\"cr\"") >= 3);
    CHECK(count(&m1, "\"k\":\"w\"") >= 20);
    CHECK(count(&m1, "\"k\":\"open\"") == 1);
    CHECK(count(&m1, "\"k\":\"close\"") == 1);
    CHECK(count(&m1, "\"k\":\"wt\"") >= 1);
    CHECK(count(&m1, "\"k\":\"wk\"") >= 1);
    CHECK(count(&m1, "\"k\":\"sync\"") >= 7);
    CHECK(count(&m1, "\"k\":\"obj\"") >= 3);   /* the sweep after hello */
    CHECK(r1.writes >= 20 && r1.reads >= 10);
    stele_ev_free(ev1);
    stele_ev_free(ev2);
    stele_ev_free(ev3);
    free(m1.data);
    free(m2.data);
    free(m3.data);
    T_END();
}

static void rm_rf(const char *dir)
{
    char p[300];
    static const char *const names[] = {"LOCK", "meta", "meta.tmp", "snapshot",
                                        "snapshot.tmp", "journal", "journal.tmp"};

    for (size_t i = 0; i < sizeof names / sizeof names[0]; i++) {
        snprintf(p, sizeof p, "%s/%s", dir, names[i]);
        unlink(p);
    }
    snprintf(p, sizeof p, "%s/quarantine", dir);
    rmdir(p);
    rmdir(dir);
}

static void sim_002(void)
{
    char dir[] = "/tmp/stele-sim-002-XXXXXX";
    sim_opts_t o;
    sim_report_t rep;
    mem_sink_t m;
    stele_ev_sink_t sk;
    stele_ev_t *ev = NULL;
    struct stat st;

    T_BEGIN("T-SIM-002", "persistence: journal, sync, compaction, crash recovery events");
    sim_opts_defaults(&o);
    o.duration_s = 6;
    o.persist_dir = dir;
    CHECK(mkdtemp(dir) != NULL);
    sink_of(&m, &sk);
    CHECK_EQ(sim_run(&o, &sk, 1, &ev, &rep), 0);
    CHECK(rep.pev_j >= 5);                  /* group syncs about every 50 virtual ms */
    CHECK(rep.pev_cp >= 1);                 /* the compaction near the end */
    CHECK_EQ(rep.pev_rc, 1);                /* once, at start-up */
    CHECK_EQ(rep.rc_clean, 1);              /* the directory was fresh */
    CHECK_EQ(rep.pev_err, 0);
    {
        char jp[300];

        snprintf(jp, sizeof jp, "%s/journal", dir);
        CHECK(stat(jp, &st) == 0);
    }
    CHECK(count(&m, "\"k\":\"j\"") >= 5);
    CHECK(count(&m, "\"k\":\"cp\"") >= 1);
    CHECK(strstr(m.data, "\"k\":\"rc\"") != NULL);
    stele_ev_free(ev);
    free(m.data);
    rm_rf(dir);

    /* the kill-style crash: recovery reports a disorderly previous stop */
    {
        char dir2[] = "/tmp/stele-sim-002b-XXXXXX";

        CHECK(mkdtemp(dir2) != NULL);
        o.persist_dir = dir2;
        o.crash = 1;
        ev = NULL;
        sink_of(&m, &sk);
        CHECK_EQ(sim_run(&o, &sk, 1, &ev, &rep), 0);
        CHECK_EQ(rep.pev_rc, 2);            /* initial open plus the recovery */
        CHECK_EQ(rep.rc_clean, 0);          /* killed, not stopped */
        CHECK(strstr(m.data, "\"clean\":false") != NULL);
        CHECK(rep.pev_err == 0);
        stele_ev_free(ev);
        free(m.data);
        rm_rf(dir2);
    }
    T_END();
}

static void sim_003(void)
{
    sim_opts_t o;
    sim_report_t rep;
    mem_sink_t m;
    stele_ev_sink_t sk;
    stele_ev_t *ev = NULL;

    T_BEGIN("T-SIM-003", "media and flood scenarios");
    sim_opts_defaults(&o);
    o.scenario = "media";
    o.duration_s = 30;
    sink_of(&m, &sk);
    CHECK_EQ(sim_run(&o, &sk, 1, &ev, &rep), 0);
    CHECK(strstr(m.data, "/pps/demo/media/PlayCurrent") != NULL);
    CHECK(count(&m, "[\"title\"") >= 3);   /* initial track plus changes */
    CHECK(count(&m, "[\"time\",\"n\"") >= 20);
    CHECK_EQ(m.too_big, 0);
    stele_ev_free(ev);
    free(m.data);

    sim_opts_defaults(&o);
    o.scenario = "flood";
    o.duration_s = 3;
    ev = NULL;
    sink_of(&m, &sk);
    CHECK_EQ(sim_run(&o, &sk, 1, &ev, &rep), 0);
    CHECK(strstr(m.data, "/pps/demo/flood/bulk") != NULL);
    CHECK(strstr(m.data, "/pps/demo/gauge/speed") != NULL);
    CHECK(rep.gauge_updates >= 100);
    CHECK(rep.gauge_gaps >= 1);             /* the publisher skips every 257th */
    CHECK(strstr(m.data, "\"vt\":[") != NULL);   /* 4096-byte values are cut */
    CHECK_EQ(m.too_big, 0);                 /* and the parts still fit 1200 bytes */
    stele_ev_free(ev);
    free(m.data);
    T_END();
}

static void sim_004(void)
{
    sim_opts_t o;
    sim_report_t rep;
    mem_sink_t m;
    stele_ev_sink_t sk[2];
    stele_ev_t *ev = NULL;
    char *buf = NULL;
    size_t blen = 0;
    FILE *f = open_memstream(&buf, &blen);
    srec_file_t rec;
    size_t errline;
    char err[256];

    T_BEGIN("T-SIM-004", "--record writes a .stelerec that the reader accepts");
    sim_opts_defaults(&o);
    o.duration_s = 3;
    sink_of(&m, &sk[0]);
    CHECK_EQ(sim_record_sink(f, o.label, o.t0, &sk[1]), 0);
    CHECK_EQ(sim_run(&o, sk, 2, &ev, &rep), 0);
    fclose(f);
    stele_ev_free(ev);
    CHECK(srec_load_buf(buf, blen, &rec, &errline, err, sizeof err) == 0);
    CHECK_STR(rec.h.label, "sim1");
    CHECK_STR(rec.h.source, "stele-sim");
    {
        int has_cr = 0, has_w = 0;

        for (size_t i = 0; i < rec.n; i++) {
            has_cr |= rec.lines[i].kind == SREC_CR &&
                      strcmp(rec.lines[i].path, "/pps/demo/hvac/status") == 0;
            has_w |= rec.lines[i].kind == SREC_W;
        }
        CHECK(has_cr && has_w);
    }
    srec_file_free(&rec);
    free(buf);
    free(m.data);
    T_END();
}

static void sim_005(void)
{
    const char *bin = getenv("STELE_SIM_BIN");
    char cmd[700];
    int rc;

    if (!bin || !bin[0]) {
        T_SKIP("T-SIM-005", "stele-sim command line", "STELE_SIM_BIN not set");
        return;
    }
    T_BEGIN("T-SIM-005", "stele-sim command line: banner, events file, record, usage");
    snprintf(cmd, sizeof cmd,
             "%s hvac --seed 3 --duration 2 --events file:/tmp/sim-005.jsonl "
             "--record /tmp/sim-005.stelerec >/tmp/sim-005.out 2>/tmp/sim-005.err", bin);
    rc = system(cmd);
    CHECK_EQ(rc, 0);
    {
        char small[200];
        FILE *f = fopen("/tmp/sim-005.err", "r");
        size_t n = f ? fread(small, 1, sizeof small - 1, f) : 0;

        small[n] = '\0';
        if (f)
            fclose(f);
        CHECK(strstr(small, "not QNX") != NULL);   /* the banner is honest */
        f = fopen("/tmp/sim-005.out", "r");
        n = f ? fread(small, 1, sizeof small - 1, f) : 0;
        small[n] = '\0';
        if (f)
            fclose(f);
        CHECK(strstr(small, "scenario=hvac") != NULL);
    }
    {
        srec_file_t rec;
        size_t errline;
        char err[256];

        CHECK(srec_load("/tmp/sim-005.stelerec", &rec, &errline, err, sizeof err) == 0);
        srec_file_free(&rec);
    }
    snprintf(cmd, sizeof cmd, "%s hvac >/dev/null 2>&1", bin);
    CHECK(system(cmd) != 0);                /* nothing to do without a sink */
    snprintf(cmd, sizeof cmd, "%s --bogus >/dev/null 2>&1", bin);
    CHECK(system(cmd) != 0);
    snprintf(cmd, sizeof cmd, "%s --help 2>&1 | grep -q 'hvac.*media.*flood'", bin);
    CHECK_EQ(system(cmd), 0);               /* --help lists the scenarios */
    snprintf(cmd, sizeof cmd,
             "%s nosuch --events - 2>&1 >/dev/null | grep -q 'unknown scenario nosuch.*hvac.*media.*flood'",
             bin);
    CHECK_EQ(system(cmd), 0);               /* so does the unknown scenario error */
    unlink("/tmp/sim-005.jsonl");
    unlink("/tmp/sim-005.stelerec");
    unlink("/tmp/sim-005.out");
    unlink("/tmp/sim-005.err");
    T_END();
}

int main(void)
{
    sim_001();
    sim_002();
    sim_003();
    sim_004();
    sim_005();
    printf("1..5\n");
    printf("# tests 5 pass %d fail %d skip %d\n", 5 - tap_fail - tap_skip, tap_fail, tap_skip);
    return tap_fail != 0;
}
