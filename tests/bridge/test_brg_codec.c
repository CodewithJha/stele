/* SPDX-License-Identifier: Apache-2.0 */
/* T-BRG-011: MQTT packet codec (host). */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../tap.h"
#include "mqtt.h"

static int dec(const void *b, size_t n, sb_mqtt_pkt_t *p, size_t *used)
{
    return sb_mqtt_decode(b, n, SB_MQTT_MAX_PACKET, p, used);
}

static void rl_case(uint32_t v, size_t nbytes, const uint8_t *bytes)
{
    uint8_t out[4];
    size_t n = 0, used = 0;
    uint32_t back = 0;

    CHECK_EQ(sb_mqtt_rl_encode(v, out, &n), SB_MQ_OK);
    CHECK_EQ(n, nbytes);
    CHECK_MEM(out, bytes, nbytes);
    CHECK_EQ(sb_mqtt_rl_decode(out, n, &back, &used), SB_MQ_OK);
    CHECK_EQ(back, v);
    CHECK_EQ(used, nbytes);
    /* every strict prefix is "need more" */
    for (size_t k = 0; k < n; k++)
        CHECK_EQ(sb_mqtt_rl_decode(out, k, &back, &used), SB_MQ_MORE);
}

static void test_remaining_length(void)
{
    uint8_t out[4], bad[8];
    size_t n, used;
    uint32_t v;

    T_BEGIN("T-BRG-011", "remaining length edge cases 127, 128, 16383, 16384, 2097151, 2097152, maximum");
    rl_case(0, 1, (const uint8_t[]){0x00});
    rl_case(127, 1, (const uint8_t[]){0x7f});
    rl_case(128, 2, (const uint8_t[]){0x80, 0x01});
    rl_case(16383, 2, (const uint8_t[]){0xff, 0x7f});
    rl_case(16384, 3, (const uint8_t[]){0x80, 0x80, 0x01});
    rl_case(2097151, 3, (const uint8_t[]){0xff, 0xff, 0x7f});
    rl_case(2097152, 4, (const uint8_t[]){0x80, 0x80, 0x80, 0x01});
    rl_case(268435455u, 4, (const uint8_t[]){0xff, 0xff, 0xff, 0x7f});
    CHECK_EQ(sb_mqtt_rl_encode(268435456u, out, &n), SB_MQ_BAD);
    CHECK_EQ(sb_mqtt_rl_encode(0xffffffffu, out, &n), SB_MQ_BAD);
    T_END();

    T_BEGIN("T-BRG-011", "malformed remaining lengths are rejected");
    memset(bad, 0xff, sizeof bad);          /* five continuation bytes */
    CHECK_EQ(sb_mqtt_rl_decode(bad, 8, &v, &used), SB_MQ_BAD);
    CHECK_EQ(sb_mqtt_rl_decode(bad, 4, &v, &used), SB_MQ_BAD);
    bad[0] = 0x80; bad[1] = 0x00;           /* 0 in two bytes: not minimal */
    CHECK_EQ(sb_mqtt_rl_decode(bad, 2, &v, &used), SB_MQ_BAD);
    bad[0] = 0xff; bad[1] = 0x80; bad[2] = 0x00;
    CHECK_EQ(sb_mqtt_rl_decode(bad, 3, &v, &used), SB_MQ_BAD);
    bad[0] = 0x80; bad[1] = 0x80; bad[2] = 0x80; bad[3] = 0x00;
    CHECK_EQ(sb_mqtt_rl_decode(bad, 4, &v, &used), SB_MQ_BAD);
    CHECK_EQ(sb_mqtt_rl_decode(bad, 0, &v, &used), SB_MQ_MORE);
    T_END();

    T_BEGIN("T-BRG-011", "a hostile remaining length is refused before any allocation");
    {
        const uint8_t hdr[5] = {0x30, 0xff, 0xff, 0xff, 0x7f};
        sb_mqtt_pkt_t p;
        stele_alloc_max_reset();
        CHECK_EQ(dec(hdr, 5, &p, &used), SB_MQ_TOOBIG);
        CHECK_EQ(stele_alloc_max(), 0);
        /* exactly the limit is accepted as a header (body still missing) */
        uint8_t h2[4] = {0x30, 0x80, 0x80, 0x08};   /* 131072 */
        CHECK_EQ(dec(h2, 4, &p, &used), SB_MQ_MORE);
        uint8_t h3[4] = {0x30, 0x81, 0x80, 0x08};   /* 131073 */
        CHECK_EQ(dec(h3, 4, &p, &used), SB_MQ_TOOBIG);
    }
    T_END();
}

