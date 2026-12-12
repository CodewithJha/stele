/* SPDX-License-Identifier: Apache-2.0 */
#include "mqtt.h"

#include <errno.h>
#include <string.h>

int sb_mqtt_rl_encode(uint32_t v, uint8_t out[4], size_t *n)
{
    size_t k = 0;

    if (v > SB_MQTT_RL_MAX)
        return SB_MQ_BAD;
    do {
        uint8_t b = (uint8_t)(v % 128);
        v /= 128;
        if (v)
            b |= 0x80;
        out[k++] = b;
    } while (v);
    *n = k;
    return SB_MQ_OK;
}

int sb_mqtt_rl_decode(const uint8_t *p, size_t len, uint32_t *v, size_t *used)
{
    uint32_t val = 0;

    for (size_t i = 0; i < 4; i++) {
        if (i >= len)
            return SB_MQ_MORE;
        val |= (uint32_t)(p[i] & 0x7f) << (7 * i);
        if (!(p[i] & 0x80)) {
            /* MQTT 3.1.1 2.2.3: the minimum number of bytes must be used */
            if (i > 0 && p[i] == 0)
                return SB_MQ_BAD;
            *v = val;
            *used = i + 1;
            return SB_MQ_OK;
        }
    }
    return SB_MQ_BAD;
}

int sb_mqtt_utf8_ok(const uint8_t *s, size_t n)
{
    size_t i = 0;

    while (i < n) {
        uint8_t c = s[i];
        uint32_t cp;
        size_t extra;

        if (c == 0)
            return 0;
        if (c < 0x80) {
            i++;
            continue;
        }
        if (c >= 0xc2 && c <= 0xdf) {
            extra = 1;
            cp = c & 0x1f;
        } else if (c >= 0xe0 && c <= 0xef) {
            extra = 2;
            cp = c & 0x0f;
        } else if (c >= 0xf0 && c <= 0xf4) {
            extra = 3;
            cp = c & 0x07;
        } else {
            return 0;
        }
        if (n - i <= extra)
            return 0;
        for (size_t k = 1; k <= extra; k++) {
            if ((s[i + k] & 0xc0) != 0x80)
                return 0;
            cp = (cp << 6) | (s[i + k] & 0x3f);
        }
        if ((extra == 2 && cp < 0x800) || (extra == 3 && cp < 0x10000) ||
            cp > 0x10ffff || (cp >= 0xd800 && cp <= 0xdfff))
            return 0;
        i += extra + 1;
    }
    return 1;
}

/* ---- decoder ------------------------------------------------------------- */

typedef struct cursor {
    const uint8_t *p;
    size_t n;
} cursor_t;

static int take_u16(cursor_t *c, uint16_t *v)
{
    if (c->n < 2)
        return 0;
    *v = (uint16_t)((c->p[0] << 8) | c->p[1]);
    c->p += 2;
    c->n -= 2;
    return 1;
}

static int take_str(cursor_t *c, const uint8_t **s, size_t *len)
{
    uint16_t n;

    if (!take_u16(c, &n) || c->n < n)
        return 0;
    if (!sb_mqtt_utf8_ok(c->p, n))
        return 0;
    *s = c->p;
    *len = n;
    c->p += n;
    c->n -= n;
    return 1;
}

static int take_bin(cursor_t *c, const uint8_t **s, size_t *len)
{
    uint16_t n;

    if (!take_u16(c, &n) || c->n < n)
        return 0;
    *s = c->p;
    *len = n;
    c->p += n;
    c->n -= n;
    return 1;
}

static int topic_name_ok(const uint8_t *t, size_t n)
{
    if (n == 0)
        return 0;
    for (size_t i = 0; i < n; i++)
        if (t[i] == '+' || t[i] == '#')
            return 0;
    return 1;
}

