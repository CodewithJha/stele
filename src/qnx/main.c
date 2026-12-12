/* SPDX-License-Identifier: Apache-2.0 */
/* steled: start-up, threads, privileges, signals, event ring
 * (ARCHITECTURE sections 7, 8, 11 and 12). */
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdarg.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <semaphore.h>
#include <sys/procmgr.h>
#include <sys/slog2.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "steled.h"

#define EXIT_FATAL 2        /* bad options, lock held, unreadable state: the start script does not retry */
#define RING_N 8192u
/* Pool thread stack. Each pool thread counts its whole stack mapping (about 256 KiB by default)
 * in the process manager's MAP_PRIVATE figure, so the stack size sets the memory per thread.
 * STACK_KB_MIN keeps well above the handlers' use (see docs/DECISIONS.md D-109). */
#define DEFAULT_STACK_KB 128u
#define STACK_KB_MIN 64u
#define STACK_KB_MAX 1024u

steled_t G;

static void usage(void)
{
    fputs("usage: steled [-m mount] [-p dir] [-S always|group:<ms>|none] [-U uid:gid]\n"
          "              [-L key=value,...] [-t threads] [-d] [-k stack_kib] [-P prio]\n"
          "              [-e spec] [-n label] [-R] [-D] [-v]\n",
          stderr);
}

static slog2_buffer_t slog_buf;

/* Levels: 0 error, 1 info (also the default), 2 debug (-v), 3 and up fine debug (-vv). */
static uint8_t sev_for(int level)
{
    switch (level) {
    case 0: return SLOG2_ERROR;
    case 1: return SLOG2_INFO;
    case 2: return SLOG2_DEBUG1;
    default: return SLOG2_DEBUG2;
    }
}

static void slog_open(void)
{
    slog2_buffer_set_config_t bc;

    memset(&bc, 0, sizeof bc);
    bc.num_buffers = 1;
    bc.buffer_set_name = "steled";
    bc.verbosity_level = sev_for(G.cfg.verbose + 1);
    bc.buffer_config[0].buffer_name = "steled";
    bc.buffer_config[0].num_pages = 8;
    if (slog2_register(&bc, &slog_buf, SLOG2_QUIET) != 0)
        slog_buf = NULL;
}

void sr_log(int level, const char *fmt, ...)
{
    va_list ap;

    if (level > G.cfg.verbose + 1)
        return;
    if (slog_buf) {
        va_start(ap, fmt);
        vslog2f(slog_buf, 0, sev_for(level), fmt, ap);
        va_end(ap);
    }
    if (G.cfg.foreground || !slog_buf) {
        va_start(ap, fmt);
        fputs("steled: ", stderr);
        vfprintf(stderr, fmt, ap);
        fputc('\n', stderr);
        va_end(ap);
    }
}

static uint64_t mono_ns(void)
{
    struct timespec ts;

    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000u + (uint64_t)ts.tv_nsec;
}

/* ---- options ------------------------------------------------------------- */

static int parse_u64(const char *s, uint64_t *out)
{
    char *end;
    unsigned long long v;

    errno = 0;
    v = strtoull(s, &end, 10);
    if (errno || end == s)
        return -1;
    if (*end == 'K' || *end == 'k')
        v <<= 10, end++;
    else if (*end == 'M' || *end == 'm')
        v <<= 20, end++;
    if (*end)
        return -1;
    *out = v;
    return 0;
}

