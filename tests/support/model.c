/* SPDX-License-Identifier: Apache-2.0 */
#define _POSIX_C_SOURCE 200809L
#include "model.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "helpers.h"
#include "stele/tree.h"

uint64_t rng_next(uint64_t *s)
{
    uint64_t x = *s ? *s : 0x9E3779B97F4A7C15ull;
    x ^= x << 13;
    x ^= x >> 7;
    x ^= x << 17;
    return *s = x;
}

#define MAXN 64
#define MAXA 10

typedef struct mattr {
    char name[32], enc[17], val[256];
    int nopers;
} mattr_t;

typedef struct mnode {
    char path[96];
    int is_dir, nopersist, na;
    unsigned mode, uid, gid;
    mattr_t a[MAXA];
} mnode_t;

typedef struct model {
    int n;
    mnode_t node[MAXN];
} model_t;

struct wl {
    uint64_t rng;
    model_t m;
    char **proj;
    int nproj, cproj;
    char *maybe;
};

static mnode_t *mfind(model_t *m, const char *path)
{
    for (int i = 0; i < m->n; i++)
        if (strcmp(m->node[i].path, path) == 0)
            return &m->node[i];
    return NULL;
}

static void mremove(model_t *m, mnode_t *n)
{
    *n = m->node[--m->n];
}

static mattr_t *afind(mnode_t *n, const char *name)
{
    for (int i = 0; i < n->na; i++)
        if (strcmp(n->a[i].name, name) == 0)
            return &n->a[i];
    return NULL;
}

static void adel(mnode_t *n, const char *name)
{
    mattr_t *a = afind(n, name);
    if (a)
        *a = n->a[--n->na];
}

static int cmp_str(const void *a, const void *b)
{
    return strcmp(*(char *const *)a, *(char *const *)b);
}

static char *join_sorted(char **lines, int n)
{
    size_t total = 1;
    qsort(lines, (size_t)n, sizeof *lines, cmp_str);
    for (int i = 0; i < n; i++)
        total += strlen(lines[i]);
    char *out = malloc(total);
    out[0] = '\0';
    for (int i = 0; i < n; i++) {
        strcat(out, lines[i]);
        free(lines[i]);
    }
    free(lines);
    return out;
}