static int decode_connect(cursor_t *c, sb_mqtt_pkt_t *p)
{
    const uint8_t *s;
    size_t n;
    uint8_t level;
    unsigned f;

    if (!take_str(c, &s, &n) || n != 4 || memcmp(s, "MQTT", 4) != 0)
        return SB_MQ_BAD;
    if (c->n < 4)
        return SB_MQ_BAD;
    level = c->p[0];
    f = c->p[1];
    c->p += 2;
    c->n -= 2;
    if (level != 4 || (f & 1))
        return SB_MQ_BAD;
    if (!(f & 0x04) && (f & 0x38))             /* will QoS and retain without will */
        return SB_MQ_BAD;
    if (((f >> 3) & 3) == 3)
        return SB_MQ_BAD;
    if ((f & 0x40) && !(f & 0x80))             /* password without user name */
        return SB_MQ_BAD;
    p->cflags = f;
    if (!take_u16(c, &p->keepalive))
        return SB_MQ_BAD;
    if (!take_str(c, &p->client_id, &p->client_id_len))
        return SB_MQ_BAD;
    if (f & 0x04) {
        if (!take_str(c, &p->will_topic, &p->will_topic_len) ||
            !topic_name_ok(p->will_topic, p->will_topic_len) ||
            !take_bin(c, &p->will_payload, &p->will_payload_len))
            return SB_MQ_BAD;
    }
    if ((f & 0x80) && !take_str(c, &p->user, &p->user_len))
        return SB_MQ_BAD;
    if ((f & 0x40) && !take_bin(c, &p->pass, &p->pass_len))
        return SB_MQ_BAD;
    return c->n == 0 ? SB_MQ_OK : SB_MQ_BAD;
}

static int decode_publish(cursor_t *c, sb_mqtt_pkt_t *p)
{
    p->dup = (p->flags >> 3) & 1;
    p->qos = (p->flags >> 1) & 3;
    p->retain = p->flags & 1;
    if (p->qos == 3 || (p->qos == 0 && p->dup))
        return SB_MQ_BAD;
    if (!take_str(c, &p->topic, &p->topic_len) || !topic_name_ok(p->topic, p->topic_len))
        return SB_MQ_BAD;
    if (p->qos > 0) {
        if (!take_u16(c, &p->id) || p->id == 0)
            return SB_MQ_BAD;
    }
    p->payload = c->p;
    p->payload_len = c->n;
    c->p += c->n;
    c->n = 0;
    return SB_MQ_OK;
}

static int decode_subscribe(cursor_t *c, sb_mqtt_pkt_t *p)
{
    if (!take_u16(c, &p->id) || p->id == 0)
        return SB_MQ_BAD;
    if (c->n == 0)
        return SB_MQ_BAD;                      /* at least one filter */
    while (c->n) {
        const uint8_t *s;
        size_t n;

        if (!take_str(c, &s, &n) || n == 0 || c->n < 1)
            return SB_MQ_BAD;
        if (c->p[0] > 2)                       /* reserved bits must be zero */
            return SB_MQ_BAD;
        if (p->nfilters == 0) {
            p->topic = s;
            p->topic_len = n;
            p->sub_qos = c->p[0];
        }
        p->nfilters++;
        c->p++;
        c->n--;
    }
    return SB_MQ_OK;
}

static int decode_body(cursor_t *c, sb_mqtt_pkt_t *p)
{
    switch (p->type) {
    case SB_MQ_CONNECT:
        return p->flags == 0 ? decode_connect(c, p) : SB_MQ_BAD;
    case SB_MQ_CONNACK:
        if (p->flags != 0 || c->n != 2 || (c->p[0] & 0xfe) || c->p[1] > 5)
            return SB_MQ_BAD;
        p->session_present = c->p[0];
        p->rc = c->p[1];
        return SB_MQ_OK;
    case SB_MQ_PUBLISH:
        return decode_publish(c, p);
    case SB_MQ_PUBACK:
        if (p->flags != 0 || c->n != 2)
            return SB_MQ_BAD;
        p->id = (uint16_t)((c->p[0] << 8) | c->p[1]);
        return p->id ? SB_MQ_OK : SB_MQ_BAD;
    case SB_MQ_SUBSCRIBE:
        return p->flags == 2 ? decode_subscribe(c, p) : SB_MQ_BAD;
    case SB_MQ_SUBACK:
        if (p->flags != 0 || c->n < 3)
            return SB_MQ_BAD;
        p->id = (uint16_t)((c->p[0] << 8) | c->p[1]);
        if (!p->id)
            return SB_MQ_BAD;
        p->rcs = c->p + 2;
        p->nrcs = c->n - 2;
        for (size_t i = 0; i < p->nrcs; i++)
            if (p->rcs[i] > 2 && p->rcs[i] != 0x80)
                return SB_MQ_BAD;
        return SB_MQ_OK;
    case SB_MQ_PINGREQ:
    case SB_MQ_PINGRESP:
    case SB_MQ_DISCONNECT:
        return (p->flags == 0 && c->n == 0) ? SB_MQ_OK : SB_MQ_BAD;
    default:
        return SB_MQ_BAD;                      /* QoS 2, UNSUBSCRIBE, reserved */
    }
}

