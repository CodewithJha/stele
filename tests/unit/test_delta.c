/* SPDX-License-Identifier: Apache-2.0 */
/* T-UNIT-007 to T-UNIT-009 and T-UNIT-013: delta.c */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../support/helpers.h"
#include "../tap.h"
#include "stele/delta.h"
#include "stele/tree.h"

static stele_ocb_t *open_ocb(stele_tree_t *t, stele_node_t *n, const char *opts)
{
    stele_open_opts_t o;
    if (stele_parse_opts(opts, &o) != 0)
        return NULL;
    stele_ocb_t *ocb = NULL;
    int rc = stele_ocb_open(t, n, &o, &ocb);
    stele_open_opts_free(&o);
    return rc ? NULL : ocb;
}

static const char *rd(stele_ocb_t *o)
{
    static char buf[4][70000];
    static int k;
    char *b = buf[k++ & 3];
    size_t n = 0;
    int rc = stele_ocb_read(o, b, 69999, &n);
    if (rc)
        snprintf(b, 64, "ERR%d", rc);
    else
        b[n] = '\0';
    return b;
}

static stele_node_t *mk(stele_tree_t *t, const char *p)
{
    stele_node_t *n = NULL;
    stele_tree_create(t, p, 0644, 0, 0, 0, NULL, &n);
    return n;
}

