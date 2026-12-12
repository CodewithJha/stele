/* SPDX-License-Identifier: Apache-2.0 */
#define _POSIX_C_SOURCE 200809L
#include "bridge.h"

#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "json.h"
#include "mqtt.h"
#include "qpp.h"
#include "stele/attr.h"
#include "stele/limits.h"
#include "stele/util.h"

#define WBUF_CAP (160u * 1024u)
#define OBUF_CAP (72u * 1024u)
#define OUT_HIGH (256u * 1024u)
#define MAX_DIRS 1024
#define NBUCKET 1024
#define PLEN SB_CFG_PATH_MAX

typedef struct attr_ent {
    char *name;
    int seen;
    struct attr_ent *next;
} attr_ent_t;

typedef struct obj_ent {
    char *path;                         /* absolute */
    char *trel;                         /* percent-encoded path below the mount */
    attr_ent_t *attrs;
    size_t nattrs;
    int topic_pub;                      /* object topic holds a retained message */
    int seen;                           /* resync bookkeeping */
    struct obj_ent *hnext, *next, *prev;
} obj_ent_t;

typedef struct dir_ent {
    char path[PLEN];
    void *h;
    int keep;
    int root;
} dir_ent_t;

typedef struct echo_ent {
    uint64_t hash, expires;
} echo_ent_t;

enum { MQ_OFF = 0, MQ_BACKOFF, MQ_CONNECTING, MQ_WAITACK, MQ_UP };
enum { W_NONE = 0, W_DELTA, W_FULL };

struct sb_bridge {
    sb_config_t cfg;
    sb_pps_t pps;
    sb_net_t net;
    sb_event_fn on_event;
    void *event_user;
    sb_log_fn log;
    void *log_user;
    int dry;
    sb_qpp_t *qpp;                      /* second consumer of the delta streams, qpp.c */
    int idle;                           /* MQTT disabled: nothing to do */
    char password[1100];
    size_t pwlen;
    char status_topic[300], set_prefix[300], sub_filter[300];

    uint64_t now;

    /* MQTT connection */
    int mq;
    void *conn;
    uint64_t next_connect, connect_started, up_since, last_tx, ping_sent;
    int ping_out;
    unsigned backoff_idx;
    uint32_t backoff_ms;
    int auth_failed, failed_once, ever_up;
    uint64_t last_auth_log;
    stele_sbuf_t out;
    size_t out_off;
    stele_sbuf_t in;
    struct {
        uint16_t id;
        uint64_t sent;
    } infl[SB_WINDOW];
    unsigned ninfl;
    uint16_t next_id, sub_id;
    int inbound_enabled;

    uint64_t published, acked, inbound, rejected, reconnects, purges;
    char last_error[160];

    /* PPS */
    int pps_ok;
    uint64_t pps_retry, next_rescan;
    size_t rr;
    dir_ent_t *dirs;
    size_t ndirs;

    /* topic map: what the broker holds retained, as far as the bridge knows */
    obj_ent_t *buckets[NBUCKET];
    obj_ent_t *objs;
    size_t nattrs_total;

    /* text being processed */
    char *wbuf;
    size_t wlen, wpos;
    int wmode;
    char wdir[PLEN], cur_path[PLEN], full_path[PLEN];
    int dirty, full_pending;
    char *obuf;

    /* resync */
    int rs_active, resync_req;
    char **rs_paths;
    size_t rs_n, rs_i;

    echo_ent_t echo[SB_ECHO_ENTRIES];
    size_t echo_head;

    /* br event bookkeeping */
    uint64_t last_br, last_sum;
    const char *last_state;
};

/* ---- small helpers ---------------------------------------------------------- */

static void blog(sb_bridge_t *b, int level, const char *fmt, ...) __attribute__((format(printf, 3, 4)));

static void blog(sb_bridge_t *b, int level, const char *fmt, ...)
{
    char msg[512];
    va_list ap;

    if (!b->log)
        return;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof msg, fmt, ap);
    va_end(ap);
    b->log(b->log_user, level, msg);
}

static void set_err(sb_bridge_t *b, const char *fmt, ...) __attribute__((format(printf, 2, 3)));

static void set_err(sb_bridge_t *b, const char *fmt, ...)
{
    va_list ap;

    va_start(ap, fmt);
    vsnprintf(b->last_error, sizeof b->last_error, fmt, ap);
    va_end(ap);
}

static uint64_t fnv(uint64_t h, const void *p, size_t n)
{
    const unsigned char *s = p;

    for (size_t i = 0; i < n; i++) {
        h ^= s[i];
        h *= 1099511628211ull;
    }
    return h;
}

static int publishing(const sb_bridge_t *b)
{
    return b->dry || b->mq == MQ_UP;
}

static int can_publish(const sb_bridge_t *b)
{
    if (b->dry)
        return 1;
    if (b->mq != MQ_UP || b->out.len - b->out_off >= OUT_HIGH)
        return 0;
    return b->cfg.qos == 0 || b->ninfl < SB_WINDOW;
}

static const char *state_name(const sb_bridge_t *b)
{
    if (b->idle)
        return "off";
    if (!b->pps_ok)
        return "pps_lost";
    if (b->dry)
        return "off";
    switch (b->mq) {
    case MQ_UP:
        return "connected";
    case MQ_BACKOFF:
        if (b->auth_failed)
            return "auth_failed";
        return b->failed_once ? "backoff" : "connecting";
    case MQ_CONNECTING:
    case MQ_WAITACK:
        return "connecting";
    default:
        return "off";
    }
}

static uint64_t counter_sum(const sb_bridge_t *b)
{
    return b->published + b->acked + b->inbound + b->rejected + b->reconnects + b->purges +
           b->ninfl + b->backoff_ms;
}

static void emit_br(sb_bridge_t *b)
{
    sb_event_t ev;

    b->last_br = b->now;
    b->last_state = state_name(b);
    b->last_sum = counter_sum(b);
    if (!b->on_event)
        return;
    memset(&ev, 0, sizeof ev);
    ev.kind = SB_EV_BR;
    ev.t_ms = b->now;
    ev.link = "mqtt";
    ev.state = b->last_state;
    ev.broker = b->cfg.broker[0] ? b->cfg.broker : NULL;
    ev.client_id = b->cfg.client_id;
    ev.published = b->published;
    ev.acked = b->acked;
    ev.inflight = b->ninfl;
    ev.inbound = b->inbound;
    ev.rejected = b->rejected;
    ev.reconnects = b->reconnects;
    ev.purges = b->purges;
    ev.last_error = b->last_error[0] ? b->last_error : NULL;
    ev.backoff_ms = b->mq == MQ_BACKOFF ? b->backoff_ms : 0;
    b->on_event(b->event_user, &ev);
}

/* ---- topics ------------------------------------------------------------------ */

size_t sb_topic_encode(const char *rel, char *out, size_t cap)
{
    for (int pass = 0; pass < 2; pass++) {
        size_t n = 0;

        for (const unsigned char *p = (const unsigned char *)rel; *p; p++) {
            char tmp[4];
            size_t k = 1;

            tmp[0] = (char)*p;
            if (*p == '%' || *p == '+' || *p == '#' || *p == ' ' || *p < 0x20 || *p == 0x7f ||
                (pass == 1 && *p >= 0x80)) {
                snprintf(tmp, sizeof tmp, "%%%02X", *p);
                k = 3;
            }
            if (n + k < cap)
                memcpy(out + n, tmp, k);
            n += k;
        }
        if (n < cap)
            out[n] = '\0';
        /* the second pass only runs when the first result is not valid UTF-8 */
        if (pass == 0 && n < cap && !sb_mqtt_utf8_ok((const uint8_t *)out, n))
            continue;
        return n;
    }
    return 0;
}

