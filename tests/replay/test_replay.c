/* SPDX-License-Identifier: Apache-2.0 */
/* Host variants of the replay tests of docs/INSPECTOR-UI.md section 10,
 * run against the in-process core (docs/DECISIONS.md). */
#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "../support/helpers.h"
#include "../tap.h"
#include "pps_mem.h"
#include "rec.h"
#include "record.h"
#include "replay.h"
#include "stele/events.h"
#include "stele/journal.h"
#include "stele/tree.h"

static stele_node_t *mkobj(stele_tree_t *t, const char *p)
{
    stele_node_t *n = NULL;
    stele_tree_create(t, p, 0644, 0, 0, 0, NULL, &n);
    return n;
}

/* ---- T-RPL-001 (host): record matches the delta blocks ------------------ */

typedef struct rec_ctx {
    stele_tree_t *t;
    stele_node_t *a;
    double now;
} rec_ctx_t;

static double rec_now(void *ctx)
{
    rec_ctx_t *c = ctx;
    c->now += 0.010;
    return c->now;
}

static void rec_between(void *ctx, int pass)
{
    rec_ctx_t *c = ctx;
    stele_node_t *n;

    if (pass == 1) {
        th_write(c->t, c->a, "x:n:2\n");
        n = mkobj(c->t, "d/c");
        th_write(c->t, n, "y::hi\n");
        stele_node_release(c->t, n);
    } else if (pass == 2) {
        stele_tree_unlink(c->t, "d/c", NULL);
        stele_truncate(c->t, c->a, NULL, NULL);
    }
}

static void rpl_001(void)
{
    stele_tree_t *t = stele_tree_new(NULL);
    sb_pps_mem_t *m;
    sb_pps_t p;
    rec_ctx_t c;
    srec_record_opts_t o;
    srec_record_stats_t st;
    const char *dirs[1];
    char *buf = NULL;
    size_t blen = 0;
    FILE *out;
    srec_file_t f;
    size_t errline;
    char err[256];
    int kinds[16];
    double dts[16];
    size_t nk = 0;

    th_rec_log_t log;
    memset(&log, 0, sizeof log);
    log.next_seq = 1;
    stele_tree_set_hooks(t, th_jhook, &log, NULL, NULL);
    stele_tree_mkdir(t, "d", 0755, 0, 0, NULL, NULL);
    stele_node_t *a = mkobj(t, "d/a");
    mkobj(t, "d/b");
    th_write(t, a, "x:n:1\n");

    m = sb_pps_mem_new(t, "/pps");
    p = sb_pps_mem_iface(m);
    out = open_memstream(&buf, &blen);
    memset(&c, 0, sizeof c);
    c.t = t;
    c.a = a;
    c.now = 1000.0;
    memset(&o, 0, sizeof o);
    o.pps = p;
    dirs[0] = "/pps/d";
    o.dirs = dirs;
    o.ndirs = 1;
    o.now_s = rec_now;
    o.now_ctx = &c;
    o.between = rec_between;
    o.between_ctx = &c;
    o.max_passes = 10;

    T_BEGIN("T-RPL-001 (host)", "recorded lines match the delta blocks read from .all");
    CHECK_EQ(srec_record(&o, out, &st), 0);
    fclose(out);
    CHECK_EQ(st.purges, 0);
    CHECK_EQ(st.bad, 0);
    CHECK(st.lines == 8);
    CHECK(srec_load_buf(buf, blen, &f, &errline, err, sizeof err) == 0);
    CHECK_STR(f.h.source, "stele-replay");
    for (size_t i = 0; i < f.n; i++) {
        kinds[nk] = f.lines[i].kind;
        dts[nk++] = f.lines[i].dt;
    }
    {
        /* cr a, w a(x=1), cr b | w a(x=2), cr c, w c(y) | rm c, tr a */
        int want[8] = {SREC_CR, SREC_W, SREC_CR, SREC_W, SREC_CR, SREC_W, SREC_RM, SREC_TR};
        const char *paths[8] = {"/pps/d/a", "/pps/d/a", "/pps/d/b", "/pps/d/a",
                                "/pps/d/c", "/pps/d/c", "/pps/d/c", "/pps/d/a"};
        int ok = nk == 8;
        for (size_t i = 0; i < nk && i < 8; i++) {
            ok &= kinds[i] == want[i];
            ok &= strcmp(f.lines[i].path, paths[i]) == 0;
        }
        CHECK(ok);
        ok = f.n >= 4 && f.lines[1].na == 1 && strcmp(f.lines[1].a[0].name, "x") == 0 &&
             strcmp(f.lines[1].a[0].val, "1") == 0 &&
             strcmp(f.lines[1].a[0].enc, "n") == 0;
        CHECK(ok);
        ok = f.n >= 4 && f.lines[3].na == 1 && strcmp(f.lines[3].a[0].val, "2") == 0;
        CHECK(ok);
        /* every w of one block carries the dt of its read */
        ok = dts[0] == dts[1] && dts[1] == dts[2] && dts[2] < dts[3] &&
             dts[3] == dts[4] && dts[4] == dts[5] && dts[5] < dts[6] && dts[6] == dts[7];
        CHECK(ok);
        srec_file_free(&f);
    }
    T_END();
    free(buf);
    sb_pps_mem_free(m);
    stele_tree_free(t);
}

