/* SPDX-License-Identifier: Apache-2.0 */
#include "stele/tree.h"

#include <errno.h>
#include <string.h>
#include <stdio.h>
#include <time.h>

/* ---- wake lists ------------------------------------------------------- */

void stele_wakelist_init(stele_wakelist_t *w)
{
    memset(w, 0, sizeof *w);
}

void stele_wakelist_free(stele_wakelist_t *w)
{
    stele_free(w->ocb);
    stele_wakelist_init(w);
}

int stele_wakelist_add(stele_wakelist_t *w, stele_ocb_t *o)
{
    for (size_t i = 0; i < w->n; i++)
        if (w->ocb[i] == o)
            return 0;
    if (w->n == w->cap) {
        size_t cap = w->cap ? w->cap * 2 : 8;
        stele_ocb_t **p = stele_realloc(w->ocb, cap * sizeof *p);
        if (!p)
            return ENOMEM;
        w->ocb = p;
        w->cap = cap;
    }
    w->ocb[w->n++] = o;
    return 0;
}

void stele_jrec_free(stele_jrec_t *r)
{
    stele_free(r->path);
    stele_wbatch_free(&r->batch);
    memset(r, 0, sizeof *r);
}

/* ---- nodes ------------------------------------------------------------ */

static uint64_t default_now(void *ctx)
{
    struct timespec ts;
    (void)ctx;
    if (timespec_get(&ts, TIME_UTC) == 0)
        return 0;
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}

uint64_t stele_tree_now(stele_tree_t *t)
{
    return t->now_ns(t->now_ctx);
}

static uint32_t hash_name(const char *s, size_t n)
{
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < n; i++) {
        h ^= (unsigned char)s[i];
        h *= 16777619u;
    }
    return h;
}

static stele_node_t *node_new(const char *name, size_t len, int is_dir)
{
    stele_node_t *n = stele_calloc(sizeof *n);
    if (!n)
        return NULL;
    n->name = stele_strndup(name, len);
    if (!n->name) {
        stele_free(n);
        return NULL;
    }
    n->is_dir = is_dir;
    return n;
}

static void attrs_free(stele_attr_t *a, size_t n)
{
    for (size_t i = 0; i < n; i++) {
        stele_free(a[i].name);
        stele_free(a[i].value);
    }
    stele_free(a);
}

static void node_free(stele_node_t *n)
{
    attrs_free(n->attrs, n->nattrs);
    stele_free(n->buckets);
    stele_free(n->name);
    stele_free(n);
}

stele_tree_t *stele_tree_new(const stele_limits_t *lim)
{
    stele_tree_t *t = stele_calloc(sizeof *t);
    if (!t)
        return NULL;
    if (lim)
        t->lim = *lim;
    else
        stele_limits_default(&t->lim);
    t->root = node_new("", 0, 1);
    if (!t->root) {
        stele_free(t);
        return NULL;
    }
    t->root->mode = 0755;
    t->now_ns = default_now;
    return t;
}

void stele_tree_free(stele_tree_t *t)
{
    if (!t)
        return;
    /* Iterative post-order walk: depth is bounded but no recursion is used. */
    stele_node_t *n = t->root;
    while (n) {
        if (n->first_child) {
            n = n->first_child;
            continue;
        }
        stele_node_t *parent = n->parent;
        if (parent)
            parent->first_child = n->next;
        node_free(n);
        n = parent;
    }
    stele_free(t);
}

void stele_tree_set_clock(stele_tree_t *t, uint64_t (*now)(void *), void *ctx)
{
    t->now_ns = now ? now : default_now;
    t->now_ctx = ctx;
}

void stele_tree_set_hooks(stele_tree_t *t, stele_jhook_fn jh, void *jctx,
                          stele_ehook_fn eh, void *ectx)
{
    t->jhook = jh;
    t->jctx = jctx;
    t->ehook = eh;
    t->ectx = ectx;
}

void stele_tree_set_purge_hook(stele_tree_t *t, stele_pghook_fn fn, void *ctx)
{
    t->pghook = fn;
    t->pgctx = ctx;
}