int sb_topic_decode(const char *comp, size_t n, char *out, size_t cap)
{
    size_t o = 0;

    for (size_t i = 0; i < n; i++) {
        unsigned char c = (unsigned char)comp[i];

        if (c == '%') {
            int v = 0;
            if (i + 2 >= n)
                return -1;
            for (int k = 1; k <= 2; k++) {
                char h = comp[i + (size_t)k];
                v <<= 4;
                if (h >= '0' && h <= '9')
                    v |= h - '0';
                else if (h >= 'A' && h <= 'F')
                    v |= h - 'A' + 10;
                else if (h >= 'a' && h <= 'f')
                    v |= h - 'a' + 10;
                else
                    return -1;
            }
            c = (unsigned char)v;
            i += 2;
        }
        if (o + 1 >= cap)
            return -1;
        out[o++] = (char)c;
    }
    out[o] = '\0';
    return (int)o;
}

/* ---- topic map ----------------------------------------------------------------- */

static obj_ent_t *obj_find(sb_bridge_t *b, const char *path)
{
    uint64_t h = fnv(1469598103934665603ull, path, strlen(path)) % NBUCKET;

    for (obj_ent_t *o = b->buckets[h]; o; o = o->hnext)
        if (strcmp(o->path, path) == 0)
            return o;
    return NULL;
}

static obj_ent_t *obj_get(sb_bridge_t *b, const char *path)
{
    obj_ent_t *o = obj_find(b, path);
    uint64_t h;
    size_t ml = strlen(b->cfg.mount);
    char enc[3 * PLEN + 1];

    if (o)
        return o;
    if (strlen(path) <= ml + 1)
        return NULL;
    o = stele_calloc(sizeof *o);
    if (!o)
        return NULL;
    sb_topic_encode(path + ml + 1, enc, sizeof enc);
    o->path = stele_strndup(path, strlen(path));
    o->trel = stele_strndup(enc, strlen(enc));
    if (!o->path || !o->trel) {
        stele_free(o->path);
        stele_free(o->trel);
        stele_free(o);
        return NULL;
    }
    o->seen = 1;
    h = fnv(1469598103934665603ull, path, strlen(path)) % NBUCKET;
    o->hnext = b->buckets[h];
    b->buckets[h] = o;
    o->next = b->objs;
    if (b->objs)
        b->objs->prev = o;
    b->objs = o;
    return o;
}

static void obj_free(sb_bridge_t *b, obj_ent_t *o)
{
    uint64_t h = fnv(1469598103934665603ull, o->path, strlen(o->path)) % NBUCKET;

    for (obj_ent_t **pp = &b->buckets[h]; *pp; pp = &(*pp)->hnext)
        if (*pp == o) {
            *pp = o->hnext;
            break;
        }
    if (o->prev)
        o->prev->next = o->next;
    else
        b->objs = o->next;
    if (o->next)
        o->next->prev = o->prev;
    while (o->attrs) {
        attr_ent_t *a = o->attrs;
        o->attrs = a->next;
        b->nattrs_total--;
        stele_free(a->name);
        stele_free(a);
    }
    stele_free(o->path);
    stele_free(o->trel);
    stele_free(o);
}

static attr_ent_t *attr_find(const obj_ent_t *o, const char *name)
{
    for (attr_ent_t *a = o->attrs; a; a = a->next)
        if (strcmp(a->name, name) == 0)
            return a;
    return NULL;
}

/* ---- publishing ------------------------------------------------------------------ */

static int alloc_id(sb_bridge_t *b)
{
    for (;;) {
        int used = 0;

        if (++b->next_id == 0)
            b->next_id = 1;
        for (unsigned i = 0; i < b->ninfl; i++)
            if (b->infl[i].id == b->next_id)
                used = 1;
        if (!used)
            return b->next_id;
    }
}

/* Queues one PUBLISH. state: counts as a state message and uses the window. */
static void enqueue_pub(sb_bridge_t *b, const char *topic, size_t tlen, const void *payload,
                        size_t plen, int qos, int retain, int state)
{
    int id = 0, rc;

    if (b->dry) {
        blog(b, 0, "would publish %.*s retain=%d qos=%d bytes=%zu payload=%.*s", (int)tlen,
             topic, retain, qos, plen, (int)(plen > 80 ? 80 : plen), (const char *)payload);
        if (state)
            b->published++;
        return;
    }
    if (qos == 1)
        id = alloc_id(b);
    rc = sb_mqtt_put_publish(&b->out, topic, tlen, payload, plen, qos, retain, 0, (uint16_t)id);
    if (rc) {
        b->rejected++;
        set_err(b, "cannot publish %.*s: %s", (int)(tlen > 60 ? 60 : tlen), topic, strerror(rc));
        return;
    }
    if (qos == 1) {
        b->infl[b->ninfl].id = (uint16_t)id;
        b->infl[b->ninfl].sent = b->now;
        b->ninfl++;
    }
    if (state)
        b->published++;
}

static int echo_take(sb_bridge_t *b, uint64_t hash)
{
    for (size_t i = 0; i < SB_ECHO_ENTRIES; i++) {
        echo_ent_t *e = &b->echo[i];
        if (e->expires > b->now && e->hash == hash) {
            e->expires = 0;
            return 1;
        }
    }
    return 0;
}

static uint64_t echo_hash(const char *path, const char *attr, const char *val, size_t vlen)
{
    uint64_t h = 1469598103934665603ull;

    h = fnv(h, path, strlen(path) + 1);
    h = fnv(h, attr, strlen(attr) + 1);
    return fnv(h, val, vlen);
}

static void state_topic(const sb_bridge_t *b, const obj_ent_t *o, const char *attr,
                        stele_sbuf_t *t)
{
    stele_sbuf_append(t, b->cfg.prefix, strlen(b->cfg.prefix));
    stele_sbuf_append(t, "/state/", 7);
    stele_sbuf_append(t, o->trel, strlen(o->trel));
    stele_sbuf_putc(t, '/');
    stele_sbuf_append(t, attr, strlen(attr));
}

/* Publishes the value of an attribute, or removes it (val NULL). The caller
 * checked can_publish(). */
static void publish_attr(sb_bridge_t *b, obj_ent_t *o, const char *attr, const char *enc,
                         const char *val, size_t vlen)
{
    stele_sbuf_t t, p;

    stele_sbuf_init(&t);
    stele_sbuf_init(&p);
    state_topic(b, o, attr, &t);
    if (val && b->cfg.json) {
        uint64_t seq = b->pps.ops->change_seq ? b->pps.ops->change_seq(b->pps.ctx, o->path, attr) : 0;
        char num[32];

        stele_sbuf_append(&p, "{\"v\":\"", 6);
        sb_json_escape(&p, val, vlen);
        stele_sbuf_append(&p, "\",\"enc\":\"", 9);
        sb_json_escape(&p, enc, strlen(enc));
        stele_sbuf_putc(&p, '"');
        if (seq) {
            snprintf(num, sizeof num, ",\"seq\":%llu", (unsigned long long)seq);
            stele_sbuf_append(&p, num, strlen(num));
        }
        if (echo_take(b, echo_hash(o->path, attr, val, vlen)))
            stele_sbuf_append(&p, ",\"src\":\"bridge\"", 15);
        stele_sbuf_putc(&p, '}');
    } else if (val) {
        stele_sbuf_append(&p, val, vlen);
    }
    if (t.err || p.err) {
        b->rejected++;
        set_err(b, "out of memory");
    } else {
        enqueue_pub(b, t.p, t.len, p.p, p.len, b->cfg.qos, b->cfg.retain, 1);
    }
    stele_sbuf_free(&t);
    stele_sbuf_free(&p);
}