/* ---- replay with a fake monotonic clock ---------------------------------- */

typedef struct fake_clk {
    uint64_t now;
    uint64_t jump;          /* added by every sleep: models a slow target */
    uint64_t dues[64];
    size_t ndues;
} fake_clk_t;

static uint64_t fk_mono(void *ctx)
{
    return ((fake_clk_t *)ctx)->now;
}

static int fk_sleep(void *ctx, uint64_t abs_ns)
{
    fake_clk_t *c = ctx;

    if (c->ndues < 64)
        c->dues[c->ndues++] = abs_ns;
    c->now = abs_ns + c->jump;
    return 0;
}

static const char *REC =
    "{\"stelerec\":1,\"label\":\"qemu1\",\"created\":\"2026-12-09T10:00:00Z\",\"source\":\"test\",\"t0\":1000.000}\n"
    "{\"dt\":0.000,\"k\":\"cr\",\"p\":\"/pps/demo/hvac/status\",\"type\":\"obj\"}\n"
    "{\"dt\":0.100,\"k\":\"w\",\"p\":\"/pps/demo/hvac/status\",\"a\":[[\"temp_c\",\"n\",\"21.5\",\"\"],[\"mode\",\"\",\"auto\",\"\"]],\"d\":[]}\n"
    "{\"dt\":0.200,\"k\":\"w\",\"p\":\"/pps/demo/hvac/status\",\"a\":[[\"temp_c\",\"n\",\"22.0\",\"\"]],\"d\":[\"mode\"]}\n"
    "{\"dt\":0.300,\"k\":\"w\",\"p\":\"/pps/demo/hvac/status\",\"a\":[[\"cut\",\"\",\"x\",\"\"]],\"d\":[],\"vt\":[5]}\n"
    "{\"dt\":0.400,\"k\":\"tr\",\"p\":\"/pps/demo/hvac/status\"}\n"
    "{\"dt\":0.500,\"k\":\"w\",\"p\":\"/pps/demo/hvac/status\",\"a\":[[\"fan\",\"n\",\"3\",\"\"]],\"d\":[]}\n"
    "{\"dt\":0.600,\"k\":\"hello\",\"ver\":\"x\",\"pid\":1,\"mount\":\"/pps\",\"sync\":\"a\",\"dir\":null,\"boot\":1,\"limits\":{}}\n";

typedef struct rpl_fixture {
    stele_tree_t *t;
    srec_target_t target;
    srec_file_t f;
    fake_clk_t clk;
    srec_replay_opts_t o;
    srec_replay_stats_t st;
} rpl_fixture_t;

