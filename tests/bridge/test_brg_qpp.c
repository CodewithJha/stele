/* SPDX-License-Identifier: Apache-2.0 */
/* QPP-U1 to QPP-U4: the QPP mirror of stele-bridge, on the host, against the FAKE QPP in
 * tests/support/fakeqpp.c. Nothing here runs QPP; the guest tests in docs/evidence/qpp/ do.
 * Time is virtual, PPS is in-process. */
#define _POSIX_C_SOURCE 200809L
#include "../support/fakeqpp.h"
#include "brg_fix.h"
#include "qpp.h"

#define CFG                                                                                      \
    "[bridge]\nmount = /pps\nlabel = t1\n[export]\npath = /pps/demo/hvac/**\n"                   \
    "[mqtt]\nbroker = h:1\n[qpp]\nenabled = yes\nroot = /dev/qpp/stele\n"
#define QD "/dev/qpp/stele/demo/hvac/status/"
#define OBJ "demo/hvac/status"
#define MQ "stele/t1/state/demo/hvac/status/"

static fq_t *start(env_t *e, const char *initial, int qpp_up)
{
    fq_t *f;

    env_init(e, CFG, 0);
    if (initial)
        th_write(e->tree, env_obj(e, OBJ), initial);
    f = fq_new("/dev/qpp");
    fq_set_up(f, qpp_up);
    e->qio = fq_io(f);
    env_start(e, 0, NULL);
    return f;
}

static void done(env_t *e, fq_t *f)
{
    env_free(e);
    fq_free(f);
}

static int has(fq_t *f, const char *path, const char *type, const char *text)
{
    const char *t = NULL, *v = NULL;

    if (!fq_get(f, path, &t, &v)) {
        printf("# no value file %s\n", path);
        return 0;
    }
    if (strcmp(t, type) != 0 || strcmp(v, text) != 0) {
        printf("# %s is %s '%s', wanted %s '%s'\n", path, t, v, type, text);
        return 0;
    }
    return 1;
}

static sb_qpp_stats_t qs(env_t *e)
{
    sb_qpp_stats_t s;

    sb_bridge_qpp_stats(e->br, &s);
    return s;
}

static void write_obj(env_t *e, const char *text)
{
    th_write(e->tree, env_find(e, OBJ), text);
}

static void test_u1(void)
{
    sb_config_t c;
    char err[128], out[512];
    env_t e;
    fq_t *f;

    T_BEGIN("QPP-U1", "mapping: PPS paths to QPP paths, names QPP refuses");
    sb_cfg_init(&c);
    CHECK_EQ(sb_cfg_parse(&c, CFG, strlen(CFG), err, sizeof err), 0);
    CHECK_EQ(sb_cfg_finish(&c, 0, err, sizeof err), 0);
    CHECK_EQ(sb_qpp_map_path(&c, "/pps/" OBJ, "temp_c", out, sizeof out), 0);
    CHECK_STR(out, QD "temp_c");
    CHECK_EQ(sb_qpp_map_path(&c, "/pps/demo/hvac/a b", "Mode-1_x", out, sizeof out), 0);
    CHECK_STR(out, "/dev/qpp/stele/demo/hvac/a b/Mode-1_x");
    CHECK_EQ(sb_qpp_map_path(&c, "/pps/" OBJ, "a.b", out, sizeof out), EINVAL);
    CHECK_EQ(sb_qpp_map_path(&c, "/pps/demo/hvac/x.y", "z", out, sizeof out), EINVAL);
    CHECK_EQ(sb_qpp_map_path(&c, "/pps/demo/hvac/x?y", "z", out, sizeof out), EINVAL);
    CHECK_EQ(sb_qpp_map_path(&c, "/pps/" OBJ, "a/b", out, sizeof out), EINVAL);
    CHECK_EQ(sb_qpp_map_path(&c, "/pps/" OBJ, "", out, sizeof out), EINVAL);
    CHECK_EQ(sb_qpp_map_path(&c, "/other/demo/o", "a", out, sizeof out), EINVAL);
    CHECK_EQ(sb_qpp_map_path(&c, "/pps/" OBJ, "temp_c", out, 10), ENAMETOOLONG);
    sb_cfg_init(&c);
    CHECK_EQ(sb_cfg_parse(&c, CFG "x = y\n", strlen(CFG "x = y\n"), err, sizeof err), -1);

    f = start(&e, "temp_c:n:21.5\nmode::auto\na.b::x\n", 1);
    th_write(e.tree, env_obj(&e, "demo/hvac/x.y"), "z::1\n");
    env_run(&e, 300);
    CHECK(fq_is_dir(f, "/dev/qpp/stele"));
    CHECK(fq_is_dir(f, "/dev/qpp/stele/demo"));
    CHECK(fq_is_dir(f, "/dev/qpp/stele/demo/hvac"));
    CHECK(fq_is_dir(f, "/dev/qpp/stele/demo/hvac/status"));
    CHECK(has(f, QD "temp_c", "double", "21.5"));
    CHECK(has(f, QD "mode", "string", "auto"));
    CHECK(!fq_get(f, QD "a.b", NULL, NULL));
    CHECK(!fq_is_dir(f, "/dev/qpp/stele/demo/hvac/x.y"));
    CHECK_EQ(qs(&e).rejected, 2);
    /* the refused names are counted once, not once per update */
    write_obj(&e, "a.b::y\n");
    th_write(e.tree, env_find(&e, "demo/hvac/x.y"), "z::2\n");
    env_run(&e, 300);
    CHECK_EQ(qs(&e).rejected, 2);
    CHECK_EQ(fq_n_files(f), 2);
    done(&e, f);
    T_END();
}

