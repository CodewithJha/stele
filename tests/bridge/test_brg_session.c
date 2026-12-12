/* SPDX-License-Identifier: Apache-2.0 */
/* T-BRG-007 to T-BRG-010 and the session behaviour around them: reconnect,
 * resynchronisation, keep alive, failures of section 6. Virtual time. */
#define _POSIX_C_SOURCE 200809L
#include "brg_fix.h"

#define TOPIC "stele/t1/state/demo/hvac/status/"

static const char *const OBJ = "demo/hvac/status";

static void ack_all(env_t *e, size_t from)
{
    for (size_t i = from; i < e->fb.npubs; i++) {
        if (!e->fb.pubs[i].id)
            continue;
        uint8_t a[4] = {0x40, 2, (uint8_t)(e->fb.pubs[i].id >> 8), (uint8_t)e->fb.pubs[i].id};
        stele_sbuf_append(&e->fb.tx, a, 4);
    }
}

static int near(uint64_t got, uint64_t want)
{
    uint64_t d = got > want ? got - want : want - got;
    if (d > 60)
        printf("# got %llu want %llu\n", (unsigned long long)got, (unsigned long long)want);
    return d <= 60;
}

static void test_007(void)
{
    env_t e;
    T_BEGIN("T-BRG-007", "broker down: backoff 1, 2, 4, 8, 16, 30, 30 s, then reconnect succeeds");
    env_init(&e, NULL, 0);
    env_obj(&e, OBJ);
    env_start(&e, 0, NULL);
    env_run(&e, 300);
    CHECK_EQ(e.fb.connects, 1);
    e.fb.refuse_tcp = 1;
    fb_drop(&e.fb);
    uint64_t t0 = e.fb.now_ms;
    int a0 = e.fb.attempts;
    env_run(&e, 400);
    CHECK_STR(env_stats(&e).state, "backoff");
    CHECK_EQ(env_stats(&e).backoff_ms, 1000);
    env_run(&e, 200000);
    static const unsigned want[] = {1, 2, 4, 8, 16, 30, 30};
    CHECK(e.fb.attempts - a0 >= 7);
    uint64_t prev = t0;
    for (int i = 0; i < 7 && a0 + i < 64; i++) {
        uint64_t at = e.fb.attempt_ms[a0 + i];
        CHECK(near(at - prev, want[i] * 1000u));
        prev = at;
    }
    CHECK_STR(env_stats(&e).state, "backoff");
    CHECK_EQ(env_stats(&e).backoff_ms, 30000);
    CHECK_EQ(e.fb.connects, 1);
    /* the broker is back */
    e.fb.refuse_tcp = 0;
    env_run(&e, 31000);
    CHECK_EQ(e.fb.connects, 2);
    CHECK_STR(env_stats(&e).state, "connected");
    CHECK_EQ(env_stats(&e).reconnects, 1);
    env_free(&e);

    /* a connection that stayed up 60 s resets the schedule; a shorter one does not */
    env_init(&e, NULL, 0);
    env_obj(&e, OBJ);
    env_start(&e, 0, NULL);
    env_run(&e, 300);
    e.fb.refuse_tcp = 1;
    fb_drop(&e.fb);
    env_run(&e, 41000);                /* attempts after 1, 3, 7, 15 and 31 s failed; the next is at 61 s */
    e.fb.refuse_tcp = 0;
    env_run(&e, 21000);
    CHECK_EQ(e.fb.connects, 2);
    env_run(&e, 20000);                /* up for less than 60 s */
    fb_drop(&e.fb);
    e.fb.refuse_tcp = 1;
    env_run(&e, 100);
    CHECK_EQ(env_stats(&e).backoff_ms, 30000);   /* the schedule continues: no reset */
    e.fb.refuse_tcp = 0;
    env_run(&e, 31000);
    CHECK_EQ(e.fb.connects, 3);
    env_run(&e, 61000);                /* up for 60 s or more */
    fb_drop(&e.fb);
    env_run(&e, 100);
    CHECK_EQ(env_stats(&e).backoff_ms, 1000);
    env_free(&e);

    /* the random factor spans 0.8 to 1.2 */
    env_init(&e, NULL, 0);
    env_obj(&e, OBJ);
    {
        /* the first value goes to the initial packet identifier */
        const uint32_t r[] = {0x12345678u, 0, 0xFFFFFFFFu};
        fb_set_random(&e.fb, r, 3);
    }
    e.fb.refuse_tcp = 1;
    env_start(&e, 0, NULL);
    env_run(&e, 100);                  /* first attempt failed: delay 1 s x 0.8 */
    CHECK_EQ(env_stats(&e).backoff_ms, 800);
    env_run(&e, 1000);                 /* second: 2 s x 1.2 */
    CHECK(env_stats(&e).backoff_ms >= 2397 && env_stats(&e).backoff_ms <= 2400);
    env_free(&e);
    T_END();
}