static void emit_map(sb_bridge_t *b, const obj_ent_t *o, const char *attr)
{
    stele_sbuf_t t;
    sb_event_t ev;

    if (!b->on_event)
        return;
    stele_sbuf_init(&t);
    state_topic(b, o, attr, &t);
    memset(&ev, 0, sizeof ev);
    ev.kind = SB_EV_MAP;
    ev.t_ms = b->now;
    ev.path = o->path;
    ev.attr = attr;
    ev.topic = t.p ? t.p : "";
    ev.retain = b->cfg.retain;
    ev.qos = b->cfg.qos;
    b->on_event(b->event_user, &ev);
    stele_sbuf_free(&t);
}

/* Publishes a whole object on <prefix>/object/<path>: the full PPS text, or an empty retained
 * payload to remove it. */
static void publish_object(sb_bridge_t *b, obj_ent_t *o, const char *text, size_t n)
{
    stele_sbuf_t t;

    stele_sbuf_init(&t);
    stele_sbuf_append(&t, b->cfg.prefix, strlen(b->cfg.prefix));
    stele_sbuf_append(&t, "/object/", 8);
    stele_sbuf_append(&t, o->trel, strlen(o->trel));
    if (!t.err)
        enqueue_pub(b, t.p, t.len, text, n, b->cfg.qos, b->cfg.retain, 1);
    stele_sbuf_free(&t);
}

/* Removes every attribute the bridge published for an object (zero-length retained payloads).
 * Returns 1 if it had to stop because nothing more could be queued; calling again continues. */
static int clear_obj(sb_bridge_t *b, obj_ent_t *o, int remove)
{
    while (o->attrs) {
        attr_ent_t *a = o->attrs;

        if (!can_publish(b))
            return 1;
        publish_attr(b, o, a->name, NULL, NULL, 0);
        o->attrs = a->next;
        o->nattrs--;
        b->nattrs_total--;
        stele_free(a->name);
        stele_free(a);
    }
    if (o->topic_pub) {
        if (!can_publish(b))
            return 1;
        publish_object(b, o, NULL, 0);
        o->topic_pub = 0;
    }
    if (remove)
        obj_free(b, o);
    return 0;
}

static int set_attr(sb_bridge_t *b, const char *objpath, const stele_line_t *l, int full)
{
    char name[STELE_NAME_MAX + 1], enc[STELE_ENC_MAX + 1];
    obj_ent_t *o;
    attr_ent_t *a;
    int created = 0;

    if (!can_publish(b))
        return 1;
    if (l->enc_len > STELE_ENC_MAX)
        return 0;
    memcpy(name, l->name, l->name_len);
    name[l->name_len] = '\0';
    memcpy(enc, l->enc, l->enc_len);
    enc[l->enc_len] = '\0';
    o = obj_get(b, objpath);
    if (!o)
        return 0;
    a = attr_find(o, name);
    if (!a) {
        if (b->nattrs_total >= SB_MAX_ATTRS) {
            b->rejected++;
            set_err(b, "exported attribute limit reached");
            return 0;
        }
        a = stele_calloc(sizeof *a);
        if (a)
            a->name = stele_strndup(name, strlen(name));
        if (!a || !a->name) {
            stele_free(a);
            return 0;
        }
        a->next = o->attrs;
        o->attrs = a;
        o->nattrs++;
        b->nattrs_total++;
        created = 1;
    }
    if (full)
        a->seen = 1;
    publish_attr(b, o, name, enc, l->val, l->val_len);
    if (created)
        emit_map(b, o, name);
    return 0;
}

/* ---- PPS text processing ----------------------------------------------------------- */

static int read_object_text(sb_bridge_t *b, const char *path, size_t *len)
{
    void *h = NULL;
    int rc = b->pps.ops->open(b->pps.ctx, path, "", &h);

    *len = 0;
    if (rc)
        return rc;
    rc = b->pps.ops->read(b->pps.ctx, h, b->obuf, OBUF_CAP, len);
    b->pps.ops->close(b->pps.ctx, h);
    return rc;
}

static void pps_fail(sb_bridge_t *b, int err, const char *what);

/* Publishes the object topic of cur_path if it changed. Returns 1 when stalled. */
static int flush_dirty(sb_bridge_t *b)
{
    obj_ent_t *o;
    size_t n = 0;
    int rc;

    if (!b->dirty)
        return 0;
    if (!can_publish(b))
        return 1;
    b->dirty = 0;
    rc = read_object_text(b, b->cur_path, &n);
    o = obj_find(b, b->cur_path);
    if (rc == ENOENT) {
        if (o && o->topic_pub) {
            publish_object(b, o, NULL, 0);
            o->topic_pub = 0;
        }
        return 0;
    }
    if (rc) {
        if (rc != EMSGSIZE)
            pps_fail(b, rc, "read");
        return 0;
    }
    o = obj_get(b, b->cur_path);
    if (!o)
        return 0;
    publish_object(b, o, b->obuf, n);
    o->topic_pub = 1;
    return 0;
}

static int finish_full(sb_bridge_t *b)
{
    obj_ent_t *o = obj_find(b, b->full_path);

    if (o) {
        for (attr_ent_t **pp = &o->attrs; *pp;) {
            attr_ent_t *a = *pp;

            if (a->seen) {
                pp = &a->next;
                continue;
            }
            if (!can_publish(b))
                return 1;
            publish_attr(b, o, a->name, NULL, NULL, 0);
            *pp = a->next;
            o->nattrs--;
            b->nattrs_total--;
            stele_free(a->name);
            stele_free(a);
        }
        if (!o->attrs && !o->topic_pub && !b->cfg.object_topics)
            obj_free(b, o);
    }
    return 0;
}

/* 0, or -1 when the result does not fit */
static int join_path(char *out, size_t cap, const char *dir, const char *name, size_t nlen)
{
    int n = snprintf(out, cap, "%s/%.*s", dir, (int)nlen, name);

    return n < 0 || (size_t)n >= cap ? -1 : 0;
}

static int handle_line(sb_bridge_t *b, const char *line, size_t len)
{
    char path[PLEN];
    stele_line_t l;
    obj_ent_t *o;

    if (line[0] == '|') {
        if (b->wmode == W_DELTA) {
            b->purges++;
            b->resync_req = 1;
        }
        return 0;
    }
    if (len > 2 && line[1] == '@' && (line[0] == '+' || line[0] == '-' || line[0] == '#')) {
        if (len - 2 > STELE_NAME_MAX || !stele_name_valid_obj(line + 2, len - 2))
            return 0;
        if (join_path(path, sizeof path, b->wdir, line + 2, len - 2) != 0 || b->wmode != W_DELTA)
            return 0;
        if (line[0] == '+') {
            if (flush_dirty(b))
                return 1;
            if (!sb_export_covers_obj(&b->cfg, path)) {
                b->cur_path[0] = '\0';
                b->dirty = 0;
                return 0;
            }
            snprintf(b->cur_path, sizeof b->cur_path, "%s", path);
            b->dirty = b->cfg.object_topics;
            return 0;
        }
        if (line[0] == '#') {
            if (flush_dirty(b))
                return 1;
            if (!sb_export_covers_obj(&b->cfg, path)) {
                b->cur_path[0] = '\0';
                b->dirty = 0;
                return 0;
            }
            snprintf(b->cur_path, sizeof b->cur_path, "%s", path);
            o = obj_find(b, path);
            if (o && clear_obj(b, o, 0))
                return 1;
            b->dirty = b->cfg.object_topics;
            return 0;
        }
        if (strcmp(b->cur_path, path) == 0)
            b->dirty = 0;
        o = obj_find(b, path);
        if (o && clear_obj(b, o, 1))
            return 1;
        return 0;
    }
    if (stele_line_parse(line, len, NULL, &l) != 0)
        return 0;
    switch (l.kind) {
    case STELE_LINE_OBJ:
        if (flush_dirty(b))
            return 1;
        if (!stele_name_valid_obj(l.name, l.name_len)) {
            b->cur_path[0] = '\0';
            return 0;
        }
        if (join_path(b->cur_path, sizeof b->cur_path, b->wdir, l.name, l.name_len) != 0) {
            b->cur_path[0] = '\0';
            return 0;
        }
        if (!sb_export_covers_obj(&b->cfg, b->cur_path)) {
            b->cur_path[0] = '\0';
            b->dirty = 0;
            return 0;
        }
        if (b->wmode == W_FULL && (o = obj_find(b, b->cur_path)) != NULL)
            for (attr_ent_t *a = o->attrs; a; a = a->next)
                a->seen = 0;
        b->dirty = b->cfg.object_topics;
        return 0;
    case STELE_LINE_ATTR:
        if (!b->cur_path[0])
            return 0;
        return set_attr(b, b->cur_path, &l, b->wmode == W_FULL);
    case STELE_LINE_DEL: {
        char name[STELE_NAME_MAX + 1];
        attr_ent_t **pp;

        if (!b->cur_path[0] || !(o = obj_find(b, b->cur_path)))
            return 0;
        memcpy(name, l.name, l.name_len);
        name[l.name_len] = '\0';
        for (pp = &o->attrs; *pp && strcmp((*pp)->name, name) != 0; pp = &(*pp)->next)
            ;
        if (*pp) {
            attr_ent_t *a = *pp;

            if (!can_publish(b))
                return 1;
            publish_attr(b, o, name, NULL, NULL, 0);
            *pp = a->next;
            o->nattrs--;
            b->nattrs_total--;
            stele_free(a->name);
            stele_free(a);
        }
        if (!o->attrs && !o->topic_pub && !b->cfg.object_topics)
            obj_free(b, o);
        return 0;
    }
    default:
        return 0;
    }
}