stele_node_t *stele_tree_root(stele_tree_t *t)
{
    return t->root;
}

stele_node_t *stele_node_child(const stele_node_t *dir, const char *name, size_t len)
{
    if (!dir->is_dir || !dir->nbuckets)
        return NULL;
    for (stele_node_t *c = dir->buckets[hash_name(name, len) & (dir->nbuckets - 1)]; c;
         c = c->hnext)
        if (strlen(c->name) == len && memcmp(c->name, name, len) == 0)
            return c;
    return NULL;
}

static int bucket_grow(stele_node_t *dir)
{
    size_t nb = dir->nbuckets ? dir->nbuckets * 2 : 8;
    stele_node_t **b = stele_calloc(nb * sizeof *b);
    if (!b)
        return ENOMEM;
    for (stele_node_t *c = dir->first_child; c; c = c->next) {
        size_t i = hash_name(c->name, strlen(c->name)) & (nb - 1);
        c->hnext = b[i];
        b[i] = c;
    }
    stele_free(dir->buckets);
    dir->buckets = b;
    dir->nbuckets = nb;
    return 0;
}

static int child_add(stele_node_t *dir, stele_node_t *c)
{
    if (dir->nchildren + 1 > dir->nbuckets * 2) {
        int rc = bucket_grow(dir);
        if (rc)
            return rc;
    }
    size_t i = hash_name(c->name, strlen(c->name)) & (dir->nbuckets - 1);
    c->hnext = dir->buckets[i];
    dir->buckets[i] = c;
    c->prev = dir->last_child;
    c->next = NULL;
    if (dir->last_child)
        dir->last_child->next = c;
    else
        dir->first_child = c;
    dir->last_child = c;
    c->parent = dir;
    c->depth = dir->depth + 1;
    dir->nchildren++;
    return 0;
}

static void child_remove(stele_node_t *c)
{
    stele_node_t *dir = c->parent;
    size_t i = hash_name(c->name, strlen(c->name)) & (dir->nbuckets - 1);
    for (stele_node_t **pp = &dir->buckets[i]; *pp; pp = &(*pp)->hnext) {
        if (*pp == c) {
            *pp = c->hnext;
            break;
        }
    }
    if (c->prev)
        c->prev->next = c->next;
    else
        dir->first_child = c->next;
    if (c->next)
        c->next->prev = c->prev;
    else
        dir->last_child = c->prev;
    c->next = c->prev = c->hnext = NULL;
    dir->nchildren--;
}

stele_node_t *stele_tree_lookup(stele_tree_t *t, const char *path)
{
    stele_node_t *n = t->root;
    while (*path == '/')
        path++;
    while (*path) {
        const char *e = strchr(path, '/');
        size_t len = e ? (size_t)(e - path) : strlen(path);
        if (len == 0 || !n->is_dir)
            return NULL;
        n = stele_node_child(n, path, len);
        if (!n)
            return NULL;
        path += len;
        while (*path == '/')
            path++;
    }
    return n;
}

const stele_attr_t *stele_node_attr(const stele_node_t *obj, const char *name)
{
    for (size_t i = 0; i < obj->nattrs; i++)
        if (strcmp(obj->attrs[i].name, name) == 0)
            return &obj->attrs[i];
    return NULL;
}

size_t stele_node_path(const stele_node_t *n, char *buf, size_t cap)
{
    size_t total = 0;
    for (const stele_node_t *p = n; p && p->parent; p = p->parent)
        total += strlen(p->name) + 1;
    if (total)
        total--;
    if (buf && total + 1 <= cap) {
        size_t end = total;
        buf[end] = '\0';
        for (const stele_node_t *p = n; p && p->parent; p = p->parent) {
            size_t l = strlen(p->name);
            end -= l;
            memcpy(buf + end, p->name, l);
            if (end)
                buf[--end] = '/';
        }
    }
    return total;
}

static char *node_path_dup(const stele_node_t *n)
{
    size_t len = stele_node_path(n, NULL, 0);
    char *p = stele_alloc(len + 1);
    if (p)
        stele_node_path(n, p, len + 1);
    return p;
}

