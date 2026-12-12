/* SPDX-License-Identifier: Apache-2.0 */
#define _POSIX_C_SOURCE 200809L
#include "stele/events.h"

#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

/* Event serialiser. Wire format: docs/INSPECTOR-UI.md section 3 and the
 * choices recorded in docs/DECISIONS.md (D-35 onwards). */

#define MAX_PENDING_PG 64

typedef struct ev_ocb {
    stele_ocb_t *ocb;
    uint64_t id;
    unsigned pid, tid;
    int prio;
    int waiting;
} ev_ocb_t;

typedef struct ev_pg {
    uint64_t id;
    char *path;
    size_t dropped;
} ev_pg_t;

struct stele_ev {
    char src[64], mount[128], mode[32];
    int novalues;
    uint64_t (*now)(void *);
    void *now_ctx;

    stele_ev_sink_t sink[STELE_EV_MAX_SINKS];
    int own[STELE_EV_MAX_SINKS];
    int nsinks;
    stele_ev_stats_t st;
    stele_sbuf_t sb;

    stele_tree_t *tree;
    stele_ehook_fn prev_ehook;
    void *prev_ectx;
    unsigned actor_pid;
    int actor_prio;
    stele_ocb_t *actor_ocb;
    uint64_t last_cseq;
    int in_hook;

    ev_ocb_t *ocbs;
    size_t nocbs, cocbs;
    uint64_t next_id;

    ev_pg_t pg[MAX_PENDING_PG];
    int npg;

    int sync_started;
    uint64_t last_sync_ns;

    int sweep_requested;
    stele_sbuf_t sweep;       /* NUL separated relative paths */
    size_t sweep_off, sweep_left;
    double credit;
    uint64_t last_credit_ns, next_sweep_ns;
};