/* Returns 1 while stalled (window full, output backed up), 0 when the buffer is used up. */
static int work_run(sb_bridge_t *b)
{
    while (b->wpos < b->wlen) {
        const char *line = b->wbuf + b->wpos;
        const char *nl = memchr(line, '\n', b->wlen - b->wpos);
        size_t ll = nl ? (size_t)(nl - line) : b->wlen - b->wpos;

        if (ll > 0 && handle_line(b, line, ll))
            return 1;
        b->wpos += ll + (nl ? 1 : 0);
    }
    if (flush_dirty(b))
        return 1;
    if (b->wmode == W_FULL && b->full_pending) {
        if (finish_full(b))
            return 1;
        b->full_pending = 0;
    }
    b->wlen = b->wpos = 0;
    b->wmode = W_NONE;
    b->cur_path[0] = '\0';
    return 0;
}

static void abort_work(sb_bridge_t *b)
{
    b->wlen = b->wpos = 0;
    b->wmode = W_NONE;
    b->dirty = 0;
    b->full_pending = 0;
    b->cur_path[0] = '\0';
    b->rs_active = 0;
    for (size_t i = 0; i < b->rs_n; i++)
        stele_free(b->rs_paths[i]);
    stele_free(b->rs_paths);
    b->rs_paths = NULL;
    b->rs_n = b->rs_i = 0;
}

/* ---- PPS handles ------------------------------------------------------------------------ */

typedef struct dirlist {
    char (*p)[PLEN];
    int *root;
    size_t n;
    int overflow;
} dirlist_t;

typedef struct child_acc {
    char (*names)[STELE_NAME_MAX + 1];
    size_t n;
} child_acc_t;

static void dirlist_add(dirlist_t *d, const char *path, int root)
{
    for (size_t i = 0; i < d->n; i++)
        if (strcmp(d->p[i], path) == 0) {
            d->root[i] |= root;
            return;
        }
    if (d->n >= MAX_DIRS) {
        d->overflow = 1;
        return;
    }
    snprintf(d->p[d->n], PLEN, "%s", path);
    d->root[d->n++] = root;
}

typedef struct sub_acc {
    char names[64][STELE_NAME_MAX + 1];
    size_t n;
} sub_acc_t;

static void sub_cb(void *user, const char *name, int is_dir)
{
    sub_acc_t *a = user;

    if (is_dir && a->n < 64)
        snprintf(a->names[a->n++], sizeof a->names[0], "%s", name);
}

static void walk_dirs(sb_bridge_t *b, dirlist_t *d, const char *dir, unsigned depth)
{
    sub_acc_t *acc;

    if (depth >= SB_PATH_DEPTH_MAX || d->n >= MAX_DIRS)
        return;
    acc = stele_calloc(sizeof *acc);
    if (!acc)
        return;
    if (b->pps.ops->list(b->pps.ctx, dir, sub_cb, acc) == 0) {
        for (size_t i = 0; i < acc->n; i++) {
            char sub[PLEN];

            if ((size_t)snprintf(sub, sizeof sub, "%s/%s", dir, acc->names[i]) >= sizeof sub)
                continue;
            dirlist_add(d, sub, 0);
            walk_dirs(b, d, sub, depth + 1);
        }
    }
    stele_free(acc);
}

/* The directory whose .all?delta is read for an export entry: the directory itself,
 * or the one that holds the object of an object entry. */
static int export_dir(const sb_bridge_t *b, const sb_path_spec_t *e, char *out, size_t cap)
{
    int n = e->rel[0] ? snprintf(out, cap, "%s/%s", b->cfg.mount, e->rel)
                      : snprintf(out, cap, "%s", b->cfg.mount);
    char *sl;

    if (n < 0 || (size_t)n >= cap)
        return -1;
    if (e->object && (sl = strrchr(out, '/')) != NULL)
        *(sl == out ? sl + 1 : sl) = '\0';
    return 0;
}

static void close_dir(sb_bridge_t *b, size_t i)
{
    if (b->dirs[i].h)
        b->pps.ops->close(b->pps.ctx, b->dirs[i].h);
    b->dirs[i] = b->dirs[--b->ndirs];
}

static void close_all_dirs(sb_bridge_t *b)
{
    while (b->ndirs)
        close_dir(b, b->ndirs - 1);
}

/* Makes the set of open ".all?delta" handles match the exported directories.
 * Returns 0 or the errno of the first exported root that could not be opened. */
static int sync_handles(sb_bridge_t *b)
{
    dirlist_t want;
    int err = 0;

    want.p = stele_alloc(sizeof(char[PLEN]) * MAX_DIRS);
    want.root = stele_alloc(sizeof(int) * MAX_DIRS);
    want.n = 0;
    want.overflow = 0;
    if (!want.p || !want.root) {
        stele_free(want.p);
        stele_free(want.root);
        return ENOMEM;
    }
    for (size_t i = 0; i < b->cfg.nexports; i++) {
        char dir[PLEN];

        if (export_dir(b, &b->cfg.exports[i], dir, sizeof dir) != 0)
            continue;
        dirlist_add(&want, dir, 1);
        if (b->cfg.exports[i].subtree && !b->cfg.exports[i].object)
            walk_dirs(b, &want, dir, 0);
    }
    for (size_t i = 0; i < b->ndirs; i++)
        b->dirs[i].keep = 0;
    for (size_t k = 0; k < want.n; k++) {
        size_t i;

        for (i = 0; i < b->ndirs; i++)
            if (strcmp(b->dirs[i].path, want.p[k]) == 0)
                break;
        if (i < b->ndirs) {
            b->dirs[i].keep = 1;
            continue;
        }
        {
            char all[PLEN + 8];
            void *h = NULL;
            int rc;

            snprintf(all, sizeof all, "%s/.all", want.p[k]);
            rc = b->pps.ops->open(b->pps.ctx, all, "delta", &h);
            if (rc) {
                if (want.root[k] && !err)
                    err = rc;
                continue;
            }
            snprintf(b->dirs[b->ndirs].path, PLEN, "%s", want.p[k]);
            b->dirs[b->ndirs].h = h;
            b->dirs[b->ndirs].keep = 1;
            b->dirs[b->ndirs].root = want.root[k];
            b->ndirs++;
        }
    }
    for (size_t i = b->ndirs; i-- > 0;)
        if (!b->dirs[i].keep)
            close_dir(b, i);
    stele_free(want.p);
    stele_free(want.root);
    return err;
}