void stele_node_release(stele_tree_t *t, stele_node_t *n)
{
    (void)t;
    if (n->deleted && n->nsubs == 0)
        node_free(n);
}

/* ---- sizes ------------------------------------------------------------ */

static uint64_t attr_bytes(const stele_attr_t *a)
{
    return (a->qual & STELE_Q_N ? 3u : 0u) + strlen(a->name) + 1 + strlen(a->enc) + 1 +
           a->vlen + 1;
}

static uint64_t header_bytes(const char *name, unsigned nopersist)
{
    return (nopersist ? 3u : 0u) + 1 + strlen(name) + 1;
}

size_t stele_render_full(const stele_node_t *obj, char *buf, size_t cap)
{
    if (obj->is_dir)
        return 0;
    stele_out_t o = {buf, cap, 0};
    if (obj->nopersist)
        stele_out_put(&o, "[n]", 3);
    stele_out_putc(&o, '@');
    stele_out_put(&o, obj->name, strlen(obj->name));
    stele_out_putc(&o, '\n');
    for (size_t i = 0; i < obj->nattrs; i++) {
        size_t room = o.pos <= cap ? cap - o.pos : 0;
        o.pos += stele_attr_render(&obj->attrs[i], buf ? buf + o.pos : NULL, buf ? room : 0);
    }
    if (obj->nopens_sub) {
        char tmp[48];
        int n = snprintf(tmp, sizeof tmp, "_opens::%u,%u\n", obj->opens_r, obj->opens_w);
        stele_out_put(&o, tmp, (size_t)n);
    }
    return o.pos;
}

/* ---- path handling for create ----------------------------------------- */

/* Splits "a/b/leaf" into the parent node and the leaf name. */
static int resolve_parent(stele_tree_t *t, const char *path, stele_node_t **parent,
                          const char **leaf, size_t *leaf_len)
{
    while (*path == '/')
        path++;
    if (*path == '\0')
        return EINVAL;

    size_t depth = 0;
    stele_node_t *dir = t->root;
    const char *p = path;
    for (;;) {
        const char *e = strchr(p, '/');
        size_t len = e ? (size_t)(e - p) : strlen(p);
        if (len == 0)
            return EINVAL;
        depth++;
        if (len > t->lim.name || len > STELE_NAME_MAX)
            return ENAMETOOLONG;
        if (depth > t->lim.depth)
            return ENAMETOOLONG;
        if (!stele_name_valid_obj(p, len))
            return EINVAL;
        if (!e) {
            *parent = dir;
            *leaf = p;
            *leaf_len = len;
            return 0;
        }
        stele_node_t *c = stele_node_child(dir, p, len);
        if (!c)
            return ENOENT;
        if (!c->is_dir)
            return ENOTDIR;
        dir = c;
        p = e + 1;
        while (*p == '/')
            p++;
        if (*p == '\0')
            return EINVAL;
    }
}

static void fire(stele_tree_t *t, const stele_event_t *ev)
{
    if (t->ehook)
        t->ehook(t->ectx, t, ev);
}

static int journal_rec(stele_tree_t *t, const stele_jrec_t *rec, uint64_t *seq)
{
    *seq = t->last_seq;
    if (!t->jhook)
        return 0;
    int rc = t->jhook(t->jctx, t, rec, seq);
    if (rc == 0 && *seq > t->last_seq)
        t->last_seq = *seq;
    return rc;
}