static void test_008(void)
{
    env_t e;
    T_BEGIN("T-BRG-008", "after reconnect every exported attribute is republished");
    env_init(&e, NULL, 0);
    stele_node_t *o = env_obj(&e, OBJ);
    stele_node_t *o2 = env_obj(&e, "demo/hvac/two");
    th_write(e.tree, o, "a:n:1\nb::x\nc::y\n");
    th_write(e.tree, o2, "p::1\n");
    env_start(&e, 0, NULL);
    env_run(&e, 300);
    CHECK_STR(fb_retained_text(&e.fb, TOPIC "a"), "1");
    /* the broker restarts without persistence and the bridge is told so */
    fb_drop(&e.fb);
    fb_forget_retained(&e.fb);
    e.fb.refuse_tcp = 1;
    env_run(&e, 300);
    /* while disconnected the application keeps changing state */
    th_write(e.tree, o, "a:n:2\n");
    th_write(e.tree, o, "a:n:3\n");
    th_write(e.tree, o, "-b\n");
    th_write(e.tree, o, "d::new\n");
    stele_tree_unlink(e.tree, "demo/hvac/two", NULL);
    env_obj(&e, "demo/hvac/three");
    th_write(e.tree, env_find(&e, "demo/hvac/three"), "q::z\n");
    env_run(&e, 1500);
    e.fb.refuse_tcp = 0;
    fb_clear_pubs(&e.fb);
    env_run(&e, 3000);
    CHECK_EQ(e.fb.connects, 2);
    size_t l;
    CHECK_STR(fb_retained_text(&e.fb, TOPIC "a"), "3");
    CHECK(fb_retained(&e.fb, TOPIC "b", &l) == NULL);
    CHECK_STR(fb_retained_text(&e.fb, TOPIC "c"), "y");
    CHECK_STR(fb_retained_text(&e.fb, TOPIC "d"), "new");
    CHECK_STR(fb_retained_text(&e.fb, "stele/t1/state/demo/hvac/three/q"), "z");
    CHECK(fb_retained(&e.fb, "stele/t1/state/demo/hvac/two/p", &l) == NULL);
    /* each current attribute exactly once: no replay of a:2 */
    CHECK_EQ(fb_count(&e.fb, TOPIC "a"), 1);
    CHECK_EQ(fb_count(&e.fb, TOPIC "c"), 1);
    CHECK_STR(fb_retained_text(&e.fb, "stele/t1/status"), "online");

    /* a broker that kept its retained messages gets stale ones cleared */
    fb_drop(&e.fb);
    e.fb.refuse_tcp = 1;
    env_run(&e, 300);
    th_write(e.tree, o, "-c\n");
    env_run(&e, 1500);
    e.fb.refuse_tcp = 0;
    env_run(&e, 5000);
    CHECK(fb_retained(&e.fb, TOPIC "c", &l) == NULL);
    CHECK_STR(fb_retained_text(&e.fb, TOPIC "a"), "3");
    /* an unacknowledged old publication is not resent: current state is */
    e.fb.withhold_puback = 1;
    th_write(e.tree, o, "a:n:4\n");
    env_run(&e, 300);
    fb_clear_pubs(&e.fb);
    th_write(e.tree, o, "a:n:5\n");
    env_run(&e, 21000);                /* PUBACK timeout 20 s: reconnect */
    e.fb.withhold_puback = 0;
    env_run(&e, 10000);
    CHECK(e.fb.connects >= 4);
    CHECK_STR(fb_retained_text(&e.fb, TOPIC "a"), "5");
    CHECK_STR(env_stats(&e).state, "connected");
    env_free(&e);
    T_END();
}

