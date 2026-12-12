/* SPDX-License-Identifier: Apache-2.0 */
#include "stele/delta.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>

#define PURGE_ALL_LINE "|@.all\n"

/* ---- queue ------------------------------------------------------------ */

static int dq_append(stele_ocb_t *o, const char *data, size_t len, int fullref,
                     size_t charged)
{
    stele_dblock_t *b = stele_alloc(sizeof *b + len + 1);
    if (!b)
        return ENOMEM;
    b->next = NULL;
    b->len = len;
    b->charged = charged;
    b->fullref = fullref;
    if (len)
        memcpy(b->data, data, len);
    b->data[len] = '\0';
    if (o->tail)
        o->tail->next = b;
    else
        o->head = b;
    o->tail = b;
    o->dq_bytes += charged;
    o->tree->dq_total += charged;
    return 0;
}

static void dq_clear(stele_ocb_t *o)
{
    stele_dblock_t *b = o->head;
    while (b) {
        stele_dblock_t *n = b->next;
        stele_free(b);
        b = n;
    }
    o->head = o->tail = NULL;
    o->tree->dq_total -= o->dq_bytes;
    o->dq_bytes = 0;
}

static void dq_pop(stele_ocb_t *o)
{
    stele_dblock_t *b = o->head;
    o->head = b->next;
    if (!o->head)
        o->tail = NULL;
    o->dq_bytes -= b->charged;
    o->tree->dq_total -= b->charged;
    stele_free(b);
}

static void purge(stele_ocb_t *o)
{
    size_t dropped = o->dq_bytes;

    dq_clear(o);
    o->purge_count++;
    if (o->kind == STELE_OCB_OBJ) {
        o->purged = 1;
        o->need_full = 1;
    } else {
        /* ".all": a purge line, then a fresh listing of the directory. */
        dq_append(o, PURGE_ALL_LINE, strlen(PURGE_ALL_LINE), 0, 0);
        for (stele_node_t *c = o->node->first_child; c; c = c->next) {
            if (c->is_dir)
                continue;
            if (o->opts.deltadir) {
                char line[STELE_NAME_MAX + 3];
                size_t n = (size_t)snprintf(line, sizeof line, "+%s\n", c->name);
                dq_append(o, line, n, 0, 0);
            } else {
                dq_append(o, c->name, strlen(c->name), 1, 0);
            }
        }
    }
    if (o->tree->pghook)
        o->tree->pghook(o->tree->pgctx, o->tree, o, dropped);
}

static void enforce_total(stele_tree_t *t)
{
    while (t->dq_total > t->lim.backlog_total) {
        stele_ocb_t *big = NULL;
        for (stele_ocb_t *o = t->ocbs; o; o = o->tree_next)
            if (o->dq_bytes && (!big || o->dq_bytes > big->dq_bytes))
                big = o;
        if (!big)
            break;
        purge(big);
    }
}

/* Queue a block. A droppable block is not kept for an OBJ OCB that will be
 * resynchronised with a full read anyway. */
static void dq_push(stele_ocb_t *o, const char *data, size_t len, int droppable)
{
    if (droppable && o->kind == STELE_OCB_OBJ && o->need_full)
        return;
    if (o->dq_bytes + len > o->backlog) {
        purge(o);
        return;
    }
    if (dq_append(o, data, len, 0, len) != 0)
        return;
    enforce_total(o->tree);
}

static void dq_push_fullref(stele_ocb_t *o, const char *name)
{
    size_t n = strlen(name);
    for (stele_dblock_t *b = o->head; b; b = b->next)
        if (b->fullref && b->len == n && memcmp(b->data, name, n) == 0)
            return;
    dq_append(o, name, n, 1, 0);
}

/* ---- open and close --------------------------------------------------- */

static int readable_at(const stele_ocb_t *o, uint64_t version)
{
    if (o->head)
        return 1;
    if (o->kind != STELE_OCB_OBJ || o->node->deleted)
        return 0;
    return o->need_full || o->seen_version != version;
}

int stele_ocb_readable(const stele_ocb_t *o)
{
    return readable_at(o, o->node->version);
}

stele_ocb_state_t stele_ocb_state(const stele_ocb_t *o)
{
    if (o->purged)
        return STELE_OCB_PURGED;
    return stele_ocb_readable(o) ? STELE_OCB_PENDING : STELE_OCB_IDLE;
}

