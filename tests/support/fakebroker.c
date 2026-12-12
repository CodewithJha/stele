/* SPDX-License-Identifier: Apache-2.0 */
#include "fakebroker.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "mqtt.h"

void fb_init(fb_t *f)
{
    memset(f, 0, sizeof *f);
    stele_sbuf_init(&f->rx);
    stele_sbuf_init(&f->tx);
    f->now_ms = 1000;
}

static void free_pubs(fb_t *f)
{
    for (size_t i = 0; i < f->npubs; i++)
        free(f->pubs[i].payload);
    free(f->pubs);
    f->pubs = NULL;
    f->npubs = f->cap = 0;
}

void fb_free(fb_t *f)
{
    free_pubs(f);
    for (size_t i = 0; i < f->nret; i++)
        free(f->ret[i].payload);
    free(f->ret);
    stele_sbuf_free(&f->rx);
    stele_sbuf_free(&f->tx);
}

void fb_clear_pubs(fb_t *f)
{
    free_pubs(f);
}

void fb_set_random(fb_t *f, const uint32_t *v, size_t n)
{
    f->nrnd = n > 8 ? 8 : n;
    memcpy(f->rnd, v, f->nrnd * sizeof v[0]);
    f->irnd = 0;
}

static uint8_t *dup_bytes(const void *p, size_t n)
{
    uint8_t *d = malloc(n ? n : 1);
    if (n)
        memcpy(d, p, n);
    return d;
}

static void store_retained(fb_t *f, const char *topic, const void *p, size_t n)
{
    for (size_t i = 0; i < f->nret; i++)
        if (strcmp(f->ret[i].topic, topic) == 0) {
            free(f->ret[i].payload);
            if (n == 0) {
                f->ret[i] = f->ret[--f->nret];
            } else {
                f->ret[i].payload = dup_bytes(p, n);
                f->ret[i].len = n;
            }
            return;
        }
    if (n == 0)
        return;
    if (f->nret == f->retcap) {
        f->retcap = f->retcap ? f->retcap * 2 : 16;
        f->ret = realloc(f->ret, f->retcap * sizeof *f->ret);
    }
    snprintf(f->ret[f->nret].topic, sizeof f->ret[0].topic, "%s", topic);
    f->ret[f->nret].payload = dup_bytes(p, n);
    f->ret[f->nret].len = n;
    f->nret++;
}

void fb_forget_retained(fb_t *f)
{
    for (size_t i = 0; i < f->nret; i++)
        free(f->ret[i].payload);
    f->nret = 0;
}