static int create_node(stele_tree_t *t, const char *path, int is_dir, uint32_t mode,
                       uint32_t uid, uint32_t gid, unsigned flags, int replay,
                       stele_wakelist_t *wake, stele_node_t **out)
{
    stele_node_t *parent;
    const char *leaf;
    size_t leaf_len;
    int rc = resolve_parent(t, path, &parent, &leaf, &leaf_len);
    if (rc)
        return rc;

    stele_node_t *ex = stele_node_child(parent, leaf, leaf_len);
    if (ex) {
        if (is_dir)
            return EEXIST;
        if (ex->is_dir)
            return EISDIR;
        if (flags & STELE_CREATE_EXCL)
            return EEXIST;
        if (out)
            *out = ex;
        return 0;
    }
    if (is_dir ? t->ndirs >= t->lim.objects : t->nobjects >= t->lim.objects)
        return ENOSPC;

    stele_node_t *n = node_new(leaf, leaf_len, is_dir);
    if (!n)
        return ENOMEM;
    n->mode = mode;
    n->uid = uid;
    n->gid = gid;
    n->nopersist = (!is_dir && (flags & STELE_CREATE_NOPERSIST)) ? 1u : 0u;

    if (!replay && t->jhook && (is_dir || !n->nopersist)) {
        /* The path is rebuilt from the parent so it is normalised. */
        stele_jrec_t rec;
        memset(&rec, 0, sizeof rec);
        rec.type = is_dir ? STELE_R_DIR_CREATE : STELE_R_OBJ_CREATE;
        size_t plen = stele_node_path(parent, NULL, 0);
        char *pp = stele_alloc(plen + leaf_len + 2);
        if (!pp) {
            node_free(n);
            return ENOMEM;
        }
        size_t off = 0;
        if (parent != t->root) {
            stele_node_path(parent, pp, plen + 1);
            off = plen;
            pp[off++] = '/';
        }
        memcpy(pp + off, leaf, leaf_len);
        pp[off + leaf_len] = '\0';
        rec.path = pp;
        rec.mode = mode;
        rec.uid = uid;
        rec.gid = gid;
        uint64_t seq;
        rc = journal_rec(t, &rec, &seq);
        stele_free(pp);
        if (rc) {
            node_free(n);
            return rc;
        }
    }

    rc = child_add(parent, n);
    if (rc) {
        node_free(n);
        return rc;
    }
    n->mtime_ns = stele_tree_now(t);
    n->last_seq = t->last_seq;
    if (is_dir)
        t->ndirs++;
    else
        t->nobjects++;

    if (!replay) {
        stele_event_t ev;
        memset(&ev, 0, sizeof ev);
        ev.kind = is_dir ? STELE_EV_MKDIR : STELE_EV_CREATE;
        ev.node = n;
        ev.dir = parent;
        ev.wake = wake;
        fire(t, &ev);
    }
    if (out)
        *out = n;
    return 0;
}

int stele_tree_mkdir(stele_tree_t *t, const char *path, uint32_t mode, uint32_t uid,
                     uint32_t gid, stele_wakelist_t *wake, stele_node_t **out)
{
    return create_node(t, path, 1, mode, uid, gid, 0, 0, wake, out);
}

int stele_tree_create(stele_tree_t *t, const char *path, uint32_t mode, uint32_t uid,
                      uint32_t gid, unsigned flags, stele_wakelist_t *wake,
                      stele_node_t **out)
{
    return create_node(t, path, 0, mode, uid, gid, flags, 0, wake, out);
}

static int remove_node(stele_tree_t *t, stele_node_t *n, int replay,
                       stele_wakelist_t *wake)
{
    stele_node_t *dir = n->parent;
    if (!replay && t->jhook && (n->is_dir || !n->nopersist)) {
        stele_jrec_t rec;
        memset(&rec, 0, sizeof rec);
        rec.type = n->is_dir ? STELE_R_DIR_DELETE : STELE_R_OBJ_DELETE;
        rec.path = node_path_dup(n);
        if (!rec.path)
            return ENOMEM;
        uint64_t seq;
        int rc = journal_rec(t, &rec, &seq);
        stele_free(rec.path);
        if (rc)
            return rc;
    }
    child_remove(n);
    n->deleted = 1;
    if (n->is_dir) {
        t->ndirs--;
    } else {
        t->nobjects--;
        t->mem_used -= n->data_bytes;
    }
    if (!replay) {
        stele_event_t ev;
        memset(&ev, 0, sizeof ev);
        ev.kind = n->is_dir ? STELE_EV_RMDIR : STELE_EV_UNLINK;
        ev.node = n;
        ev.dir = dir;
        ev.v0 = ev.v1 = n->version;
        ev.wake = wake;
        fire(t, &ev);
    }
    n->parent = NULL;
    if (n->nsubs == 0)
        node_free(n);
    return 0;
}