static int rpl_setup(rpl_fixture_t *x, const char *rec, double speed, uint64_t jump)
{
    size_t errline;
    char err[256];

    memset(x, 0, sizeof *x);
    if (srec_load_buf(rec, strlen(rec), &x->f, &errline, err, sizeof err))
        return -1;
    x->t = stele_tree_new(NULL);
    if (srec_target_tree(x->t, "/pps", &x->target))
        return -1;
    x->clk.now = 1000000000ull;
    x->clk.jump = jump;
    memset(&x->o, 0, sizeof x->o);
    x->o.speed = speed;
    x->o.loops = 1;
    x->o.mono_ns = fk_mono;
    x->o.mono_ctx = &x->clk;
    x->o.sleep_until = fk_sleep;
    x->o.sleep_ctx = &x->clk;
    return 0;
}

static void rpl_teardown(rpl_fixture_t *x)
{
    stele_free(x->target.ctx);
    srec_file_free(&x->f);
    stele_tree_free(x->t);
}

static void rpl_002(void)
{
    rpl_fixture_t x;
    stele_node_t *n;

    T_BEGIN("T-RPL-002 (host)", "replay at -s 1 applies lines in order and reports late lines");
    CHECK_EQ(rpl_setup(&x, REC, 1, 0), 0);
    CHECK_EQ(srec_replay(&x.f, &x.target, &x.o, &x.st), 0);
    CHECK_EQ(x.st.applied, 5);          /* the hello line is ignored */
    CHECK_EQ(x.st.ignored, 1);
    CHECK_EQ(x.st.skipped, 1);          /* the w with vt */
    CHECK_EQ(x.st.late, 0);
    n = stele_tree_lookup(x.t, "demo/hvac/status");
    CHECK(n != NULL);
    if (n) {
        const stele_attr_t *fan = stele_node_attr(n, "fan");
        CHECK(fan && fan->vlen == 1 && fan->value[0] == '3');
        CHECK(stele_node_attr(n, "temp_c") == NULL);  /* tr removed it */
        CHECK(stele_node_attr(n, "cut") == NULL);     /* vt line was skipped */
    }
    rpl_teardown(&x);

    /* a target that is 50 ms late on every line */
    CHECK_EQ(rpl_setup(&x, REC, 1, 50000000ull), 0);
    CHECK_EQ(srec_replay(&x.f, &x.target, &x.o, &x.st), 0);
    CHECK_EQ(x.st.late, 5);             /* every timed line; skipped ones are not timed */
    rpl_teardown(&x);
    T_END();
}

static void rpl_003(void)
{
    rpl_fixture_t x;
    int ok;

    T_BEGIN("T-RPL-003 (host)", "speed factors and -s 0");
    CHECK_EQ(rpl_setup(&x, REC, 4, 0), 0);
    CHECK_EQ(srec_replay(&x.f, &x.target, &x.o, &x.st), 0);
    ok = x.clk.ndues == 5;      /* the vt line is skipped, the hello ignored */
    if (ok) {
        /* dt 0.1 apart at 4x: the slots are 25 ms apart and do not drift */
        uint64_t base = x.clk.dues[0];
        ok = x.clk.dues[0] == base && x.clk.dues[1] == base + 25000000ull &&
             x.clk.dues[2] == base + 50000000ull && x.clk.dues[4] == base + 125000000ull;
    }
    CHECK(ok);
    CHECK_EQ(x.st.late, 0);
    rpl_teardown(&x);

    CHECK_EQ(rpl_setup(&x, REC, 0, 0), 0);
    CHECK_EQ(srec_replay(&x.f, &x.target, &x.o, &x.st), 0);
    CHECK_EQ(x.clk.ndues, 0);           /* as fast as possible: no sleeps */
    CHECK_EQ(x.st.applied, 5);
    rpl_teardown(&x);
    T_END();
}