static void on_packet(fb_t *f, const sb_mqtt_pkt_t *p)
{
    switch (p->type) {
    case SB_MQ_CONNECT:
        snprintf(f->client_id, sizeof f->client_id, "%.*s", (int)p->client_id_len, (const char *)p->client_id);
        snprintf(f->user, sizeof f->user, "%.*s", (int)p->user_len, p->user ? (const char *)p->user : "");
        snprintf(f->pass, sizeof f->pass, "%.*s", (int)p->pass_len, p->pass ? (const char *)p->pass : "");
        f->has_will = (p->cflags & 4) != 0;
        f->will_retain = (p->cflags & 0x20) != 0;
        f->will_qos = (int)((p->cflags >> 3) & 3);
        if (f->has_will) {
            snprintf(f->will_topic, sizeof f->will_topic, "%.*s", (int)p->will_topic_len, (const char *)p->will_topic);
            snprintf(f->will_payload, sizeof f->will_payload, "%.*s", (int)p->will_payload_len, (const char *)p->will_payload);
        }
        f->cflags = p->cflags;
        f->keepalive = p->keepalive;
        if (f->connects < 64)
            f->connect_ms[f->connects] = f->now_ms;
        f->connects++;
        if (!f->silent) {
            sb_mqtt_put_connack(&f->tx, 0, f->connack_rc);
            if (f->garbage_after_connack)
                stele_sbuf_append(&f->tx, "\x00\x00", 2);
        }
        break;
    case SB_MQ_PUBLISH:
        if (f->npubs == f->cap) {
            f->cap = f->cap ? f->cap * 2 : 64;
            f->pubs = realloc(f->pubs, f->cap * sizeof *f->pubs);
        }
        {
            fb_pub_t *r = &f->pubs[f->npubs++];
            snprintf(r->topic, sizeof r->topic, "%.*s", (int)p->topic_len, (const char *)p->topic);
            r->payload = dup_bytes(p->payload, p->payload_len);
            r->len = p->payload_len;
            r->qos = p->qos;
            r->retain = p->retain;
            r->dup = p->dup;
            r->id = p->id;
            r->t_ms = f->now_ms;
            if (p->retain)
                store_retained(f, r->topic, p->payload, p->payload_len);
        }
        if (p->qos == 1 && !f->withhold_puback && !f->silent)
            sb_mqtt_put_puback(&f->tx, p->id);
        break;
    case SB_MQ_SUBSCRIBE:
        f->subscribes++;
        snprintf(f->sub_filter, sizeof f->sub_filter, "%.*s", (int)p->topic_len, (const char *)p->topic);
        f->sub_qos = p->sub_qos;
        if (!f->silent)
            sb_mqtt_put_suback(&f->tx, p->id, f->suback_rc ? f->suback_rc : p->sub_qos);
        break;
    case SB_MQ_PINGREQ:
        f->pingreqs++;
        f->last_pingreq_ms = f->now_ms;
        if (!f->silent && !f->no_pingresp)
            sb_mqtt_put_pingresp(&f->tx);
        break;
    case SB_MQ_DISCONNECT:
        f->disconnects++;
        break;
    case SB_MQ_PUBACK:
        f->puback_in++;
        break;
    default:
        f->bad_packets++;
    }
}

static void process_rx(fb_t *f)
{
    size_t off = 0;

    while (off < f->rx.len) {
        sb_mqtt_pkt_t p;
        size_t used = 0;
        int rc = sb_mqtt_decode((const uint8_t *)f->rx.p + off, f->rx.len - off,
                                SB_MQTT_MAX_PACKET, &p, &used);

        if (rc == SB_MQ_MORE)
            break;
        if (rc != SB_MQ_OK) {
            f->bad_packets++;
            off = f->rx.len;
            break;
        }
        off += used;
        on_packet(f, &p);
    }
    if (off) {
        memmove(f->rx.p, f->rx.p + off, f->rx.len - off);
        f->rx.len -= off;
    }
}

void fb_drop(fb_t *f)
{
    f->dropped = 1;
}

void fb_inject_publish(fb_t *f, const char *topic, const void *payload, size_t len, int qos,
                       uint16_t id)
{
    sb_mqtt_put_publish(&f->tx, topic, strlen(topic), payload, len, qos, 0, 0, id);
}

size_t fb_count(const fb_t *f, const char *topic)
{
    size_t n = 0;
    for (size_t i = 0; i < f->npubs; i++)
        if (strcmp(f->pubs[i].topic, topic) == 0)
            n++;
    return n;
}

const fb_pub_t *fb_last(const fb_t *f, const char *topic)
{
    for (size_t i = f->npubs; i-- > 0;)
        if (strcmp(f->pubs[i].topic, topic) == 0)
            return &f->pubs[i];
    return NULL;
}

const uint8_t *fb_retained(const fb_t *f, const char *topic, size_t *len)
{
    for (size_t i = 0; i < f->nret; i++)
        if (strcmp(f->ret[i].topic, topic) == 0) {
            *len = f->ret[i].len;
            return f->ret[i].payload;
        }
    *len = 0;
    return NULL;
}

static const char *as_text(const uint8_t *p, size_t n)
{
    static char buf[8][4096];
    static int k;
    char *b = buf[k++ & 7];

    if (n >= sizeof buf[0])
        n = sizeof buf[0] - 1;
    if (p)
        memcpy(b, p, n);
    b[p ? n : 0] = '\0';
    return b;
}