static char *line_fmt(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
#include <stdarg.h>
static char *line_fmt(const char *fmt, ...)
{
    char buf[1024];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    return strdup(buf);
}

/* Persistent projection of the model. */
static char *mdump(const model_t *m)
{
    char **lines = malloc(sizeof *lines * (size_t)(MAXN * (MAXA + 1)));
    int n = 0;
    for (int i = 0; i < m->n; i++) {
        const mnode_t *x = &m->node[i];
        if (x->is_dir) {
            lines[n++] = line_fmt("D %s %o %u %u\n", x->path, x->mode, x->uid, x->gid);
        } else if (!x->nopersist) {
            lines[n++] = line_fmt("O %s %o %u %u\n", x->path, x->mode, x->uid, x->gid);
            for (int k = 0; k < x->na; k++)
                if (!x->a[k].nopers)
                    lines[n++] = line_fmt("A %s %s [%s] %s\n", x->path, x->a[k].name,
                                          x->a[k].enc, x->a[k].val);
        }
    }
    return join_sorted(lines, n);
}

static void walk(const stele_node_t *d, char ***lines, int *n, int *cap, int *bad)
{
    char path[1024];
    for (const stele_node_t *c = d->first_child; c; c = c->next) {
        stele_node_path(c, path, sizeof path);
        if (*n + 2 + (int)c->nattrs >= *cap) {
            *cap = *cap * 2 + (int)c->nattrs + 8;
            *lines = realloc(*lines, sizeof **lines * (size_t)*cap);
        }
        if (c->is_dir) {
            (*lines)[(*n)++] = line_fmt("D %s %o %u %u\n", path, c->mode, c->uid, c->gid);
            walk(c, lines, n, cap, bad);
        } else {
            if (c->nopersist)
                *bad = 1;
            (*lines)[(*n)++] = line_fmt("O %s %o %u %u\n", path, c->mode, c->uid, c->gid);
            for (size_t k = 0; k < c->nattrs; k++) {
                if (c->attrs[k].qual & STELE_Q_N)
                    *bad = 1;
                (*lines)[(*n)++] = line_fmt("A %s %s [%s] %s\n", path, c->attrs[k].name,
                                            c->attrs[k].enc, c->attrs[k].value);
            }
        }
    }
}

char *tree_dump(const stele_tree_t *t)
{
    int n = 0, cap = 64, bad = 0;
    char **lines = malloc(sizeof *lines * (size_t)cap);
    walk(t->root, &lines, &n, &cap, &bad);
    char *s = join_sorted(lines, n);
    if (!bad)
        return s;
    char *r = malloc(strlen(s) + 16);
    strcpy(r, "!NONPERSISTENT\n");
    strcat(r, s);
    free(s);
    return r;
}

/* ---- workload ---------------------------------------------------------------- */

static const char *const DIRS[] = {"d1", "d2", "d1/s", "d2/t"};
static const char *const OBJS[] = {"o0", "o1", "o2", "d1/o3", "d1/o4", "d2/o5", "d1/s/o6",
                                   "d2/t/o7", "o8", "d2/o9"};
static const char *const ANAMES[] = {"a", "b", "c", "temp_c", "lvl", "name"};
static const char *const ENCS[] = {"", "n", "json", "c"};
static const char *const ITEMS[] = {"x", "y", "z", "w"};

static const char *pick(uint64_t *r, const char *const *v, size_t n)
{
    return v[rng_next(r) % n];
}

static void rand_val(uint64_t *r, char *out, size_t cap)
{
    size_t n = rng_next(r) % 40 == 0 ? 120 : rng_next(r) % 12;
    if (n >= cap)
        n = cap - 1;
    for (size_t i = 0; i < n; i++)
        out[i] = (char)("abcdefghij0123456789"[rng_next(r) % 20]);
    out[n] = '\0';
}

static const char *leaf(const char *p)
{
    const char *s = strrchr(p, '/');
    return s ? s + 1 : p;
}

static void parent_path(const char *p, char *out, size_t cap)
{
    const char *s = strrchr(p, '/');
    size_t n = s ? (size_t)(s - p) : 0;
    if (n >= cap)
        n = cap - 1;
    memcpy(out, p, n);
    out[n] = '\0';
}

static int has_children(model_t *m, const char *dir)
{
    size_t n = strlen(dir);
    for (int i = 0; i < m->n; i++)
        if (strncmp(m->node[i].path, dir, n) == 0 && m->node[i].path[n] == '/')
            return 1;
    return 0;
}

static void model_set(mnode_t *o, const char *name, const char *enc, const char *val,
                      int qn, int qclr)
{
    mattr_t *a = afind(o, name);
    if (!a) {
        a = &o->a[o->na++];
        memset(a, 0, sizeof *a);
        snprintf(a->name, sizeof a->name, "%s", name);
        a->nopers = qn;
    } else if (qn) {
        a->nopers = 1;
    } else if (qclr) {
        a->nopers = 0;
    }
    snprintf(a->enc, sizeof a->enc, "%s", enc);
    snprintf(a->val, sizeof a->val, "%s", val);
}

static void model_item(mnode_t *o, int add, const char *item)
{
    mattr_t *a = afind(o, "tags");
    char want[16];
    snprintf(want, sizeof want, "%s,", item);
    if (!a) {
        if (!add)
            return;
        a = &o->a[o->na++];
        memset(a, 0, sizeof *a);
        snprintf(a->name, sizeof a->name, "tags");
    }
    /* split the value into items and rebuild */
    char out[256] = "";
    int found = 0;
    for (const char *p = a->val; *p;) {
        const char *e = strchr(p, ',');
        size_t len = (size_t)(e - p) + 1;
        if (len == strlen(want) && memcmp(p, want, len) == 0) {
            found = 1;
            if (!add)
                goto next;
        }
        strncat(out, p, len);
    next:
        p += len;
    }
    if (add && !found)
        strcat(out, want);
    snprintf(a->val, sizeof a->val, "%s", out);
}

wl_t *wl_new(uint64_t seed)
{
    wl_t *w = calloc(1, sizeof *w);
    w->rng = seed;
    w->proj = malloc(sizeof *w->proj * 16);
    w->cproj = 16;
    w->proj[w->nproj++] = mdump(&w->m);
    return w;
}

void wl_free(wl_t *w)
{
    for (int i = 0; i < w->nproj; i++)
        free(w->proj[i]);
    free(w->proj);
    free(w->maybe);
    free(w);
}

int wl_acked(const wl_t *w)
{
    return w->nproj - 1;
}

const char *wl_proj(const wl_t *w, int i)
{
    return w->proj[i];
}

const char *wl_maybe(const wl_t *w)
{
    return w->maybe;
}

static void commit(wl_t *w, const model_t *m2)
{
    w->m = *m2;
    if (w->nproj == w->cproj) {
        w->cproj *= 2;
        w->proj = realloc(w->proj, sizeof *w->proj * (size_t)w->cproj);
    }
    w->proj[w->nproj++] = mdump(&w->m);
    free(w->maybe);
    w->maybe = NULL;
}

int wl_step(wl_t *w, stele_tree_t *t)
{
    uint64_t *r = &w->rng;
    model_t *m2 = malloc(sizeof *m2);
    *m2 = w->m;
    int rc = 0, kind = (int)(rng_next(r) % 100);
    unsigned mode = 0600 + (unsigned)(rng_next(r) % 4) * 8, uid = 1000 + (unsigned)(rng_next(r) % 3), gid = 100;

    if (kind < 10) {                                              /* mkdir */
        const char *d = pick(r, DIRS, 4);
        char par[96];
        parent_path(d, par, sizeof par);
        if (!mfind(m2, d) && (!par[0] || mfind(m2, par))) {
            rc = stele_tree_mkdir(t, d, mode, uid, gid, NULL, NULL);
            mnode_t *n = &m2->node[m2->n++];
            memset(n, 0, sizeof *n);
            snprintf(n->path, sizeof n->path, "%s", d);
            n->is_dir = 1;
            n->mode = mode;
            n->uid = uid;
            n->gid = gid;
        } else {
            goto none;
        }
    } else if (kind < 14) {                                       /* rmdir */
        const char *d = pick(r, DIRS, 4);
        mnode_t *n = mfind(m2, d);
        if (n && !has_children(m2, d)) {
            rc = stele_tree_rmdir(t, d, NULL);
            mremove(m2, n);
        } else {
            goto none;
        }
    } else if (kind < 26) {                                       /* create */
        const char *o = pick(r, OBJS, 10);
        char par[96];
        parent_path(o, par, sizeof par);
        if (!mfind(m2, o) && (!par[0] || mfind(m2, par))) {
            int np = rng_next(r) % 7 == 0;
            rc = stele_tree_create(t, o, mode, uid, gid,
                                   STELE_CREATE_EXCL | (np ? STELE_CREATE_NOPERSIST : 0),
                                   NULL, NULL);
            mnode_t *n = &m2->node[m2->n++];
            memset(n, 0, sizeof *n);
            snprintf(n->path, sizeof n->path, "%s", o);
            n->nopersist = np;
            n->mode = mode;
            n->uid = uid;
            n->gid = gid;
        } else {
            goto none;
        }
    } else if (kind < 33) {                                       /* unlink */
        const char *o = pick(r, OBJS, 10);
        mnode_t *n = mfind(m2, o);
        if (n && !n->is_dir) {
            rc = stele_tree_unlink(t, o, NULL);
            mremove(m2, n);
        } else {
            goto none;
        }
    } else if (kind < 38) {                                       /* truncate */
        const char *o = pick(r, OBJS, 10);
        mnode_t *n = mfind(m2, o);
        if (n && !n->is_dir) {
            rc = stele_truncate(t, stele_tree_lookup(t, o), NULL, NULL);
            n->na = 0;
        } else {
            goto none;
        }
    } else if (kind < 43) {                                       /* object qualifier */
        const char *o = pick(r, OBJS, 10);
        mnode_t *n = mfind(m2, o);
        if (n && !n->is_dir) {
            int np = rng_next(r) % 2;
            char text[128];
            snprintf(text, sizeof text, "[%sn]@%s\n", np ? "" : "-", leaf(o));
            rc = th_write(t, stele_tree_lookup(t, o), text);
            n->nopersist = np;
        } else {
            goto none;
        }
    } else {                                                      /* write */
        const char *o = pick(r, OBJS, 10);
        mnode_t *n = mfind(m2, o);
        if (!n || n->is_dir)
            goto none;
        char text[2048] = "";
        int lines = 1 + (int)(rng_next(r) % 4);
        for (int i = 0; i < lines; i++) {
            char line[512], val[256];
            int k = (int)(rng_next(r) % 100);
            const char *name = pick(r, ANAMES, 6);
            if (k < 60) {                                         /* set */
                const char *enc = pick(r, ENCS, 4);
                int q = (int)(rng_next(r) % 10);   /* 0: [n], 1: [-n] */
                rand_val(r, val, sizeof val);
                snprintf(line, sizeof line, "%s%s:%s:%s\n", q == 0 ? "[n]" : q == 1 ? "[-n]" : "",
                         name, enc, val);
                model_set(n, name, enc, val, q == 0, q == 1);
            } else if (k < 75) {                                  /* delete */
                snprintf(line, sizeof line, "-%s\n", name);
                adel(n, name);
            } else if (k < 85) {                                  /* replace the item set */
                snprintf(val, sizeof val, "%s,%s,", pick(r, ITEMS, 4), "q");
                snprintf(line, sizeof line, "tags::%s\n", val);
                model_set(n, "tags", "", val, 0, 0);
            } else {                                              /* item add / remove */
                int add = rng_next(r) % 3 != 0;
                const char *item = pick(r, ITEMS, 4);
                snprintf(line, sizeof line, "[%si]tags::%s,\n", add ? "" : "-", item);
                model_item(n, add, item);
            }
            strcat(text, line);
        }
        if (n->na > MAXA - 2) {
            free(m2);
            return wl_step(w, t);   /* keep the model arrays within bounds */
        }
        rc = th_write(t, stele_tree_lookup(t, o), text);
    }
    if (rc == 0) {
        commit(w, m2);
    } else {
        free(w->maybe);
        w->maybe = mdump(m2);
    }
    free(m2);
    return rc;
none:
    free(m2);
    return wl_step(w, t);
}