static void pps_fail(sb_bridge_t *b, int err, const char *what)
{
    if (b->pps_ok || b->ndirs)
        blog(b, 0, "PPS %s failed: %s", what, strerror(err));
    close_all_dirs(b);
    abort_work(b);
    b->pps_ok = 0;
    b->pps_retry = b->now + SB_PPS_RETRY_MS;
    set_err(b, "pps: %s: %s", what, strerror(err));
}

/* Reads and throws away whatever is queued. Used when nothing can be published
 * (the next resync republishes everything) and before a resync starts. */
static void drain_silent(sb_bridge_t *b)
{
    for (size_t i = 0; i < b->ndirs; i++) {
        for (int guard = 0; guard < 1000 && b->ndirs > i; guard++) {
            size_t n = 0;
            int rc;

            if (!b->pps.ops->ready(b->pps.ctx, b->dirs[i].h))
                break;
            rc = b->pps.ops->read(b->pps.ctx, b->dirs[i].h, b->wbuf, WBUF_CAP, &n);
            if (rc == ENOENT) {
                close_dir(b, i);
                i--;
                break;
            }
            if (rc) {
                pps_fail(b, rc, "read");
                return;
            }
            if (n == 0)
                break;
        }
    }
}

/* ---- resync ---------------------------------------------------------------------------- */

typedef struct obj_acc {
    char (*p)[PLEN];
    size_t n, cap;
    const char *dir;
    const sb_config_t *cfg;
} obj_acc_t;

static void obj_cb(void *user, const char *name, int is_dir)
{
    obj_acc_t *a = user;

    char path[PLEN];

    if (is_dir || a->n >= a->cap || !stele_name_valid_obj(name, strlen(name)))
        return;
    if (snprintf(path, sizeof path, "%s/%s", a->dir, name) >= (int)sizeof path ||
        !sb_export_covers_obj(a->cfg, path))
        return;
    snprintf(a->p[a->n++], PLEN, "%s", path);
}

static int begin_resync(sb_bridge_t *b)
{
    obj_acc_t acc;
    int rc;

    b->resync_req = 0;
    rc = sync_handles(b);
    if (rc) {
        pps_fail(b, rc, "open");
        b->resync_req = 1;
        return 1;
    }
    drain_silent(b);
    if (!b->pps_ok) {
        b->resync_req = 1;
        return 1;
    }
    acc.cap = 4096 + 256;
    acc.n = 0;
    acc.cfg = &b->cfg;
    acc.p = stele_alloc(sizeof(char[PLEN]) * acc.cap);
    if (!acc.p) {
        b->resync_req = 1;
        return 0;
    }
    for (obj_ent_t *o = b->objs; o; o = o->next)
        o->seen = 0;
    for (size_t i = 0; i < b->ndirs; i++) {
        acc.dir = b->dirs[i].path;
        rc = b->pps.ops->list(b->pps.ctx, b->dirs[i].path, obj_cb, &acc);
        if (rc && rc != ENOENT) {
            stele_free(acc.p);
            pps_fail(b, rc, "list");
            b->resync_req = 1;
            return 1;
        }
    }
    b->rs_paths = stele_alloc(sizeof(char *) * (acc.n + 1));
    if (!b->rs_paths) {
        stele_free(acc.p);
        b->resync_req = 1;
        return 0;
    }
    b->rs_n = 0;
    for (size_t i = 0; i < acc.n; i++) {
        obj_ent_t *o = obj_find(b, acc.p[i]);

        if (o)
            o->seen = 1;
        b->rs_paths[b->rs_n] = stele_strndup(acc.p[i], strlen(acc.p[i]));
        if (b->rs_paths[b->rs_n])
            b->rs_n++;
    }
    stele_free(acc.p);
    b->rs_i = 0;
    b->rs_active = 1;
    blog(b, 1, "resync of %zu objects", b->rs_n);
    return 1;
}

static void dir_of(const char *path, char *out, size_t cap)
{
    const char *sl = strrchr(path, '/');
    size_t n = sl ? (size_t)(sl - path) : 0;

    if (n >= cap)
        n = cap - 1;
    memcpy(out, path, n);
    out[n] = '\0';
}

static int rs_step(sb_bridge_t *b)
{
    int progress = 0;

    for (;;) {
        char *path;
        void *h = NULL;
        size_t n = 0;
        int rc;

        if (b->wmode != W_NONE) {
            if (work_run(b))
                return progress;
            progress = 1;
        }
        if (b->rs_i >= b->rs_n)
            break;
        if (!can_publish(b))
            return progress;
        path = b->rs_paths[b->rs_i++];
        rc = b->pps.ops->open(b->pps.ctx, path, "", &h);
        if (rc == ENOENT) {
            obj_ent_t *o = obj_find(b, path);
            if (o)
                o->seen = 0;
            progress = 1;
            continue;
        }
        if (rc) {
            pps_fail(b, rc, "open");
            return 1;
        }
        rc = b->pps.ops->read(b->pps.ctx, h, b->wbuf, WBUF_CAP, &n);
        b->pps.ops->close(b->pps.ctx, h);
        if (rc == EMSGSIZE) {
            b->rejected++;
            set_err(b, "object too large for the read buffer: %.100s", path);
            progress = 1;
            continue;
        }
        if (rc) {
            pps_fail(b, rc, "read");
            return 1;
        }
        dir_of(path, b->wdir, sizeof b->wdir);
        snprintf(b->full_path, sizeof b->full_path, "%s", path);
        b->wmode = W_FULL;
        b->full_pending = 1;
        b->wlen = n;
        b->wpos = 0;
        b->cur_path[0] = '\0';
        progress = 1;
    }
    for (;;) {
        obj_ent_t *o;

        for (o = b->objs; o && o->seen; o = o->next)
            ;
        if (!o)
            break;
        if (clear_obj(b, o, 1))
            return progress;
        progress = 1;
    }
    abort_work(b);
    return 1;
}

/* ---- inbound ------------------------------------------------------------------------------ */

static void reject(sb_bridge_t *b, const char *why, const char *topic, size_t tlen)
{
    b->rejected++;
    set_err(b, "inbound rejected: %s (%.*s)", why, (int)(tlen > 80 ? 80 : tlen), topic);
    blog(b, 1, "%s", b->last_error);
}