static void rpl_004(void)
{
    rpl_fixture_t x;
    srec_remap_t rm[1];

    T_BEGIN("T-RPL-004 (host)", "--remap rewrites paths");
    CHECK_EQ(rpl_setup(&x, REC, 0, 0), 0);
    snprintf(rm[0].from, sizeof rm[0].from, "/pps/demo");
    snprintf(rm[0].to, sizeof rm[0].to, "/pps/test");
    x.o.remaps = rm;
    x.o.nremaps = 1;
    CHECK_EQ(srec_replay(&x.f, &x.target, &x.o, &x.st), 0);
    CHECK(stele_tree_lookup(x.t, "test/hvac/status") != NULL);
    CHECK(stele_tree_lookup(x.t, "demo/hvac/status") == NULL);
    rpl_teardown(&x);
    T_END();
}

static void rpl_005(void)
{
    rpl_fixture_t x;
    char *buf = NULL;
    size_t blen = 0;
    FILE *out = open_memstream(&buf, &blen);

    T_BEGIN("T-RPL-005 (host)", "-n dry run prints the writes and performs none");
    CHECK_EQ(rpl_setup(&x, REC, 0, 0), 0);
    x.o.dry = 1;
    x.o.out = out;
    CHECK_EQ(srec_replay(&x.f, &x.target, &x.o, &x.st), 0);
    fclose(out);
    CHECK_EQ(x.st.applied, 5);
    CHECK(stele_tree_lookup(x.t, "demo/hvac/status") == NULL);   /* nothing happened */
    CHECK(strstr(buf, "create obj /pps/demo/hvac/status") != NULL);
    CHECK(strstr(buf, "write /pps/demo/hvac/status temp_c:n:21.5 mode::auto") != NULL);
    CHECK(strstr(buf, "write /pps/demo/hvac/status temp_c:n:22.0 -mode") != NULL);
    CHECK(strstr(buf, "truncate /pps/demo/hvac/status") != NULL);
    free(buf);
    rpl_teardown(&x);
    T_END();
}

/* ---- T-RPL-006: invalid files ------------------------------------------- */

static void rpl_006(void)
{
    static const char *const hdr =
        "{\"stelerec\":1,\"label\":\"l\",\"created\":\"2026-12-09T10:00:00Z\",\"source\":\"t\",\"t0\":1.000}\n";
    static const char *const good =
        "{\"dt\":0.000,\"k\":\"cr\",\"p\":\"/pps/a\",\"type\":\"obj\"}\n";
    struct {
        const char *text;
        size_t line;
    } bad[] = {
        {"not json\n", 1},
        {"{\"stelerec\":2,\"label\":\"l\",\"created\":\"c\",\"source\":\"s\",\"t0\":1}\n", 1},
        {"{\"stelerec\":1,\"label\":\"l\"}\n", 1},
        {"", 1},
    };
    srec_file_t f;
    size_t errline;
    char err[256];

    T_BEGIN("T-RPL-006", "invalid files fail with the line number");
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        int rc = srec_load_buf(bad[i].text, strlen(bad[i].text), &f, &errline, err, sizeof err);
        CHECK(rc == -1 && errline == bad[i].line);
    }
    {
        char b1[512], b2[512], b3[512], b4[512];

        snprintf(b1, sizeof b1, "%snot json\n", hdr);
        CHECK(srec_load_buf(b1, strlen(b1), &f, &errline, err, sizeof err) == -1 && errline == 2);
        snprintf(b2, sizeof b2, "%s{\"dt\":0.0,\"k\":\"nope\"}\n", hdr);
        CHECK(srec_load_buf(b2, strlen(b2), &f, &errline, err, sizeof err) == -1 && errline == 2);
        snprintf(b3, sizeof b3, "%s%s{\"dt\":0.1,\"k\":\"tr\"}\n", hdr, good);
        CHECK(srec_load_buf(b3, strlen(b3), &f, &errline, err, sizeof err) == -1 && errline == 3);
        /* dt going backwards is reported on its own line */
        snprintf(b4, sizeof b4, "%s{\"dt\":0.5,\"k\":\"tr\",\"p\":\"/pps/a\"}\n{\"dt\":0.4,\"k\":\"tr\",\"p\":\"/pps/a\"}\n", hdr);
        CHECK(srec_load_buf(b4, strlen(b4), &f, &errline, err, sizeof err) == -1 && errline == 3);
    }
    /* a header alone is a valid, empty recording */
    CHECK(srec_load_buf(hdr, strlen(hdr), &f, &errline, err, sizeof err) == 0 && f.n == 0);
    srec_file_free(&f);
    {
        char b5[512];
        /* a bad attribute name in a w line */
        snprintf(b5, sizeof b5, "%s{\"dt\":0.0,\"k\":\"w\",\"p\":\"/pps/a\",\"a\":[[\"1bad\",\"\",\"v\",\"\"]],\"d\":[]}\n", hdr);
        CHECK(srec_load_buf(b5, strlen(b5), &f, &errline, err, sizeof err) == -1 && errline == 2);
    }
    T_END();
}