int stele_ocb_open(stele_tree_t *t, stele_node_t *node, stele_open_opts_t *opts,
                   stele_ocb_t **out)
{
    if (node->deleted)
        return ENOENT;
    if (node->nsubs >= t->lim.opens || t->nocbs >= t->lim.ocbs)
        return ENFILE;
    stele_ocb_t *o = stele_calloc(sizeof *o);
    if (!o)
        return ENOMEM;
    o->tree = t;
    o->node = node;
    o->kind = node->is_dir ? STELE_OCB_ALL : STELE_OCB_OBJ;
    o->opts = *opts;
    opts->filter = NULL;
    o->backlog = (size_t)(o->opts.backlog_kb ? o->opts.backlog_kb : t->lim.backlog_kb) * 1024;
    o->seen_version = node->version;

    stele_ocb_t **pp = &node->subs;
    while (*pp)
        pp = &(*pp)->node_next;
    *pp = o;
    node->nsubs++;
    if (o->kind == STELE_OCB_OBJ && o->opts.opens)
        node->nopens_sub++;
    o->tree_next = t->ocbs;
    if (t->ocbs)
        t->ocbs->tree_prev = o;
    t->ocbs = o;
    t->nocbs++;
    if (!t->ehook)
        stele_tree_set_hooks(t, t->jhook, t->jctx, stele_delta_event, NULL);

    if (o->kind == STELE_OCB_OBJ) {
        o->need_full = 1;
    } else {
        /* Initial listing of the directory's objects. */
        for (stele_node_t *c = node->first_child; c; c = c->next) {
            if (c->is_dir)
                continue;
            if (o->opts.deltadir) {
                char line[STELE_NAME_MAX + 3];
                size_t n = (size_t)snprintf(line, sizeof line, "+%s\n", c->name);
                dq_push(o, line, n, 0);
            } else if (o->opts.delta) {
                size_t n = stele_render_full(c, NULL, 0);
                char *tmp = stele_alloc(n + 1);
                if (tmp) {
                    stele_render_full(c, tmp, n + 1);
                    dq_push(o, tmp, n, 0);
                    stele_free(tmp);
                }
            } else {
                dq_push_fullref(o, c->name);
            }
        }
    }
    *out = o;
    return 0;
}

static void wake_if(stele_ocb_t *o, int was, uint64_t v1, stele_wakelist_t *w);

/* Queues "%@name.r,w" for the object's ?opens OCBs, except skip. */
static void notify_opens(stele_node_t *node, const stele_ocb_t *skip, stele_wakelist_t *w)
{
    char line[STELE_NAME_MAX + 32];
    if (!node->nopens_sub || node->deleted)
        return;
    size_t n = (size_t)snprintf(line, sizeof line, "%%@%s.%u,%u\n", node->name,
                                node->opens_r, node->opens_w);
    for (stele_ocb_t *o = node->subs; o; o = o->node_next) {
        if (o == skip || o->kind != STELE_OCB_OBJ || !o->opts.opens)
            continue;
        int was = readable_at(o, node->version);
        dq_push(o, line, n, 0);
        wake_if(o, was, node->version, w);
    }
}

void stele_ocb_set_access(stele_ocb_t *o, int rd, int wr, stele_wakelist_t *wake)
{
    stele_node_t *node = o->node;
    if (o->kind != STELE_OCB_OBJ || o->acc_r || o->acc_w || (!rd && !wr))
        return;
    o->acc_r = rd != 0;
    o->acc_w = wr != 0;
    node->opens_r += o->acc_r;
    node->opens_w += o->acc_w;
    /* The opener is told by its first read (stele_ocb_read), with the counts
     * of that moment. */
    o->opens_first = o->kind == STELE_OCB_OBJ && o->opts.opens;
    notify_opens(node, o, wake);
}

void stele_ocb_close(stele_ocb_t *o)
{
    stele_ocb_close_w(o, NULL);
}

void stele_ocb_close_w(stele_ocb_t *o, stele_wakelist_t *wake)
{
    stele_tree_t *t = o->tree;
    stele_node_t *node = o->node;
    for (stele_ocb_t **pp = &node->subs; *pp; pp = &(*pp)->node_next) {
        if (*pp == o) {
            *pp = o->node_next;
            break;
        }
    }
    node->nsubs--;
    if (o->kind == STELE_OCB_OBJ && o->opts.opens)
        node->nopens_sub--;
    if (o->acc_r || o->acc_w) {
        node->opens_r -= o->acc_r;
        node->opens_w -= o->acc_w;
        notify_opens(node, NULL, wake);
    }
    if (o->tree_prev)
        o->tree_prev->tree_next = o->tree_next;
    else
        t->ocbs = o->tree_next;
    if (o->tree_next)
        o->tree_next->tree_prev = o->tree_prev;
    t->nocbs--;
    dq_clear(o);
    stele_open_opts_free(&o->opts);
    stele_free(o);
    stele_node_release(t, node);
}