static void handle_inbound(sb_bridge_t *b, const sb_mqtt_pkt_t *pkt)
{
    char topic[1024], objpath[PLEN], attr[STELE_NAME_MAX + 1];
    char *comps[SB_PATH_DEPTH_MAX + 2];
    char dec[SB_PATH_DEPTH_MAX + 2][STELE_NAME_MAX + 1];
    size_t sl = strlen(b->set_prefix), nc = 0, pos = 0, ml = strlen(b->cfg.mount);
    static char val[32768 + 8];
    const char *pl = (const char *)pkt->payload;
    size_t vlen, plen = pkt->payload_len, tl = pkt->topic_len;
    const char *enc;
    char encbuf[STELE_ENC_MAX + 1];
    int idx, rc;

    if (tl >= sizeof topic || tl <= sl || memcmp(pkt->topic, b->set_prefix, sl) != 0)
        return;                                 /* not a set topic: ignored */
    memcpy(topic, pkt->topic, tl);
    topic[tl] = '\0';
    /* split below <prefix>/set/ into components */
    {
        const char *p = topic + sl;

        while (1) {
            const char *e = strchr(p, '/');
            size_t cl = e ? (size_t)(e - p) : strlen(p);

            if (nc >= SB_PATH_DEPTH_MAX + 1 || cl == 0 || cl > 3 * STELE_NAME_MAX ||
                sb_topic_decode(p, cl, dec[nc], sizeof dec[nc]) < 0) {
                reject(b, "bad topic", topic, tl);
                return;
            }
            comps[nc] = dec[nc];
            nc++;
            if (!e)
                break;
            p = e + 1;
        }
    }
    if (nc < 2) {
        reject(b, "bad topic", topic, tl);
        return;
    }
    if (ml >= sizeof objpath) {
        reject(b, "bad object path", topic, tl);
        return;
    }
    memcpy(objpath, b->cfg.mount, ml + 1);
    pos = ml;
    for (size_t i = 0; i + 1 < nc; i++) {
        size_t cl = strlen(comps[i]);

        if (!stele_name_valid_obj(comps[i], cl) || pos + cl + 2 >= sizeof objpath) {
            reject(b, "bad object path", topic, tl);
            return;
        }
        objpath[pos++] = '/';
        memcpy(objpath + pos, comps[i], cl + 1);
        pos += cl;
    }
    idx = sb_inbound_match(&b->cfg, objpath);
    if (idx < 0) {
        reject(b, "not allowlisted", topic, tl);
        return;
    }
    if (!stele_name_valid_attr(comps[nc - 1], strlen(comps[nc - 1])) || strlen(comps[nc - 1]) > STELE_NAME_MAX) {
        reject(b, "bad attribute name", topic, tl);
        return;
    }
    snprintf(attr, sizeof attr, "%s", comps[nc - 1]);
    enc = b->cfg.allow[idx].enc;
    if (b->cfg.json) {
        int has_enc = 0;

        rc = sb_json_parse_set(pl, plen, val, sizeof val, &vlen, encbuf, sizeof encbuf, &has_enc);
        if (rc) {
            reject(b, rc == EFBIG ? "value too large" : "bad json payload", topic, tl);
            return;
        }
        if (has_enc) {
            if (encbuf[0] && !stele_enc_valid(encbuf, strlen(encbuf))) {
                reject(b, "bad encoding", topic, tl);
                return;
            }
            if (enc[0] && strcmp(enc, encbuf) != 0) {
                reject(b, "encoding not allowed", topic, tl);
                return;
            }
            enc = encbuf;
        }
    } else {
        if (plen > sizeof val - 1) {
            reject(b, "value too large", topic, tl);
            return;
        }
        memcpy(val, pl, plen);
        vlen = plen;
    }
    if (vlen > 32 * 1024) {
        reject(b, "value too large", topic, tl);
        return;
    }
    if (memchr(val, '\n', vlen) || memchr(val, '\0', vlen)) {
        reject(b, "payload has a newline or NUL", topic, tl);
        return;
    }
    rc = b->pps.ops->write_attr(b->pps.ctx, objpath, attr, enc, val, vlen);
    if (rc) {
        b->rejected++;
        set_err(b, "inbound write to %.100s failed: %s", objpath, strerror(rc));
        blog(b, 1, "%s", b->last_error);
        return;
    }
    b->inbound++;
    b->echo[b->echo_head].hash = echo_hash(objpath, attr, val, vlen);
    b->echo[b->echo_head].expires = b->now + SB_ECHO_WINDOW_MS;
    b->echo_head = (b->echo_head + 1) % SB_ECHO_ENTRIES;
}

/* ---- connection ----------------------------------------------------------------------------- */

static const unsigned backoff_s[] = {1, 2, 4, 8, 16, 30};

static void fail_conn(sb_bridge_t *b, const char *reason, int auth)
{
    uint32_t r;
    uint64_t base;
    int was_up = b->mq == MQ_UP;

    if (b->conn) {
        b->net.ops->close(b->net.ctx, b->conn);
        b->conn = NULL;
    }
    stele_sbuf_free(&b->out);
    stele_sbuf_free(&b->in);
    b->out_off = 0;
    b->ninfl = 0;
    b->ping_out = 0;
    b->inbound_enabled = 0;
    abort_work(b);
    if (was_up && b->now - b->up_since >= 60000u)
        b->backoff_idx = 0;
    if (auth) {
        base = 30000u;
        b->backoff_idx = sizeof backoff_s / sizeof backoff_s[0] - 1;
    } else {
        base = backoff_s[b->backoff_idx] * 1000u;
        if (b->backoff_idx < sizeof backoff_s / sizeof backoff_s[0] - 1)
            b->backoff_idx++;
    }
    r = b->net.ops->random(b->net.ctx);
    /* factor 0.8 to 1.2 in permille, from the full 32-bit range */
    b->backoff_ms = (uint32_t)(base * (800u + (uint64_t)r * 400u / 4294967296ull) / 1000u);
    b->next_connect = b->now + b->backoff_ms;
    b->mq = MQ_BACKOFF;
    b->auth_failed = auth;
    b->failed_once = 1;
    set_err(b, "%s", reason);
    if (auth) {
        if (b->last_auth_log == 0 || b->now - b->last_auth_log >= 60000u) {
            blog(b, 0, "MQTT authentication refused by broker");
            b->last_auth_log = b->now ? b->now : 1;
        }
    } else {
        blog(b, 1, "MQTT connection lost: %s; retry in %u ms", reason, (unsigned)b->backoff_ms);
    }
    emit_br(b);
}

static int flush_out(sb_bridge_t *b)
{
    int progress = 0;

    while (b->conn && b->out.len > b->out_off) {
        size_t sent = 0;
        int rc = b->net.ops->send(b->net.ctx, b->conn, b->out.p + b->out_off,
                                  b->out.len - b->out_off, &sent);

        if (rc) {
            fail_conn(b, strerror(rc), 0);
            return 1;
        }
        if (sent == 0)
            break;
        b->out_off += sent;
        b->last_tx = b->now;
        progress = 1;
    }
    if (b->out.len && b->out_off == b->out.len) {
        b->out.len = 0;
        b->out_off = 0;
    } else if (b->out_off > 65536) {
        memmove(b->out.p, b->out.p + b->out_off, b->out.len - b->out_off);
        b->out.len -= b->out_off;
        b->out_off = 0;
    }
    return progress;
}

static void send_connect(sb_bridge_t *b)
{
    sb_mqtt_connect_t c;
    int rc;

    memset(&c, 0, sizeof c);
    c.client_id = b->cfg.client_id;
    c.keepalive = (uint16_t)b->cfg.keepalive;
    c.user = b->cfg.username;
    c.pass = b->password;
    c.pass_len = b->pwlen;
    c.will_topic = b->status_topic;
    c.will_payload = "offline";
    c.will_len = 7;
    c.will_qos = 1;
    c.will_retain = 1;
    rc = sb_mqtt_put_connect(&b->out, &c);
    if (rc) {
        fail_conn(b, strerror(rc), 0);
        return;
    }
    b->mq = MQ_WAITACK;
    b->connect_started = b->now;
}

static void start_connect(sb_bridge_t *b)
{
    int rc;

    b->conn = NULL;
    rc = b->net.ops->connect(b->net.ctx, b->cfg.broker_host, b->cfg.broker_port, &b->conn);
    if (rc == 0) {
        send_connect(b);
    } else if (rc == EINPROGRESS) {
        b->mq = MQ_CONNECTING;
        b->connect_started = b->now;
        emit_br(b);
    } else {
        b->conn = NULL;
        fail_conn(b, strerror(rc), 0);
    }
}

