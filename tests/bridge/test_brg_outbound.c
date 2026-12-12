/* SPDX-License-Identifier: Apache-2.0 */
/* T-BRG-001 to T-BRG-006: outbound publishing and inbound writes, against the
 * in-test fake broker and the in-process PPS. Time is virtual. */
#define _POSIX_C_SOURCE 200809L
#include "brg_fix.h"

static void up(env_t *e, const char *cfg, const char *pw)
{
    env_init(e, cfg, 0);
    env_start(e, 0, pw);
    env_run(e, 300);
}

static const char *const T_HVAC = "demo/hvac/status";
#define TOPIC "stele/t1/state/demo/hvac/status/"

static void test_001(void)
{
    env_t e;
    T_BEGIN("T-BRG-001", "an attribute change is published as a retained message on the state topic");
    env_init(&e, NULL, 0);
    stele_node_t *o = env_obj(&e, T_HVAC);
    th_write(e.tree, o, "temp_c:n:22.0\nmode::auto\n");
    env_start(&e, 0, NULL);
    env_run(&e, 300);
    CHECK_EQ(e.fb.connects, 1);
    CHECK_STR(env_stats(&e).state, "connected");
    CHECK_STR(fb_retained_text(&e.fb, TOPIC "temp_c"), "22.0");
    CHECK_STR(fb_retained_text(&e.fb, TOPIC "mode"), "auto");
    const fb_pub_t *p = fb_last(&e.fb, TOPIC "temp_c");
    CHECK(p != NULL);
    if (p) {
        CHECK(p->retain);
        CHECK_EQ(p->qos, 1);
    }
    CHECK_STR(fb_retained_text(&e.fb, "stele/t1/status"), "online");
    /* a later change */
    th_write(e.tree, o, "temp_c:n:23.5\n");
    env_run(&e, 100);
    CHECK_STR(fb_retained_text(&e.fb, TOPIC "temp_c"), "23.5");
    CHECK_EQ(fb_count(&e.fb, TOPIC "mode"), 1);
    /* a value of an unexported object is not published */
    env_obj(&e, "demo/ctl/c1");
    th_write(e.tree, env_find(&e, "demo/ctl/c1"), "x:n:1\n");
    env_run(&e, 100);
    CHECK_EQ(fb_count(&e.fb, "stele/t1/state/demo/ctl/c1/x"), 0);
    /* the map events name the topic */
    CHECK(e.nmap >= 2);
    CHECK(strstr(e.maps[0], "stele/t1/state/") != NULL);
    env_free(&e);
    T_END();
}

static void test_002(void)
{
    env_t e;
    T_BEGIN("T-BRG-002", "QoS 0 publishing: no packet identifier, no acknowledgement, no window");
    env_init(&e, "[bridge]\nmount=/pps\nlabel=t1\n[export]\npath=/pps/demo/hvac/**\n"
                 "[mqtt]\nbroker=h:1\nqos=0\nretain=no\n", 0);
    stele_node_t *o = env_obj(&e, T_HVAC);
    th_write(e.tree, o, "a:n:1\n");
    e.fb.withhold_puback = 1;
    env_start(&e, 0, NULL);
    env_run(&e, 300);
    const fb_pub_t *p = fb_last(&e.fb, TOPIC "a");
    CHECK(p != NULL);
    if (p) {
        CHECK_EQ(p->qos, 0);
        CHECK_EQ(p->id, 0);
        CHECK(!p->retain);
    }
    /* 40 values with no PUBACK ever arriving: all go out */
    for (int i = 0; i < 40; i++) {
        char w[32];
        snprintf(w, sizeof w, "a:n:%d\n", 100 + i);
        th_write(e.tree, o, w);
        env_run(&e, 10);
    }
    CHECK_EQ(fb_count(&e.fb, TOPIC "a"), 41);
    CHECK_EQ(env_stats(&e).inflight, 0);
    CHECK_STR(fb_text(&e.fb, TOPIC "a"), "139");
    env_free(&e);
    T_END();
}