/* ---- events ----------------------------------------------------------- */

static void wake_if(stele_ocb_t *o, int was, uint64_t v1, stele_wakelist_t *w)
{
    if (!was && w && readable_at(o, v1))
        stele_wakelist_add(w, o);
}

static void sort_wake(stele_wakelist_t *w)
{
    for (size_t i = 1; i < w->n; i++) {
        stele_ocb_t *x = w->ocb[i];
        size_t j = i;
        while (j > 0 && w->ocb[j - 1]->prio < x->prio) {
            w->ocb[j] = w->ocb[j - 1];
            j--;
        }
        w->ocb[j] = x;
    }
}

/* Block text for one OCB: "@name" plus the changes that pass its filter. */
static int build_block(const char *name, const stele_event_t *ev,
                       const stele_filter_t *f, stele_sbuf_t *sb)
{
    size_t lines = 0;
    stele_sbuf_append(sb, "@", 1);
    stele_sbuf_append(sb, name, strlen(name));
    stele_sbuf_append(sb, "\n", 1);
    for (size_t i = 0; i < ev->nchg; i++) {
        if (f && !stele_filter_match_chg(f, &ev->chg[i]))
            continue;
        size_t n = stele_chg_render(&ev->chg[i], NULL, 0);
        char *tmp = stele_alloc(n);
        if (!tmp)
            return 0;
        stele_chg_render(&ev->chg[i], tmp, n);
        stele_sbuf_append(sb, tmp, n);
        stele_free(tmp);
        lines++;
    }
    return sb->err ? 0 : (int)lines;
}

static void handle_write(stele_ocb_t *o, const stele_event_t *ev)
{
    int was = readable_at(o, ev->v0);
    const char *name = ev->node->name;
    int uptodate = o->seen_version == ev->v0;
    int match = !o->opts.filter || stele_filter_match(o->opts.filter, ev->chg, ev->nchg);

    if (o->kind == STELE_OCB_OBJ) {
        int is_writer = ev->writer == o && !o->opts.reflect;
        if (is_writer || !match) {
            if (uptodate)
                o->seen_version = ev->v1;
        } else if (o->opts.delta) {
            stele_sbuf_t sb;
            stele_sbuf_init(&sb);
            if (build_block(name, ev, o->opts.filter, &sb) > 0)
                dq_push(o, sb.p, sb.len, 1);
            stele_sbuf_free(&sb);
            if (uptodate)
                o->seen_version = ev->v1;
        }
        /* full mode: the version moved, so the OCB is pending */
    } else {
        if (o->opts.deltadir || !match)
            return;
        if (o->opts.delta) {
            stele_sbuf_t sb;
            stele_sbuf_init(&sb);
            if (build_block(name, ev, o->opts.filter, &sb) > 0)
                dq_push(o, sb.p, sb.len, 0);
            stele_sbuf_free(&sb);
        } else {
            dq_push_fullref(o, name);
        }
    }
    wake_if(o, was, ev->v1, ev->wake);
}

static void notify_line(stele_ocb_t *o, const stele_event_t *ev, char prefix,
                        int droppable)
{
    char line[STELE_NAME_MAX + 4];
    size_t n;
    int was = readable_at(o, ev->v0);
    if (o->kind == STELE_OCB_ALL && o->opts.deltadir) {
        if (prefix != '+' && prefix != '-')
            return;
        n = (size_t)snprintf(line, sizeof line, "%c%s\n", prefix, ev->node->name);
    } else {
        n = (size_t)snprintf(line, sizeof line, "%c@%s\n", prefix, ev->node->name);
    }
    dq_push(o, line, n, droppable);
    wake_if(o, was, ev->v1, ev->wake);
}

static void handle_truncate(stele_ocb_t *o, const stele_event_t *ev)
{
    int was = readable_at(o, ev->v0);
    if (o->kind == STELE_OCB_OBJ) {
        int uptodate = o->seen_version == ev->v0;
        if (ev->writer == o && !o->opts.reflect) {
            if (uptodate)
                o->seen_version = ev->v1;
            return;
        }
        notify_line(o, ev, '#', 1);
        if (o->opts.delta && uptodate)
            o->seen_version = ev->v1;
        wake_if(o, was, ev->v1, ev->wake);
    } else {
        notify_line(o, ev, '#', 0);
    }
}

