/* SPDX-License-Identifier: Apache-2.0 */
/* Object tree write path, open options and delta rendering. The input is an
 * op script: every op is one opcode byte followed by its operands. Paths come
 * from a small pool (so ops collide) or from raw bytes in the script. The
 * limits are small so that every ENOSPC, ENFILE, EFBIG and purge path is
 * reachable. Invariants: a failed call changes nothing visible, the full
 * rendering of every object parses back, the node counters match a walk,
 * the queued-byte counter matches the OCBs, and a read never exceeds its
 * buffer. */
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "stele/delta.h"
#include "stele/tree.h"

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size);

#define REQUIRE(c) do { if (!(c)) { fprintf(stderr, "fuzz_tree: %s (line %d)\n", #c, __LINE__); abort(); } } while (0)
#define NOCB 8

typedef struct script {
    const uint8_t *p;
    size_t n, pos;
} script_t;

static int more(const script_t *s) { return s->pos < s->n; }
static unsigned next(script_t *s) { return s->pos < s->n ? s->p[s->pos++] : 0; }

static const char *const pool[] = {
    "d", "d/e", "d/e/f", "g", "d/a", "d/b", "d/e/c", "g/h", "o", "d/e/f/z",
    "d/e/f/i/j/k/l/m/n/p/q/r/s/t/u/v/w", ".all", "d/.all", "x?y", "", "/d/a",
};
#define NPOOL (sizeof pool / sizeof pool[0])

static const char *const optpool[] = {
    "", "delta", "delta,reflect", "wait", "deltadir", "opens", "backlog=1", "nopersist",
    "delta,f=a>1", "f=-a", "delta,notify=1:x", "verbose=3", "delta,opens,backlog=2",
};
#define NOPT (sizeof optpool / sizeof optpool[0])

/* The decoded pick is copied: the script bytes are not NUL terminated. */
static const char *pick_path(script_t *s, char *buf, size_t cap)
{
    unsigned b = next(s);
    if (b < NPOOL)
        return pool[b];
    {
        size_t n = next(s) % 48;
        size_t i;
        if (n >= cap)
            n = cap - 1;
        for (i = 0; i < n; i++)
            buf[i] = (char)next(s);
        buf[n] = '\0';
        return buf;
    }
}

static char *pick_text(script_t *s, size_t max)
{
    size_t n = next(s);
    size_t hi = next(s) & 3;
    char *t;

    n |= hi << 8;
    if (n > max)
        n = max;
    t = malloc(n + 1);
    if (!t)
        return NULL;
    for (size_t i = 0; i < n; i++)
        t[i] = (char)next(s);
    t[n] = '\0';
    return t;
}

typedef struct fz {
    stele_tree_t *t;
    stele_ocb_t *ocb[NOCB];
    uint64_t seq;
    int fail;          /* make the journal hook fail */
    uint64_t clock;
} fz_t;

static int jhook(void *ctx, stele_tree_t *t, const stele_jrec_t *rec, uint64_t *seq)
{
    fz_t *z = ctx;
    (void)t;
    (void)rec;
    if (z->fail)
        return z->fail;
    *seq = ++z->seq;
    return 0;
}

static uint64_t now(void *ctx)
{
    fz_t *z = ctx;
    return z->clock += 1000;
}

static char *render(const stele_node_t *n, size_t *len)
{
    size_t need = stele_render_full(n, NULL, 0);
    char *b = malloc(need + 1);
    if (!b)
        return NULL;
    REQUIRE(stele_render_full(n, b, need) == need);
    b[need] = '\0';
    *len = need;
    return b;
}

static void check_render(const stele_node_t *n)
{
    size_t len;
    char *b;
    stele_wbatch_t wb;

    if (n->is_dir || n->deleted)
        return;
    b = render(n, &len);
    if (!b)
        return;
    if (n->nopens_sub) {
        /* the read-only _opens line closes the rendering and is not writable */
        len--;
        while (len > 0 && b[len - 1] != '\n')
            len--;
        b[len] = '\0';
    }
    stele_wbatch_init(&wb);
    if (stele_parse_write(b, len, NULL, &wb) != 0) {
        fprintf(stderr, "fuzz_tree: object does not parse back: [%s]\n", b);
        abort();
    }
    stele_wbatch_free(&wb);
    free(b);
}