static void test_003(void)
{
    env_t e;
    T_BEGIN("T-BRG-003", "QoS 1 publishing: PUBACK completes a message, at most 16 in flight");
    env_init(&e, NULL, 0);
    stele_node_t *o = env_obj(&e, T_HVAC);
    th_write(e.tree, o, "a:n:1\n");
    env_start(&e, 0, NULL);
    env_run(&e, 300);
    CHECK(fb_last(&e.fb, TOPIC "a")->id != 0);
    CHECK_EQ(env_stats(&e).inflight, 0);
    CHECK_EQ(env_stats(&e).acked, 1);          /* the value; "online" goes out at QoS 0 */

    e.fb.withhold_puback = 1;
    fb_clear_pubs(&e.fb);
    for (int i = 0; i < 30; i++) {
        char w[32], nm[8];
        snprintf(nm, sizeof nm, "k%02d", i);
        snprintf(w, sizeof w, "%s:n:%d\n", nm, i);
        th_write(e.tree, o, w);
    }
    env_run(&e, 500);
    CHECK_EQ(e.fb.npubs, 16);
    CHECK_EQ(env_stats(&e).inflight, 16);
    env_run(&e, 5000);
    CHECK_EQ(e.fb.npubs, 16);          /* the 17th is held back */
    /* one PUBACK frees one slot */
    uint8_t ack[4] = {0x40, 2, (uint8_t)(e.fb.pubs[0].id >> 8), (uint8_t)e.fb.pubs[0].id};
    stele_sbuf_append(&e.fb.tx, ack, 4);
    env_run(&e, 100);
    CHECK_EQ(e.fb.npubs, 17);
    CHECK_EQ(env_stats(&e).inflight, 16);
    /* acknowledge the rest: the remaining 13 follow, 16 at most at a time */
    for (size_t i = 1; i < 17; i++) {
        uint8_t a[4] = {0x40, 2, (uint8_t)(e.fb.pubs[i].id >> 8), (uint8_t)e.fb.pubs[i].id};
        stele_sbuf_append(&e.fb.tx, a, 4);
    }
    env_run(&e, 200);
    CHECK_EQ(e.fb.npubs, 30);
    CHECK_EQ(env_stats(&e).inflight, 13);
    for (size_t i = 17; i < e.fb.npubs; i++) {
        uint8_t a[4] = {0x40, 2, (uint8_t)(e.fb.pubs[i].id >> 8), (uint8_t)e.fb.pubs[i].id};
        stele_sbuf_append(&e.fb.tx, a, 4);
    }
    env_run(&e, 200);
    CHECK_EQ(env_stats(&e).inflight, 0);
    CHECK_EQ(e.fb.connects, 1);
    env_free(&e);
    T_END();
}

static void test_004(void)
{
    env_t e;
    T_BEGIN("T-BRG-004", "deletions publish a zero-length retained payload");
    env_init(&e, NULL, 0);
    stele_node_t *o = env_obj(&e, T_HVAC);
    stele_node_t *o2 = env_obj(&e, "demo/hvac/other");
    stele_node_t *o3 = env_obj(&e, "demo/hvac/gone");
    th_write(e.tree, o, "a:n:1\nb::x\nc::y\n");
    th_write(e.tree, o2, "p::1\nq::2\n");
    th_write(e.tree, o3, "z::1\n");
    env_start(&e, 0, NULL);
    env_run(&e, 300);
    size_t len;
    CHECK(fb_retained(&e.fb, TOPIC "a", &len) != NULL);
    /* attribute deleted */
    CHECK_EQ(th_write(e.tree, o, "-a\n"), 0);
    env_run(&e, 100);
    const fb_pub_t *p = fb_last(&e.fb, TOPIC "a");
    CHECK(p && p->len == 0 && p->retain);
    CHECK(fb_retained(&e.fb, TOPIC "a", &len) == NULL);
    CHECK(fb_retained(&e.fb, TOPIC "b", &len) != NULL);
    /* object truncated: all its attributes are cleared */
    CHECK_EQ(stele_truncate(e.tree, o2, NULL, NULL), 0);
    env_run(&e, 100);
    CHECK(fb_retained(&e.fb, "stele/t1/state/demo/hvac/other/p", &len) == NULL);
    CHECK(fb_retained(&e.fb, "stele/t1/state/demo/hvac/other/q", &len) == NULL);
    CHECK(fb_retained(&e.fb, TOPIC "c", &len) != NULL);
    /* object deleted */
    CHECK_EQ(stele_tree_unlink(e.tree, "demo/hvac/gone", NULL), 0);
    env_run(&e, 100);
    CHECK(fb_retained(&e.fb, "stele/t1/state/demo/hvac/gone/z", &len) == NULL);
    p = fb_last(&e.fb, "stele/t1/state/demo/hvac/gone/z");
    CHECK(p && p->len == 0 && p->retain);
    /* an attribute that comes back is published again */
    th_write(e.tree, o, "a:n:9\n");
    env_run(&e, 100);
    CHECK_STR(fb_retained_text(&e.fb, TOPIC "a"), "9");
    env_free(&e);
    T_END();
}