int sb_mqtt_decode(const uint8_t *buf, size_t len, size_t max_packet, sb_mqtt_pkt_t *p,
                   size_t *used)
{
    uint32_t rl;
    size_t nrl, total;
    cursor_t c;
    int rc;

    memset(p, 0, sizeof *p);
    if (len < 1)
        return SB_MQ_MORE;
    p->type = buf[0] >> 4;
    p->flags = buf[0] & 15u;
    if (p->type == 0 || p->type == 15)
        return SB_MQ_BAD;
    rc = sb_mqtt_rl_decode(buf + 1, len - 1, &rl, &nrl);
    if (rc != SB_MQ_OK)
        return rc;
    if (rl > max_packet)
        return SB_MQ_TOOBIG;
    total = 1 + nrl + (size_t)rl;
    if (len < total)
        return SB_MQ_MORE;
    c.p = buf + 1 + nrl;
    c.n = rl;
    rc = decode_body(&c, p);
    if (rc != SB_MQ_OK) {
        memset(p, 0, sizeof *p);
        return rc;
    }
    *used = total;
    return SB_MQ_OK;
}

/* ---- encoder ------------------------------------------------------------- */

static int put_packet(stele_sbuf_t *sb, uint8_t b0, const uint8_t *body, size_t n)
{
    uint8_t rl[4];
    size_t k;
    size_t before = sb->len;

    if (n > SB_MQTT_MAX_PACKET)
        return EMSGSIZE;
    sb_mqtt_rl_encode((uint32_t)n, rl, &k);
    if (stele_sbuf_putc(sb, (char)b0) || stele_sbuf_append(sb, rl, k) ||
        (n && stele_sbuf_append(sb, body, n)) || sb->err) {
        sb->len = before;
        return ENOMEM;
    }
    return 0;
}

static int body_u16(stele_sbuf_t *b, unsigned v)
{
    uint8_t x[2] = {(uint8_t)(v >> 8), (uint8_t)v};
    return stele_sbuf_append(b, x, 2);
}

static int body_str(stele_sbuf_t *b, const void *s, size_t n)
{
    if (n > 65535)
        return EINVAL;
    if (body_u16(b, (unsigned)n))
        return ENOMEM;
    if (n && stele_sbuf_append(b, s, n))
        return ENOMEM;
    return 0;
}

static int finish(stele_sbuf_t *sb, uint8_t b0, stele_sbuf_t *body, int rc)
{
    if (rc == 0 && body->err)
        rc = ENOMEM;
    if (rc == 0)
        rc = put_packet(sb, b0, (const uint8_t *)body->p, body->len);
    stele_sbuf_free(body);
    return rc;
}