static void count(const stele_node_t *d, size_t *objs, size_t *dirs)
{
    for (const stele_node_t *c = d->first_child; c; c = c->next) {
        if (c->is_dir) {
            (*dirs)++;
            count(c, objs, dirs);
        } else {
            (*objs)++;
            check_render(c);
        }
    }
}

static void check_tree(fz_t *z)
{
    size_t objs = 0, dirs = 0, q = 0, n = 0;

    count(z->t->root, &objs, &dirs);
    REQUIRE(objs == z->t->nobjects);
    REQUIRE(dirs == z->t->ndirs);
    for (stele_ocb_t *o = z->t->ocbs; o; o = o->tree_next) {
        q += o->dq_bytes;
        n++;
    }
    REQUIRE(n == z->t->nocbs);
    REQUIRE(q == z->t->dq_total);
}

static void wake(stele_wakelist_t *wl)
{
    for (size_t i = 0; i < wl->n; i++)
        (void)stele_ocb_readable(wl->ocb[i]);
    wl->n = 0;
}

static void do_write(fz_t *z, script_t *s, stele_wakelist_t *wl)
{
    char pb[64];
    const char *path = pick_path(s, pb, sizeof pb);
    unsigned w = next(s) % NOCB;
    char *text = pick_text(s, 600);
    stele_node_t *n = stele_tree_lookup(z->t, path);
    stele_wbatch_t b;
    char *before = NULL;
    size_t blen = 0;

    if (!text)
        return;
    stele_wbatch_init(&b);
    if (n && !n->is_dir && stele_parse_write(text, strlen(text), NULL, &b) == 0) {
        int rc;
        if (z->fail)
            before = render(n, &blen);
        rc = stele_apply(z->t, n, &b, z->ocb[w], wl);
        if (rc && before) {
            size_t l2;
            char *after = render(n, &l2);
            REQUIRE(after && l2 == blen && memcmp(before, after, blen) == 0);
            free(after);
        }
        free(before);
    }
    stele_wbatch_free(&b);
    free(text);
    wake(wl);
}

static void do_open(fz_t *z, script_t *s, stele_wakelist_t *wl)
{
    char pb[64];
    const char *path = pick_path(s, pb, sizeof pb);
    unsigned slot = next(s) % NOCB, sel = next(s);
    char *raw = sel >= NOPT ? pick_text(s, 100) : NULL;
    stele_node_t *n = stele_tree_lookup(z->t, path);
    stele_open_opts_t o;

    if (n && !z->ocb[slot] && stele_parse_opts(raw ? raw : optpool[sel], &o) == 0) {
        stele_ocb_t *ocb = NULL;
        int rc = stele_ocb_open(z->t, n, &o, &ocb);
        if (rc == 0) {
            z->ocb[slot] = ocb;
            if (!n->is_dir) {
                unsigned a = next(s);
                stele_ocb_set_access(ocb, a & 1, (a >> 1) & 1, wl);
            }
        } else {
            stele_open_opts_free(&o);
        }
    }
    free(raw);
    wake(wl);
}

static void do_read(fz_t *z, script_t *s)
{
    unsigned slot = next(s) % NOCB;
    size_t cap = (size_t)next(s) * (1 + (next(s) & 15));
    stele_ocb_t *o = z->ocb[slot];
    char *buf;
    size_t len = 0;
    int rc;

    if (!o)
        return;
    buf = malloc(cap + 1);
    if (!buf)
        return;
    rc = stele_ocb_read(o, buf, cap, &len);
    REQUIRE(rc == 0 || rc == EMSGSIZE);
    REQUIRE(len <= cap);
    if (rc == 0 && len) {
        /* what a delta read returns is made of lines the parser accepts */
        stele_wbatch_t wb;
        stele_wbatch_init(&wb);
        (void)stele_parse_write(buf, len, NULL, &wb);
        stele_wbatch_free(&wb);
    }
    free(buf);
}