static const char *const inb_cfg =
    "[bridge]\nmount=/pps\nlabel=t1\n[export]\npath=/pps/demo/hvac/**\n"
    "[mqtt]\nbroker=h:1\n"
    "[inbound]\nallow=/pps/demo/ctl/c1 enc=n\nallow=/pps/demo/ctl/sub/**\n";

static void test_005(void)
{
    env_t e;
    T_BEGIN("T-BRG-005", "an allowlisted inbound message is written to the object in /pps");
    up(&e, inb_cfg, NULL);
    CHECK_STR(e.fb.sub_filter, "stele/t1/set/#");
    CHECK_EQ(e.fb.sub_qos, 1);
    stele_node_t *c1 = env_obj(&e, "demo/ctl/c1");
    stele_tree_mkdir(e.tree, "demo/ctl/sub", 0755, 0, 0, NULL, NULL);
    stele_node_t *s1 = env_obj(&e, "demo/ctl/sub/s1");
    env_run(&e, 100);
    fb_inject_publish(&e.fb, "stele/t1/set/demo/ctl/c1/setpoint_c", "21.5", 4, 1, 77);
    env_run(&e, 100);
    CHECK_STR(th_attr(c1, "setpoint_c"), "21.5");
    const stele_attr_t *a = stele_node_attr(c1, "setpoint_c");
    CHECK(a && strcmp(a->enc, "n") == 0);
    CHECK_EQ(env_stats(&e).inbound, 1);
    CHECK_EQ(env_stats(&e).rejected, 0);
    CHECK_EQ(e.fb.puback_in, 1);          /* the QoS 1 message was acknowledged */
    /* subtree entry, empty encoding */
    fb_inject_publish(&e.fb, "stele/t1/set/demo/ctl/sub/s1/mode", "auto", 4, 0, 0);
    env_run(&e, 100);
    CHECK_STR(th_attr(s1, "mode"), "auto");
    a = stele_node_attr(s1, "mode");
    CHECK(a && a->enc[0] == '\0');
    /* empty payload writes an empty value */
    fb_inject_publish(&e.fb, "stele/t1/set/demo/ctl/c1/empty", "", 0, 0, 0);
    env_run(&e, 100);
    CHECK(th_attr(c1, "empty") != NULL && th_attr(c1, "empty")[0] == '\0');
    /* the write is published back on the state topic only if exported (it is not) */
    CHECK_EQ(fb_count(&e.fb, "stele/t1/state/demo/ctl/c1/setpoint_c"), 0);
    /* the object must exist: nothing is created */
    fb_inject_publish(&e.fb, "stele/t1/set/demo/ctl/sub/nope/mode", "x", 1, 0, 0);
    env_run(&e, 100);
    CHECK(env_find(&e, "demo/ctl/sub/nope") == NULL);
    CHECK_EQ(env_stats(&e).rejected, 1);
    env_free(&e);
    T_END();

    T_BEGIN("T-BRG-005", "inbound json payload {\"v\":...} is accepted, other shapes are rejected");
    env_init(&e, "[bridge]\nmount=/pps\nlabel=t1\n[export]\npath=/pps/demo/hvac/**\n"
                 "[mqtt]\nbroker=h:1\npayload=json\n[inbound]\nallow=/pps/demo/ctl/c1 enc=n\n", 0);
    c1 = env_obj(&e, "demo/ctl/c1");
    env_start(&e, 0, NULL);
    env_run(&e, 300);
    const char *j = "{\"v\":\"7.25\"}";
    fb_inject_publish(&e.fb, "stele/t1/set/demo/ctl/c1/sp", j, strlen(j), 1, 5);
    env_run(&e, 100);
    CHECK_STR(th_attr(c1, "sp"), "7.25");
    j = "{\"v\":\"hello\",\"enc\":\"n\"}";
    fb_inject_publish(&e.fb, "stele/t1/set/demo/ctl/c1/name", j, strlen(j), 0, 0);
    env_run(&e, 100);
    CHECK_STR(th_attr(c1, "name"), "hello");
    CHECK_EQ(env_stats(&e).rejected, 0);
    j = "{\"v\":\"x\",\"enc\":\"s\"}";   /* the allowlist entry pins enc = n */
    fb_inject_publish(&e.fb, "stele/t1/set/demo/ctl/c1/name2", j, strlen(j), 0, 0);
    env_run(&e, 100);
    CHECK(th_attr(c1, "name2") == NULL);
    CHECK_EQ(env_stats(&e).rejected, 1);
    j = "7.25";   /* not JSON in json mode */
    fb_inject_publish(&e.fb, "stele/t1/set/demo/ctl/c1/sp", j, strlen(j), 0, 0);
    env_run(&e, 100);
    CHECK_EQ(env_stats(&e).rejected, 2);
    env_free(&e);
    T_END();
}