int stele_tree_unlink(stele_tree_t *t, const char *path, stele_wakelist_t *wake)
{
    stele_node_t *n = stele_tree_lookup(t, path);
    if (!n)
        return ENOENT;
    if (n->is_dir)
        return n == t->root ? EBUSY : EISDIR;
    return remove_node(t, n, 0, wake);
}

int stele_tree_rmdir(stele_tree_t *t, const char *path, stele_wakelist_t *wake)
{
    stele_node_t *n = stele_tree_lookup(t, path);
    if (!n)
        return ENOENT;
    if (!n->is_dir)
        return ENOTDIR;
    if (n == t->root)
        return EBUSY;
    if (n->nchildren)
        return ENOTEMPTY;
    return remove_node(t, n, 0, wake);
}

/* ---- apply ------------------------------------------------------------ */

static int find_attr(const stele_attr_t *a, size_t n, const char *name)
{
    for (size_t i = 0; i < n; i++)
        if (strcmp(a[i].name, name) == 0)
            return (int)i;
    return -1;
}

static int copy_attr(stele_attr_t *d, const stele_attr_t *s)
{
    *d = *s;
    d->name = stele_strndup(s->name, strlen(s->name));
    d->value = stele_strndup(s->value, s->vlen);
    if (!d->name || !d->value) {
        stele_free(d->name);
        stele_free(d->value);
        d->name = d->value = NULL;
        return ENOMEM;
    }
    return 0;
}

static int set_value(stele_attr_t *a, const char *v, size_t n)
{
    char *nv = stele_strndup(v, n);
    if (!nv)
        return ENOMEM;
    stele_free(a->value);
    a->value = nv;
    a->vlen = n;
    return 0;
}

static int jop(stele_wbatch_t *jb, int kind, const char *name, const char *enc,
               const char *val, size_t vlen)
{
    return stele_wbatch_add(jb, kind, name, strlen(name), enc, enc ? strlen(enc) : 0,
                            val, vlen, 0, 0);
}