static uint64_t default_now(void *ctx)
{
    struct timespec ts;

    (void)ctx;
    clock_gettime(CLOCK_REALTIME, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}

static uint64_t ev_now(const stele_ev_t *ev)
{
    return ev->now(ev->now_ctx);
}

/* ---- JSON writing ------------------------------------------------------- */

static void sbf(stele_sbuf_t *sb, const char *fmt, ...)
{
    char tmp[256];
    va_list ap;
    int n;

    va_start(ap, fmt);
    n = vsnprintf(tmp, sizeof tmp, fmt, ap);
    va_end(ap);
    if (n > 0)
        stele_sbuf_append(sb, tmp, (size_t)n < sizeof tmp ? (size_t)n : sizeof tmp - 1);
}

static void puts_(stele_sbuf_t *sb, const char *s)
{
    stele_sbuf_append(sb, s, strlen(s));
}

/* Length of the well-formed UTF-8 sequence at s, or 0. */
static size_t utf8_seq(const unsigned char *s, size_t n)
{
    if (s[0] < 0x80)
        return 1;
    if (s[0] >= 0xC2 && s[0] <= 0xDF && n >= 2 && (s[1] & 0xC0) == 0x80)
        return 2;
    if (s[0] >= 0xE0 && s[0] <= 0xEF && n >= 3 && (s[1] & 0xC0) == 0x80 &&
        (s[2] & 0xC0) == 0x80) {
        if (s[0] == 0xE0 && s[1] < 0xA0)
            return 0;
        if (s[0] == 0xED && s[1] > 0x9F)
            return 0;
        return 3;
    }
    if (s[0] >= 0xF0 && s[0] <= 0xF4 && n >= 4 && (s[1] & 0xC0) == 0x80 &&
        (s[2] & 0xC0) == 0x80 && (s[3] & 0xC0) == 0x80) {
        if (s[0] == 0xF0 && s[1] < 0x90)
            return 0;
        if (s[0] == 0xF4 && s[1] > 0x8F)
            return 0;
        return 4;
    }
    return 0;
}

/* Quoted JSON string. Bytes that are not well-formed UTF-8 become \u00XX so
 * that the output is always valid JSON. */
static void jstr(stele_sbuf_t *sb, const char *s, size_t n)
{
    const unsigned char *u = (const unsigned char *)s;
    size_t i = 0;

    stele_sbuf_putc(sb, '"');
    while (i < n) {
        unsigned char c = u[i];
        if (c == '"' || c == '\\') {
            stele_sbuf_putc(sb, '\\');
            stele_sbuf_putc(sb, (char)c);
            i++;
        } else if (c == '\n') {
            puts_(sb, "\\n");
            i++;
        } else if (c == '\r') {
            puts_(sb, "\\r");
            i++;
        } else if (c == '\t') {
            puts_(sb, "\\t");
            i++;
        } else if (c < 0x20) {
            sbf(sb, "\\u%04x", c);
            i++;
        } else if (c < 0x80) {
            stele_sbuf_putc(sb, (char)c);
            i++;
        } else {
            size_t l = utf8_seq(u + i, n - i);
            if (l) {
                stele_sbuf_append(sb, s + i, l);
                i += l;
            } else {
                sbf(sb, "\\u%04x", c);
                i++;
            }
        }
    }
    stele_sbuf_putc(sb, '"');
}

static void jstrz(stele_sbuf_t *sb, const char *s)
{
    if (s)
        jstr(sb, s, strlen(s));
    else
        puts_(sb, "null");
}

/* Largest l <= max that does not split a UTF-8 sequence. */
static size_t cut_len(const char *s, size_t n, size_t max)
{
    size_t l = n < max ? n : max;
    int back = 0;

    while (l > 0 && l < n && ((unsigned char)s[l] & 0xC0) == 0x80 && back < 3) {
        l--;
        back++;
    }
    return l;
}

/* ---- envelope and sending ----------------------------------------------- */

static void begin(stele_ev_t *ev, stele_sbuf_t *sb, const char *kind)
{
    uint64_t t = ev_now(ev);
    uint64_t seq = ++ev->st.seq;

    sb->len = 0;
    sbf(sb, "{\"v\":%d,\"src\":", STELE_EV_FORMAT);
    jstrz(sb, ev->src);
    sbf(sb, ",\"seq\":%llu,\"t\":%llu.%03llu,\"k\":\"%s\"", (unsigned long long)seq,
        (unsigned long long)(t / 1000000000ull),
        (unsigned long long)((t / 1000000ull) % 1000ull), kind);
}

static void finish(stele_ev_t *ev, stele_sbuf_t *sb)
{
    stele_sbuf_putc(sb, '}');
    if (sb->err || sb->len > STELE_EV_DGRAM_MAX) {
        ev->st.too_big++;
        return;
    }
    for (int i = 0; i < ev->nsinks; i++) {
        if (ev->sink[i].send(ev->sink[i].ctx, sb->p, sb->len) != 0)
            ev->st.send_errors++;
    }
    ev->st.sent++;
}

/* Upper bound of the envelope plus the closing brace. */
static size_t env_max(const stele_ev_t *ev, const char *kind)
{
    return 6 * strlen(ev->src) + strlen(kind) + 96;
}

/* ---- packing of list-like events --------------------------------------- */

typedef struct aent {
    const char *name, *enc, *val;
    size_t vlen;
    unsigned qual;
} aent_t;

static const char *qual_text(unsigned q)
{
    return (q & STELE_Q_N) ? "n" : "";
}

/* One attribute entry ["name","enc","value","q"] with the value cut to
 * limit bytes. cut is the full length when it was cut, else 0. */
static void render_entry(const stele_ev_t *ev, stele_sbuf_t *sb, const aent_t *a, size_t limit,
                         uint64_t *cut)
{
    size_t keep = ev->novalues ? 0 : cut_len(a->val, a->vlen, limit);

    *cut = (!ev->novalues && keep < a->vlen) ? a->vlen : 0;
    stele_sbuf_putc(sb, '[');
    jstrz(sb, a->name);
    stele_sbuf_putc(sb, ',');
    jstrz(sb, a->enc);
    stele_sbuf_putc(sb, ',');
    jstr(sb, a->val, keep);
    stele_sbuf_putc(sb, ',');
    jstrz(sb, qual_text(a->qual));
    stele_sbuf_putc(sb, ']');
}

/* Emits one logical event that has an attribute list "a" and, optionally, a
 * deleted-names list "d". head and tail are ready-made field text that starts
 * with a comma. The event is split into parts when it does not fit. Either
 * all parts are sent or the event is dropped as too big. */
static void emit_attrs(stele_ev_t *ev, const char *kind, const char *head, const char *tail,
                       const aent_t *a, size_t na, const char *const *dn, size_t nd, int with_d)
{
    size_t total = na + nd, i, groups = 0, fixed, budget;
    size_t *lim = stele_calloc((total + 1) * sizeof *lim);
    size_t *gstart = stele_calloc((total + 2) * sizeof *gstart);
    stele_sbuf_t tmp;

    stele_sbuf_init(&tmp);
    if (!lim || !gstart)
        goto out;
    fixed = env_max(ev, kind) + strlen(head) + strlen(tail) + 48 + 40;
    if (fixed >= STELE_EV_DGRAM_MAX) {
        ev->st.seq++;
        ev->st.too_big++;
        goto out;
    }
    budget = STELE_EV_DGRAM_MAX - fixed;

    size_t acc = 0;
    int bad = 0;
    for (i = 0; i < total; i++) {
        size_t sz;
        if (i < na) {
            size_t l = STELE_EV_VALUE_MAX;
            for (;;) {
                uint64_t cut;
                tmp.len = 0;
                render_entry(ev, &tmp, &a[i], l, &cut);
                sz = tmp.len + 1 + 8;
                if (sz <= budget || l == 0)
                    break;
                l /= 2;
            }
            lim[i] = l;
        } else {
            tmp.len = 0;
            jstrz(&tmp, dn[i - na]);
            sz = tmp.len + 1;
        }
        if (sz > budget) {
            bad = 1;
            break;
        }
        if (i == 0 || acc + sz > budget) {
            gstart[groups++] = i;
            acc = 0;
        }
        acc += sz;
    }
    if (bad) {
        ev->st.seq++;
        ev->st.too_big++;
        goto out;
    }
    if (total == 0) {
        gstart[groups++] = 0;
    }
    gstart[groups] = total;
    if (groups > 1)
        ev->st.split++;

    for (size_t g = 0; g < groups; g++) {
        size_t from = gstart[g], to = gstart[g + 1];
        size_t af = from < na ? from : na, at = to < na ? to : na;
        size_t df = from > na ? from - na : 0, dt = to > na ? to - na : 0;
        stele_sbuf_t *sb = &ev->sb;
        uint64_t cuts[256];
        int any_cut = 0;

        begin(ev, sb, kind);
        puts_(sb, head);
        if (groups > 1)
            sbf(sb, ",\"part\":%zu,\"parts\":%zu", g + 1, groups);
        puts_(sb, ",\"a\":[");
        for (i = af; i < at; i++) {
            uint64_t cut = 0;
            if (i > af)
                stele_sbuf_putc(sb, ',');
            render_entry(ev, sb, &a[i], lim[i], &cut);
            if (i - af < 256) {
                cuts[i - af] = cut;
                if (cut)
                    any_cut = 1;
            }
            if (cut)
                ev->st.cut++;
        }
        stele_sbuf_putc(sb, ']');
        if (with_d) {
            puts_(sb, ",\"d\":[");
            for (i = df; i < dt; i++) {
                if (i > df)
                    stele_sbuf_putc(sb, ',');
                jstrz(sb, dn[i]);
            }
            stele_sbuf_putc(sb, ']');
        }
        if (ev->novalues) {
            puts_(sb, ",\"vl\":[");
            for (i = af; i < at; i++)
                sbf(sb, "%s%zu", i > af ? "," : "", a[i].vlen);
            stele_sbuf_putc(sb, ']');
        } else if (any_cut) {
            puts_(sb, ",\"vt\":[");
            for (i = af; i < at; i++)
                sbf(sb, "%s%llu", i > af ? "," : "",
                    (unsigned long long)(i - af < 256 ? cuts[i - af] : 0));
            stele_sbuf_putc(sb, ']');
        }
        puts_(sb, tail);
        finish(ev, sb);
    }
out:
    stele_sbuf_free(&tmp);
    stele_free(lim);
    stele_free(gstart);
}

/* A list of ready-made JSON items under key, split into parts. */
static void emit_list(stele_ev_t *ev, const char *kind, const char *head, const char *key,
                      const char *const *items, const size_t *lens, size_t n, const char *tail)
{
    size_t fixed = env_max(ev, kind) + strlen(head) + strlen(tail) + strlen(key) + 48 + 8;
    size_t budget, groups = 0, acc = 0, i;
    size_t *gstart;

    if (fixed >= STELE_EV_DGRAM_MAX) {
        ev->st.seq++;
        ev->st.too_big++;
        return;
    }
    budget = STELE_EV_DGRAM_MAX - fixed;
    gstart = stele_calloc((n + 2) * sizeof *gstart);
    if (!gstart)
        return;
    for (i = 0; i < n; i++) {
        if (lens[i] + 1 > budget) {
            ev->st.seq++;
            ev->st.too_big++;
            stele_free(gstart);
            return;
        }
        if (i == 0 || acc + lens[i] + 1 > budget) {
            gstart[groups++] = i;
            acc = 0;
        }
        acc += lens[i] + 1;
    }
    if (n == 0)
        gstart[groups++] = 0;
    gstart[groups] = n;
    if (groups > 1)
        ev->st.split++;
    for (size_t g = 0; g < groups; g++) {
        stele_sbuf_t *sb = &ev->sb;

        begin(ev, sb, kind);
        puts_(sb, head);
        if (groups > 1)
            sbf(sb, ",\"part\":%zu,\"parts\":%zu", g + 1, groups);
        sbf(sb, ",\"%s\":[", key);
        for (i = gstart[g]; i < gstart[g + 1]; i++) {
            if (i > gstart[g])
                stele_sbuf_putc(sb, ',');
            stele_sbuf_append(sb, items[i], lens[i]);
        }
        stele_sbuf_putc(sb, ']');
        puts_(sb, tail);
        finish(ev, sb);
    }
    stele_free(gstart);
}

/* ---- lifecycle ---------------------------------------------------------- */

stele_ev_t *stele_ev_new(const stele_ev_opts_t *o)
{
    stele_ev_t *ev = stele_calloc(sizeof *ev);

    if (!ev)
        return NULL;
    snprintf(ev->src, sizeof ev->src, "%s", o->src ? o->src : "stele");
    snprintf(ev->mount, sizeof ev->mount, "%s", o->mount ? o->mount : "/pps");
    snprintf(ev->mode, sizeof ev->mode, "%s", o->mode ? o->mode : "");
    ev->novalues = o->novalues;
    ev->now = o->now_ns ? o->now_ns : default_now;
    ev->now_ctx = o->now_ctx;
    ev->next_id = 1;
    stele_sbuf_init(&ev->sb);
    stele_sbuf_init(&ev->sweep);
    return ev;
}

void stele_ev_free(stele_ev_t *ev)
{
    if (!ev)
        return;
    stele_ev_detach(ev);
    for (int i = 0; i < ev->nsinks; i++)
        if (ev->own[i] && ev->sink[i].close)
            ev->sink[i].close(ev->sink[i].ctx);
    stele_sbuf_free(&ev->sb);
    stele_sbuf_free(&ev->sweep);
    stele_free(ev->ocbs);
    stele_free(ev);
}

int stele_ev_add_sink(stele_ev_t *ev, const stele_ev_sink_t *sink, int own)
{
    if (ev->nsinks >= STELE_EV_MAX_SINKS)
        return ENOSPC;
    ev->sink[ev->nsinks] = *sink;
    ev->own[ev->nsinks] = own;
    ev->nsinks++;
    return 0;
}

void stele_ev_stats(const stele_ev_t *ev, stele_ev_stats_t *out)
{
    *out = ev->st;
}

int stele_ev_novalues(const stele_ev_t *ev)
{
    return ev->novalues;
}

/* ---- OCB registry ------------------------------------------------------- */

static ev_ocb_t *find_ocb(const stele_ev_t *ev, const stele_ocb_t *o)
{
    for (size_t i = 0; i < ev->nocbs; i++)
        if (ev->ocbs[i].ocb == o)
            return &ev->ocbs[i];
    return NULL;
}

uint64_t stele_ev_ocb_id(const stele_ev_t *ev, const stele_ocb_t *ocb)
{
    const ev_ocb_t *r = ocb ? find_ocb(ev, ocb) : NULL;

    return r ? r->id : 0;
}

int stele_ev_ocb_waiting(const stele_ev_t *ev, const stele_ocb_t *ocb)
{
    const ev_ocb_t *r = find_ocb(ev, ocb);

    return r ? r->waiting : 0;
}

/* Absolute path of a node: mount point plus the tree path. */
static void node_abs(const stele_ev_t *ev, const stele_node_t *n, stele_sbuf_t *out)
{
    size_t need = stele_node_path(n, NULL, 0);

    puts_(out, ev->mount);
    if (need) {
        char *p = stele_alloc(need + 1);
        if (p) {
            stele_node_path(n, p, need + 1);
            stele_sbuf_putc(out, '/');
            stele_sbuf_append(out, p, need);
            stele_free(p);
        }
    }
}

static void child_abs(const stele_ev_t *ev, const stele_node_t *dir, const char *name,
                      stele_sbuf_t *out)
{
    node_abs(ev, dir, out);
    stele_sbuf_putc(out, '/');
    puts_(out, name);
}

int stele_ev_ocb_open(stele_ev_t *ev, stele_tree_t *t, stele_node_t *node, const char *opts_text,
                      unsigned pid, unsigned tid, int prio, stele_ocb_t **out)
{
    stele_open_opts_t o;
    stele_ocb_t *ocb = NULL;
    stele_sbuf_t sb, path;
    int rc, is_all, delta, deltadir, has_notify;
    char notify[STELE_NOTIFY_ID_MAX + 1];
    const char *filter = NULL;
    size_t flen = 0;

    if (!opts_text)
        opts_text = "";
    rc = stele_parse_opts(opts_text, &o);
    if (rc)
        return rc;
    delta = (int)o.delta;
    deltadir = (int)o.deltadir;
    has_notify = o.has_notify;
    snprintf(notify, sizeof notify, "%s", o.notify_id);
    rc = stele_ocb_open(t, node, &o, &ocb);
    stele_open_opts_free(&o);
    if (rc)
        return rc;
    ocb->prio = prio;
    is_all = ocb->kind == STELE_OCB_ALL;

    if (ev->nocbs == ev->cocbs) {
        size_t nc = ev->cocbs ? ev->cocbs * 2 : 16;
        ev_ocb_t *na = stele_realloc(ev->ocbs, nc * sizeof *na);
        if (!na) {
            stele_ocb_close(ocb);
            return ENOMEM;
        }
        ev->ocbs = na;
        ev->cocbs = nc;
    }
    ev_ocb_t *r = &ev->ocbs[ev->nocbs++];
    memset(r, 0, sizeof *r);
    r->ocb = ocb;
    r->id = ev->next_id++;
    r->pid = pid;
    r->tid = tid;
    r->prio = prio;

    stele_sbuf_init(&sb);
    stele_sbuf_init(&path);
    node_abs(ev, node, &path);
    stele_sbuf_putc(&path, '\0');

    begin(ev, &sb, "open");
    sbf(&sb, ",\"ocb\":%llu,\"pid\":%u,\"tid\":%u,\"prio\":%d,\"p\":", (unsigned long long)r->id,
        pid, tid, prio);
    jstrz(&sb, path.p);
    sbf(&sb, ",\"kind\":\"%s\",\"mode\":\"%s\",\"opts\":[", is_all ? "all" : "obj",
        is_all ? ((delta || deltadir) ? "delta" : "full") : (delta ? "full+delta" : "full"));
    {
        const char *p = opts_text;
        int first = 1;
        while (*p) {
            const char *e = strchr(p, ',');
            size_t l = e ? (size_t)(e - p) : strlen(p);
            if (l >= 2 && p[0] == 'f' && p[1] == '=') {
                filter = p + 2;
                flen = l - 2;
            } else if (l) {
                if (!first)
                    stele_sbuf_putc(&sb, ',');
                jstr(&sb, p, l);
                first = 0;
            }
            if (!e)
                break;
            p = e + 1;
        }
    }
    puts_(&sb, "],\"f\":");
    if (!filter)
        puts_(&sb, "null");
    else if (ev->novalues)
        puts_(&sb, "\"redacted\"");
    else
        jstr(&sb, filter, flen);
    sbf(&sb, ",\"bl\":%zu,\"grp\":", ocb->backlog);
    if (has_notify)
        jstrz(&sb, notify);
    else
        puts_(&sb, "null");
    finish(ev, &sb);
    ev->sb.len = 0;
    stele_sbuf_free(&sb);
    stele_sbuf_free(&path);
    *out = ocb;
    return 0;
}

void stele_ev_ocb_close(stele_ev_t *ev, stele_ocb_t *ocb)
{
    stele_ev_ocb_close_w(ev, ocb, NULL);
}

void stele_ev_ocb_close_w(stele_ev_t *ev, stele_ocb_t *ocb, stele_wakelist_t *wake)
{
    ev_ocb_t *r = find_ocb(ev, ocb);

    if (r) {
        begin(ev, &ev->sb, "close");
        sbf(&ev->sb, ",\"ocb\":%llu", (unsigned long long)r->id);
        finish(ev, &ev->sb);
        size_t idx = (size_t)(r - ev->ocbs);
        memmove(&ev->ocbs[idx], &ev->ocbs[idx + 1], (ev->nocbs - idx - 1) * sizeof *r);
        ev->nocbs--;
    }
    if (ev->actor_ocb == ocb)
        ev->actor_ocb = NULL;
    stele_ocb_close_w(ocb, wake);
}

int stele_ev_ocb_read(stele_ev_t *ev, stele_ocb_t *ocb, char *buf, size_t cap, size_t *len)
{
    int rc = stele_ocb_read(ocb, buf, cap, len);
    ev_ocb_t *r = find_ocb(ev, ocb);

    if (rc != 0 || !r)
        return rc;
    if (*len > 0) {
        r->waiting = 0;
    } else if (ocb->opts.wait && !r->waiting) {
        r->waiting = 1;
        begin(ev, &ev->sb, "wt");
        sbf(&ev->sb, ",\"ocb\":%llu,\"prio\":%d", (unsigned long long)r->id, r->prio);
        finish(ev, &ev->sb);
    }
    return rc;
}

void stele_ev_actor(stele_ev_t *ev, unsigned pid, int prio, stele_ocb_t *ocb)
{
    ev->actor_pid = pid;
    ev->actor_prio = prio;
    ev->actor_ocb = ocb;
}

/* ---- direct emitters ---------------------------------------------------- */

void stele_ev_node(stele_ev_t *ev, const char *kind, const char *path, int is_dir, uint64_t ocb,
                   unsigned pid)
{
    stele_sbuf_t *sb = &ev->sb;
    int tr = strcmp(kind, "tr") == 0;

    begin(ev, sb, kind);
    puts_(sb, ",\"p\":");
    jstrz(sb, path);
    if (!tr)
        sbf(sb, ",\"type\":\"%s\"", is_dir ? "dir" : "obj");
    sbf(sb, ",\"ocb\":%llu,\"pid\":%u", (unsigned long long)ocb, pid);
    finish(ev, sb);
}

void stele_ev_w(stele_ev_t *ev, const char *path, uint64_t cseq, const stele_attrchg_t *chg,
                size_t n, uint64_t ocb, unsigned pid, int prio, int np)
{
    aent_t *a = stele_calloc((n + 1) * sizeof *a);
    const char **d = stele_calloc((n + 1) * sizeof *d);
    size_t na = 0, nd = 0;
    stele_sbuf_t head, tail;

    if (!a || !d)
        goto out;
    for (size_t i = 0; i < n; i++) {
        if (chg[i].deleted) {
            d[nd++] = chg[i].name;
        } else {
            a[na].name = chg[i].name;
            a[na].enc = chg[i].enc;
            a[na].val = chg[i].value;
            a[na].vlen = chg[i].vlen;
            a[na].qual = chg[i].qual;
            na++;
        }
    }
    stele_sbuf_init(&head);
    stele_sbuf_init(&tail);
    puts_(&head, ",\"p\":");
    jstrz(&head, path);
    sbf(&head, ",\"cseq\":%llu", (unsigned long long)cseq);
    sbf(&tail, ",\"ocb\":%llu,\"pid\":%u,\"prio\":%d,\"np\":%s", (unsigned long long)ocb, pid,
        prio, np ? "true" : "false");
    stele_sbuf_putc(&head, '\0');
    stele_sbuf_putc(&tail, '\0');
    emit_attrs(ev, "w", head.p, tail.p, a, na, d, nd, 1);
    stele_sbuf_free(&head);
    stele_sbuf_free(&tail);
out:
    stele_free(a);
    stele_free(d);
}

void stele_ev_obj(stele_ev_t *ev, const char *path, uint64_t ver, const stele_attr_t *attrs,
                  size_t n, int np)
{
    aent_t *a = stele_calloc((n + 1) * sizeof *a);
    stele_sbuf_t head, tail;

    if (!a)
        return;
    for (size_t i = 0; i < n; i++) {
        a[i].name = attrs[i].name;
        a[i].enc = attrs[i].enc;
        a[i].val = attrs[i].value;
        a[i].vlen = attrs[i].vlen;
        a[i].qual = attrs[i].qual;
    }
    stele_sbuf_init(&head);
    stele_sbuf_init(&tail);
    puts_(&head, ",\"p\":");
    jstrz(&head, path);
    sbf(&head, ",\"ver\":%llu", (unsigned long long)ver);
    sbf(&tail, ",\"q\":\"%s\",\"np\":%s", np ? "n" : "", np ? "true" : "false");
    stele_sbuf_putc(&head, '\0');
    stele_sbuf_putc(&tail, '\0');
    emit_attrs(ev, "obj", head.p, tail.p, a, n, NULL, 0, 0);
    stele_sbuf_free(&head);
    stele_sbuf_free(&tail);
    stele_free(a);
}

/* ---- tree hooks --------------------------------------------------------- */

static void flush_pg(stele_ev_t *ev)
{
    for (int i = 0; i < ev->npg; i++) {
        begin(ev, &ev->sb, "pg");
        sbf(&ev->sb, ",\"ocb\":%llu,\"p\":", (unsigned long long)ev->pg[i].id);
        jstrz(&ev->sb, ev->pg[i].path);
        sbf(&ev->sb, ",\"dropped\":%zu", ev->pg[i].dropped);
        finish(ev, &ev->sb);
        stele_free(ev->pg[i].path);
    }
    ev->npg = 0;
}

static void emit_pg(stele_ev_t *ev, uint64_t id, const char *path, size_t dropped)
{
    begin(ev, &ev->sb, "pg");
    sbf(&ev->sb, ",\"ocb\":%llu,\"p\":", (unsigned long long)id);
    jstrz(&ev->sb, path);
    sbf(&ev->sb, ",\"dropped\":%zu", dropped);
    finish(ev, &ev->sb);
}

static void purge_hook(void *ctx, stele_tree_t *t, stele_ocb_t *ocb, size_t dropped)
{
    stele_ev_t *ev = ctx;
    stele_sbuf_t p;
    ev_ocb_t *r = find_ocb(ev, ocb);

    (void)t;
    if (!r)
        return;
    stele_sbuf_init(&p);
    node_abs(ev, ocb->node, &p);
    stele_sbuf_putc(&p, '\0');
    if (ev->in_hook && ev->npg < MAX_PENDING_PG) {
        ev->pg[ev->npg].id = r->id;
        ev->pg[ev->npg].dropped = dropped;
        ev->pg[ev->npg].path = stele_strndup(p.p, strlen(p.p));
        ev->npg++;
    } else {
        emit_pg(ev, r->id, p.p, dropped);
    }
    stele_sbuf_free(&p);
}

static void ev_hook(void *ctx, stele_tree_t *t, const stele_event_t *e)
{
    stele_ev_t *ev = ctx;
    stele_sbuf_t p;
    uint64_t ocb_id;
    unsigned pid;
    int prio;
    const ev_ocb_t *w = e->writer ? find_ocb(ev, e->writer) : NULL;

    ev->in_hook++;
    if (ev->prev_ehook)
        ev->prev_ehook(ev->prev_ectx, t, e);
    else
        stele_delta_event(NULL, t, e);

    ocb_id = w ? w->id : stele_ev_ocb_id(ev, ev->actor_ocb);
    pid = w ? w->pid : ev->actor_pid;
    prio = w ? w->prio : ev->actor_prio;
    stele_sbuf_init(&p);
    switch (e->kind) {
    case STELE_EV_CREATE:
    case STELE_EV_MKDIR:
    case STELE_EV_UNLINK:
    case STELE_EV_RMDIR:
        child_abs(ev, e->dir ? e->dir : t->root, e->node->name, &p);
        stele_sbuf_putc(&p, '\0');
        stele_ev_node(ev, (e->kind == STELE_EV_CREATE || e->kind == STELE_EV_MKDIR) ? "cr" : "rm",
                      p.p, e->kind == STELE_EV_MKDIR || e->kind == STELE_EV_RMDIR, ocb_id, pid);
        break;
    case STELE_EV_TRUNCATE:
        node_abs(ev, e->node, &p);
        stele_sbuf_putc(&p, '\0');
        stele_ev_node(ev, "tr", p.p, 0, ocb_id, pid);
        break;
    case STELE_EV_WRITE: {
        uint64_t cseq = 0;
        node_abs(ev, e->node, &p);
        stele_sbuf_putc(&p, '\0');
        if (e->node->last_seq > ev->last_cseq) {
            cseq = e->node->last_seq;
            ev->last_cseq = cseq;
        }
        stele_ev_w(ev, p.p, cseq, e->chg, e->nchg, ocb_id, pid, prio, e->node->nopersist ? 1 : 0);
        if (e->wake && e->wake->n) {
            stele_sbuf_t ids;
            size_t n = 0;
            stele_sbuf_init(&ids);
            for (size_t i = 0; i < e->wake->n; i++) {
                ev_ocb_t *r = find_ocb(ev, e->wake->ocb[i]);
                if (r && r->waiting) {
                    r->waiting = 0;
                    if (n)
                        stele_sbuf_putc(&ids, ' ');
                    sbf(&ids, "%llu", (unsigned long long)r->id);
                    n++;
                }
            }
            if (n) {
                stele_sbuf_t head, tail;
                char **items = stele_calloc(n * sizeof *items);
                size_t *lens = stele_calloc(n * sizeof *lens);
                size_t k = 0;
                stele_sbuf_putc(&ids, '\0');
                for (char *tok = ids.p; tok && *tok && items && lens;) {
                    char *sp = strchr(tok, ' ');
                    items[k] = tok;
                    lens[k] = sp ? (size_t)(sp - tok) : strlen(tok);
                    k++;
                    tok = sp ? sp + 1 : NULL;
                }
                stele_sbuf_init(&head);
                stele_sbuf_init(&tail);
                puts_(&head, ",\"p\":");
                jstrz(&head, p.p);
                stele_sbuf_putc(&head, '\0');
                sbf(&tail, ",\"n\":%zu", n);
                stele_sbuf_putc(&tail, '\0');
                if (items && lens)
                    emit_list(ev, "wk", head.p, "ocbs", (const char *const *)items, lens, k,
                              tail.p);
                stele_sbuf_free(&head);
                stele_sbuf_free(&tail);
                stele_free(items);
                stele_free(lens);
            }
            stele_sbuf_free(&ids);
        }
        break;
    }
    default:
        break;
    }
    stele_sbuf_free(&p);
    ev->in_hook--;
    if (ev->in_hook == 0)
        flush_pg(ev);
}

int stele_ev_attach(stele_ev_t *ev, stele_tree_t *t)
{
    if (ev->tree)
        stele_ev_detach(ev);
    ev->tree = t;
    ev->prev_ehook = t->ehook == ev_hook ? NULL : t->ehook;
    ev->prev_ectx = t->ectx;
    ev->last_cseq = t->last_seq;
    stele_tree_set_hooks(t, t->jhook, t->jctx, ev_hook, ev);
    stele_tree_set_purge_hook(t, purge_hook, ev);
    return 0;
}

void stele_ev_detach(stele_ev_t *ev)
{
    if (ev->tree) {
        if (ev->tree->ehook == ev_hook)
            stele_tree_set_hooks(ev->tree, ev->tree->jhook, ev->tree->jctx, ev->prev_ehook,
                                 ev->prev_ectx);
        if (ev->tree->pghook == purge_hook)
            stele_tree_set_purge_hook(ev->tree, NULL, NULL);
    }
    ev->tree = NULL;
    ev->nocbs = 0;
    ev->actor_ocb = NULL;
    for (int i = 0; i < ev->npg; i++)
        stele_free(ev->pg[i].path);
    ev->npg = 0;
    ev->sweep_requested = 0;
    ev->sweep_left = 0;
}

/* ---- periodic ----------------------------------------------------------- */

static void collect(const stele_node_t *dir, stele_sbuf_t *out, size_t *count)
{
    for (const stele_node_t *c = dir->first_child; c; c = c->next) {
        if (c->deleted)
            continue;
        if (c->is_dir) {
            collect(c, out, count);
        } else {
            size_t need = stele_node_path(c, NULL, 0);
            char *p = stele_alloc(need + 1);
            if (p) {
                stele_node_path(c, p, need + 1);
                stele_sbuf_append(out, p, need + 1);
                (*count)++;
                stele_free(p);
            }
        }
    }
}

void stele_ev_request_sweep(stele_ev_t *ev)
{
    ev->sweep_requested = 1;
}

static void emit_sync(stele_ev_t *ev)
{
    size_t n = ev->nocbs, *lens, *offs, i;
    const char **items;
    stele_sbuf_t blob;

    stele_sbuf_init(&blob);
    lens = stele_calloc((n + 1) * sizeof *lens);
    offs = stele_calloc((n + 1) * sizeof *offs);
    items = stele_calloc((n + 1) * sizeof *items);
    if (!lens || !offs || !items)
        goto out;
    for (i = 0; i < n; i++) {
        const ev_ocb_t *r = &ev->ocbs[i];
        const char *state;
        stele_ocb_state_t s = stele_ocb_state(r->ocb);
        size_t b0 = blob.len;

        if (s == STELE_OCB_PURGED)
            state = "purged";
        else if (r->waiting && s != STELE_OCB_PENDING)
            state = "waiting";
        else
            state = s == STELE_OCB_PENDING ? "pending" : "idle";
        sbf(&blob, "[%llu,\"%s\",%zu]", (unsigned long long)r->id, state, r->ocb->dq_bytes);
        offs[i] = b0;
        lens[i] = blob.len - b0;
    }
    for (i = 0; i < n; i++)
        items[i] = blob.p + offs[i];
    emit_list(ev, "sync", "", "ocbs", items, lens, n, "");
out:
    stele_free(lens);
    stele_free(offs);
    stele_free(items);
    stele_sbuf_free(&blob);
}

static void sweep_some(stele_ev_t *ev, uint64_t now)
{
    if (!ev->sweep_left)
        return;
    ev->credit += (double)(now - ev->last_credit_ns) / 1e9 * STELE_EV_SWEEP_RATE;
    if (ev->credit > STELE_EV_SWEEP_RATE)
        ev->credit = STELE_EV_SWEEP_RATE;
    ev->last_credit_ns = now;
    while (ev->sweep_left && ev->credit >= 1.0) {
        const char *rel = ev->sweep.p + ev->sweep_off;
        size_t l = strlen(rel);
        stele_node_t *nd = stele_tree_lookup(ev->tree, rel);

        ev->sweep_off += l + 1;
        ev->sweep_left--;
        if (!nd || nd->deleted || nd->is_dir)
            continue;
        ev->credit -= 1.0;
        stele_sbuf_t p;
        stele_sbuf_init(&p);
        node_abs(ev, nd, &p);
        stele_sbuf_putc(&p, '\0');
        stele_ev_obj(ev, p.p, nd->version, nd->attrs, nd->nattrs, nd->nopersist ? 1 : 0);
        stele_sbuf_free(&p);
    }
}

void stele_ev_tick(stele_ev_t *ev)
{
    uint64_t now = ev_now(ev);

    if (!ev->tree)
        return;
    if (!ev->sync_started) {
        ev->sync_started = 1;
        ev->last_sync_ns = now;
    } else if (now - ev->last_sync_ns >= (uint64_t)STELE_EV_SYNC_PERIOD_S * 1000000000ull) {
        ev->last_sync_ns += (uint64_t)STELE_EV_SYNC_PERIOD_S * 1000000000ull;
        if (now - ev->last_sync_ns >= 2000000000ull)
            ev->last_sync_ns = now;
        emit_sync(ev);
    }
    if (!ev->sweep_left && (ev->sweep_requested ||
                            (ev->next_sweep_ns && now >= ev->next_sweep_ns))) {
        size_t count = 0;
        ev->sweep_requested = 0;
        ev->sweep.len = 0;
        ev->sweep_off = 0;
        collect(ev->tree->root, &ev->sweep, &count);
        ev->sweep_left = count;
        ev->credit = STELE_EV_SWEEP_RATE;
        ev->last_credit_ns = now;
        ev->next_sweep_ns = now + (uint64_t)STELE_EV_SWEEP_PERIOD_S * 1000000000ull;
    }
    sweep_some(ev, now);
}

/* ---- hello, persistence, limits, bridge --------------------------------- */

void stele_ev_hello(stele_ev_t *ev, const stele_ev_hello_t *h)
{
    stele_limits_t def;
    const stele_limits_t *l = h->limits;
    stele_sbuf_t *sb = &ev->sb;

    if (!l) {
        stele_limits_default(&def);
        l = &def;
    }
    begin(ev, sb, "hello");
    sbf(sb, ",\"ver\":\"%s\",\"pid\":%u,\"mount\":", STELE_VERSION, h->pid);
    jstrz(sb, ev->mount);
    puts_(sb, ",\"sync\":");
    jstrz(sb, h->sync);
    puts_(sb, ",\"dir\":");
    jstrz(sb, h->dir);
    sbf(sb, ",\"boot\":%llu,\"limits\":{", (unsigned long long)h->boot);
    sbf(sb,
        "\"objects\":%u,\"depth\":%u,\"name\":%u,\"attrs\":%u,\"value\":%u,\"write\":%u,"
        "\"object\":%u,\"mem\":%llu,\"backlog\":%llu,\"backlog_max\":%llu,"
        "\"backlog_total\":%llu,\"opens\":%u,\"ocbs\":%u,",
        l->objects, l->depth, l->name, l->attrs, l->value, l->write, l->object,
        (unsigned long long)l->mem, (unsigned long long)l->backlog_kb * 1024,
        (unsigned long long)l->backlog_max_kb * 1024, (unsigned long long)l->backlog_total,
        l->opens, l->ocbs);
    sbf(sb, "\"groups\":%u,\"journal\":%llu,\"journal_records\":%u}", l->groups,
        (unsigned long long)l->journal_bytes, l->journal_records);
    if (ev->mode[0]) {
        puts_(sb, ",\"mode\":");
        jstrz(sb, ev->mode);
    }
    finish(ev, sb);
    ev->sweep_requested = 1;
    ev->sweep_left = 0;
}

void stele_ev_pevent_cb(void *evp, const stele_pevent_t *pe)
{
    stele_ev_t *ev = evp;
    stele_sbuf_t *sb = &ev->sb;
    static const char *const res[] = {"ok", "truncated", "rescued"};

    switch (pe->kind) {
    case STELE_PEV_J:
        begin(ev, sb, "j");
        sbf(sb, ",\"rec\":%llu,\"bytes\":%llu,\"size\":%llu,\"records\":%llu,\"gen\":%llu,"
                "\"dseq\":%llu",
            (unsigned long long)pe->rec, (unsigned long long)pe->bytes,
            (unsigned long long)pe->size, (unsigned long long)pe->records,
            (unsigned long long)pe->gen, (unsigned long long)pe->dseq);
        break;
    case STELE_PEV_CP:
        begin(ev, sb, "cp");
        sbf(sb, ",\"gen\":%llu,\"snap\":%llu,\"objects\":%llu,\"dirs\":%llu,\"ms\":%llu",
            (unsigned long long)pe->gen, (unsigned long long)pe->snap_bytes,
            (unsigned long long)pe->objects, (unsigned long long)pe->dirs,
            (unsigned long long)pe->ms);
        break;
    case STELE_PEV_RC:
        begin(ev, sb, "rc");
        sbf(sb, ",\"boot\":%llu,\"gen\":%llu,\"replayed\":%llu,\"torn\":%llu,\"result\":\"%s\","
                "\"quarantine\":",
            (unsigned long long)pe->boot, (unsigned long long)pe->gen,
            (unsigned long long)pe->replayed, (unsigned long long)pe->torn,
            res[pe->result >= 0 && pe->result <= 2 ? pe->result : 0]);
        if (pe->quarantine[0])
            jstrz(sb, pe->quarantine);
        else
            puts_(sb, "null");
        sbf(sb, ",\"clean\":%s", pe->clean ? "true" : "false");
        break;
    case STELE_PEV_ERR:
        begin(ev, sb, "journal_error");
        sbf(sb, ",\"errno\":%d,\"op\":", pe->err);
        jstrz(sb, pe->op ? pe->op : "append");
        puts_(sb, ",\"text\":");
        {
            const char *tx = pe->text ? pe->text : "";
            jstr(sb, tx, cut_len(tx, strlen(tx), 200));
        }
        break;
    default:
        return;
    }
    finish(ev, sb);
}

const char *stele_ev_errname(int err, char *buf, size_t cap)
{
    static const struct {
        int e;
        const char *n;
    } tab[] = {{EPERM, "EPERM"},   {ENOENT, "ENOENT"},         {EIO, "EIO"},
               {EACCES, "EACCES"}, {EEXIST, "EEXIST"},         {ENOTDIR, "ENOTDIR"},
               {EISDIR, "EISDIR"}, {EINVAL, "EINVAL"},         {ENFILE, "ENFILE"},
               {ENOSPC, "ENOSPC"}, {EFBIG, "EFBIG"},           {ENAMETOOLONG, "ENAMETOOLONG"},
               {ENOMEM, "ENOMEM"}, {EBUSY, "EBUSY"},           {EMSGSIZE, "EMSGSIZE"},
               {ENOTSUP, "ENOTSUP"}, {EBADMSG, "EBADMSG"}};

    for (size_t i = 0; i < sizeof tab / sizeof tab[0]; i++)
        if (tab[i].e == err)
            return tab[i].n;
    snprintf(buf, cap, "E%d", err);
    return buf;
}

void stele_ev_lim(stele_ev_t *ev, const char *key, const char *path, uint64_t ocb, unsigned pid,
                  int err)
{
    stele_sbuf_t *sb = &ev->sb;
    char nb[24];

    begin(ev, sb, "lim");
    puts_(sb, ",\"key\":");
    jstrz(sb, key);
    puts_(sb, ",\"p\":");
    jstrz(sb, path);
    sbf(sb, ",\"ocb\":%llu,\"pid\":%u,\"err\":", (unsigned long long)ocb, pid);
    jstrz(sb, stele_ev_errname(err, nb, sizeof nb));
    finish(ev, sb);
}

static void jstr_cap(stele_sbuf_t *sb, const char *s)
{
    if (!s) {
        puts_(sb, "null");
        return;
    }
    jstr(sb, s, cut_len(s, strlen(s), 200));
}

void stele_ev_br(stele_ev_t *ev, const stele_ev_br_t *b)
{
    stele_sbuf_t *sb = &ev->sb;

    begin(ev, sb, "br");
    puts_(sb, ",\"link\":");
    jstr_cap(sb, b->link);
    puts_(sb, ",\"state\":");
    jstr_cap(sb, b->state);
    puts_(sb, ",\"broker\":");
    jstr_cap(sb, b->broker);
    puts_(sb, ",\"client_id\":");
    jstr_cap(sb, b->client_id);
    puts_(sb, ",\"root\":");
    jstr_cap(sb, b->root);
    sbf(sb,
        ",\"published\":%llu,\"acked\":%llu,\"inflight\":%llu,\"inbound\":%llu,\"rejected\":%llu,"
        "\"reconnects\":%llu,\"purges\":%llu,\"type_conflicts\":%llu,\"stale\":%llu",
        (unsigned long long)b->published, (unsigned long long)b->acked,
        (unsigned long long)b->inflight, (unsigned long long)b->inbound,
        (unsigned long long)b->rejected, (unsigned long long)b->reconnects,
        (unsigned long long)b->purges, (unsigned long long)b->type_conflicts,
        (unsigned long long)b->stale);
    puts_(sb, ",\"last_error\":");
    jstr_cap(sb, b->last_error);
    if (b->backoff_ms % 1000 == 0)
        sbf(sb, ",\"backoff_s\":%u", b->backoff_ms / 1000);
    else
        sbf(sb, ",\"backoff_s\":%u.%03u", b->backoff_ms / 1000, b->backoff_ms % 1000);
    finish(ev, sb);
}

void stele_ev_map(stele_ev_t *ev, const stele_ev_map_t *m)
{
    stele_sbuf_t *sb = &ev->sb;

    begin(ev, sb, "map");
    puts_(sb, ",\"p\":");
    jstr_cap(sb, m->path);
    puts_(sb, ",\"attr\":");
    jstr_cap(sb, m->attr);
    puts_(sb, ",\"topic\":");
    jstr_cap(sb, m->topic);
    sbf(sb, ",\"retain\":%s,\"qos\":%d,\"qpp_type\":", m->retain ? "true" : "false", m->qos);
    jstr_cap(sb, m->qpp_type);
    finish(ev, sb);
}