static void test_u2(void)
{
    env_t e;
    fq_t *f;

    T_BEGIN("QPP-U2", "type choice at first sight, and type conflicts");
    CHECK_EQ(sb_qpp_pick_type("n", "21.5", 4), SB_QT_DOUBLE);
    CHECK_EQ(sb_qpp_pick_type("n", "-3", 2), SB_QT_DOUBLE);
    CHECK_EQ(sb_qpp_pick_type("n", "1e3", 3), SB_QT_DOUBLE);
    CHECK_EQ(sb_qpp_pick_type("n", "abc", 3), SB_QT_STRING);
    CHECK_EQ(sb_qpp_pick_type("n", "", 0), SB_QT_STRING);
    CHECK_EQ(sb_qpp_pick_type("n", "nan", 3), SB_QT_STRING);
    CHECK_EQ(sb_qpp_pick_type("n", "1e999", 5), SB_QT_STRING);
    CHECK_EQ(sb_qpp_pick_type("n", "0x10", 4), SB_QT_STRING);
    CHECK_EQ(sb_qpp_pick_type("b", "true", 4), SB_QT_BOOL);
    CHECK_EQ(sb_qpp_pick_type("b", "false", 5), SB_QT_BOOL);
    CHECK_EQ(sb_qpp_pick_type("b", "1", 1), SB_QT_STRING);
    CHECK_EQ(sb_qpp_pick_type("", "21.5", 4), SB_QT_STRING);
    CHECK_EQ(sb_qpp_pick_type("c", "x", 1), SB_QT_STRING);
    CHECK_EQ(sb_qpp_pick_type("b64", "AAAA", 4), SB_QT_STRING);
    CHECK_EQ(sb_qpp_pick_type("json", "{}", 2), SB_QT_STRING);
    CHECK(sb_qpp_fits(SB_QT_STRING, "anything at all", 15));
    CHECK(!sb_qpp_fits(SB_QT_DOUBLE, "x", 1));
    CHECK(!sb_qpp_fits(SB_QT_BOOL, "yes", 3));
    CHECK_STR(sb_qpp_type_name(SB_QT_BOOL), "boolean");

    f = start(&e, "t:n:21.5\nflag:b:true\nmode::auto\nc:c:12\nj:n:abc\n", 1);
    env_run(&e, 300);
    CHECK(has(f, QD "t", "double", "21.5"));
    CHECK(has(f, QD "flag", "boolean", "true"));
    CHECK(has(f, QD "mode", "string", "auto"));
    CHECK(has(f, QD "c", "string", "12"));
    CHECK(has(f, QD "j", "string", "abc"));
    write_obj(&e, "t:n:oops\n");
    env_run(&e, 100);
    CHECK(has(f, QD "t", "double", "21.5"));        /* the old value stays */
    CHECK_EQ(qs(&e).type_conflicts, 1);
    write_obj(&e, "flag:b:maybe\n");
    env_run(&e, 100);
    CHECK(has(f, QD "flag", "boolean", "true"));
    CHECK_EQ(qs(&e).type_conflicts, 2);
    write_obj(&e, "t:n:1e3\nflag:b:false\nmode::7\nj:n:5\n");
    env_run(&e, 100);
    CHECK(has(f, QD "t", "double", "1e3"));
    CHECK(has(f, QD "flag", "boolean", "false"));
    CHECK(has(f, QD "mode", "string", "7"));
    CHECK(has(f, QD "j", "string", "5"));
    CHECK_EQ(qs(&e).type_conflicts, 2);
    CHECK_EQ(qs(&e).rejected, 0);
    /* the br event of the qpp link carries the counters, and map events name the QPP path */
    env_run(&e, 1500);
    CHECK(e.nqbr > 0);
    CHECK_EQ(e.last_qbr.type_conflicts, 2);
    CHECK_EQ(e.last_qbr.published, qs(&e).written);
    CHECK_STR(e.last_qbr.link, "qpp");
    int mapped = 0;
    for (int i = 0; i < e.nmap && i < 32; i++)
        mapped += strstr(e.maps[i], "/dev/qpp/stele/demo/hvac/status/flag") != NULL;
    CHECK_EQ(mapped, 1);
    done(&e, f);
    T_END();
}