static void run(fz_t *z, script_t *s)
{
    stele_wakelist_t wl;
    unsigned ops = 0;

    stele_wakelist_init(&wl);
    while (more(s) && ops++ < 400) {
        /* a wake list is acted on before the next call, as the resource
         * manager does; a later close would leave dangling entries */
        wake(&wl);
        char pb[64];
        unsigned op = next(s) % 16;
        const char *path;
        size_t o0 = z->t->nobjects, d0 = z->t->ndirs;
        int rc;

        switch (op) {
        case 0:
            path = pick_path(s, pb, sizeof pb);
            rc = stele_tree_mkdir(z->t, path, 0755, 0, 0, &wl, NULL);
            REQUIRE(rc == 0 || z->t->ndirs == d0);
            break;
        case 1:
            path = pick_path(s, pb, sizeof pb);
            rc = stele_tree_rmdir(z->t, path, &wl);
            REQUIRE(rc == 0 || z->t->ndirs == d0);
            break;
        case 2: {
            unsigned f = next(s) & 3;
            path = pick_path(s, pb, sizeof pb);
            rc = stele_tree_create(z->t, path, 0644, 1, 2, f, &wl, NULL);
            REQUIRE(rc == 0 || z->t->nobjects == o0);
            break;
        }
        case 3:
            path = pick_path(s, pb, sizeof pb);
            rc = stele_tree_unlink(z->t, path, &wl);
            REQUIRE(rc == 0 || z->t->nobjects == o0);
            break;
        case 4: case 5: case 6:
            do_write(z, s, &wl);
            break;
        case 7: {
            stele_node_t *n;
            path = pick_path(s, pb, sizeof pb);
            n = stele_tree_lookup(z->t, path);
            if (n && !n->is_dir)
                (void)stele_truncate(z->t, n, z->ocb[next(s) % NOCB], &wl);
            break;
        }
        case 8: {
            stele_node_t *n;
            path = pick_path(s, pb, sizeof pb);
            n = stele_tree_lookup(z->t, path);
            if (n && !n->is_dir)
                (void)stele_tree_set_nopersist(z->t, n, (int)(next(s) & 1), NULL, &wl);
            break;
        }
        case 9: case 10:
            do_open(z, s, &wl);
            break;
        case 11: case 12: case 13:
            do_read(z, s);
            break;
        case 14: {
            unsigned slot = next(s) % NOCB;
            if (z->ocb[slot]) {
                if (next(s) & 1)
                    stele_ocb_close_w(z->ocb[slot], &wl);
                else
                    stele_ocb_close(z->ocb[slot]);
                z->ocb[slot] = NULL;
            }
            wake(&wl);
            break;
        }
        default: {
            unsigned f = next(s);
            z->fail = (f & 1) ? EIO : 0;
            z->clock += (f >> 1) * 1000ull;
            check_tree(z);
            break;
        }
        }
    }
    check_tree(z);
    stele_wakelist_free(&wl);
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    fz_t z;
    stele_limits_t lim;
    script_t s = {data, size, 0};

    memset(&z, 0, sizeof z);
    stele_limits_default(&lim);
    lim.objects = 12;
    lim.depth = 6;
    lim.attrs = 6;
    lim.value = 64;
    lim.write = 512;
    lim.object = 384;
    lim.mem = 16 * 1024;
    lim.backlog_kb = 1;
    lim.backlog_max_kb = 4;
    lim.backlog_total = 3 * 1024;
    lim.opens = 3;
    lim.ocbs = 6;
    z.t = stele_tree_new(&lim);
    if (!z.t)
        return 0;
    z.clock = 1000000;
    stele_tree_set_clock(z.t, now, &z);
    stele_tree_set_hooks(z.t, jhook, &z, NULL, NULL);
    run(&z, &s);
    for (int i = 0; i < NOCB; i++)
        if (z.ocb[i])
            stele_ocb_close(z.ocb[i]);
    stele_tree_free(z.t);
    return 0;
}