static void unit_007(void)
{
    T_BEGIN("T-UNIT-007", "delta: one block per write, reflect rule, ordering across objects in .all");
    stele_tree_t *t = stele_tree_new(NULL);
    stele_tree_mkdir(t, "d", 0755, 0, 0, NULL, NULL);
    stele_node_t *a = mk(t, "d/a"), *b = mk(t, "d/b");
    th_write(t, a, "x::0\n");

    stele_ocb_t *w = open_ocb(t, a, "delta");
    stele_ocb_t *r = open_ocb(t, a, "delta");
    CHECK(w && r);
    CHECK(stele_ocb_readable(r));
    CHECK_STR(rd(r), "@a\nx::0\n");           /* first read: full object */
    CHECK_STR(rd(w), "@a\nx::0\n");
    CHECK(!stele_ocb_readable(r));
    CHECK_STR(rd(r), "");

    /* every write is its own block; writes are never merged */
    stele_wakelist_t wl;
    stele_wakelist_init(&wl);
    CHECK_EQ(th_write_as(t, a, "x::1\n", w, &wl), 0);
    CHECK_EQ(th_write_as(t, a, "x::2\ny::3\n", w, &wl), 0);
    CHECK_EQ(th_write_as(t, a, "x::2\n", w, &wl), 0);      /* same value again: still a write, still a block */
    CHECK_EQ(th_write_as(t, a, "-y\n", w, &wl), 0);
    CHECK_STR(rd(r), "@a\nx::1\n@a\nx::2\ny::3\n@a\nx::2\n@a\n-y\n");
    CHECK_EQ(wl.n, 1);                                        /* only the reader wakes, once */
    CHECK(wl.n && wl.ocb[0] == r);
    CHECK(!stele_ocb_readable(r));

    /* the writer does not see its own writes */
    CHECK(!stele_ocb_readable(w));
    CHECK_STR(rd(w), "");

    /* a write by somebody else reaches the writer */
    CHECK_EQ(th_write(t, a, "z::9\n"), 0);
    CHECK_STR(rd(w), "@a\nz::9\n");
    CHECK_STR(rd(r), "@a\nz::9\n");

    /* truncate */
    CHECK_EQ(stele_truncate(t, a, w, NULL), 0);
    CHECK_STR(rd(r), "#@a\n");
    CHECK_STR(rd(w), "");
    stele_ocb_close(w);
    stele_ocb_close(r);

    /* reflect: the writer receives its own changes */
    stele_ocb_t *rf = open_ocb(t, a, "delta,reflect");
    CHECK_STR(rd(rf), "@a\n");
    CHECK_EQ(th_write_as(t, a, "q::1\n", rf, NULL), 0);
    CHECK_STR(rd(rf), "@a\nq::1\n");
    stele_ocb_close(rf);

    /* full mode (no delta): the whole object, once, however many writes */
    stele_ocb_t *full = open_ocb(t, a, "");
    CHECK_STR(rd(full), "@a\nq::1\n");
    th_write(t, a, "q::2\n");
    th_write(t, a, "q::3\n");
    CHECK_STR(rd(full), "@a\nq::3\n");
    CHECK(!stele_ocb_readable(full));
    stele_ocb_close(full);

    /* wake order follows client priority, highest first */
    stele_ocb_t *p1 = open_ocb(t, a, "delta"), *p2 = open_ocb(t, a, "delta"),
                *p3 = open_ocb(t, a, "delta");
    rd(p1); rd(p2); rd(p3);
    p1->prio = 10; p2->prio = 30; p3->prio = 20;
    stele_wakelist_t w2;
    stele_wakelist_init(&w2);
    th_write_as(t, a, "k::1\n", NULL, &w2);
    CHECK_EQ(w2.n, 3);
    CHECK(w2.n == 3 && w2.ocb[0] == p2 && w2.ocb[1] == p3 && w2.ocb[2] == p1);
    stele_wakelist_free(&w2);
    stele_ocb_close(p1); stele_ocb_close(p2); stele_ocb_close(p3);

    /* filters: a block only carries matching attributes; no match, no block */
    stele_ocb_t *fl = open_ocb(t, a, "delta,f=lvl>5");
    rd(fl);
    th_write(t, a, "lvl:n:3\n");
    CHECK(!stele_ocb_readable(fl));
    th_write(t, a, "lvl:n:9\n");
    CHECK_STR(rd(fl), "@a\nlvl:n:9\n");
    stele_ocb_close(fl);

    /* ".all": listing at open, then blocks in write order across objects */
    stele_ocb_t *all = open_ocb(t, stele_tree_lookup(t, "d"), "delta");
    CHECK(all != NULL);
    char first[1024];
    snprintf(first, sizeof first, "%s", rd(all));
    CHECK(strstr(first, "@a\n") != NULL);
    CHECK(strstr(first, "@b\n") != NULL);
    th_write(t, b, "n::1\n");
    th_write(t, a, "n::2\n");
    th_write(t, b, "n::3\n");
    th_write(t, a, "n::4\n");
    CHECK_STR(rd(all), "@b\nn::1\n@a\nn::2\n@b\nn::3\n@a\nn::4\n");
    stele_node_t *c = mk(t, "d/c");
    CHECK_STR(rd(all), "+@c\n");
    th_write(t, c, "m::1\n");
    CHECK_EQ(stele_tree_unlink(t, "d/c", NULL), 0);
    CHECK_STR(rd(all), "@c\nm::1\n-@c\n");
    stele_ocb_close(all);

    /* ".all" in full mode: whole objects, one per read, each only once */
    stele_ocb_t *af = open_ocb(t, stele_tree_lookup(t, "d"), "");
    int reads = 0;
    for (;;) {
        const char *s = rd(af);
        if (!*s)
            break;
        reads++;
    }
    CHECK_EQ(reads, 2);
    th_write(t, b, "n::7\n");
    th_write(t, b, "n::8\n");
    CHECK_STR(rd(af), "@b\nn::8\n");
    CHECK_STR(rd(af), "");
    stele_ocb_close(af);

    /* ?deltadir: only +name and -name */
    stele_ocb_t *dd = open_ocb(t, stele_tree_lookup(t, "d"), "deltadir");
    rd(dd);
    th_write(t, a, "w::1\n");
    CHECK(!stele_ocb_readable(dd));
    mk(t, "d/e");
    CHECK_STR(rd(dd), "+e\n");
    CHECK_EQ(stele_tree_unlink(t, "d/e", NULL), 0);
    CHECK_STR(rd(dd), "-e\n");
    stele_ocb_close(dd);

    /* deletion of an object seen by an object OCB */
    stele_ocb_t *od = open_ocb(t, b, "delta");
    rd(od);
    CHECK_EQ(stele_tree_unlink(t, "d/b", NULL), 0);
    CHECK_STR(rd(od), "-@b\n");
    stele_ocb_close(od);

    /* open limits: 200 per object (ENFILE) */
    stele_ocb_t *many[201];
    int n = 0;
    for (; n < 201; n++) {
        many[n] = open_ocb(t, a, "");
        if (!many[n])
            break;
    }
    CHECK_EQ(n, 200);
    for (int i = 0; i < n; i++)
        stele_ocb_close(many[i]);
    stele_wakelist_free(&wl);
    stele_tree_free(t);
    T_END();
}