static void test_u3(void)
{
    env_t e;
    fq_t *f;
    char w[64];

    T_BEGIN("QPP-U3", "latest value per attribute: a burst becomes one write");
    f = start(&e, "t:n:0\nu:n:0\nv:n:0\n", 1);
    env_run(&e, 300);
    int base = fq_n_puts(f);
    CHECK_EQ(base, 3);
    for (int i = 1; i <= 50; i++) {
        snprintf(w, sizeof w, "t:n:%d\nu:n:%d\n", i, i * 2);
        write_obj(&e, w);
    }
    env_run(&e, 100);
    CHECK_EQ(fq_n_puts(f) - base, 2);               /* t and u once each, v untouched */
    CHECK(has(f, QD "t", "double", "50"));
    CHECK(has(f, QD "u", "double", "100"));
    CHECK(has(f, QD "v", "double", "0"));
    CHECK_EQ(qs(&e).attrs, 3);
    /* one change per step is one write each */
    write_obj(&e, "t:n:51\n");
    env_run(&e, 100);
    write_obj(&e, "t:n:52\n");
    env_run(&e, 100);
    CHECK_EQ(fq_n_puts(f) - base, 4);
    done(&e, f);
    T_END();
}

static void mkdirs(fq_t *f, const char *path)
{
    sb_qpp_io_t io = fq_io(f);
    char p[256];

    for (size_t i = strlen("/dev/qpp") + 1; path[i]; i++)
        if (path[i] == '/') {
            snprintf(p, sizeof p, "%.*s", (int)i, path);
            io.ops->mkdir(io.ctx, p);
        }
    io.ops->mkdir(io.ctx, path);
}