static void test_006(void)
{
    env_t e;
    T_BEGIN("T-BRG-006", "a non-allowlisted inbound message is rejected and counted");
    up(&e, inb_cfg, NULL);
    stele_node_t *c1 = env_obj(&e, "demo/ctl/c1");
    stele_node_t *c2 = env_obj(&e, "demo/ctl/c2");
    stele_node_t *hv = env_obj(&e, T_HVAC);
    env_run(&e, 100);
    unsigned long long n0 = (unsigned long long)e.nbr;
    /* object not in the allowlist */
    fb_inject_publish(&e.fb, "stele/t1/set/demo/ctl/c2/x", "1", 1, 1, 9);
    env_run(&e, 50);
    CHECK_EQ(env_stats(&e).rejected, 1);
    CHECK(th_attr(c2, "x") == NULL);
    /* an exported object is not writable either */
    fb_inject_publish(&e.fb, "stele/t1/set/demo/hvac/status/temp_c", "1", 1, 0, 0);
    env_run(&e, 50);
    CHECK_EQ(env_stats(&e).rejected, 2);
    CHECK(th_attr(hv, "temp_c") == NULL);
    /* invalid attribute name */
    fb_inject_publish(&e.fb, "stele/t1/set/demo/ctl/c1/bad%20name", "1", 1, 0, 0);
    fb_inject_publish(&e.fb, "stele/t1/set/demo/ctl/c1/ba:d", "1", 1, 0, 0);
    env_run(&e, 50);
    CHECK_EQ(env_stats(&e).rejected, 4);
    /* newline and NUL in the payload */
    fb_inject_publish(&e.fb, "stele/t1/set/demo/ctl/c1/x", "a\nb:n:1", 7, 0, 0);
    fb_inject_publish(&e.fb, "stele/t1/set/demo/ctl/c1/y", "a\0b", 3, 0, 0);
    env_run(&e, 50);
    CHECK_EQ(env_stats(&e).rejected, 6);
    CHECK(th_attr(c1, "x") == NULL && th_attr(c1, "y") == NULL);
    /* too long a value */
    {
        static char big[40000];
        memset(big, 'v', sizeof big);
        fb_inject_publish(&e.fb, "stele/t1/set/demo/ctl/c1/z", big, sizeof big, 0, 0);
        env_run(&e, 50);
        CHECK_EQ(env_stats(&e).rejected, 7);
        CHECK(th_attr(c1, "z") == NULL);
    }
    /* no attribute component, wrong prefix */
    fb_inject_publish(&e.fb, "stele/t1/set/demo", "1", 1, 0, 0);
    env_run(&e, 50);
    CHECK_EQ(env_stats(&e).rejected, 8);
    CHECK_EQ(env_stats(&e).inbound, 0);
    env_run(&e, 1500);                        /* br events are limited to one per second */
    CHECK(strlen(e.last_error) > 0);
    CHECK((unsigned long long)e.nbr > n0);       /* a br event reported it */
    CHECK_EQ(e.last_br.rejected, 8);
    /* a rejected message is still acknowledged: no redelivery loop */
    CHECK(e.fb.puback_in >= 1);
    CHECK_STR(env_stats(&e).state, "connected");
    env_free(&e);

    /* inbound disabled: no subscription, messages are rejected */
    env_init(&e, NULL, 0);
    env_start(&e, 0, NULL);
    env_run(&e, 300);
    CHECK_EQ(e.fb.subscribes, 0);
    env_free(&e);
    T_END();
}

static const char *const mixed_cfg =
    "[bridge]\nmount = /pps\nlabel = t1\n"
    "[export]\nobject = /pps/demo/hvac/status\n"
    "[mqtt]\nbroker = h:1\n"
    "[inbound]\nallow = /pps/demo/hvac/control enc=n\n";