static void on_connack(sb_bridge_t *b, const sb_mqtt_pkt_t *p)
{
    if (p->rc != 0) {
        int auth = p->rc == 4 || p->rc == 5;
        char why[64];

        snprintf(why, sizeof why, auth ? "auth failed (CONNACK %d)" : "connection refused (CONNACK %d)",
                 p->rc);
        fail_conn(b, why, auth);
        return;
    }
    b->mq = MQ_UP;
    b->up_since = b->now;
    b->auth_failed = 0;
    b->last_error[0] = '\0';
    if (b->ever_up)
        b->reconnects++;
    b->ever_up = 1;
    blog(b, 1, "connected to %s as %s", b->cfg.broker, b->cfg.client_id);
    enqueue_pub(b, b->status_topic, strlen(b->status_topic), "online", 6, 0, 1, 0);
    if (b->cfg.nallow > 0) {
        b->sub_id = (uint16_t)alloc_id(b);
        if (sb_mqtt_put_subscribe(&b->out, b->sub_id, b->sub_filter, 1) == 0)
            b->inbound_enabled = 1;
    }
    b->resync_req = 1;
    emit_br(b);
}

static void handle_packet(sb_bridge_t *b, const sb_mqtt_pkt_t *p)
{
    if (b->mq == MQ_WAITACK) {
        if (p->type != SB_MQ_CONNACK)
            fail_conn(b, "protocol", 0);
        else
            on_connack(b, p);
        return;
    }
    switch (p->type) {
    case SB_MQ_PUBLISH:
        if (p->qos == 2) {
            fail_conn(b, "protocol", 0);
            return;
        }
        if (b->inbound_enabled)
            handle_inbound(b, p);
        if (p->qos == 1)
            sb_mqtt_put_puback(&b->out, p->id);
        break;
    case SB_MQ_PUBACK:
        for (unsigned i = 0; i < b->ninfl; i++)
            if (b->infl[i].id == p->id) {
                memmove(&b->infl[i], &b->infl[i + 1], (b->ninfl - i - 1) * sizeof b->infl[0]);
                b->ninfl--;
                b->acked++;
                break;
            }
        break;
    case SB_MQ_SUBACK:
        if (p->id == b->sub_id && p->nrcs >= 1 && p->rcs[0] == 0x80) {
            b->inbound_enabled = 0;
            set_err(b, "subscription refused by broker; inbound disabled");
            blog(b, 0, "%s", b->last_error);
            emit_br(b);
        }
        break;
    case SB_MQ_PINGRESP:
        b->ping_out = 0;
        break;
    default:
        fail_conn(b, "protocol", 0);
    }
}

static int conn_io(sb_bridge_t *b)
{
    int progress = flush_out(b);
    int ready;

    if (!b->conn)
        return 1;
    ready = b->net.ops->poll(b->net.ctx, b->conn, SB_POLLIN);
    if (ready & (SB_POLLIN | SB_POLLERR)) {
        for (int guard = 0; guard < 64 && b->conn; guard++) {
            char tmp[16384];
            size_t n = 0;
            int rc = b->net.ops->recv(b->net.ctx, b->conn, tmp, sizeof tmp, &n);

            if (rc == EAGAIN || rc == EWOULDBLOCK)
                break;
            if (rc) {
                fail_conn(b, strerror(rc), 0);
                return 1;
            }
            if (n == 0) {
                fail_conn(b, "connection closed by broker", 0);
                return 1;
            }
            stele_sbuf_append(&b->in, tmp, n);
            if (b->in.err) {
                fail_conn(b, "out of memory", 0);
                return 1;
            }
            progress = 1;
        }
    }
    {
        size_t off = 0;

        while (b->conn && off < b->in.len) {
            sb_mqtt_pkt_t pkt;
            size_t used = 0;
            int rc = sb_mqtt_decode((const uint8_t *)b->in.p + off, b->in.len - off,
                                    SB_MQTT_MAX_PACKET, &pkt, &used);

            if (rc == SB_MQ_MORE)
                break;
            if (rc != SB_MQ_OK) {
                fail_conn(b, "protocol", 0);
                return 1;
            }
            off += used;
            handle_packet(b, &pkt);
            progress = 1;
        }
        if (!b->conn)
            return 1;
        if (off) {
            memmove(b->in.p, b->in.p + off, b->in.len - off);
            b->in.len -= off;
        }
    }
    if (b->mq == MQ_WAITACK) {
        if (b->now - b->connect_started >= SB_CONNECT_TIMEOUT_MS) {
            fail_conn(b, "CONNACK timeout", 0);
            return 1;
        }
    } else if (b->mq == MQ_UP) {
        uint64_t ka = (uint64_t)b->cfg.keepalive * 1000u;

        for (unsigned i = 0; i < b->ninfl; i++)
            if (b->now - b->infl[i].sent >= SB_PUBACK_TIMEOUT_MS) {
                fail_conn(b, "PUBACK timeout", 0);
                return 1;
            }
        if (b->ping_out) {
            if (b->now - b->ping_sent >= ka) {
                fail_conn(b, "PINGRESP timeout", 0);
                return 1;
            }
        } else if (b->now - b->last_tx >= ka && b->out.len == b->out_off) {
            sb_mqtt_put_pingreq(&b->out);
            b->ping_out = 1;
            b->ping_sent = b->now;
            progress = 1;
        }
    }
    return flush_out(b) || progress;
}

static int net_step(sb_bridge_t *b)
{
    int rc;

    switch (b->mq) {
    case MQ_BACKOFF:
        if (b->now >= b->next_connect) {
            start_connect(b);
            return 1;
        }
        return 0;
    case MQ_CONNECTING:
        rc = b->net.ops->connect_done(b->net.ctx, b->conn);
        if (rc == 0) {
            send_connect(b);
            return 1;
        }
        if (rc == EINPROGRESS) {
            if (b->now - b->connect_started >= SB_CONNECT_TIMEOUT_MS) {
                fail_conn(b, "connect timeout", 0);
                return 1;
            }
            return 0;
        }
        fail_conn(b, strerror(rc), 0);
        return 1;
    case MQ_WAITACK:
    case MQ_UP:
        return conn_io(b);
    default:
        return 0;
    }
}

/* ---- PPS pump ------------------------------------------------------------------------------------ */

static int pps_maintain(sb_bridge_t *b)
{
    int rc;

    if (!b->pps_ok) {
        if (b->now < b->pps_retry)
            return 0;
        rc = sync_handles(b);
        if (rc) {
            close_all_dirs(b);
            b->pps_retry = b->now + SB_PPS_RETRY_MS;
            set_err(b, "pps: open: %s", strerror(rc));
            return 0;
        }
        b->pps_ok = 1;
        b->next_rescan = b->now + SB_RESCAN_MS;
        blog(b, 1, "PPS available");
        if (publishing(b))
            b->resync_req = 1;
        emit_br(b);
        return 1;
    }
    for (size_t i = 0; i < b->cfg.nexports; i++)
        if (b->cfg.exports[i].subtree && b->now >= b->next_rescan && b->wmode == W_NONE &&
            !b->rs_active) {
            b->next_rescan = b->now + SB_RESCAN_MS;
            rc = sync_handles(b);
            if (rc)
                pps_fail(b, rc, "open");
            return 1;
        }
    return 0;
}

static int pump_pps(sb_bridge_t *b)
{
    if (!b->pps_ok)
        return 0;
    if (!publishing(b)) {
        size_t before = b->ndirs;

        for (size_t i = 0; i < b->ndirs; i++)
            if (b->pps.ops->ready(b->pps.ctx, b->dirs[i].h)) {
                drain_silent(b);
                return 1;
            }
        (void)before;
        return 0;
    }
    if (b->rs_active)
        return rs_step(b);
    if (b->resync_req)
        return begin_resync(b);
    if (b->wmode != W_NONE)
        return work_run(b) ? 0 : 1;
    for (size_t k = 0; k < b->ndirs; k++) {
        size_t i = (b->rr + k) % b->ndirs;
        size_t n = 0;
        int rc;

        if (!b->pps.ops->ready(b->pps.ctx, b->dirs[i].h))
            continue;
        rc = b->pps.ops->read(b->pps.ctx, b->dirs[i].h, b->wbuf, WBUF_CAP, &n);
        if (rc == ENOENT) {
            close_dir(b, i);
            return 1;
        }
        if (rc) {
            pps_fail(b, rc, "read");
            return 1;
        }
        b->rr = i + 1;
        if (n == 0)
            continue;
        snprintf(b->wdir, sizeof b->wdir, "%s", b->dirs[i].path);
        b->wmode = W_DELTA;
        b->wlen = n;
        b->wpos = 0;
        b->cur_path[0] = '\0';
        b->dirty = 0;
        work_run(b);
        return 1;
    }
    return 0;
}