static void test_009(void)
{
    env_t e;
    T_BEGIN("T-BRG-009", "loop prevention: separate namespaces, state topics are never imported");
    env_init(&e, "[bridge]\nmount=/pps\nlabel=t1\n[export]\npath=/pps/demo/hvac/**\n"
                 "[mqtt]\nbroker=h:1\n[inbound]\nallow=/pps/demo/ctl/c1 enc=n\n", 0);
    stele_node_t *o = env_obj(&e, OBJ);
    stele_node_t *c1 = env_obj(&e, "demo/ctl/c1");
    th_write(e.tree, o, "a:n:1\n");
    env_start(&e, 0, NULL);
    env_run(&e, 300);
    unsigned w0 = sb_pps_mem_write_count(e.mem);
    /* everything the bridge published stays out of PPS */
    CHECK(e.fb.npubs >= 2);
    for (int i = 0; i < 20; i++) {
        char w[32];
        snprintf(w, sizeof w, "a:n:%d\n", i);
        th_write(e.tree, o, w);
        env_run(&e, 50);
    }
    CHECK_EQ(sb_pps_mem_write_count(e.mem), w0);
    CHECK(th_attr(c1, "a") == NULL);
    /* a message that arrives on a state topic (a misconfigured broker bridge) is ignored */
    fb_inject_publish(&e.fb, "stele/t1/state/demo/ctl/c1/x", "9", 1, 1, 3);
    fb_inject_publish(&e.fb, "stele/t1/object/demo/ctl/c1", "@c1\nx:n:9\n", 11, 0, 0);
    env_run(&e, 100);
    CHECK_EQ(sb_pps_mem_write_count(e.mem), w0);
    CHECK(th_attr(c1, "x") == NULL);
    CHECK_EQ(env_stats(&e).inbound, 0);
    /* an inbound write is not republished under the set topic or imported again */
    size_t n0 = e.fb.npubs;
    fb_inject_publish(&e.fb, "stele/t1/set/demo/ctl/c1/sp", "5", 1, 0, 0);
    env_run(&e, 300);
    CHECK_STR(th_attr(c1, "sp"), "5");
    CHECK_EQ(sb_pps_mem_write_count(e.mem), w0 + 1);
    CHECK_EQ(e.fb.npubs, n0);
    for (size_t i = 0; i < e.fb.npubs; i++)
        CHECK(strstr(e.fb.pubs[i].topic, "/set/") == NULL);
    env_free(&e);

    /* the loader rejects an inbound path that is also exported */
    sb_config_t c;
    char err[200];
    const char *bad = "[bridge]\nmount=/pps\n[export]\npath=/pps/demo/**\n"
                      "[inbound]\nallow=/pps/demo/ctl/c1\n";
    sb_cfg_init(&c);
    CHECK(sb_cfg_parse(&c, bad, strlen(bad), err, sizeof err) != 0);
    CHECK(strstr(err, "export") != NULL);
    T_END();
}

static void test_010(void)
{
    env_t e;
    T_BEGIN("T-BRG-010", "keep alive: PINGREQ when idle; a silent broker causes a reconnect");
    env_init(&e, NULL, 0);
    env_obj(&e, OBJ);
    env_start(&e, 0, NULL);
    env_run(&e, 300);
    CHECK_EQ(e.fb.keepalive, 30);
    uint64_t t0 = e.fb.connect_ms[0];
    env_run(&e, 29000);
    CHECK_EQ(e.fb.pingreqs, 0);
    env_run(&e, 2500);
    CHECK_EQ(e.fb.pingreqs, 1);
    CHECK(near(e.fb.last_pingreq_ms - t0, 30000));
    env_run(&e, 31000);
    CHECK_EQ(e.fb.pingreqs, 2);
    CHECK_EQ(e.fb.connects, 1);
    /* traffic counts as activity: no PINGREQ while publishing */
    env_run(&e, 300);
    {
        stele_node_t *o = env_find(&e, OBJ);
        int p0 = e.fb.pingreqs;
        for (int i = 0; i < 12; i++) {
            char w[32];
            snprintf(w, sizeof w, "v:n:%d\n", i);
            th_write(e.tree, o, w);
            env_run(&e, 10000);
        }
        CHECK_EQ(e.fb.pingreqs, p0);
    }
    /* the broker goes silent: PINGREQ goes out, no PINGRESP, closed at the next interval */
    e.fb.no_pingresp = 1;
    {
        int p1 = e.fb.pingreqs;
        for (int i = 0; i < 40 && e.fb.pingreqs == p1; i++)
            env_run(&e, 1000);
        CHECK_EQ(e.fb.pingreqs, p1 + 1);
    }
    int a0 = e.fb.attempts;
    uint64_t tp = e.fb.last_pingreq_ms;
    env_run(&e, tp + 29000 - e.fb.now_ms);
    CHECK_EQ(e.fb.attempts, a0);
    CHECK_STR(env_stats(&e).state, "connected");
    env_run(&e, 1400);
    CHECK_STR(env_stats(&e).state, "backoff");
    CHECK(strstr(env_stats(&e).last_error ? env_stats(&e).last_error : "", "PINGRESP") != NULL);
    e.fb.no_pingresp = 0;
    env_run(&e, 3000);
    CHECK_EQ(e.fb.connects, 2);
    CHECK_STR(env_stats(&e).state, "connected");
    env_free(&e);

    /* fully silent peer (reads, never answers, not even CONNACK) */
    env_init(&e, NULL, 0);
    e.fb.silent = 1;
    env_start(&e, 0, NULL);
    env_run(&e, 9000);
    CHECK_STR(env_stats(&e).state, "connecting");
    env_run(&e, 1400);                 /* no CONNACK for 10 s */
    CHECK_STR(env_stats(&e).state, "backoff");
    CHECK(strstr(env_stats(&e).last_error, "CONNACK") != NULL);
    env_free(&e);
    T_END();
}