static void unit_008(void)
{
    T_BEGIN("T-UNIT-008", "delta: backlog accounting and purge, backlog_total purges the largest queue");
    stele_tree_t *t = stele_tree_new(NULL);
    stele_node_t *a = mk(t, "a");
    stele_ocb_t *o = open_ocb(t, a, "delta,backlog=1");
    CHECK_EQ(o->backlog, 1024);
    rd(o);

    /* accounting: queue bytes equal the sum of the blocks */
    th_write(t, a, "v::0123456789\n");   /* "@a\nv::0123456789\n" = 17 bytes */
    CHECK_EQ(o->dq_bytes, 17);
    CHECK_EQ(t->dq_total, 17);
    th_write(t, a, "v::abcdefghij\n");
    CHECK_EQ(o->dq_bytes, 34);
    CHECK_EQ(t->dq_total, 34);
    size_t n;
    char buf[100];
    CHECK_EQ(stele_render_delta(o, buf, sizeof buf, &n), 0);
    CHECK_EQ(n, 34);
    CHECK_EQ(o->dq_bytes, 0);
    CHECK_EQ(t->dq_total, 0);

    /* overflow: purge, then the next read is "|@a" + the full object */
    char val[100];
    memset(val, 'x', 99);
    val[99] = 0;
    char w[200];
    int writes = 0;
    while (o->purge_count == 0 && writes < 100) {
        snprintf(w, sizeof w, "v::%s\n", val);
        val[writes % 90] = (char)('a' + writes % 20);
        th_write(t, a, w);
        writes++;
    }
    CHECK_EQ(o->purge_count, 1);
    CHECK(writes > 5 && writes < 20);   /* about 1024 / 106 */
    CHECK_EQ(o->dq_bytes, 0);
    CHECK_EQ(t->dq_total, 0);
    CHECK_EQ(stele_ocb_state(o), STELE_OCB_PURGED);
    CHECK(stele_ocb_readable(o));
    th_write(t, a, "after::1\n");       /* nothing queued while purged */
    CHECK_EQ(o->dq_bytes, 0);
    const char *s = rd(o);
    CHECK(strncmp(s, "|@a\n@a\n", 7) == 0);
    CHECK(strstr(s, "after::1\n") != NULL);
    CHECK_EQ(stele_ocb_state(o), STELE_OCB_IDLE);
    CHECK_STR(rd(o), "");
    th_write(t, a, "p::1\n");
    CHECK_STR(rd(o), "@a\np::1\n");     /* deltas flow again */
    stele_ocb_close(o);

    /* too-large backlog request is rejected by the parser; max is accepted */
    stele_open_opts_t oo;
    CHECK_EQ(stele_parse_opts("backlog=4097", &oo), EINVAL);
    CHECK_EQ(stele_parse_opts("backlog=4096", &oo), 0);
    stele_ocb_t *big = NULL;
    CHECK_EQ(stele_ocb_open(t, a, &oo, &big), 0);
    CHECK_EQ(big->backlog, 4096u * 1024);
    stele_ocb_close(big);
    stele_open_opts_free(&oo);

    /* backlog_total: the largest queue is purged, the others survive */
    stele_limits_t lim;
    stele_limits_default(&lim);
    lim.backlog_total = 2000;
    stele_tree_t *t2 = stele_tree_new(&lim);
    stele_node_t *x = mk(t2, "x"), *y = mk(t2, "y"), *z = mk(t2, "z");
    stele_ocb_t *ox = open_ocb(t2, x, "delta"), *oy = open_ocb(t2, y, "delta"),
                *oz = open_ocb(t2, z, "delta");
    rd(ox); rd(oy); rd(oz);
    char big400[420];
    memset(big400, 'q', 400);
    big400[400] = 0;
    char wr[500];
    snprintf(wr, sizeof wr, "v::%s\n", big400);
    th_write(t2, y, wr);                 /* 1 block, ~407 bytes */
    th_write(t2, z, wr);
    th_write(t2, x, "v::0\n");
    th_write(t2, x, "v::1\n");
    CHECK_EQ(oy->dq_bytes, 407);
    CHECK_EQ(t2->dq_total, 407 + 407 + 2 * 8);
    snprintf(wr, sizeof wr, "w::%s\n", big400);
    th_write(t2, y, wr);
    th_write(t2, y, wr);
    CHECK_EQ(oy->purge_count, 0);        /* 3 blocks = 1221 bytes, total 1644 */
    th_write(t2, y, wr);                 /* 4 blocks = 1628 bytes, total 2051 > 2000 */
    CHECK_EQ(oy->purge_count, 1);       /* the largest queue was purged */
    CHECK_EQ(oz->purge_count, 0);
    CHECK_EQ(ox->purge_count, 0);
    CHECK_EQ(oy->dq_bytes, 0);
    CHECK(t2->dq_total <= 2000);
    CHECK_EQ(t2->dq_total, oz->dq_bytes + ox->dq_bytes);
    CHECK_STR(rd(ox), "@x\nv::0\n@x\nv::1\n");
    CHECK(strncmp(rd(oy), "|@y\n", 4) == 0);
    stele_ocb_close(ox); stele_ocb_close(oy); stele_ocb_close(oz);
    CHECK_EQ(t2->dq_total, 0);
    stele_tree_free(t2);

    /* closing an OCB with queued data releases the accounting */
    stele_ocb_t *c = open_ocb(t, a, "delta");
    rd(c);
    th_write(t, a, "c::1\n");
    CHECK(t->dq_total > 0);
    stele_ocb_close(c);
    CHECK_EQ(t->dq_total, 0);
    stele_tree_free(t);
    T_END();
}