/* ---- T-RPL-020 (host): journal conversion -------------------------------- */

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

static void rpl_020(void)
{
    char dir[] = "/tmp/stele-rpl-020-XXXXXX";
    stele_persist_opts_t o;
    stele_tree_t *t = NULL;
    stele_recovery_t info;
    stele_node_t *a, *b;
    char jpath[300];
    char *buf = NULL;
    size_t blen = 0;
    FILE *out;
    srec_jstats_t st;
    srec_file_t f;
    size_t errline;
    char err[256];
    int has_cr = 0, has_w = 0, has_rm = 0, has_tr = 0;

    T_BEGIN("T-RPL-020 (host)", "a journal converts to a recording with dt from time_ns");
    CHECK(mkdtemp(dir) != NULL);
    memset(&o, 0, sizeof o);
    o.dir = dir;
    o.sync = STELE_SYNC_ALWAYS;
    CHECK_EQ(stele_tree_open(&o, &t, &info), 0);
    stele_tree_mkdir(t, "j", 0755, 0, 0, NULL, NULL);
    a = mkobj(t, "j/a");
    b = mkobj(t, "j/b");
    th_write(t, a, "x:n:1\ny::two\n");
    th_write(t, a, "x:n:2\n-y\n");
    stele_truncate(t, b, NULL, NULL);
    stele_tree_unlink(t, "j/b", NULL);
    stele_tree_abandon(t);              /* kill -9: the journal keeps everything */

    snprintf(jpath, sizeof jpath, "%s/journal", dir);
    out = open_memstream(&buf, &blen);
    CHECK_EQ(srec_from_journal(jpath, "/pps", out, &st), 0);
    fclose(out);
    CHECK(st.records >= 5);
    CHECK(st.lines >= 5);
    CHECK(srec_load_buf(buf, blen, &f, &errline, err, sizeof err) == 0);
    for (size_t i = 0; i < f.n; i++) {
        has_cr |= f.lines[i].kind == SREC_CR && strcmp(f.lines[i].path, "/pps/j/a") == 0;
        has_w |= f.lines[i].kind == SREC_W && strcmp(f.lines[i].path, "/pps/j/a") == 0;
        has_rm |= f.lines[i].kind == SREC_RM && strcmp(f.lines[i].path, "/pps/j/b") == 0;
        has_tr |= f.lines[i].kind == SREC_TR && strcmp(f.lines[i].path, "/pps/j/b") == 0;
    }
    CHECK(has_cr && has_w && has_rm && has_tr);
    {
        /* the write of x=2 with the deletion of y decodes as one w line */
        int found = 0;
        for (size_t i = 0; i < f.n; i++) {
            if (f.lines[i].kind == SREC_W && f.lines[i].nd == 1 &&
                strcmp(f.lines[i].d[0], "y") == 0)
                found = 1;
        }
        CHECK(found);
    }
    /* and the recording replays: final state has j/a with x=2 and no y */
    {
        stele_tree_t *t2 = stele_tree_new(NULL);
        srec_target_t target;
        srec_replay_opts_t ro;
        srec_replay_stats_t rst;
        stele_node_t *n;

        CHECK_EQ(srec_target_tree(t2, "/pps", &target), 0);
        memset(&ro, 0, sizeof ro);
        ro.speed = 0;
        ro.loops = 1;
        CHECK_EQ(srec_replay(&f, &target, &ro, &rst), 0);
        n = stele_tree_lookup(t2, "j/a");
        CHECK(n != NULL);
        if (n) {
            const stele_attr_t *x = stele_node_attr(n, "x");
            CHECK(x && x->vlen == 1 && x->value[0] == '2');
            CHECK(stele_node_attr(n, "y") == NULL);
        }
        CHECK(stele_tree_lookup(t2, "j/b") == NULL);
        stele_free(target.ctx);
        stele_tree_free(t2);
    }
    srec_file_free(&f);
    free(buf);

    CHECK_EQ(srec_from_journal("/etc/hostname", "/pps", stderr, &st), EBADMSG);
    rm_rf(dir);
    T_END();
}