static void test_failures(void)
{
    env_t e;
    T_BEGIN("T-BRG-016", "refused CONNECT: auth_failed for codes 4 and 5, backoff for others, recovery");
    env_init(&e, NULL, 0);
    e.fb.connack_rc = 5;
    env_start(&e, 0, NULL);
    env_run(&e, 500);
    CHECK_STR(env_stats(&e).state, "auth_failed");
    CHECK(strstr(env_stats(&e).last_error, "auth") != NULL);
    env_run(&e, 120000);
    CHECK(e.fb.attempts >= 5);
    CHECK(env_stats(&e).backoff_ms == 30000);
    e.fb.connack_rc = 3;
    env_run(&e, 31000);
    CHECK_STR(env_stats(&e).state, "backoff");
    e.fb.connack_rc = 0;
    env_run(&e, 31000);
    CHECK_STR(env_stats(&e).state, "connected");
    env_free(&e);
    T_END();

    T_BEGIN("T-BRG-016", "malformed packet from the broker: protocol error, connection closed, reconnect");
    env_init(&e, NULL, 0);
    e.fb.garbage_after_connack = 1;
    env_start(&e, 0, NULL);
    env_run(&e, 500);
    CHECK_STR(env_stats(&e).state, "backoff");
    CHECK(strlen(env_stats(&e).last_error) > 0);
    CHECK(e.fb.closes >= 1);
    e.fb.garbage_after_connack = 0;
    env_run(&e, 3000);
    CHECK_STR(env_stats(&e).state, "connected");
    env_free(&e);
    T_END();

    T_BEGIN("T-BRG-016", "SUBACK failure disables inbound and is reported");
    env_init(&e, "[bridge]\nmount=/pps\nlabel=t1\n[export]\npath=/pps/demo/hvac/**\n"
                 "[mqtt]\nbroker=h:1\n[inbound]\nallow=/pps/demo/ctl/c1\n", 0);
    e.fb.suback_rc = 0x80;
    env_obj(&e, "demo/ctl/c1");
    env_start(&e, 0, NULL);
    env_run(&e, 500);
    CHECK_STR(env_stats(&e).state, "connected");
    CHECK(!env_stats(&e).inbound_enabled);
    CHECK(strstr(env_stats(&e).last_error, "subscription refused") != NULL);
    fb_inject_publish(&e.fb, "stele/t1/set/demo/ctl/c1/x", "1", 1, 0, 0);
    env_run(&e, 100);
    CHECK(th_attr(env_find(&e, "demo/ctl/c1"), "x") == NULL);
    env_free(&e);
    T_END();

    T_BEGIN("T-BRG-016", "partial sends and a slow connect are handled");
    env_init(&e, NULL, 0);
    stele_node_t *o = env_obj(&e, OBJ);
    th_write(e.tree, o, "a:n:1\nb::\n");
    e.fb.send_chunk = 3;
    e.fb.connect_delay_ms = 400;
    env_start(&e, 0, NULL);
    env_run(&e, 200);
    CHECK_STR(env_stats(&e).state, "connecting");
    env_run(&e, 3000);
    CHECK_STR(env_stats(&e).state, "connected");
    CHECK_STR(fb_retained_text(&e.fb, TOPIC "a"), "1");
    CHECK_EQ(fb_retained_text(&e.fb, TOPIC "b")[0], 0);   /* an empty value is a zero-length payload */
    env_free(&e);
    T_END();
}