static int apply_core(stele_tree_t *t, stele_node_t *obj, const stele_wbatch_t *b,
                      stele_ocb_t *writer, stele_wakelist_t *wake, int replay,
                      uint64_t rtime)
{
    if (obj->is_dir)
        return EISDIR;
    if (obj->deleted)
        return ENOENT;
    if (b->has_obj && strcmp(b->obj_name, obj->name) != 0)
        return EINVAL;
    if (b->bytes > t->lim.write)
        return EFBIG;

    unsigned n_after = obj->nopersist;
    if (b->has_obj) {
        if (b->oqset & STELE_Q_N)
            n_after = 1;
        if (b->oqclr & STELE_Q_N)
            n_after = 0;
    }

    int rc = 0;
    size_t nwork = 0;
    stele_attr_t *work = stele_calloc((obj->nattrs + b->n + 1) * sizeof *work);
    const char **touched = stele_calloc((b->n + 1) * sizeof *touched);
    stele_attrchg_t *chg = stele_calloc((b->n + 1) * sizeof *chg);
    stele_wbatch_t jb, ib;
    stele_wbatch_init(&jb);
    stele_wbatch_init(&ib);
    stele_sbuf_t sb;
    stele_sbuf_init(&sb);
    size_t ntouched = 0, nchg = 0;
    if (!work || !touched || !chg) {
        rc = ENOMEM;
        goto out;
    }
    for (size_t i = 0; i < obj->nattrs; i++) {
        rc = copy_attr(&work[nwork], &obj->attrs[i]);
        if (rc)
            goto out;
        nwork++;
    }

    for (size_t k = 0; k < b->n; k++) {
        const stele_op_t *op = &b->ops[k];
        int idx = find_attr(work, nwork, op->name);
        int seen = 0;
        for (size_t j = 0; j < ntouched; j++)
            if (strcmp(touched[j], op->name) == 0)
                seen = 1;
        if (!seen)
            touched[ntouched++] = op->name;
        if (strlen(op->name) > t->lim.name) {
            rc = ENAMETOOLONG;
            goto out;
        }

        if (op->kind == STELE_OP_DEL) {
            if (idx >= 0) {
                int was_p = !(work[idx].qual & STELE_Q_N);
                stele_free(work[idx].name);
                stele_free(work[idx].value);
                memmove(&work[idx], &work[idx + 1], (nwork - (size_t)idx - 1) * sizeof *work);
                nwork--;
                if (was_p && (rc = jop(&jb, STELE_OP_DEL, op->name, NULL, NULL, 0)))
                    goto out;
            }
            continue;
        }

        const char *newval = op->val;
        size_t newlen = op->vlen;
        if (op->kind == STELE_OP_ITEM_ADD || op->kind == STELE_OP_ITEM_DEL) {
            int changed;
            stele_sbuf_free(&sb);
            rc = stele_item_apply(op->kind, idx >= 0 ? work[idx].value : "",
                                  idx >= 0 ? work[idx].vlen : 0, op->val, op->vlen, &sb,
                                  &changed);
            if (rc)
                goto out;
            if (idx < 0 && op->kind == STELE_OP_ITEM_DEL)
                continue;
            newval = sb.p ? sb.p : "";
            newlen = sb.len;
        }
        if (newlen > t->lim.value) {
            rc = EFBIG;
            goto out;
        }

        int was_p = 0;
        if (idx < 0) {
            if (nwork >= t->lim.attrs) {
                rc = ENOSPC;
                goto out;
            }
            idx = (int)nwork++;
            memset(&work[idx], 0, sizeof work[idx]);
            work[idx].name = stele_strndup(op->name, strlen(op->name));
            work[idx].value = stele_strndup("", 0);
            if (!work[idx].name || !work[idx].value) {
                rc = ENOMEM;
                goto out;
            }
            strcpy(work[idx].enc, op->enc);
        } else {
            was_p = !(work[idx].qual & STELE_Q_N);
            if (op->kind == STELE_OP_SET)
                strcpy(work[idx].enc, op->enc);
        }
        if ((rc = set_value(&work[idx], newval, newlen)))
            goto out;
        if (op->qset & STELE_Q_N)
            work[idx].qual |= STELE_Q_N;
        if (op->qclr & STELE_Q_N)
            work[idx].qual &= ~STELE_Q_N;
        if (op->kind != STELE_OP_SET)
            work[idx].qual |= STELE_Q_I;
        int now_p = !(work[idx].qual & STELE_Q_N);

        if (now_p) {
            if (op->kind != STELE_OP_SET && was_p)
                rc = jop(&jb, op->kind, op->name, NULL, op->val, op->vlen);
            else
                rc = jop(&jb, STELE_OP_SET, op->name, work[idx].enc, work[idx].value,
                         work[idx].vlen);
        } else if (was_p) {
            rc = jop(&jb, STELE_OP_DEL, op->name, NULL, NULL, 0);
        }
        if (rc)
            goto out;
    }

    uint64_t abytes = 0;
    for (size_t i = 0; i < nwork; i++)
        abytes += attr_bytes(&work[i]);
    if (abytes + header_bytes(obj->name, n_after) > t->lim.object) {
        rc = EFBIG;
        goto out;
    }
    if (abytes > obj->data_bytes && t->mem_used + (abytes - obj->data_bytes) > t->lim.mem) {
        rc = ENOSPC;
        goto out;
    }

    for (size_t j = 0; j < ntouched; j++) {
        int idx = find_attr(work, nwork, touched[j]);
        if (idx >= 0) {
            chg[nchg].name = work[idx].name;
            chg[nchg].enc = work[idx].enc;
            chg[nchg].value = work[idx].value;
            chg[nchg].vlen = work[idx].vlen;
            chg[nchg].qual = work[idx].qual;
            nchg++;
        } else if (find_attr(obj->attrs, obj->nattrs, touched[j]) >= 0) {
            chg[nchg].name = touched[j];
            chg[nchg].enc = "";
            chg[nchg].value = "";
            chg[nchg].deleted = 1;
            nchg++;
        }
    }
    if (nchg == 0 && n_after == obj->nopersist) {
        rc = 0;
        goto out;   /* nothing changed: no version bump, no events */
    }

    uint64_t seq = t->last_seq;
    if (!replay && t->jhook) {
        int was_p = !obj->nopersist, will_p = !n_after;
        stele_jrec_t rec;
        memset(&rec, 0, sizeof rec);
        int need = 0;
        if (was_p && will_p && jb.n) {
            rec.type = STELE_R_WRITE;
            rec.batch = jb;
            need = 1;
        } else if (was_p && !will_p) {
            rec.type = STELE_R_OBJ_NOPERSIST;
            need = 1;
        } else if (!was_p && will_p) {
            for (size_t i = 0; i < nwork && !rc; i++)
                if (!(work[i].qual & STELE_Q_N))
                    rc = jop(&ib, STELE_OP_SET, work[i].name, work[i].enc, work[i].value,
                             work[i].vlen);
            if (rc)
                goto out;
            rec.type = STELE_R_OBJ_IMAGE;
            rec.batch = ib;
            rec.mode = obj->mode;
            rec.uid = obj->uid;
            rec.gid = obj->gid;
            need = 1;
        }
        if (need) {
            rec.path = node_path_dup(obj);
            if (!rec.path) {
                rc = ENOMEM;
                goto out;
            }
            rc = journal_rec(t, &rec, &seq);
            stele_free(rec.path);
            if (rc)
                goto out;
        }
    } else if (replay) {
        seq = t->last_seq;
    }

    /* Commit: from here on nothing can fail. */
    uint64_t v0 = obj->version;
    for (size_t j = 0; j < ntouched; j++) {
        int idx = find_attr(work, nwork, touched[j]);
        if (idx >= 0)
            work[idx].last_seq = seq;
    }
    attrs_free(obj->attrs, obj->nattrs);
    obj->attrs = work;
    obj->nattrs = nwork;
    obj->cattrs = obj->nattrs + b->n + 1;
    work = NULL;
    t->mem_used = t->mem_used - obj->data_bytes + abytes;
    obj->data_bytes = abytes;
    obj->nopersist = n_after;
    obj->version++;
    obj->last_seq = seq;
    obj->mtime_ns = replay ? rtime : stele_tree_now(t);

    if (!replay) {
        stele_event_t ev;
        memset(&ev, 0, sizeof ev);
        ev.kind = STELE_EV_WRITE;
        ev.node = obj;
        ev.dir = obj->parent;
        ev.chg = chg;
        ev.nchg = nchg;
        ev.writer = writer;
        ev.v0 = v0;
        ev.v1 = obj->version;
        ev.wake = wake;
        fire(t, &ev);
    }

out:
    if (work)
        attrs_free(work, nwork);
    stele_free(touched);
    stele_free(chg);
    stele_wbatch_free(&jb);
    stele_wbatch_free(&ib);
    stele_sbuf_free(&sb);
    return rc;
}