/* ---- public ------------------------------------------------------------------------------------------ */

void sb_bridge_step(sb_bridge_t *b)
{
    for (int iter = 0; iter < 10000; iter++) {
        int progress = 0;

        b->now = b->net.ops->now_ms(b->net.ctx);
        if (!b->idle) {
            progress |= pps_maintain(b);
            if (!b->dry)
                progress |= net_step(b);
            progress |= pump_pps(b);
        }
        if (b->qpp)
            progress |= sb_qpp_step(b->qpp, b->now);
        if (!progress)
            break;
    }
    b->now = b->net.ops->now_ms(b->net.ctx);
    if (!b->last_state || strcmp(state_name(b), b->last_state) != 0)
        emit_br(b);
    else if (b->now - b->last_br >= 1000u && counter_sum(b) != b->last_sum)
        emit_br(b);
}

void sb_bridge_stop(sb_bridge_t *b)
{
    b->now = b->net.ops->now_ms(b->net.ctx);
    if (b->mq == MQ_UP) {
        enqueue_pub(b, b->status_topic, strlen(b->status_topic), "offline", 7, 0, 1, 0);
        sb_mqtt_put_disconnect(&b->out);
        for (int i = 0; i < 16 && b->conn && b->out.len > b->out_off; i++)
            flush_out(b);
    }
    if (b->conn) {
        b->net.ops->close(b->net.ctx, b->conn);
        b->conn = NULL;
    }
    stele_sbuf_free(&b->out);
    stele_sbuf_free(&b->in);
    sb_qpp_free(b->qpp);
    b->qpp = NULL;
    b->out_off = 0;
    b->ninfl = 0;
    b->mq = MQ_OFF;
    b->idle = 1;
    abort_work(b);
    close_all_dirs(b);
    b->pps_ok = 0;
    emit_br(b);
}

void sb_bridge_stats(const sb_bridge_t *b, sb_bridge_stats_t *s)
{
    memset(s, 0, sizeof *s);
    s->state = state_name(b);
    s->published = b->published;
    s->acked = b->acked;
    s->inflight = b->ninfl;
    s->inbound = b->inbound;
    s->rejected = b->rejected;
    s->reconnects = b->reconnects;
    s->purges = b->purges;
    s->backoff_ms = b->mq == MQ_BACKOFF ? b->backoff_ms : 0;
    s->last_error = b->last_error;
    s->inbound_enabled = b->inbound_enabled;
}

void sb_bridge_qpp_stats(const sb_bridge_t *b, sb_qpp_stats_t *s)
{
    if (b->qpp) {
        sb_qpp_stats(b->qpp, s);
    } else {
        memset(s, 0, sizeof *s);
        s->state = "off";
    }
}

int sb_bridge_wait_ms(const sb_bridge_t *b)
{
    uint64_t now = b->net.ops->now_ms(b->net.ctx), best = 1000, t = 0;
    int qms = b->qpp ? sb_qpp_wait_ms(b->qpp, now) : 1000;

    if (b->idle)
        return qms;
    if (b->mq == MQ_BACKOFF)
        t = b->next_connect;
    else if (b->mq == MQ_UP)
        t = b->last_tx + (uint64_t)b->cfg.keepalive * 1000u;
    else if (b->mq == MQ_CONNECTING || b->mq == MQ_WAITACK)
        t = b->now + 200;
    if (!b->pps_ok && (t == 0 || b->pps_retry < t))
        t = b->pps_retry;
    if (t) {
        best = t > now ? t - now : 0;
        if (best > 1000)
            best = 1000;
    }
    if (b->mq == MQ_UP && b->ninfl && best > 250)
        best = 250;
    return qms < (int)best ? qms : (int)best;
}

int sb_bridge_net_fd(const sb_bridge_t *b)
{
    if (!b->conn || !b->net.ops->fd)
        return -1;
    return b->net.ops->fd(b->net.ctx, b->conn);
}

int sb_bridge_want_write(const sb_bridge_t *b)
{
    return b->conn && (b->mq == MQ_CONNECTING || b->out.len > b->out_off);
}

size_t sb_bridge_pps_fds(const sb_bridge_t *b, int *fds, size_t cap)
{
    size_t n = 0;

    if (b->qpp)
        n = sb_qpp_pps_fds(b->qpp, fds, cap);
    /* A full window means PPS is not read, so a readable descriptor must not wake poll(). */
    if (b->mq == MQ_UP && b->ninfl >= SB_WINDOW)
        return n;
    for (size_t i = 0; i < b->ndirs && n < cap; i++) {
        int fd = b->pps.ops->fd(b->pps.ctx, b->dirs[i].h);

        if (fd >= 0)
            fds[n++] = fd;
    }
    return n;
}

sb_bridge_t *sb_bridge_new(const sb_bridge_opts_t *o)
{
    sb_bridge_t *b = stele_calloc(sizeof *b);

    if (!b)
        return NULL;
    b->cfg = *o->cfg;
    b->pps = o->pps;
    b->net = o->net;
    b->on_event = o->on_event;
    b->event_user = o->event_user;
    b->log = o->log;
    b->log_user = o->log_user;
    b->dry = o->dry_run;
    if (b->cfg.qpp_enabled && !b->dry && o->qpp.ops) {
        b->qpp = sb_qpp_new(&b->cfg, b->pps, o->qpp, b->on_event, b->event_user, b->log,
                            b->log_user);
        if (!b->qpp) {
            sb_bridge_free(b);
            return NULL;
        }
    }
    if (o->password && o->password_len < sizeof b->password) {
        memcpy(b->password, o->password, o->password_len);
        b->pwlen = o->password_len;
    }
    b->wbuf = stele_alloc(WBUF_CAP);
    b->obuf = stele_alloc(OBUF_CAP);
    b->dirs = stele_calloc(sizeof(dir_ent_t) * MAX_DIRS);
    if (!b->wbuf || !b->obuf || !b->dirs) {
        sb_bridge_free(b);
        return NULL;
    }
    snprintf(b->status_topic, sizeof b->status_topic, "%s/status", b->cfg.prefix);
    snprintf(b->set_prefix, sizeof b->set_prefix, "%s/set/", b->cfg.prefix);
    snprintf(b->sub_filter, sizeof b->sub_filter, "%s/set/#", b->cfg.prefix);
    b->now = b->net.ops->now_ms(b->net.ctx);
    b->idle = !b->cfg.mqtt_enabled && !b->dry;
    b->mq = (b->dry || b->idle) ? MQ_OFF : MQ_BACKOFF;
    b->next_connect = b->now;
    b->next_id = (uint16_t)(b->net.ops->random(b->net.ctx) & 0x7fff);
    if (b->dry)
        b->resync_req = 1;
    return b;
}

void sb_bridge_free(sb_bridge_t *b)
{
    if (!b)
        return;
    if (b->conn)
        b->net.ops->close(b->net.ctx, b->conn);
    if (b->dirs)
        close_all_dirs(b);
    abort_work(b);
    sb_qpp_free(b->qpp);
    while (b->objs)
        obj_free(b, b->objs);
    stele_sbuf_free(&b->out);
    stele_sbuf_free(&b->in);
    stele_free(b->dirs);
    stele_free(b->wbuf);
    stele_free(b->obuf);
    stele_free(b);
}
