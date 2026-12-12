/* SPDX-License-Identifier: Apache-2.0 */
/* Deterministic in-test MQTT broker, driven through the bridge's transport
 * abstraction. No sockets, no real time: the test owns the clock. */
#ifndef STELE_TEST_FAKEBROKER_H
#define STELE_TEST_FAKEBROKER_H

#include <stddef.h>
#include <stdint.h>

#include "net.h"
#include "stele/util.h"

typedef struct fb_pub {
    char topic[512];
    uint8_t *payload;
    size_t len;
    int qos, retain, dup;
    uint16_t id;
    uint64_t t_ms;
} fb_pub_t;

typedef struct fb_retained {
    char topic[512];
    uint8_t *payload;
    size_t len;
} fb_retained_t;

typedef struct fb {
    /* clock and randomness */
    uint64_t now_ms;
    uint32_t rnd[8];
    size_t nrnd, irnd;                 /* if nrnd == 0 the value 0x80000000 (factor 1.0) */

    /* behaviour */
    int connack_rc;                    /* CONNACK return code, default 0 */
    int refuse_tcp;                    /* connect() fails with ECONNREFUSED */
    int silent;                        /* read everything, answer nothing */
    int withhold_puback;               /* do not acknowledge QoS 1 PUBLISH */
    int no_pingresp;
    int suback_rc;                     /* 0 or 0x80; default 0 */
    size_t send_chunk;                 /* accept at most this many bytes per send (0: all) */
    uint64_t connect_delay_ms;         /* connect_done() says EINPROGRESS this long */
    int garbage_after_connack;         /* send a malformed packet after CONNACK */

    /* state */
    int connected;                     /* a connection object exists */
    int dropped;                       /* the broker closed it: recv() reports EOF */
    int pending_connect;
    uint64_t ready_at;
    stele_sbuf_t rx;                   /* bytes from the bridge, not yet parsed */
    stele_sbuf_t tx;                   /* bytes to the bridge */
    size_t tx_off;
    int connack_sent;

    /* record */
    fb_pub_t *pubs;
    size_t npubs, cap;
    fb_retained_t *ret;
    size_t nret, retcap;
    int attempts;                      /* connect() calls */
    uint64_t attempt_ms[64];
    int connects;                      /* CONNECT packets accepted */
    uint64_t connect_ms[64];
    int pingreqs, disconnects, subscribes, bad_packets, closes, puback_in;
    uint64_t last_pingreq_ms;
    char sub_filter[256];
    int sub_qos;
    char client_id[64], user[64], pass[64], will_topic[256], will_payload[32];
    int has_will, will_retain, will_qos;
    unsigned cflags, keepalive;
} fb_t;

void fb_init(fb_t *f);
void fb_free(fb_t *f);
sb_net_t fb_net(fb_t *f);

void fb_set_random(fb_t *f, const uint32_t *v, size_t n);
/* Drops the connection from the broker side (restart, network failure). */
void fb_drop(fb_t *f);
/* The broker forgets its retained messages (a restart without persistence). */
void fb_forget_retained(fb_t *f);
/* Delivers a PUBLISH to the bridge as a subscribed broker would. */
void fb_inject_publish(fb_t *f, const char *topic, const void *payload, size_t len, int qos,
                       uint16_t id);

void fb_clear_pubs(fb_t *f);
size_t fb_count(const fb_t *f, const char *topic);
const fb_pub_t *fb_last(const fb_t *f, const char *topic);
/* Retained payload as the broker holds it, or NULL; *len gets its length. */
const uint8_t *fb_retained(const fb_t *f, const char *topic, size_t *len);
/* Copy of the last payload as a C string (empty when none), for CHECK_STR. */
const char *fb_text(const fb_t *f, const char *topic);
const char *fb_retained_text(const fb_t *f, const char *topic);

#endif