static void unit_009(void)
{
    T_BEGIN("T-UNIT-009", "delta: render as many whole blocks as fit, EMSGSIZE when the first does not fit");
    stele_tree_t *t = stele_tree_new(NULL);
    stele_node_t *a = mk(t, "a");
    stele_ocb_t *o = open_ocb(t, a, "delta");
    rd(o);
    th_write(t, a, "a::1\n");   /* "@a\na::1\n" = 8 bytes each */
    th_write(t, a, "b::2\n");
    th_write(t, a, "c::3\n");
    char buf[64];
    size_t n = 99;

    CHECK_EQ(stele_render_delta(o, buf, 7, &n), EMSGSIZE);   /* first block needs 8 */
    CHECK_EQ(n, 0);
    CHECK_EQ(o->dq_bytes, 24);                                 /* queue intact */
    CHECK_EQ(stele_ocb_read(o, buf, 7, &n), EMSGSIZE);
    CHECK_EQ(o->dq_bytes, 24);
    CHECK(stele_ocb_readable(o));

    CHECK_EQ(stele_render_delta(o, buf, 8, &n), 0);          /* exactly one */
    CHECK_EQ(n, 8);
    CHECK(memcmp(buf, "@a\na::1\n", 8) == 0);
    CHECK_EQ(o->dq_bytes, 16);

    CHECK_EQ(stele_render_delta(o, buf, 15, &n), 0);         /* one fits, two do not */
    CHECK_EQ(n, 8);
    CHECK(memcmp(buf, "@a\nb::2\n", 8) == 0);
    CHECK_EQ(o->dq_bytes, 8);

    th_write(t, a, "d::4\n");
    th_write(t, a, "e::5\n");
    CHECK_EQ(stele_render_delta(o, buf, 24, &n), 0);         /* three of the three fit */
    CHECK_EQ(n, 24);
    CHECK(memcmp(buf, "@a\nc::3\n@a\nd::4\n@a\ne::5\n", 24) == 0);
    CHECK_EQ(stele_render_delta(o, buf, 24, &n), 0);         /* empty queue */
    CHECK_EQ(n, 0);

    /* as many as fit, via read() */
    th_write(t, a, "f::6\n");
    th_write(t, a, "g::7\n");
    th_write(t, a, "h::8\n");
    CHECK_EQ(stele_ocb_read(o, buf, 20, &n), 0);
    CHECK_EQ(n, 16);
    CHECK_EQ(stele_ocb_read(o, buf, 20, &n), 0);
    CHECK_EQ(n, 8);

    /* a block larger than the buffer never gets stuck forever: a bigger buffer works */
    char val[300];
    memset(val, 'v', 299);
    val[299] = 0;
    char w[400];
    snprintf(w, sizeof w, "big::%s\n", val);
    th_write(t, a, w);
    CHECK_EQ(stele_ocb_read(o, buf, sizeof buf, &n), EMSGSIZE);
    char large[1000];
    CHECK_EQ(stele_ocb_read(o, large, sizeof large, &n), 0);
    CHECK_EQ(n, 3 + 5 + 299 + 1);   /* "@a\n" + "big::" + value + "\n" */
    stele_ocb_close(o);

    /* full-object reads: EMSGSIZE when the object does not fit, nothing consumed */
    stele_ocb_t *f = open_ocb(t, a, "");
    CHECK_EQ(stele_ocb_read(f, buf, 10, &n), EMSGSIZE);
    CHECK(stele_ocb_readable(f));
    CHECK_EQ(stele_ocb_read(f, large, sizeof large, &n), 0);
    CHECK(n > 300);
    stele_ocb_close(f);
    stele_tree_free(t);
    T_END();
}

