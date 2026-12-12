/* SPDX-License-Identifier: Apache-2.0 */
#ifndef STELE_BRIDGE_MQTT_H
#define STELE_BRIDGE_MQTT_H

#include <stddef.h>
#include <stdint.h>

#include "stele/util.h"

/* Minimal MQTT 3.1.1 packet codec (BRIDGES section 3.1). No I/O, no
 * allocation in the decoder: decoded pointers refer into the input. */

#define SB_MQTT_MAX_PACKET (128u * 1024u)   /* BRIDGES section 9 */
#define SB_MQTT_RL_MAX 268435455u

enum {
    SB_MQ_OK = 0,
    SB_MQ_MORE = 1,        /* need more bytes */
    SB_MQ_BAD = -1,        /* malformed or not supported */
    SB_MQ_TOOBIG = -2      /* remaining length above the packet limit */
};

enum {
    SB_MQ_CONNECT = 1,
    SB_MQ_CONNACK = 2,
    SB_MQ_PUBLISH = 3,
    SB_MQ_PUBACK = 4,
    SB_MQ_SUBSCRIBE = 8,
    SB_MQ_SUBACK = 9,
    SB_MQ_PINGREQ = 12,
    SB_MQ_PINGRESP = 13,
    SB_MQ_DISCONNECT = 14
};

/* Remaining length: 1 to 4 bytes, minimal encoding, at most SB_MQTT_RL_MAX. */
int sb_mqtt_rl_encode(uint32_t v, uint8_t out[4], size_t *n);
/* SB_MQ_OK, SB_MQ_MORE (truncated) or SB_MQ_BAD (fifth byte, non-minimal). */
int sb_mqtt_rl_decode(const uint8_t *p, size_t len, uint32_t *v, size_t *used);

/* Well-formed UTF-8 without U+0000 and without surrogates (MQTT 1.5.3). */
int sb_mqtt_utf8_ok(const uint8_t *s, size_t n);

typedef struct sb_mqtt_pkt {
    int type;
    unsigned flags;
    uint16_t id;                       /* PUBLISH (QoS>0), PUBACK, SUBSCRIBE, SUBACK */
    int qos, retain, dup;              /* PUBLISH */
    const uint8_t *topic;              /* PUBLISH topic, first SUBSCRIBE filter */
    size_t topic_len;
    const uint8_t *payload;
    size_t payload_len;
    int session_present, rc;           /* CONNACK */
    const uint8_t *rcs;                /* SUBACK return codes */
    size_t nrcs;
    int sub_qos;                       /* SUBSCRIBE: QoS of the first filter */
    size_t nfilters;
    /* CONNECT */
    unsigned cflags;
    uint16_t keepalive;
    const uint8_t *client_id, *user, *pass, *will_topic, *will_payload;
    size_t client_id_len, user_len, pass_len, will_topic_len, will_payload_len;
} sb_mqtt_pkt_t;

/* Decode one packet from the front of buf. SB_MQ_OK sets *used. The remaining
 * length is checked against max_packet as soon as the header is complete. */
int sb_mqtt_decode(const uint8_t *buf, size_t len, size_t max_packet,
                   sb_mqtt_pkt_t *p, size_t *used);

typedef struct sb_mqtt_connect {
    const char *client_id;
    uint16_t keepalive;
    const char *user;                  /* NULL or "" : not sent */
    const void *pass;
    size_t pass_len;
    const char *will_topic;            /* NULL: no will */
    const void *will_payload;
    size_t will_len;
    int will_qos, will_retain;
} sb_mqtt_connect_t;

/* Encoders append to sb. They return 0, EINVAL (invalid argument), EMSGSIZE
 * (over the packet limit) or ENOMEM; sb is unchanged on error. */
int sb_mqtt_put_connect(stele_sbuf_t *sb, const sb_mqtt_connect_t *c);
int sb_mqtt_put_connack(stele_sbuf_t *sb, int session_present, int rc);
int sb_mqtt_put_publish(stele_sbuf_t *sb, const char *topic, size_t tlen,
                        const void *payload, size_t plen, int qos, int retain,
                        int dup, uint16_t id);
int sb_mqtt_put_puback(stele_sbuf_t *sb, uint16_t id);
int sb_mqtt_put_subscribe(stele_sbuf_t *sb, uint16_t id, const char *filter, int qos);
int sb_mqtt_put_suback(stele_sbuf_t *sb, uint16_t id, int rc);
int sb_mqtt_put_pingreq(stele_sbuf_t *sb);
int sb_mqtt_put_pingresp(stele_sbuf_t *sb);
int sb_mqtt_put_disconnect(stele_sbuf_t *sb);

#endif