static void test_034(void)
{
    env_t e;

    T_BEGIN("T-BRG-034", "one directory with an exported object and an inbound object");
    env_init(&e, mixed_cfg, 0);
    stele_node_t *st = env_obj(&e, "demo/hvac/status");
    stele_node_t *ctl = env_obj(&e, "demo/hvac/control");
    stele_node_t *other = env_obj(&e, "demo/hvac/other");
    th_write(e.tree, st, "temp_c:n:22.0\n");
    th_write(e.tree, ctl, "setpoint_c:n:20.0\n");
    th_write(e.tree, other, "x:n:1\n");
    env_start(&e, 0, NULL);
    env_run(&e, 300);
    /* the initial resync publishes the exported object only */
    CHECK_STR(fb_retained_text(&e.fb, TOPIC "temp_c"), "22.0");
    CHECK_EQ(fb_count(&e.fb, "stele/t1/state/demo/hvac/control/setpoint_c"), 0);
    CHECK_EQ(fb_count(&e.fb, "stele/t1/state/demo/hvac/other/x"), 0);
    /* later changes, to all three objects */
    th_write(e.tree, st, "temp_c:n:23.0\n");
    th_write(e.tree, ctl, "setpoint_c:n:21.0\n");
    th_write(e.tree, other, "x:n:2\n");
    env_run(&e, 300);
    CHECK_STR(fb_retained_text(&e.fb, TOPIC "temp_c"), "23.0");
    CHECK_EQ(fb_count(&e.fb, "stele/t1/state/demo/hvac/control/setpoint_c"), 0);
    CHECK_EQ(fb_count(&e.fb, "stele/t1/state/demo/hvac/other/x"), 0);
    /* inbound to the writable object; it is not echoed to the state topics */
    CHECK_EQ(e.fb.subscribes, 1);
    fb_inject_publish(&e.fb, "stele/t1/set/demo/hvac/control/setpoint_c", "19.5", 4, 1, 5);
    env_run(&e, 300);
    CHECK_STR(th_attr(ctl, "setpoint_c"), "19.5");
    CHECK_EQ(env_stats(&e).inbound, 1);
    CHECK_EQ(fb_count(&e.fb, "stele/t1/state/demo/hvac/control/setpoint_c"), 0);
    /* inbound to the exported object and to the unlisted one is refused */
    fb_inject_publish(&e.fb, "stele/t1/set/demo/hvac/status/temp_c", "1", 1, 0, 0);
    fb_inject_publish(&e.fb, "stele/t1/set/demo/hvac/other/x", "9", 1, 0, 0);
    env_run(&e, 300);
    CHECK_STR(th_attr(st, "temp_c"), "23.0");
    CHECK_STR(th_attr(other, "x"), "2");
    CHECK_EQ(env_stats(&e).rejected, 2);
    /* a new object in the directory is not exported; deleting the exported object clears its topics */
    stele_node_t *nw = env_obj(&e, "demo/hvac/newobj");
    th_write(e.tree, nw, "y:n:3\n");
    env_run(&e, 300);
    CHECK_EQ(fb_count(&e.fb, "stele/t1/state/demo/hvac/newobj/y"), 0);
    th_write(e.tree, st, "mode::auto\n");
    env_run(&e, 300);
    CHECK_STR(fb_retained_text(&e.fb, TOPIC "mode"), "auto");
    stele_tree_unlink(e.tree, "demo/hvac/status", NULL);
    env_run(&e, 300);
    CHECK(fb_retained_text(&e.fb, TOPIC "mode") == NULL || fb_retained_text(&e.fb, TOPIC "mode")[0] == '\0');
    env_free(&e);
    T_END();

    T_BEGIN("T-BRG-034", "a directory entry still exports every object in the directory");
    env_init(&e, NULL, 0);
    th_write(e.tree, env_obj(&e, "demo/hvac/a"), "x:n:1\n");
    th_write(e.tree, env_obj(&e, "demo/hvac/b"), "y:n:2\n");
    env_start(&e, 0, NULL);
    env_run(&e, 300);
    CHECK_STR(fb_retained_text(&e.fb, "stele/t1/state/demo/hvac/a/x"), "1");
    CHECK_STR(fb_retained_text(&e.fb, "stele/t1/state/demo/hvac/b/y"), "2");
    env_free(&e);
    T_END();
}

int main(void)
{
    TAP_START("test_brg_outbound");
    test_034();
    test_001();
    test_002();
    test_003();
    test_004();
    test_005();
    test_006();
    return tap_finish();
}