typedef struct purge_log {
    int n;
    stele_ocb_t *last;
    size_t dropped[8];
} purge_log_t;

static void on_purge(void *ctx, stele_tree_t *t, stele_ocb_t *o, size_t dropped)
{
    purge_log_t *l = ctx;
    (void)t;
    if (l->n < 8)
        l->dropped[l->n] = dropped;
    l->n++;
    l->last = o;
}

static void unit_013(void)
{
    T_BEGIN("T-UNIT-013", "delta: purge hook reports the OCB and the queued bytes thrown away");
    stele_tree_t *t = stele_tree_new(NULL);
    purge_log_t log;
    memset(&log, 0, sizeof log);
    stele_node_t *a = mk(t, "a");
    stele_ocb_t *o = open_ocb(t, a, "delta,backlog=1");
    char big[700], w[800];
    memset(big, 'x', sizeof big - 1);
    big[sizeof big - 1] = 0;
    snprintf(w, sizeof w, "f::%s\n", big);

    size_t n;
    char buf[2000];
    CHECK_EQ(stele_ocb_read(o, buf, sizeof buf, &n), 0);   /* first (full) read */
    /* no hook installed: purging works as before */
    CHECK_EQ(th_write(t, a, w), 0);
    CHECK_EQ(th_write(t, a, w), 0);
    CHECK_EQ(stele_ocb_state(o), STELE_OCB_PURGED);
    CHECK_EQ(stele_ocb_read(o, buf, sizeof buf, &n), 0);   /* resynchronise */
    CHECK_EQ(stele_ocb_state(o), STELE_OCB_IDLE);
    stele_tree_set_purge_hook(t, on_purge, &log);
    CHECK_EQ(th_write(t, a, w), 0);   /* queued, fits */
    CHECK_EQ(log.n, 0);
    size_t queued = o->dq_bytes;
    CHECK(queued > 0);
    CHECK_EQ(th_write(t, a, w), 0);   /* second block exceeds the backlog */
    CHECK_EQ(log.n, 1);
    CHECK(log.last == o);
    CHECK_EQ(log.dropped[0], queued);
    CHECK_EQ(o->purge_count, 2);   /* one before the hook was set, one after */

    stele_tree_set_purge_hook(t, NULL, NULL);
    stele_ocb_close(o);
    stele_tree_free(t);
    T_END();
}