int stele_apply(stele_tree_t *t, stele_node_t *obj, const stele_wbatch_t *b,
                stele_ocb_t *writer, stele_wakelist_t *wake)
{
    return apply_core(t, obj, b, writer, wake, 0, 0);
}

static int truncate_core(stele_tree_t *t, stele_node_t *obj, stele_ocb_t *writer,
                         stele_wakelist_t *wake, int replay, uint64_t rtime)
{
    if (obj->is_dir)
        return EISDIR;
    if (obj->deleted)
        return ENOENT;
    if (!replay && t->jhook && !obj->nopersist) {
        stele_jrec_t rec;
        memset(&rec, 0, sizeof rec);
        rec.type = STELE_R_TRUNCATE;
        rec.path = node_path_dup(obj);
        if (!rec.path)
            return ENOMEM;
        uint64_t seq;
        int rc = journal_rec(t, &rec, &seq);
        stele_free(rec.path);
        if (rc)
            return rc;
    }
    uint64_t v0 = obj->version;
    attrs_free(obj->attrs, obj->nattrs);
    obj->attrs = NULL;
    obj->nattrs = obj->cattrs = 0;
    t->mem_used -= obj->data_bytes;
    obj->data_bytes = 0;
    obj->version++;
    obj->last_seq = t->last_seq;
    obj->mtime_ns = replay ? rtime : stele_tree_now(t);
    if (!replay) {
        stele_event_t ev;
        memset(&ev, 0, sizeof ev);
        ev.kind = STELE_EV_TRUNCATE;
        ev.node = obj;
        ev.dir = obj->parent;
        ev.writer = writer;
        ev.v0 = v0;
        ev.v1 = obj->version;
        ev.wake = wake;
        fire(t, &ev);
    }
    return 0;
}