static int parse_limits(char *spec, stele_limits_t *l)
{
    for (char *tok = strtok(spec, ","); tok; tok = strtok(NULL, ",")) {
        char *eq = strchr(tok, '=');
        uint64_t v;

        if (!eq)
            return -1;
        *eq++ = 0;
        if (parse_u64(eq, &v) != 0)
            return -1;
        if (!strcmp(tok, "objects")) l->objects = (uint32_t)v;
        else if (!strcmp(tok, "depth")) l->depth = (uint32_t)v;
        else if (!strcmp(tok, "name")) l->name = (uint32_t)v;
        else if (!strcmp(tok, "attrs")) l->attrs = (uint32_t)v;
        else if (!strcmp(tok, "value")) l->value = (uint32_t)v;
        else if (!strcmp(tok, "write")) l->write = (uint32_t)v;
        else if (!strcmp(tok, "object")) l->object = (uint32_t)v;
        else if (!strcmp(tok, "mem")) l->mem = v;
        else if (!strcmp(tok, "backlog")) l->backlog_kb = (uint32_t)(v >> 10);
        else if (!strcmp(tok, "backlog_total")) l->backlog_total = v;
        else if (!strcmp(tok, "opens")) l->opens = (uint32_t)v;
        else if (!strcmp(tok, "ocbs")) l->ocbs = (uint32_t)v;
        else if (!strcmp(tok, "groups")) l->groups = (uint32_t)v;
        else if (!strcmp(tok, "journal")) l->journal_bytes = v;
        else if (!strcmp(tok, "journal_records")) l->journal_records = (uint32_t)v;
        else return -1;
    }
    return 0;
}

static int parse_args(int argc, char **argv)
{
    steled_cfg_t *c = &G.cfg;
    int ch;

    c->mount = "/pps";
    c->dir = "/var/stele";
    c->sync = STELE_SYNC_GROUP;
    c->group_ms = 50;
    c->uid = 450;
    c->gid = 450;
    c->drop = 1;
    c->threads = 16;
    c->stack_kb = DEFAULT_STACK_KB;
    c->persist_prio = 10;
    stele_limits_default(&c->lim);
    while ((ch = getopt(argc, argv, "m:p:S:U:L:t:dk:P:e:n:RDv")) != -1) {
        switch (ch) {
        case 'm': c->mount = optarg; break;
        case 'p': c->dir = optarg; break;
        case 'S':
            if (!strcmp(optarg, "always")) {
                c->sync = STELE_SYNC_ALWAYS;
            } else if (!strcmp(optarg, "none")) {
                c->sync = STELE_SYNC_NONE;
            } else if (!strncmp(optarg, "group:", 6)) {
                uint64_t ms;

                if (parse_u64(optarg + 6, &ms) || ms < 10 || ms > 1000) {
                    fprintf(stderr, "steled: -S group:<ms> needs 10 to 1000\n");
                    return -1;
                }
                c->sync = STELE_SYNC_GROUP;
                c->group_ms = (unsigned)ms;
            } else {
                fprintf(stderr, "steled: bad -S value '%s'\n", optarg);
                return -1;
            }
            break;
        case 'U': {
            unsigned u, g;
            char x;

            if (sscanf(optarg, "%u:%u%c", &u, &g, &x) != 2) {
                fprintf(stderr, "steled: -U needs uid:gid\n");
                return -1;
            }
            c->uid = u;
            c->gid = g;
            break;
        }
        case 'L':
            if (parse_limits(optarg, &c->lim) != 0) {
                fprintf(stderr, "steled: bad -L '%s'\n", optarg);
                return -1;
            }
            break;
        case 't': c->threads = atoi(optarg); break;
        case 'd': c->dynamic_pool = 1; break;
        case 'k': {
            uint64_t kb;

            if (parse_u64(optarg, &kb) || (kb != 0 && (kb < STACK_KB_MIN || kb > STACK_KB_MAX))) {
                fprintf(stderr, "steled: -k needs 0 (system default) or %u to %u KiB\n", STACK_KB_MIN,
                        STACK_KB_MAX);
                return -1;
            }
            c->stack_kb = (unsigned)kb;
            break;
        }
        case 'P': c->persist_prio = atoi(optarg); break;
        case 'e': c->evspec = optarg; break;
        case 'n': c->label = optarg; break;
        case 'R': c->rescue = 1; break;
        case 'D': c->foreground = 1; break;
        case 'v': c->verbose++; break;
        default: return -1;
        }
    }
    if (optind != argc || c->threads < 2 || c->threads > 64)
        return -1;
    return 0;
}

/* ---- event ring and sender thread ---------------------------------------- */

typedef struct slot {
    uint16_t len;
    char data[STELE_EV_DGRAM_MAX];
} slot_t;