/* T-OPT-001: ?opens maintains _opens::r,w; T-OPT-002: %@name.r,w on changes;
 * T-OPT-008: the example of the public 7.1 text; T-OPT-009: what the text does not say */
static void opens_001_002(void)
{
    T_BEGIN("T-OPT-001", "?opens: _opens counts readers and writers, read-only, never persisted");
    stele_tree_t *t = stele_tree_new(NULL);
    stele_node_t *a = mk(t, "a");
    th_write(t, a, "x::0\n");
    stele_wakelist_t wl;
    stele_wakelist_init(&wl);

    stele_ocb_t *plain = open_ocb(t, a, "");
    stele_ocb_set_access(plain, 1, 0, &wl);               /* O_RDONLY */
    CHECK_STR(rd(plain), "@a\nx::0\n");                   /* no ?opens: no _opens */

    stele_ocb_t *m = open_ocb(t, a, "opens");
    stele_ocb_set_access(m, 1, 1, &wl);                    /* O_RDWR: reader and writer */
    CHECK_STR(rd(m), "%@a.2,1\n");                         /* its own open, counting itself */
    CHECK_STR(rd(m), "@a\nx::0\n_opens::2,1\n");
    stele_ocb_t *wo = open_ocb(t, a, "");
    stele_ocb_set_access(wo, 0, 1, &wl);                   /* O_WRONLY */
    CHECK_EQ(a->opens_r, 2);
    CHECK_EQ(a->opens_w, 2);
    CHECK_STR(rd(m), "%@a.2,2\n");                         /* a plain open counts too */
    CHECK_EQ(th_write(t, a, "_opens::9,9\n"), EPERM);       /* read-only */
    CHECK_EQ(th_write(t, a, "-_opens\n"), EPERM);
    CHECK_EQ(a->opens_w, 2);
    stele_ocb_close(wo);
    CHECK_EQ(a->opens_w, 1);
    stele_ocb_set_access(wo = open_ocb(t, a, ""), 0, 0, &wl);   /* no access recorded */
    CHECK_EQ(a->opens_r, 2);
    stele_ocb_close(wo);
    stele_ocb_close(plain);
    stele_ocb_close(m);
    CHECK_EQ(a->opens_r, 0);
    CHECK_EQ(a->opens_w, 0);
    CHECK_EQ(a->nopens_sub, 0);
    char full[256];
    CHECK(stele_render_full(a, full, sizeof full) > 0);
    CHECK(strstr(full, "_opens") == NULL);
    T_END();

    T_BEGIN("T-OPT-002", "?opens: %@name.r,w for every ?opens descriptor on each open and close, its own open included");
    stele_ocb_t *f1 = open_ocb(t, a, "opens");
    stele_ocb_set_access(f1, 1, 0, &wl);
    CHECK_STR(rd(f1), "%@a.1,0\n");
    CHECK_STR(rd(f1), "@a\nx::0\n_opens::1,0\n");
    CHECK(!stele_ocb_readable(f1));
    stele_ocb_t *f2 = open_ocb(t, a, "opens,delta");
    stele_ocb_set_access(f2, 0, 1, &wl);
    CHECK(stele_ocb_readable(f1));
    CHECK_STR(rd(f1), "%@a.1,1\n");
    CHECK_STR(rd(f2), "%@a.1,1\n");
    CHECK_STR(rd(f2), "@a\nx::0\n_opens::1,1\n");
    CHECK(!stele_ocb_readable(f2));
    stele_ocb_t *plain2 = open_ocb(t, a, "");
    stele_ocb_set_access(plain2, 1, 1, &wl);
    CHECK_STR(rd(f1), "%@a.2,2\n");                        /* one line for one O_RDWR open */
    CHECK_STR(rd(f2), "%@a.2,2\n");
    CHECK_STR(rd(plain2), "@a\nx::0\n_opens::2,2\n");     /* no ?opens: no %@ line */
    CHECK(!stele_ocb_readable(plain2));
    stele_ocb_close(plain2);
    CHECK_STR(rd(f1), "%@a.1,1\n");
    CHECK_STR(rd(f2), "%@a.1,1\n");
    wl.n = 0;
    stele_ocb_close(f2);
    CHECK_STR(rd(f1), "%@a.1,0\n");
    CHECK_EQ(th_write(t, a, "y::1\n"), 0);
    CHECK_STR(rd(f1), "@a\nx::0\ny::1\n_opens::1,0\n");
    stele_ocb_close_w(f1, &wl);
    CHECK_EQ(a->opens_r, 0);
    stele_wakelist_free(&wl);
    stele_tree_free(t);
    T_END();

    /* The two examples of the "opens" option in the 7.1 text. */
    T_BEGIN("T-OPT-008", "?opens: the documented example gives %@test_obj.1,1 and then %@test_obj.1,2");
    t = stele_tree_new(NULL);
    stele_wakelist_init(&wl);
    stele_node_t *o = mk(t, "test_obj");
    stele_ocb_t *fd = open_ocb(t, o, "opens");
    stele_ocb_set_access(fd, 1, 1, &wl);                  /* O_CREAT|O_RDWR */
    CHECK_STR(rd(fd), "%@test_obj.1,1\n");                 /* "after reading from this file descriptor" */
    CHECK_STR(rd(fd), "@test_obj\n_opens::1,1\n");
    stele_ocb_t *fw = open_ocb(t, o, "");
    stele_ocb_set_access(fw, 0, 1, &wl);                  /* O_WRONLY, without ?opens */
    CHECK_STR(rd(fd), "%@test_obj.1,2\n");
    stele_ocb_close(fw);
    CHECK_STR(rd(fd), "%@test_obj.1,1\n");                 /* decreases on close() */
    stele_ocb_close(fd);
    stele_wakelist_free(&wl);
    stele_tree_free(t);
    T_END();

    T_BEGIN("T-OPT-009", "?opens: no notice for .all, none after the object is deleted, counts do not bump the version");
    t = stele_tree_new(NULL);
    stele_wakelist_init(&wl);
    stele_tree_mkdir(t, "d", 0755, 0, 0, NULL, NULL);
    o = mk(t, "d/a");
    th_write(t, o, "x::0\n");
    stele_ocb_t *all = open_ocb(t, o->parent, "");
    CHECK_STR(rd(all), "@a\nx::0\n");
    stele_ocb_t *ob = open_ocb(t, o, "opens");
    stele_ocb_set_access(ob, 1, 0, &wl);
    CHECK_STR(rd(ob), "%@a.1,0\n");
    CHECK_STR(rd(ob), "@a\nx::0\n_opens::1,0\n");
    uint64_t v = o->version;
    stele_ocb_t *w2 = open_ocb(t, o, "");
    stele_ocb_set_access(w2, 0, 1, &wl);
    CHECK_EQ(o->version, v);
    CHECK(!stele_ocb_readable(all));                      /* .all hears of changes, not of opens */
    CHECK_STR(rd(ob), "%@a.1,1\n");
    CHECK_EQ(stele_tree_unlink(t, "d/a", &wl), 0);
    CHECK_STR(rd(ob), "-@a\n");                            /* a single -@a ... */
    stele_ocb_close_w(w2, &wl);
    CHECK_STR(rd(ob), "");                                 /* ... and nothing after it */
    CHECK_STR(rd(all), "-@a\n");
    stele_ocb_close(ob);
    stele_ocb_close(all);
    stele_wakelist_free(&wl);
    stele_tree_free(t);
    T_END();
}
int main(void)
{
    TAP_START("delta");
    opens_001_002();
    unit_007();
    unit_008();
    unit_009();
    unit_013();
    return tap_finish();
}