static void test_u4a(void)
{
    env_t e;
    fq_t *f;

    T_BEGIN("QPP-U4", "QPP absent at start: idle, retry every 5 s, MQTT unaffected, then resync");
    f = start(&e, "temp_c:n:21.5\n", 0);
    env_run(&e, 300);
    CHECK_STR(qs(&e).state, "waiting");
    CHECK_EQ(fq_n_files(f), 0);
    CHECK_STR(env_stats(&e).state, "connected");
    CHECK_STR(fb_retained_text(&e.fb, MQ "temp_c"), "21.5");
    fq_set_up(f, 1);
    env_run(&e, 3000);                              /* the next look is 5 s after the first */
    CHECK_STR(qs(&e).state, "waiting");
    CHECK_EQ(fq_n_files(f), 0);
    env_run(&e, 3000);
    CHECK_STR(qs(&e).state, "connected");
    CHECK(has(f, QD "temp_c", "double", "21.5"));
    CHECK_EQ(qs(&e).resyncs, 1);
    write_obj(&e, "temp_c:n:22\n");
    env_run(&e, 100);
    CHECK(has(f, QD "temp_c", "double", "22"));
    CHECK_STR(fb_retained_text(&e.fb, MQ "temp_c"), "22");
    done(&e, f);
    T_END();
}

static void test_u4b(void)
{
    env_t e;
    fq_t *f;

    T_BEGIN("QPP-U4", "QPP disappears while running: wait, then rewrite the current state");
    f = start(&e, "temp_c:n:21.5\nmode::auto\n", 1);
    env_run(&e, 300);
    CHECK(has(f, QD "mode", "string", "auto"));
    fq_set_up(f, 0);
    env_run(&e, 3000);
    CHECK_STR(qs(&e).state, "waiting");
    write_obj(&e, "temp_c:n:23\n-mode\n");         /* changes while QPP is away */
    env_run(&e, 300);
    CHECK_STR(fb_retained_text(&e.fb, MQ "temp_c"), "23");
    fq_set_up(f, 1);                                /* a restarted QPP is empty */
    env_run(&e, 7000);
    CHECK_STR(qs(&e).state, "connected");
    CHECK(has(f, QD "temp_c", "double", "23"));
    CHECK(!fq_get(f, QD "mode", NULL, NULL));
    CHECK_EQ(qs(&e).resyncs, 2);
    CHECK_EQ(qs(&e).stale, 0);
    done(&e, f);
    T_END();
}

static void test_u4f(void)
{
    env_t e;
    fq_t *f;

    T_BEGIN("QPP-U4", "QPP stopped and started again between two looks: the empty QPP is noticed and refilled");
    f = start(&e, "temp_c:n:21.5\n", 1);
    env_run(&e, 300);
    CHECK(has(f, QD "temp_c", "double", "21.5"));
    fq_set_up(f, 0);
    fq_set_up(f, 1);                                /* the mount never looks absent to the mirror */
    CHECK(!fq_get(f, QD "temp_c", NULL, NULL));
    env_run(&e, 12000);
    CHECK_STR(qs(&e).state, "connected");
    CHECK(has(f, QD "temp_c", "double", "21.5"));
    CHECK_EQ(qs(&e).resyncs, 2);
    done(&e, f);
    T_END();
}

static void test_u4c(void)
{
    env_t e;
    fq_t *f;

    T_BEGIN("QPP-U4", "steled restarts: reopen the streams and resync");
    f = start(&e, "temp_c:n:21.5\n", 1);
    env_run(&e, 300);
    sb_pps_mem_set_down(e.mem, 1);
    env_run(&e, 1000);
    CHECK_STR(qs(&e).state, "pps_lost");
    write_obj(&e, "temp_c:n:30.5\nnew::x\n");
    env_run(&e, 1000);
    sb_pps_mem_set_down(e.mem, 0);
    env_run(&e, 3000);
    CHECK_STR(qs(&e).state, "connected");
    CHECK(has(f, QD "temp_c", "double", "30.5"));
    CHECK(has(f, QD "new", "string", "x"));
    CHECK(qs(&e).resyncs >= 2);
    write_obj(&e, "temp_c:n:31\n");
    env_run(&e, 100);
    CHECK(has(f, QD "temp_c", "double", "31"));
    done(&e, f);
    T_END();
}