static void test_roundtrip(void)
{
    stele_sbuf_t sb;
    sb_mqtt_pkt_t p;
    size_t used;

    T_BEGIN("T-BRG-011", "CONNECT with credentials and will round-trips");
    stele_sbuf_init(&sb);
    sb_mqtt_connect_t c = {.client_id = "stele-qemu1", .keepalive = 30, .user = "bob",
                           .pass = "s3cret", .pass_len = 6,
                           .will_topic = "stele/qemu1/status", .will_payload = "offline",
                           .will_len = 7, .will_qos = 1, .will_retain = 1};
    CHECK_EQ(sb_mqtt_put_connect(&sb, &c), 0);
    CHECK_EQ(dec(sb.p, sb.len, &p, &used), SB_MQ_OK);
    CHECK_EQ(used, sb.len);
    CHECK_EQ(p.type, SB_MQ_CONNECT);
    CHECK_EQ(p.keepalive, 30);
    CHECK_EQ(p.cflags, 0x02 | 0x04 | 0x08 | 0x20 | 0x80 | 0x40);
    CHECK(p.client_id_len == 11 && memcmp(p.client_id, "stele-qemu1", 11) == 0);
    CHECK(p.user_len == 3 && memcmp(p.user, "bob", 3) == 0);
    CHECK(p.pass_len == 6 && memcmp(p.pass, "s3cret", 6) == 0);
    CHECK(p.will_payload_len == 7 && memcmp(p.will_payload, "offline", 7) == 0);
    CHECK(p.will_topic_len == 18);
    stele_sbuf_free(&sb);
    stele_sbuf_init(&sb);
    sb_mqtt_connect_t c2 = {.client_id = "x", .keepalive = 5};
    CHECK_EQ(sb_mqtt_put_connect(&sb, &c2), 0);
    CHECK_EQ(dec(sb.p, sb.len, &p, &used), SB_MQ_OK);
    CHECK_EQ(p.cflags, 0x02);
    stele_sbuf_free(&sb);
    T_END();

    T_BEGIN("T-BRG-011", "PUBLISH QoS 0 and 1, retain, empty payload and large payloads round-trip");
    static const size_t sizes[] = {0, 1, 100, 16300, 16384, 70000, 131000};
    for (size_t i = 0; i < sizeof sizes / sizeof sizes[0]; i++) {
        char *pl = malloc(sizes[i] + 1);
        memset(pl, 'a' + (int)i, sizes[i]);
        for (int qos = 0; qos <= 1; qos++) {
            stele_sbuf_init(&sb);
            int rc = sb_mqtt_put_publish(&sb, "stele/q/state/a/b", 17, pl, sizes[i], qos,
                                         qos == 0, 0, (uint16_t)(qos ? 77 : 0));
            if (sizes[i] + 17 + 4 > SB_MQTT_MAX_PACKET) {
                CHECK_EQ(rc, EMSGSIZE);
            } else {
                CHECK_EQ(rc, 0);
                CHECK_EQ(dec(sb.p, sb.len, &p, &used), SB_MQ_OK);
                CHECK_EQ(used, sb.len);
                CHECK_EQ(p.type, SB_MQ_PUBLISH);
                CHECK_EQ(p.qos, qos);
                CHECK_EQ(p.retain, qos == 0);
                CHECK_EQ(p.id, qos ? 77 : 0);
                CHECK_EQ(p.payload_len, sizes[i]);
                if (sizes[i])
                    CHECK_MEM(p.payload, pl, sizes[i]);
            }
            stele_sbuf_free(&sb);
        }
        free(pl);
    }
    T_END();

    T_BEGIN("T-BRG-011", "CONNACK, PUBACK, SUBSCRIBE, SUBACK, PINGREQ, PINGRESP, DISCONNECT round-trip");
    stele_sbuf_init(&sb);
    sb_mqtt_put_connack(&sb, 0, 5);
    CHECK_EQ(dec(sb.p, sb.len, &p, &used), SB_MQ_OK);
    CHECK(p.type == SB_MQ_CONNACK && p.rc == 5 && p.session_present == 0);
    stele_sbuf_free(&sb);
    stele_sbuf_init(&sb);
    sb_mqtt_put_puback(&sb, 65535);
    CHECK_EQ(dec(sb.p, sb.len, &p, &used), SB_MQ_OK);
    CHECK(p.type == SB_MQ_PUBACK && p.id == 65535);
    stele_sbuf_free(&sb);
    stele_sbuf_init(&sb);
    sb_mqtt_put_subscribe(&sb, 9, "stele/q/set/#", 1);
    CHECK_EQ(dec(sb.p, sb.len, &p, &used), SB_MQ_OK);
    CHECK(p.type == SB_MQ_SUBSCRIBE && p.id == 9 && p.sub_qos == 1 && p.nfilters == 1);
    CHECK(p.topic_len == 13 && memcmp(p.topic, "stele/q/set/#", 13) == 0);
    stele_sbuf_free(&sb);
    stele_sbuf_init(&sb);
    sb_mqtt_put_suback(&sb, 9, 0x80);
    CHECK_EQ(dec(sb.p, sb.len, &p, &used), SB_MQ_OK);
    CHECK(p.type == SB_MQ_SUBACK && p.id == 9 && p.nrcs == 1 && p.rcs[0] == 0x80);
    stele_sbuf_free(&sb);
    stele_sbuf_init(&sb);
    sb_mqtt_put_pingreq(&sb);
    sb_mqtt_put_pingresp(&sb);
    sb_mqtt_put_disconnect(&sb);
    CHECK_EQ(sb.len, 6);
    CHECK_EQ(dec(sb.p, sb.len, &p, &used), SB_MQ_OK);
    CHECK(p.type == SB_MQ_PINGREQ && used == 2);
    CHECK_EQ(dec(sb.p + 2, sb.len - 2, &p, &used), SB_MQ_OK);
    CHECK_EQ(p.type, SB_MQ_PINGRESP);
    CHECK_EQ(dec(sb.p + 4, sb.len - 4, &p, &used), SB_MQ_OK);
    CHECK_EQ(p.type, SB_MQ_DISCONNECT);
    stele_sbuf_free(&sb);
    T_END();

    T_BEGIN("T-BRG-011", "encoders reject invalid arguments and leave the buffer unchanged");
    stele_sbuf_init(&sb);
    CHECK_EQ(sb_mqtt_put_publish(&sb, "a/+", 3, "x", 1, 0, 0, 0, 0), EINVAL);
    CHECK_EQ(sb_mqtt_put_publish(&sb, "", 0, "x", 1, 0, 0, 0, 0), EINVAL);
    CHECK_EQ(sb_mqtt_put_publish(&sb, "a", 1, "x", 1, 1, 0, 0, 0), EINVAL);
    CHECK_EQ(sb_mqtt_put_publish(&sb, "a", 1, "x", 1, 2, 0, 0, 1), EINVAL);
    CHECK_EQ(sb_mqtt_put_puback(&sb, 0), EINVAL);
    CHECK_EQ(sb_mqtt_put_subscribe(&sb, 0, "a/#", 1), EINVAL);
    CHECK_EQ(sb.len, 0);
    stele_sbuf_free(&sb);
    T_END();
}