int sb_mqtt_put_connect(stele_sbuf_t *sb, const sb_mqtt_connect_t *c)
{
    stele_sbuf_t b;
    unsigned f = 0x02;                          /* clean session */
    int rc = 0;
    size_t cid = strlen(c->client_id);
    int has_user = c->user && c->user[0];

    if (!sb_mqtt_utf8_ok((const uint8_t *)c->client_id, cid) ||
        (c->pass_len && !has_user))
        return EINVAL;
    if (c->will_topic) {
        f |= 0x04 | ((unsigned)c->will_qos << 3) | (c->will_retain ? 0x20u : 0);
        if (c->will_qos < 0 || c->will_qos > 1 || !c->will_topic[0])
            return EINVAL;
    }
    if (has_user)
        f |= 0x80;
    if (c->pass_len)
        f |= 0x40;
    stele_sbuf_init(&b);
    rc = body_str(&b, "MQTT", 4);
    stele_sbuf_putc(&b, 4);
    stele_sbuf_putc(&b, (char)f);
    body_u16(&b, c->keepalive);
    if (!rc)
        rc = body_str(&b, c->client_id, cid);
    if (!rc && c->will_topic) {
        rc = body_str(&b, c->will_topic, strlen(c->will_topic));
        if (!rc)
            rc = body_str(&b, c->will_payload, c->will_len);
    }
    if (!rc && has_user)
        rc = body_str(&b, c->user, strlen(c->user));
    if (!rc && c->pass_len)
        rc = body_str(&b, c->pass, c->pass_len);
    return finish(sb, 0x10, &b, rc);
}

int sb_mqtt_put_connack(stele_sbuf_t *sb, int session_present, int rc)
{
    const uint8_t body[2] = {(uint8_t)(session_present ? 1 : 0), (uint8_t)rc};
    return put_packet(sb, 0x20, body, 2);
}

int sb_mqtt_put_publish(stele_sbuf_t *sb, const char *topic, size_t tlen,
                        const void *payload, size_t plen, int qos, int retain, int dup,
                        uint16_t id)
{
    stele_sbuf_t b;
    int rc;

    if (qos < 0 || qos > 1 || (qos > 0 && id == 0) || (qos == 0 && dup) ||
        !topic_name_ok((const uint8_t *)topic, tlen) ||
        !sb_mqtt_utf8_ok((const uint8_t *)topic, tlen))
        return EINVAL;
    if (tlen + plen + 4 > SB_MQTT_MAX_PACKET)
        return EMSGSIZE;
    stele_sbuf_init(&b);
    rc = body_str(&b, topic, tlen);
    if (!rc && qos > 0)
        body_u16(&b, id);
    if (!rc && plen)
        stele_sbuf_append(&b, payload, plen);
    return finish(sb, (uint8_t)(0x30 | (dup ? 8 : 0) | (qos << 1) | (retain ? 1 : 0)), &b,
                  rc);
}

int sb_mqtt_put_puback(stele_sbuf_t *sb, uint16_t id)
{
    const uint8_t body[2] = {(uint8_t)(id >> 8), (uint8_t)id};
    return id ? put_packet(sb, 0x40, body, 2) : EINVAL;
}

int sb_mqtt_put_subscribe(stele_sbuf_t *sb, uint16_t id, const char *filter, int qos)
{
    stele_sbuf_t b;
    int rc;

    if (!id || qos < 0 || qos > 1 || !filter[0] ||
        !sb_mqtt_utf8_ok((const uint8_t *)filter, strlen(filter)))
        return EINVAL;
    stele_sbuf_init(&b);
    body_u16(&b, id);
    rc = body_str(&b, filter, strlen(filter));
    stele_sbuf_putc(&b, (char)qos);
    return finish(sb, 0x82, &b, rc);
}

int sb_mqtt_put_suback(stele_sbuf_t *sb, uint16_t id, int rc)
{
    const uint8_t body[3] = {(uint8_t)(id >> 8), (uint8_t)id, (uint8_t)rc};
    return put_packet(sb, 0x90, body, 3);
}

int sb_mqtt_put_pingreq(stele_sbuf_t *sb)
{
    return put_packet(sb, 0xc0, NULL, 0);
}

int sb_mqtt_put_pingresp(stele_sbuf_t *sb)
{
    return put_packet(sb, 0xd0, NULL, 0);
}

int sb_mqtt_put_disconnect(stele_sbuf_t *sb)
{
    return put_packet(sb, 0xe0, NULL, 0);
}