const char *fb_text(const fb_t *f, const char *topic)
{
    const fb_pub_t *p = fb_last(f, topic);
    return as_text(p ? p->payload : NULL, p ? p->len : 0);
}

const char *fb_retained_text(const fb_t *f, const char *topic)
{
    size_t n;
    const uint8_t *p = fb_retained(f, topic, &n);
    return as_text(p, n);
}

/* ---- transport ------------------------------------------------------------- */

static int n_connect(void *ctx, const char *host, uint16_t port, void **conn)
{
    fb_t *f = ctx;

    (void)host;
    (void)port;
    if (f->attempts < 64)
        f->attempt_ms[f->attempts] = f->now_ms;
    f->attempts++;
    if (f->refuse_tcp)
        return ECONNREFUSED;
    f->connected = 1;
    f->dropped = 0;
    f->rx.len = 0;
    f->tx.len = 0;
    f->tx_off = 0;
    f->pending_connect = f->connect_delay_ms > 0;
    f->ready_at = f->now_ms + f->connect_delay_ms;
    *conn = f;
    return f->pending_connect ? EINPROGRESS : 0;
}

static int n_connect_done(void *ctx, void *conn)
{
    fb_t *f = ctx;

    (void)conn;
    if (f->pending_connect && f->now_ms < f->ready_at)
        return EINPROGRESS;
    f->pending_connect = 0;
    return 0;
}

static int n_send(void *ctx, void *conn, const void *buf, size_t len, size_t *sent)
{
    fb_t *f = ctx;
    size_t n = len;

    (void)conn;
    *sent = 0;
    if (!f->connected || f->dropped)
        return EPIPE;
    if (f->send_chunk && n > f->send_chunk)
        n = f->send_chunk;
    stele_sbuf_append(&f->rx, buf, n);
    *sent = n;
    process_rx(f);
    return 0;
}

static int n_recv(void *ctx, void *conn, void *buf, size_t cap, size_t *n)
{
    fb_t *f = ctx;
    size_t avail = f->tx.len - f->tx_off;

    (void)conn;
    *n = 0;
    if (!f->connected)
        return ENOTCONN;
    if (avail) {
        *n = avail < cap ? avail : cap;
        memcpy(buf, f->tx.p + f->tx_off, *n);
        f->tx_off += *n;
        if (f->tx_off == f->tx.len) {
            f->tx.len = 0;
            f->tx_off = 0;
        }
        return 0;
    }
    if (f->dropped)
        return 0;                       /* EOF */
    return EAGAIN;
}

static int n_poll(void *ctx, void *conn, int events)
{
    fb_t *f = ctx;
    int r = 0;

    (void)conn;
    if (!f->connected)
        return SB_POLLERR;
    if ((events & SB_POLLIN) && (f->tx.len > f->tx_off || f->dropped))
        r |= SB_POLLIN;
    if (events & SB_POLLOUT)
        r |= SB_POLLOUT;
    return r;
}

static void n_close(void *ctx, void *conn)
{
    fb_t *f = ctx;

    (void)conn;
    f->connected = 0;
    f->closes++;
}

static uint64_t n_now(void *ctx)
{
    return ((fb_t *)ctx)->now_ms;
}

static uint32_t n_random(void *ctx)
{
    fb_t *f = ctx;

    if (f->nrnd == 0)
        return 0x80000000u;
    return f->rnd[f->irnd++ % f->nrnd];
}

static const sb_net_ops_t fb_ops = {
    .connect = n_connect,
    .connect_done = n_connect_done,
    .send = n_send,
    .recv = n_recv,
    .poll = n_poll,
    .close = n_close,
    .fd = NULL,
    .now_ms = n_now,
    .random = n_random,
};

sb_net_t fb_net(fb_t *f)
{
    sb_net_t n = {&fb_ops, f};
    return n;
}