static slot_t *ring;
static atomic_ullong ring_head, ring_tail;   /* producer (under tree_lock), consumer */
static sem_t ring_sem;
static stele_ev_sink_t real_sink;
static int have_real_sink;
static stele_ev_spec_t evspec;
static volatile sig_atomic_t reopen_sink;

static int ring_send(void *ctx, const char *data, size_t n)
{
    unsigned long long h = atomic_load_explicit(&ring_head, memory_order_relaxed);
    unsigned long long t = atomic_load_explicit(&ring_tail, memory_order_acquire);

    (void)ctx;
    if (n > STELE_EV_DGRAM_MAX || h - t >= RING_N)
        return ENOBUFS;     /* counted by the emitter; the sequence numbers show the gap */
    memcpy(ring[h % RING_N].data, data, n);
    ring[h % RING_N].len = (uint16_t)n;
    atomic_store_explicit(&ring_head, h + 1, memory_order_release);
    sem_post(&ring_sem);
    return 0;
}

static void *ev_thread(void *arg)
{
    (void)arg;
    for (;;) {
        unsigned long long t, h;

        sem_wait(&ring_sem);
        if (reopen_sink && have_real_sink) {
            reopen_sink = 0;
            if (real_sink.close)
                real_sink.close(real_sink.ctx);
            have_real_sink = stele_ev_spec_open(&evspec, &real_sink) == 0;
        }
        t = atomic_load_explicit(&ring_tail, memory_order_relaxed);
        h = atomic_load_explicit(&ring_head, memory_order_acquire);
        while (t != h) {
            if (have_real_sink)
                real_sink.send(real_sink.ctx, ring[t % RING_N].data, ring[t % RING_N].len);
            t++;
            atomic_store_explicit(&ring_tail, t, memory_order_release);
        }
    }
    return NULL;
}

/* ---- threads ------------------------------------------------------------- */

static int start_thread(void *(*fn)(void *), int prio)
{
    pthread_attr_t at;
    pthread_t th;
    struct sched_param sp;
    int rc;

    pthread_attr_init(&at);
    pthread_attr_setdetachstate(&at, PTHREAD_CREATE_DETACHED);
    memset(&sp, 0, sizeof sp);
    sp.sched_priority = prio;
    pthread_attr_setinheritsched(&at, PTHREAD_EXPLICIT_SCHED);
    pthread_attr_setschedpolicy(&at, SCHED_RR);
    pthread_attr_setschedparam(&at, &sp);
    rc = pthread_create(&th, &at, fn, NULL);
    pthread_attr_destroy(&at);
    return rc;
}

/* The persist thread sleeps in MsgReceivePulse() on a private channel. A periodic CLOCK_MONOTONIC
 * timer delivers one pulse every PERSIST_TICK_MS; the pulse carries the priority of this thread
 * (SIGEV_PULSE_PRIO_INHERIT, the timer is created here), so a group fsync is scheduled at -P and
 * not at a priority of the timer's choosing. stele_journal_tick() decides whether the group
 * interval of -S group:<ms> has passed and, if so, does the one fsync for every record written
 * since the last one. */
#define PERSIST_TICK_MS 10
#define PERSIST_PULSE (_PULSE_CODE_MINAVAIL + 1)

static int persist_timer_setup(int *chid_out, timer_t *tid_out)
{
    struct sigevent sev;
    struct itimerspec its;
    int chid, coid;

    chid = ChannelCreate(_NTO_CHF_PRIVATE);
    if (chid < 0)
        return errno;
    coid = ConnectAttach(0, 0, chid, _NTO_SIDE_CHANNEL, 0);
    if (coid < 0) {
        int e = errno;

        ChannelDestroy(chid);
        return e;
    }
    SIGEV_PULSE_INIT(&sev, coid, SIGEV_PULSE_PRIO_INHERIT, PERSIST_PULSE, 0);
    if (timer_create(CLOCK_MONOTONIC, &sev, tid_out) != 0) {
        int e = errno;

        ConnectDetach(coid);
        ChannelDestroy(chid);
        return e;
    }
    memset(&its, 0, sizeof its);
    its.it_value.tv_nsec = PERSIST_TICK_MS * 1000000L;
    its.it_interval.tv_nsec = PERSIST_TICK_MS * 1000000L;
    if (timer_settime(*tid_out, 0, &its, NULL) != 0) {
        int e = errno;

        timer_delete(*tid_out);
        ConnectDetach(coid);
        ChannelDestroy(chid);
        return e;
    }
    *chid_out = chid;
    return 0;
}