int stele_truncate(stele_tree_t *t, stele_node_t *obj, stele_ocb_t *writer,
                   stele_wakelist_t *wake)
{
    return truncate_core(t, obj, writer, wake, 0, 0);
}

int stele_tree_set_nopersist(stele_tree_t *t, stele_node_t *obj, int nopersist,
                             stele_ocb_t *writer, stele_wakelist_t *wake)
{
    stele_wbatch_t b;
    stele_wbatch_init(&b);
    b.has_obj = 1;
    b.obj_name = stele_strndup(obj->name, strlen(obj->name));
    if (!b.obj_name)
        return ENOMEM;
    if (nopersist)
        b.oqset = STELE_Q_N;
    else
        b.oqclr = STELE_Q_N;
    int rc = apply_core(t, obj, &b, writer, wake, 0, 0);
    stele_wbatch_free(&b);
    return rc;
}

/* ---- replay ----------------------------------------------------------- */

int stele_tree_replay(stele_tree_t *t, const stele_jrec_t *r, uint64_t seq,
                      uint64_t time_ns)
{
    stele_node_t *n;
    int rc;
    t->last_seq = seq;
    switch (r->type) {
    case STELE_R_DIR_CREATE:
        rc = create_node(t, r->path, 1, r->mode, r->uid, r->gid, 0, 1, NULL, &n);
        if (!rc)
            n->mtime_ns = time_ns;
        return rc;
    case STELE_R_OBJ_CREATE:
        rc = create_node(t, r->path, 0, r->mode, r->uid, r->gid, STELE_CREATE_EXCL, 1,
                         NULL, &n);
        if (!rc)
            n->mtime_ns = time_ns;
        return rc;
    case STELE_R_OBJ_DELETE:
        n = stele_tree_lookup(t, r->path);
        if (!n || n == t->root)
            return ENOENT;
        if (n->is_dir)
            return EISDIR;
        return remove_node(t, n, 1, NULL);
    case STELE_R_DIR_DELETE:
        n = stele_tree_lookup(t, r->path);
        if (!n || n == t->root)
            return ENOENT;
        if (!n->is_dir)
            return ENOTDIR;
        if (n->nchildren)
            return ENOTEMPTY;
        return remove_node(t, n, 1, NULL);
    case STELE_R_WRITE:
        n = stele_tree_lookup(t, r->path);
        if (!n || n->is_dir)
            return ENOENT;
        return apply_core(t, n, &r->batch, NULL, NULL, 1, time_ns);
    case STELE_R_TRUNCATE:
        n = stele_tree_lookup(t, r->path);
        if (!n || n->is_dir)
            return ENOENT;
        return truncate_core(t, n, NULL, NULL, 1, time_ns);
    case STELE_R_OBJ_NOPERSIST:
        n = stele_tree_lookup(t, r->path);
        if (!n || n->is_dir)
            return ENOENT;
        return remove_node(t, n, 1, NULL);
    case STELE_R_OBJ_IMAGE:
        n = stele_tree_lookup(t, r->path);
        if (n) {
            if (n->is_dir)
                return EISDIR;
            rc = truncate_core(t, n, NULL, NULL, 1, time_ns);
            if (rc)
                return rc;
        } else {
            rc = create_node(t, r->path, 0, r->mode, r->uid, r->gid, STELE_CREATE_EXCL,
                             1, NULL, &n);
            if (rc)
                return rc;
        }
        n->mode = r->mode;
        n->uid = r->uid;
        n->gid = r->gid;
        n->nopersist = 0;
        rc = apply_core(t, n, &r->batch, NULL, NULL, 1, time_ns);
        n->mtime_ns = time_ns;
        return rc;
    default:
        return EINVAL;
    }
}