void stele_delta_event(void *ctx, stele_tree_t *t, const stele_event_t *ev)
{
    (void)ctx;
    (void)t;
    switch (ev->kind) {
    case STELE_EV_WRITE:
        for (stele_ocb_t *o = ev->node->subs; o; o = o->node_next)
            handle_write(o, ev);
        if (ev->dir)
            for (stele_ocb_t *o = ev->dir->subs; o; o = o->node_next)
                handle_write(o, ev);
        break;
    case STELE_EV_CREATE:
        if (ev->dir)
            for (stele_ocb_t *o = ev->dir->subs; o; o = o->node_next)
                notify_line(o, ev, '+', 0);
        break;
    case STELE_EV_UNLINK:
        for (stele_ocb_t *o = ev->node->subs; o; o = o->node_next)
            notify_line(o, ev, '-', 0);
        if (ev->dir)
            for (stele_ocb_t *o = ev->dir->subs; o; o = o->node_next)
                notify_line(o, ev, '-', 0);
        break;
    case STELE_EV_TRUNCATE:
        for (stele_ocb_t *o = ev->node->subs; o; o = o->node_next)
            handle_truncate(o, ev);
        if (ev->dir)
            for (stele_ocb_t *o = ev->dir->subs; o; o = o->node_next)
                handle_truncate(o, ev);
        break;
    default:
        break;
    }
    if (ev->wake)
        sort_wake(ev->wake);
}

/* ---- reading ---------------------------------------------------------- */

static int drain(stele_ocb_t *o, char *buf, size_t cap, size_t *len, size_t max_units)
{
    size_t pos = 0, units = 0;
    while (o->head && (max_units == 0 || units < max_units)) {
        stele_dblock_t *b = o->head;
        const char *text = b->data;
        size_t n = b->len;
        char *tmp = NULL;
        if (b->fullref) {
            stele_node_t *c = stele_node_child(o->node, b->data, b->len);
            if (!c || c->deleted || c->is_dir) {
                dq_pop(o);
                continue;
            }
            n = stele_render_full(c, NULL, 0);
            tmp = stele_alloc(n + 1);
            if (!tmp) {
                *len = pos;
                return pos ? 0 : ENOMEM;
            }
            stele_render_full(c, tmp, n + 1);
            text = tmp;
        }
        if (pos + n > cap) {
            stele_free(tmp);
            if (pos == 0)
                return EMSGSIZE;
            break;
        }
        if (n)
            memcpy(buf + pos, text, n);
        pos += n;
        units++;
        stele_free(tmp);
        dq_pop(o);
    }
    *len = pos;
    return 0;
}

int stele_render_delta(stele_ocb_t *o, char *buf, size_t cap, size_t *len)
{
    *len = 0;
    return drain(o, buf, cap, len, 0);
}

int stele_ocb_read(stele_ocb_t *o, char *buf, size_t cap, size_t *len)
{
    stele_node_t *node = o->node;
    *len = 0;

    if (o->kind == STELE_OCB_ALL) {
        size_t units = (o->opts.delta || o->opts.deltadir) ? 0 : 1;
        return drain(o, buf, cap, len, units);
    }
    if (node->deleted)
        return drain(o, buf, cap, len, 0);

    if (o->opens_first) {
        char ln[STELE_NAME_MAX + 32];
        size_t ln_n = (size_t)snprintf(ln, sizeof ln, "%%@%s.%u,%u\n", node->name,
                                       node->opens_r, node->opens_w);
        if (ln_n > cap)
            return EMSGSIZE;
        memcpy(buf, ln, ln_n);
        o->opens_first = 0;
        *len = ln_n;
        return 0;
    }
    if (o->need_full) {
        char pl[STELE_NAME_MAX + 4];
        size_t plen = 0;
        if (o->purged)
            plen = (size_t)snprintf(pl, sizeof pl, "|@%s\n", node->name);
        size_t need = plen + stele_render_full(node, NULL, 0);
        if (need > cap)
            return EMSGSIZE;
        dq_clear(o);
        memcpy(buf, pl, plen);
        stele_render_full(node, buf + plen, cap - plen);
        o->need_full = 0;
        o->purged = 0;
        o->seen_version = node->version;
        *len = need;
        return 0;
    }

    size_t pos = 0;
    int rc = drain(o, buf, cap, &pos, 0);
    if (rc)
        return rc;
    if (o->seen_version != node->version) {
        size_t need = stele_render_full(node, NULL, 0);
        if (pos + need <= cap) {
            stele_render_full(node, buf + pos, cap - pos);
            pos += need;
            o->seen_version = node->version;
        } else if (pos == 0) {
            return EMSGSIZE;
        }
    }
    *len = pos;
    return 0;
}