static void *persist_thread(void *arg)
{
    unsigned n = 0;
    int chid = -1, rc;
    timer_t tid;
    struct _pulse pulse;

    (void)arg;
    rc = persist_timer_setup(&chid, &tid);
    if (rc)
        sr_log(0, "persist pulse timer: %s; falling back to nanosleep", strerror(rc));
    for (;;) {
        if (rc == 0) {
            if (MsgReceivePulse(chid, &pulse, sizeof pulse, NULL) < 0)
                continue;
            if (pulse.code != PERSIST_PULSE)
                continue;
        } else {
            struct timespec ts = {0, PERSIST_TICK_MS * 1000000L};

            nanosleep(&ts, NULL);
        }
        sr_lock();
        if (G.stopping) {
            sr_unlock();
            return NULL;
        }
        stele_journal_tick(G.tree, mono_ns());
        if (++n % 10 == 0)
            stele_ev_tick(G.ev);
        sr_unlock();
    }
}

static sigset_t sigs;

static void orderly_stop(void)
{
    sr_resmgr_stop();           /* leaves tree_lock held: nothing else touches the tree */
    for (sr_ocb_t *o = G.ocbs; o; o = o->next)
        if (o->core) {
            o->core->user = NULL;
            stele_ev_ocb_close(G.ev, o->core);
            o->core = NULL;
        }
    stele_ev_detach(G.ev);
    if (stele_tree_close(G.tree) != 0)
        sr_log(0, "orderly stop: snapshot failed, journal still recoverable");
    sr_log(1, "stopped");
    exit(0);
}

static void *signal_thread(void *arg)
{
    (void)arg;
    for (;;) {
        int sig = 0;

        if (sigwait(&sigs, &sig) != 0)
            continue;
        if (sig == SIGHUP) {
            reopen_sink = 1;
            sem_post(&ring_sem);
            continue;
        }
        sr_log(1, "signal %d: stopping", sig);
        orderly_stop();
    }
    return NULL;
}

/* ---- privileges ---------------------------------------------------------- */

static void chown_tree(const char *path, uid_t uid, gid_t gid)
{
    DIR *d;
    struct dirent *e;

    chown(path, uid, gid);
    d = opendir(path);
    if (!d)
        return;
    while ((e = readdir(d)) != NULL) {
        char sub[1024];
        struct stat st;

        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, ".."))
            continue;
        snprintf(sub, sizeof sub, "%s/%s", path, e->d_name);
        if (lstat(sub, &st) != 0)
            continue;
        if (S_ISDIR(st.st_mode))
            chown_tree(sub, uid, gid);
        else
            chown(sub, uid, gid);
    }
    closedir(d);
}

static int mkdir_p(const char *path, mode_t mode)
{
    char tmp[512];
    size_t n = strlen(path);

    if (n >= sizeof tmp)
        return ENAMETOOLONG;
    memcpy(tmp, path, n + 1);
    for (char *p = tmp + 1; *p; p++)
        if (*p == '/') {
            *p = 0;
            mkdir(tmp, 0755);
            *p = '/';
        }
    if (mkdir(tmp, mode) != 0 && errno != EEXIST)
        return errno;
    return 0;
}

/* Keep exactly PATHSPACE and PUBLIC_CHANNEL, lock the set, then switch user
 * (ARCHITECTURE 8). The flag combination was checked on SDP 8.0 in QEMU
 * (docs/evidence/day2/). */