static void test_connect_packet(void)
{
    env_t e;
    T_BEGIN("T-BRG-017", "CONNECT carries client id, credentials, keep alive and a retained 'offline' will");
    env_init(&e, "[bridge]\nmount=/pps\nlabel=t1\n[export]\npath=/pps/demo/hvac/**\n"
                 "[mqtt]\nbroker=h:1\nusername=bob\nkeepalive=45\n", 0);
    env_start(&e, 0, "s3cret");
    env_run(&e, 300);
    CHECK_STR(e.fb.client_id, "stele-t1");
    CHECK_STR(e.fb.user, "bob");
    CHECK_STR(e.fb.pass, "s3cret");
    CHECK_EQ(e.fb.keepalive, 45);
    CHECK(e.fb.cflags & 0x02);            /* clean session */
    CHECK(e.fb.has_will && e.fb.will_retain);
    CHECK_STR(e.fb.will_topic, "stele/t1/status");
    CHECK_STR(e.fb.will_payload, "offline");
    CHECK(strstr(e.logbuf, "s3cret") == NULL);
    env_free(&e);
    T_END();

    T_BEGIN("T-BRG-017", "orderly stop publishes offline, sends DISCONNECT and closes");
    env_init(&e, NULL, 0);
    env_obj(&e, OBJ);
    env_start(&e, 0, NULL);
    env_run(&e, 300);
    CHECK_STR(fb_retained_text(&e.fb, "stele/t1/status"), "online");
    sb_bridge_stop(e.br);
    CHECK_STR(fb_retained_text(&e.fb, "stele/t1/status"), "offline");
    CHECK_EQ(e.fb.disconnects, 1);
    CHECK(e.fb.closes >= 1);
    CHECK_EQ(sb_pps_mem_open_count(e.mem), 0);
    env_free(&e);
    T_END();
}

static void test_pps_side(void)
{
    env_t e;
    T_BEGIN("T-BRG-018", "steled restart: pps_lost, then reconnect to PPS and full resync");
    env_init(&e, NULL, 0);
    stele_node_t *o = env_obj(&e, OBJ);
    th_write(e.tree, o, "a:n:1\n");
    env_start(&e, 0, NULL);
    env_run(&e, 300);
    sb_pps_mem_set_down(e.mem, 1);
    env_run(&e, 1500);
    CHECK_STR(env_stats(&e).state, "pps_lost");
    CHECK_EQ(e.fb.connects, 1);          /* the MQTT link stays up */
    th_write(e.tree, o, "a:n:2\n");
    env_run(&e, 1000);
    sb_pps_mem_set_down(e.mem, 0);
    env_run(&e, 7000);
    CHECK_STR(env_stats(&e).state, "connected");
    CHECK_STR(fb_retained_text(&e.fb, TOPIC "a"), "2");
    th_write(e.tree, o, "a:n:3\n");
    env_run(&e, 200);
    CHECK_STR(fb_retained_text(&e.fb, TOPIC "a"), "3");
    env_free(&e);
    T_END();

    T_BEGIN("T-BRG-018", "an OCB purge (queue overflow) triggers a resync and is counted");
    env_init(&e, NULL, 0);
    e.tree->lim.backlog_kb = 1;
    o = env_obj(&e, OBJ);
    th_write(e.tree, o, "a:n:0\n");
    env_start(&e, 0, NULL);
    env_run(&e, 300);
    e.fb.withhold_puback = 1;          /* a full window stops reading from PPS */
    for (int i = 0; i < 16; i++) {
        char w[32], nm[8];
        snprintf(nm, sizeof nm, "w%02d", i);
        snprintf(w, sizeof w, "%s:n:%d\n", nm, i);
        th_write(e.tree, o, w);
        env_run(&e, 5);
    }
    char big[300];
    memset(big, 'x', sizeof big - 1);
    big[sizeof big - 1] = 0;
    for (int i = 0; i < 40; i++) {
        char w[400];
        snprintf(w, sizeof w, "big::%s%d\n", big, i);
        th_write(e.tree, o, w);
    }
    th_write(e.tree, o, "last::final\n");
    e.fb.withhold_puback = 0;
    ack_all(&e, 0);
    env_run(&e, 3000);
    CHECK(env_stats(&e).purges >= 1);
    CHECK_STR(fb_retained_text(&e.fb, TOPIC "last"), "final");
    CHECK_STR(env_stats(&e).state, "connected");
    env_free(&e);
    T_END();
}