/* ---- T-INS-010: exported recording round trip ----------------------------- */

typedef struct mem_sink {
    char text[128][1400];
    size_t len[128];
    int n;
} mem_sink_t;

static int sink_send(void *ctx, const char *data, size_t len)
{
    mem_sink_t *m = ctx;

    if (m->n < 128 && len < 1400) {
        memcpy(m->text[m->n], data, len);
        m->len[m->n] = len;
        m->n++;
    }
    return 0;
}

static uint64_t ins_clock(void *ctx)
{
    (void)ctx;
    return 1796810400ull * 1000000000ull;
}

static void ins_010(void)
{
    stele_tree_t *t = stele_tree_new(NULL);
    stele_ev_opts_t eo;
    stele_ev_t *ev;
    stele_ev_sink_t sink;
    mem_sink_t m;
    char path[] = "/tmp/stele-ins-010-XXXXXX";
    FILE *out;
    stele_sbuf_t sb;
    srec_file_t f;
    size_t errline;
    char err[256];
    const char *bin = getenv("STELE_REPLAY_BIN");
    int fd;

    T_BEGIN("T-INS-010", "export produces a .stelerec that stele-replay -n accepts");
    memset(&m, 0, sizeof m);
    memset(&eo, 0, sizeof eo);
    eo.src = "qemu1";
    eo.now_ns = ins_clock;
    ev = stele_ev_new(&eo);
    sink.ctx = &m;
    sink.send = sink_send;
    sink.close = NULL;
    CHECK_EQ(stele_ev_add_sink(ev, &sink, 0), 0);
    CHECK_EQ(stele_ev_attach(ev, t), 0);
    {
        stele_ev_hello_t h = {0};

        h.pid = 100;
        h.sync = "group:50";
        h.dir = NULL;
        h.boot = 1;
        h.limits = NULL;
        stele_ev_hello(ev, &h);
    }
    stele_tree_mkdir(t, "demo", 0755, 0, 0, NULL, NULL);
    stele_node_t *a = mkobj(t, "demo/status");
    th_write(t, a, "temp_c:n:21.5\nmode::auto\n");
    th_write(t, a, "temp_c:n:22.0\n-mode\n");
    stele_truncate(t, a, NULL, NULL);
    th_write(t, a, "fan:n:3\n");
    stele_tree_unlink(t, "demo/status", NULL);

    fd = mkstemp(path);
    CHECK(fd >= 0);
    out = fdopen(fd, "w");
    {
        srec_header_t h;

        memset(&h, 0, sizeof h);
        snprintf(h.label, sizeof h.label, "qemu1");
        srec_iso8601(1796810400.0, h.created);
        snprintf(h.source, sizeof h.source, "export");
        h.t0 = 1796810400.0;
        stele_sbuf_init(&sb);
        srec_put_header(&sb, &h);
        fwrite(sb.p, 1, sb.len, out);
    }
    {
        int nlines = 0;
        for (int i = 0; i < m.n; i++) {
            sb.len = 0;
            if (srec_event_to_line(m.text[i], m.len[i], 1796810400.0, &sb) == 0) {
                fwrite(sb.p, 1, sb.len, out);
                nlines++;
            }
        }
        CHECK(nlines == m.n);
    }
    stele_sbuf_free(&sb);
    fclose(out);
    CHECK(srec_load(path, &f, &errline, err, sizeof err) == 0);
    {
        int cr = 0, w = 0, tr = 0, rm = 0, other = 0;
        for (size_t i = 0; i < f.n; i++) {
            cr += f.lines[i].kind == SREC_CR;
            w += f.lines[i].kind == SREC_W;
            tr += f.lines[i].kind == SREC_TR;
            rm += f.lines[i].kind == SREC_RM;
            other += f.lines[i].kind == SREC_OTHER;
        }
        CHECK(cr >= 1 && w >= 2 && tr == 1 && rm == 1 && other >= 1);
    }
    srec_file_free(&f);
    if (bin && bin[0]) {
        char cmd[600];
        int rc;

        snprintf(cmd, sizeof cmd, "%s -n %s >/dev/null 2>&1", bin, path);
        rc = system(cmd);
        CHECK(rc == 0);
    } else {
        T_DIAG("STELE_REPLAY_BIN not set, binary round trip not run");
        CHECK(0);
    }
    unlink(path);
    stele_ev_free(ev);
    stele_tree_free(t);
    T_END();
}