static void test_u4d(void)
{
    env_t e;
    fq_t *f;

    T_BEGIN("QPP-U4", "write errors are counted and dropped, MQTT keeps going, a type clash is replaced");
    f = start(&e, "temp_c:n:21.5\n", 1);
    env_run(&e, 300);
    fq_fail_puts(f, 1, EIO);
    write_obj(&e, "temp_c:n:22\n");
    env_run(&e, 100);
    CHECK_EQ(qs(&e).rejected, 1);
    CHECK(has(f, QD "temp_c", "double", "21.5"));
    CHECK_STR(qs(&e).state, "connected");
    write_obj(&e, "temp_c:n:23\n");
    env_run(&e, 100);
    CHECK(has(f, QD "temp_c", "double", "23"));
    CHECK_STR(fb_retained_text(&e.fb, MQ "temp_c"), "23");
    CHECK_EQ(env_stats(&e).rejected, 0);
    /* a permanently failing QPP does not hold up MQTT */
    fq_fail_puts(f, 100000, EIO);
    for (int i = 0; i < 20; i++) {
        char w[32];

        snprintf(w, sizeof w, "temp_c:n:%d\n", 100 + i);
        write_obj(&e, w);
        env_run(&e, 20);
    }
    CHECK_STR(fb_retained_text(&e.fb, MQ "temp_c"), "119");
    CHECK_EQ(fb_count(&e.fb, MQ "temp_c"), 23);   /* 21.5, 22, 23 and 20 more */
    CHECK_EQ(qs(&e).rejected, 21);
    done(&e, f);

    /* an old file of the same name with another datatype is replaced once */
    env_init(&e, CFG, 0);
    th_write(e.tree, env_obj(&e, OBJ), "temp_c:n:21.5\n");
    f = fq_new("/dev/qpp");
    mkdirs(f, "/dev/qpp/stele/demo/hvac/status");
    CHECK_EQ(fq_preload(f, QD "temp_c", "string", "old"), 0);
    e.qio = fq_io(f);
    env_start(&e, 0, NULL);
    env_run(&e, 300);
    CHECK(has(f, QD "temp_c", "double", "21.5"));
    CHECK_EQ(qs(&e).rejected, 0);
    done(&e, f);
    T_END();
}

static void test_u4e(void)
{
    env_t e;
    fq_t *f;

    T_BEGIN("QPP-U4", "deletion: attribute and object are unlinked, a failed unlink is counted as stale");
    f = start(&e, "temp_c:n:21.5\nmode::auto\n", 1);
    th_write(e.tree, env_obj(&e, "demo/hvac/other"), "x::1\n");
    env_run(&e, 300);
    CHECK_EQ(fq_n_files(f), 3);
    write_obj(&e, "-mode\n");
    env_run(&e, 100);
    CHECK(!fq_get(f, QD "mode", NULL, NULL));
    CHECK(fq_get(f, QD "temp_c", NULL, NULL));
    CHECK_EQ(qs(&e).stale, 0);
    CHECK_EQ(stele_tree_unlink(e.tree, "demo/hvac/status", NULL), 0);
    env_run(&e, 100);
    CHECK(!fq_get(f, QD "temp_c", NULL, NULL));
    CHECK(!fq_is_dir(f, "/dev/qpp/stele/demo/hvac/status"));
    CHECK(fq_is_dir(f, "/dev/qpp/stele/demo/hvac/other"));
    CHECK_EQ(qs(&e).stale, 0);
    /* QPP refuses to unlink: the value stays and is counted */
    fq_fail_unlink(f, EPERM);
    th_write(e.tree, env_find(&e, "demo/hvac/other"), "y::2\n-x\n");
    env_run(&e, 100);
    CHECK(fq_get(f, "/dev/qpp/stele/demo/hvac/other/x", NULL, NULL));
    CHECK_EQ(qs(&e).stale, 1);
    CHECK(has(f, "/dev/qpp/stele/demo/hvac/other/y", "string", "2"));
    done(&e, f);
    T_END();
}

int main(void)
{
    TAP_START("brg_qpp");
    test_u1();
    test_u2();
    test_u3();
    test_u4a();
    test_u4b();
    test_u4f();
    test_u4c();
    test_u4d();
    test_u4e();
    return tap_finish();
}