static void test_modes(void)
{
    env_t e;
    T_BEGIN("T-BRG-019", "json payload carries value, encoding and Stele sequence number");
    env_init(&e, "[bridge]\nmount=/pps\nlabel=t1\n[export]\npath=/pps/demo/hvac/**\n"
                 "[mqtt]\nbroker=h:1\npayload=json\n", 0);
    stele_node_t *o = env_obj(&e, OBJ);
    th_write(e.tree, o, "temp_c:n:22.0\nmsg::say \"hi\"\n");
    env_start(&e, 0, NULL);
    env_run(&e, 300);
    const char *j = fb_retained_text(&e.fb, TOPIC "temp_c");
    CHECK(strncmp(j, "{\"v\":\"22.0\",\"enc\":\"n\",\"seq\":", 28) == 0);
    CHECK(j[strlen(j) - 1] == '}');
    CHECK(strstr(fb_retained_text(&e.fb, TOPIC "msg"), "\"v\":\"say \\\"hi\\\"\"") != NULL);
    env_free(&e);
    T_END();

    T_BEGIN("T-BRG-019", "object topics carry the object in PPS text; topic names are percent-encoded");
    env_init(&e, "[bridge]\nmount=/pps\nlabel=t1\n[export]\npath=/pps/demo/hvac/**\n"
                 "[mqtt]\nbroker=h:1\nobject_topics=yes\n", 0);
    o = env_obj(&e, OBJ);
    th_write(e.tree, o, "a:n:1\nb::two\n");
    env_start(&e, 0, NULL);
    env_run(&e, 300);
    CHECK_STR(fb_retained_text(&e.fb, "stele/t1/object/demo/hvac/status"), "@status\na:n:1\nb::two\n");
    th_write(e.tree, o, "b::three\n");
    env_run(&e, 100);
    CHECK_STR(fb_retained_text(&e.fb, "stele/t1/object/demo/hvac/status"), "@status\na:n:1\nb::three\n");
    env_free(&e);
    T_END();

    T_BEGIN("T-BRG-019", "topic components are percent-encoded and decoded");
    {
        char out[64];
        CHECK_EQ(sb_topic_encode("a b+c#d%e/f", out, sizeof out), 19);
        CHECK_STR(out, "a%20b%2Bc%23d%25e/f");
        CHECK_EQ(sb_topic_decode("a%20b%2Bc%23d%25e", 17, out, sizeof out), 9);
        CHECK_STR(out, "a b+c#d%e");
        CHECK(sb_topic_decode("a%2", 3, out, sizeof out) < 0);
        CHECK(sb_topic_decode("a%zz", 4, out, sizeof out) < 0);
    }
    T_END();

    T_BEGIN("T-BRG-019", "dry run: nothing is connected, publications are logged");
    env_init(&e, "[bridge]\nmount=/pps\nlabel=t1\n[export]\npath=/pps/demo/hvac/**\n[mqtt]\n", 1);
    o = env_obj(&e, OBJ);
    th_write(e.tree, o, "a:n:1\nb::two\n");
    env_start(&e, 1, NULL);
    env_run(&e, 3000);
    CHECK_EQ(e.fb.attempts, 0);
    CHECK_EQ(e.drylines, 2);
    CHECK(strstr(e.logbuf, "stele/t1/state/demo/hvac/status/a") != NULL);
    CHECK_STR(env_stats(&e).state, "off");
    th_write(e.tree, o, "a:n:7\n");
    env_run(&e, 300);
    CHECK_EQ(e.drylines, 3);
    CHECK_EQ(e.fb.attempts, 0);
    env_free(&e);
    T_END();
}

int main(void)
{
    TAP_START("test_brg_session");
    test_007();
    test_008();
    test_009();
    test_010();
    test_failures();
    test_connect_packet();
    test_pps_side();
    test_modes();
    return tap_finish();
}