/* ---- T-RPL-007: the POSIX target creates missing directories (D-84) ------- */

static void rpl_007(void)
{
    char dir[] = "/tmp/stele-rpl-007-XXXXXX";
    char to[300], p[400], gone[] = "/stele-rpl-007-no-such-mount";
    srec_remap_t rm[2];
    rpl_fixture_t x;
    struct stat sb;
    srec_target_t px;

    T_BEGIN("T-RPL-007", "the POSIX target creates missing directories, -n creates nothing");
    CHECK(mkdtemp(dir) != NULL);
    CHECK_EQ(srec_target_posix(NULL, &px), 0);
    snprintf(to, sizeof to, "%s", dir);
    snprintf(rm[0].from, sizeof rm[0].from, "/pps");
    snprintf(rm[0].to, sizeof rm[0].to, "%s", to);

    CHECK_EQ(rpl_setup(&x, REC, 0, 0), 0);
    stele_free(x.target.ctx);
    x.target = px;
    x.o.remaps = rm;
    x.o.nremaps = 1;
    x.o.dry = 1;
    x.o.out = fopen("/dev/null", "w");
    CHECK_EQ(srec_replay(&x.f, &x.target, &x.o, &x.st), 0);
    fclose(x.o.out);
    snprintf(p, sizeof p, "%s/demo", dir);
    CHECK(stat(p, &sb) != 0);           /* a dry run creates nothing */

    x.o.dry = 0;
    x.o.out = NULL;
    CHECK_EQ(srec_replay(&x.f, &x.target, &x.o, &x.st), 0);
    snprintf(p, sizeof p, "%s/demo/hvac", dir);
    CHECK(stat(p, &sb) == 0 && S_ISDIR(sb.st_mode));
    snprintf(p, sizeof p, "%s/demo/hvac/status", dir);
    CHECK(stat(p, &sb) == 0 && S_ISREG(sb.st_mode));
    CHECK_EQ(srec_replay(&x.f, &x.target, &x.o, &x.st), 0);   /* directories exist already */

    /* the top-level directory (the mount point) is never created */
    snprintf(rm[1].from, sizeof rm[1].from, "/pps/demo");
    snprintf(rm[1].to, sizeof rm[1].to, "%s/a/b", gone);
    rm[0] = rm[1];
    x.o.nremaps = 1;
    CHECK_EQ(srec_replay(&x.f, &x.target, &x.o, &x.st), 2);
    CHECK_EQ(x.st.err, ENOENT);
    CHECK(stat(gone, &sb) != 0);
    rpl_teardown(&x);
    rm_rf(dir);
    T_END();
}

int main(void)
{
    rpl_001();
    rpl_002();
    rpl_003();
    rpl_004();
    rpl_005();
    rpl_006();
    rpl_020();
    rpl_007();
    ins_010();
    printf("1..9\n");
    printf("# tests 9 pass %d fail %d skip %d\n", 9 - tap_fail - tap_skip, tap_fail, tap_skip);
    return tap_fail != 0;
}