static void expect_bad(const uint8_t *b, size_t n, int want)
{
    sb_mqtt_pkt_t p;
    size_t used = 0;
    CHECK_EQ(dec(b, n, &p, &used), want);
}

static void test_malformed(void)
{
    T_BEGIN("T-BRG-011", "malformed packets are rejected");
    expect_bad((const uint8_t[]){0x00, 0x00}, 2, SB_MQ_BAD);                 /* type 0 */
    expect_bad((const uint8_t[]){0xf0, 0x00}, 2, SB_MQ_BAD);                 /* type 15 */
    expect_bad((const uint8_t[]){0x50, 0x02, 0x00, 0x01}, 4, SB_MQ_BAD);     /* PUBREC */
    expect_bad((const uint8_t[]){0x62, 0x02, 0x00, 0x01}, 4, SB_MQ_BAD);     /* PUBREL */
    expect_bad((const uint8_t[]){0x20, 0x02, 0x00, 0x06}, 4, SB_MQ_BAD);     /* CONNACK rc 6 */
    expect_bad((const uint8_t[]){0x20, 0x02, 0x02, 0x00}, 4, SB_MQ_BAD);     /* flags bit 1 */
    expect_bad((const uint8_t[]){0x20, 0x03, 0x00, 0x00, 0x00}, 5, SB_MQ_BAD); /* length 3 */
    expect_bad((const uint8_t[]){0x21, 0x02, 0x00, 0x00}, 4, SB_MQ_BAD);     /* fixed flags */
    expect_bad((const uint8_t[]){0x40, 0x02, 0x00, 0x00}, 4, SB_MQ_BAD);     /* PUBACK id 0 */
    expect_bad((const uint8_t[]){0x40, 0x03, 0x00, 0x01, 0x00}, 5, SB_MQ_BAD);
    expect_bad((const uint8_t[]){0xd0, 0x01, 0x00}, 3, SB_MQ_BAD);           /* PINGRESP body */
    expect_bad((const uint8_t[]){0x36, 0x05, 0x00, 0x01, 'a', 0, 1}, 7, SB_MQ_BAD); /* QoS 3 */
    expect_bad((const uint8_t[]){0x38, 0x03, 0x00, 0x01, 'a'}, 5, SB_MQ_BAD);       /* QoS0 DUP */
    expect_bad((const uint8_t[]){0x32, 0x05, 0x00, 0x01, 'a', 0, 0}, 7, SB_MQ_BAD); /* id 0 */
    expect_bad((const uint8_t[]){0x30, 0x04, 0x00, 0x02, 'a', '#'}, 6, SB_MQ_BAD);  /* wildcard */
    expect_bad((const uint8_t[]){0x30, 0x03, 0x00, 0x01, 0x00}, 5, SB_MQ_BAD);      /* NUL in topic */
    expect_bad((const uint8_t[]){0x30, 0x02, 0x00, 0x00}, 4, SB_MQ_BAD);            /* empty topic */
    expect_bad((const uint8_t[]){0x30, 0x03, 0x00, 0x05, 'a'}, 5, SB_MQ_BAD);       /* topic overruns */
    expect_bad((const uint8_t[]){0x30, 0x04, 0x00, 0x02, 0xc3, 0x28}, 6, SB_MQ_BAD); /* bad UTF-8 */
    expect_bad((const uint8_t[]){0x30, 0x05, 0x00, 0x03, 0xed, 0xa0, 0x80}, 7, SB_MQ_BAD); /* surrogate */
    expect_bad((const uint8_t[]){0x30, 0x04, 0x00, 0x02, 0xc0, 0x80}, 6, SB_MQ_BAD); /* overlong */
    expect_bad((const uint8_t[]){0x90, 0x02, 0x00, 0x01}, 4, SB_MQ_BAD);     /* SUBACK no code */
    expect_bad((const uint8_t[]){0x90, 0x03, 0x00, 0x01, 0x03}, 5, SB_MQ_BAD); /* rc 3 */
    expect_bad((const uint8_t[]){0x80, 0x06, 0x00, 0x01, 0x00, 0x01, 'a', 0}, 8, SB_MQ_BAD); /* flags */
    expect_bad((const uint8_t[]){0x82, 0x02, 0x00, 0x01}, 4, SB_MQ_BAD);     /* no filter */
    expect_bad((const uint8_t[]){0x82, 0x06, 0x00, 0x01, 0x00, 0x01, 'a', 0x04}, 8, SB_MQ_BAD);
    expect_bad((const uint8_t[]){0x10, 0x00}, 2, SB_MQ_BAD);                 /* empty CONNECT */
    expect_bad((const uint8_t[]){0x10, 0x0c, 0, 4, 'M', 'Q', 'T', 'T', 3, 2, 0, 5, 0, 0}, 14,
               SB_MQ_BAD);                                                   /* level 3 */
    expect_bad((const uint8_t[]){0x10, 0x0c, 0, 4, 'M', 'Q', 'T', 'T', 4, 0x42, 0, 5, 0, 0},
               14, SB_MQ_BAD);                                               /* password, no user */
    expect_bad((const uint8_t[]){0x10, 0x0d, 0, 4, 'M', 'Q', 'T', 'T', 4, 3, 0, 5, 0, 0, 7},
               15, SB_MQ_BAD);                                               /* reserved bit */
    expect_bad((const uint8_t[]){0x10, 0x0d, 0, 4, 'M', 'Q', 'T', 'T', 4, 2, 0, 5, 0, 0, 7},
               15, SB_MQ_BAD);                                               /* trailing byte */
    T_END();

    T_BEGIN("T-BRG-011", "every strict prefix of a valid packet is 'need more'");
    stele_sbuf_t sb;
    sb_mqtt_pkt_t p;
    size_t used;
    stele_sbuf_init(&sb);
    sb_mqtt_connect_t c = {.client_id = "id", .keepalive = 30, .user = "u", .pass = "p",
                           .pass_len = 1, .will_topic = "w", .will_payload = "x",
                           .will_len = 1, .will_qos = 0};
    sb_mqtt_put_connect(&sb, &c);
    sb_mqtt_put_publish(&sb, "t/x", 3, "hello", 5, 1, 1, 0, 3);
    sb_mqtt_put_subscribe(&sb, 4, "t/#", 1);
    sb_mqtt_put_connack(&sb, 1, 0);
    size_t off = 0;
    int packets = 0;
    while (off < sb.len) {
        size_t u = 0;
        CHECK_EQ(dec(sb.p + off, sb.len - off, &p, &u), SB_MQ_OK);
        for (size_t k = 0; k < u; k++)
            CHECK_EQ(dec(sb.p + off, k, &p, &used), SB_MQ_MORE);
        off += u;
        packets++;
    }
    CHECK_EQ(packets, 4);
    stele_sbuf_free(&sb);
    T_END();
}

int main(void)
{
    TAP_START("brg_codec");
    test_remaining_length();
    test_roundtrip();
    test_malformed();
    return tap_finish();
}