static int drop_privileges(void)
{
    if (!G.cfg.drop || getuid() != 0 || G.cfg.uid == 0)
        return 0;
    if (procmgr_ability(0,
                        PROCMGR_ADN_NONROOT | PROCMGR_AOP_ALLOW | PROCMGR_AOP_LOCK |
                            PROCMGR_AID_PATHSPACE,
                        PROCMGR_ADN_NONROOT | PROCMGR_AOP_ALLOW | PROCMGR_AOP_LOCK |
                            PROCMGR_AID_PUBLIC_CHANNEL,
                        PROCMGR_ADN_NONROOT | PROCMGR_AOP_DENY | PROCMGR_AOP_LOCK |
                            PROCMGR_AID_EOL) != EOK) {
        sr_log(0, "procmgr_ability: %s", strerror(errno));
        return -1;
    }
    if (setgid(G.cfg.gid) != 0 || setuid(G.cfg.uid) != 0) {
        sr_log(0, "switch to %u:%u failed: %s", (unsigned)G.cfg.uid, (unsigned)G.cfg.gid,
               strerror(errno));
        return -1;
    }
    return 0;
}

/* ---- main ---------------------------------------------------------------- */

int main(int argc, char **argv)
{
    steled_cfg_t *c = &G.cfg;
    stele_persist_opts_t po;
    stele_recovery_t info;
    stele_ev_opts_t eo;
    stele_ev_hello_t hello;
    thread_pool_attr_t tpa;
    thread_pool_t *pool;
    pthread_attr_t pool_at;
    pthread_mutexattr_t ma;
    char host[64] = "steled", sync[32], mountbuf[256];
    int rc;

    if (parse_args(argc, argv) != 0) {
        usage();
        return EXIT_FATAL;
    }
    if (!c->label) {
        gethostname(host, sizeof host);
        c->label = host;
    }
    if (!c->foreground && procmgr_daemon(EXIT_SUCCESS, PROCMGR_DAEMON_NOCLOSE | PROCMGR_DAEMON_NODEVNULL |
                                                            PROCMGR_DAEMON_NOCHDIR) < 0) {
        fprintf(stderr, "steled: procmgr_daemon: %s\n", strerror(errno));
        return 1;
    }
    slog_open();

    sigemptyset(&sigs);
    sigaddset(&sigs, SIGTERM);
    sigaddset(&sigs, SIGINT);
    sigaddset(&sigs, SIGQUIT);
    sigaddset(&sigs, SIGHUP);
    pthread_sigmask(SIG_BLOCK, &sigs, NULL);
    signal(SIGPIPE, SIG_IGN);

    pthread_mutexattr_init(&ma);
    pthread_mutexattr_setprotocol(&ma, PTHREAD_PRIO_INHERIT);
    pthread_mutex_init(&G.lock, &ma);

    /* event emitter: serialisation under tree_lock, sending in its own thread */
    memset(&eo, 0, sizeof eo);
    eo.src = c->label;
    eo.mount = c->mount;
    if (c->evspec) {
        char err[128];

        if (stele_ev_spec_parse(c->evspec, &evspec, err, sizeof err) != 0) {
            fprintf(stderr, "steled: -e: %s\n", err);
            return EXIT_FATAL;
        }
        eo.novalues = evspec.novalues;
    }
    G.ev = stele_ev_new(&eo);
    ring = calloc(RING_N, sizeof *ring);
    if (!G.ev || !ring) {
        fprintf(stderr, "steled: out of memory\n");
        return 1;
    }
    sem_init(&ring_sem, 0, 0);
    {
        stele_ev_sink_t s = {NULL, ring_send, NULL};

        stele_ev_add_sink(G.ev, &s, 0);
    }
    if (c->evspec && evspec.kind != STELE_EVSPEC_OFF) {
        rc = stele_ev_spec_open(&evspec, &real_sink);
        if (rc)
            sr_log(0, "event stream %s: %s (continuing without it)", c->evspec, strerror(rc));
        else
            have_real_sink = 1;
    }

    /* persistence directory, then recovery as root so the files can be handed over */
    memset(&po, 0, sizeof po);
    po.dir = c->dir;
    po.sync = c->sync;
    po.group_ms = c->group_ms;
    po.rescue = c->rescue;
    po.limits = &c->lim;
    po.on_event = stele_ev_pevent_cb;
    po.event_ctx = G.ev;
    if (c->sync != STELE_SYNC_NONE) {
        rc = mkdir_p(c->dir, 0700);
        if (rc) {
            sr_log(0, "cannot create %s: %s", c->dir, strerror(rc));
            return EXIT_FATAL;
        }
        if (getuid() == 0 && c->drop)
            chown_tree(c->dir, c->uid, c->gid);
    }
    rc = stele_tree_open(&po, &G.tree, &info);
    if (rc == EBUSY) {
        sr_log(0, "%s: locked by another steled", c->dir);
        return EXIT_FATAL;
    }
    if (rc) {
        sr_log(0, "recovery of %s failed: %s (use -R to quarantine and start empty)", c->dir,
               strerror(rc));
        return EXIT_FATAL;
    }
    if (c->sync != STELE_SYNC_NONE && getuid() == 0 && c->drop)
        chown_tree(c->dir, c->uid, c->gid);
    stele_ev_attach(G.ev, G.tree);

    /* attach, then give up everything but the pathname ability */
    G.dpp = dispatch_create();
    if (!G.dpp) {
        sr_log(0, "dispatch_create: %s", strerror(errno));
        return 1;
    }
    rc = sr_resmgr_attach();
    if (rc) {
        sr_log(0, "resmgr_attach %s: %s", c->mount, strerror(rc));
        return rc == EPERM ? EXIT_FATAL : 1;
    }
    if (drop_privileges() != 0)
        return 1;

    snprintf(mountbuf, sizeof mountbuf, "%s", c->mount);
    if (c->sync == STELE_SYNC_ALWAYS)
        snprintf(sync, sizeof sync, "always");
    else if (c->sync == STELE_SYNC_NONE)
        snprintf(sync, sizeof sync, "none");
    else
        snprintf(sync, sizeof sync, "group:%u", c->group_ms);
    memset(&hello, 0, sizeof hello);
    hello.pid = (unsigned)getpid();
    hello.sync = sync;
    hello.dir = c->sync == STELE_SYNC_NONE ? NULL : c->dir;
    hello.boot = info.boot;
    hello.limits = &c->lim;

    if (start_thread(ev_thread, 9) || start_thread(signal_thread, 10) ||
        start_thread(persist_thread, c->persist_prio)) {
        sr_log(0, "pthread_create: %s", strerror(errno));
        return 1;
    }
    sr_lock();
    stele_ev_hello(G.ev, &hello);
    sr_unlock();
    sr_log(1, "serving %s (uid %u, sync %s, recovery %s, pool %s %d, stack %u KiB)", c->mount, (unsigned)getuid(), sync,
           info.result == STELE_RC_OK ? "clean" : "repaired", c->dynamic_pool ? "dynamic up to" : "fixed", c->threads,
           c->stack_kb);

    memset(&tpa, 0, sizeof tpa);
    tpa.handle = G.dpp;
    tpa.block_func = dispatch_block;
    tpa.unblock_func = dispatch_unblock;
    tpa.handler_func = dispatch_handler;
    tpa.context_alloc = dispatch_context_alloc;
    tpa.context_free = dispatch_context_free;
    if (c->stack_kb) {
        pthread_attr_init(&pool_at);
        pthread_attr_setstacksize(&pool_at, (size_t)c->stack_kb << 10);
        tpa.attr = &pool_at;
    }
    /* Fixed pool: all threads exist from the start and none exits, so the memory of the process
     * does not move with the load. -d restores the pool that grows from 2 to the maximum. */
    tpa.lo_water = c->dynamic_pool ? 2 : (unsigned short)c->threads;
    tpa.hi_water = c->dynamic_pool ? 4 : (unsigned short)c->threads;
    tpa.increment = 1;
    tpa.maximum = (unsigned short)c->threads;
    pool = thread_pool_create(&tpa, POOL_FLAG_EXIT_SELF);
    if (!pool) {
        sr_log(0, "thread_pool_create: %s", strerror(errno));
        return 1;
    }
    thread_pool_start(pool);
    return 1;
}
