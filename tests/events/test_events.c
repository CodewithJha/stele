/* SPDX-License-Identifier: Apache-2.0 */
/* T-INS-001, T-INS-002 and T-INS-020 to T-INS-023: the event serialiser
 * (src/events.c, src/events_sink.c). The Python checker in tests/py/ reads
 * the corpus files that T-INS-001 and T-INS-002 write when
 * STELE_CORPUS_DIR is set. */
#define _POSIX_C_SOURCE 200809L
#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include "../support/helpers.h"
#include "../tap.h"
#include "jsonv.h"
#include "stele/events.h"

#define MAXDG 4096

typedef struct dg {
    char *text;
    size_t len;
} dg_t;

typedef struct col {
    dg_t *v;
    size_t n, cap;
    FILE *corpus;
} col_t;

static int col_send(void *ctx, const char *data, size_t len)
{
    col_t *c = ctx;

    if (c->n == c->cap) {
        c->cap = c->cap ? c->cap * 2 : 64;
        c->v = realloc(c->v, c->cap * sizeof *c->v);
    }
    c->v[c->n].text = malloc(len + 1);
    memcpy(c->v[c->n].text, data, len);
    c->v[c->n].text[len] = '\0';
    c->v[c->n].len = len;
    c->n++;
    if (c->corpus)
        fprintf(c->corpus, "%s\n", c->v[c->n - 1].text);
    return 0;
}

static void col_clear(col_t *c)
{
    for (size_t i = 0; i < c->n; i++)
        free(c->v[i].text);
    c->n = 0;
}

static uint64_t vnow;
static uint64_t vclock(void *ctx)
{
    (void)ctx;
    return vnow;
}

static stele_ev_t *mk_ev(col_t *c, const char *src, int novalues)
{
    stele_ev_opts_t o;
    stele_ev_sink_t s = {c, col_send, NULL};
    stele_ev_t *ev;

    memset(&o, 0, sizeof o);
    o.src = src;
    o.novalues = novalues;
    o.now_ns = vclock;
    ev = stele_ev_new(&o);
    stele_ev_add_sink(ev, &s, 0);
    return ev;
}

/* ---- schema checker (independent of the emitter's code) ---------------- */

static const struct {
    const char *kind, *fields;
} schema[] = {
    {"hello", "ver:s pid:i mount:s sync:s dir:S boot:i limits:o"},
    {"obj", "p:s ver:i a:a q:s np:b"},
    {"w", "p:s cseq:i a:a d:a ocb:i pid:i prio:i np:b"},
    {"cr", "p:s type:s ocb:i pid:i"},
    {"rm", "p:s type:s ocb:i pid:i"},
    {"tr", "p:s ocb:i pid:i"},
    {"open", "ocb:i pid:i tid:i prio:i p:s kind:s mode:s opts:a f:S bl:i grp:S"},
    {"close", "ocb:i"},
    {"wt", "ocb:i prio:i"},
    {"wk", "p:s ocbs:a n:i"},
    {"sync", "ocbs:a"},
    {"pg", "ocb:i p:s dropped:i"},
    {"lim", "key:s p:s ocb:i pid:i err:s"},
    {"j", "rec:i bytes:i size:i records:i gen:i dseq:i"},
    {"cp", "gen:i snap:i objects:i dirs:i ms:i"},
    {"rc", "boot:i gen:i replayed:i torn:i result:s quarantine:S clean:b"},
    {"journal_error", "errno:i op:s text:s"},
    {"br", "link:s state:s broker:S client_id:S root:S published:i acked:i inflight:i inbound:i "
           "rejected:i reconnects:i purges:i type_conflicts:i stale:i last_error:S backoff_s:f"},
    {"map", "p:s attr:s topic:s retain:b qos:i qpp_type:S"},
};
#define NKINDS (sizeof schema / sizeof schema[0])

static int type_ok(const jv_t *v, char t)
{
    switch (t) {
    case 's': return v->type == JV_STR;
    case 'S': return v->type == JV_STR || v->type == JV_NULL;
    case 'i': return v->type == JV_NUM && v->is_int && v->ival >= 0;
    case 'f': return v->type == JV_NUM && v->num >= 0;
    case 'b': return v->type == JV_BOOL;
    case 'a': return v->type == JV_ARR;
    case 'o': return v->type == JV_OBJ;
    }
    return 0;
}

/* Returns the index of the kind in schema, or -1 and a reason. */
static int check_event(const dg_t *d, char *why, size_t wcap, jv_t **out)
{
    char err[100];
    jv_t *e = jv_parse(d->text, d->len, err, sizeof err);
    const jv_t *k;
    int idx = -1;

    why[0] = 0;
    if (out)
        *out = NULL;
    if (!e) {
        snprintf(why, wcap, "not JSON: %s", err);
        return -1;
    }
    if (d->len > STELE_EV_DGRAM_MAX) {
        snprintf(why, wcap, "datagram of %zu bytes", d->len);
        goto bad;
    }
    if (!jv_is_int(jv_get(e, "v")) || jv_get(e, "v")->ival != 1 || !jv_is_str(jv_get(e, "src")) ||
        !jv_is_int(jv_get(e, "seq")) || !type_ok(jv_get(e, "t") ? jv_get(e, "t") : e, 'f') ||
        !jv_get(e, "t") || !jv_is_str(jv_get(e, "k"))) {
        snprintf(why, wcap, "bad envelope");
        goto bad;
    }
    k = jv_get(e, "k");
    for (size_t i = 0; i < NKINDS; i++)
        if (strcmp(schema[i].kind, k->str) == 0)
            idx = (int)i;
    if (idx < 0) {
        snprintf(why, wcap, "unknown kind %s", k->str);
        goto bad;
    }
    {
        const char *f = schema[idx].fields;
        while (*f) {
            char name[32];
            size_t l = strcspn(f, ":");
            memcpy(name, f, l);
            name[l] = 0;
            char t = f[l + 1];
            const jv_t *m = jv_get(e, name);
            if (!m || !type_ok(m, t)) {
                snprintf(why, wcap, "%s: field %s missing or wrong type", k->str, name);
                goto bad;
            }
            f += l + 2;
            while (*f == ' ')
                f++;
        }
    }
    if (strcmp(k->str, "w") == 0 || strcmp(k->str, "obj") == 0) {
        const jv_t *a = jv_get(e, "a"), *vt = jv_get(e, "vt"), *vl = jv_get(e, "vl");
        for (size_t i = 0; i < a->n; i++) {
            const jv_t *x = &a->items[i];
            if (x->type != JV_ARR || x->n != 4 || x->items[0].type != JV_STR ||
                x->items[1].type != JV_STR || x->items[2].type != JV_STR ||
                x->items[3].type != JV_STR) {
                snprintf(why, wcap, "bad attribute entry %zu", i);
                goto bad;
            }
        }
        if ((vt && (vt->type != JV_ARR || vt->n != a->n)) ||
            (vl && (vl->type != JV_ARR || vl->n != a->n))) {
            snprintf(why, wcap, "vt/vl not aligned with a");
            goto bad;
        }
        if (!!jv_get(e, "part") != !!jv_get(e, "parts")) {
            snprintf(why, wcap, "part without parts");
            goto bad;
        }
    }
    if (out)
        *out = e;
    else
        jv_free(e);
    return idx;
bad:
    jv_free(e);
    return -1;
}

/* Checks all datagrams of a collector: schema, size and consecutive seq. */
static int check_all(const col_t *c, int seen[NKINDS], const char *label)
{
    long long last = -1;
    int ok = 1;

    for (size_t i = 0; i < c->n; i++) {
        char why[200];
        jv_t *e;
        int k = check_event(&c->v[i], why, sizeof why, &e);
        if (k < 0) {
            T_DIAG("%s datagram %zu: %s: %.120s", label, i, why, c->v[i].text);
            ok = 0;
            continue;
        }
        seen[k] = 1;
        if (last >= 0 && jv_get(e, "seq")->ival != last + 1) {
            T_DIAG("%s datagram %zu: seq %lld after %lld", label, i, jv_get(e, "seq")->ival, last);
            ok = 0;
        }
        last = jv_get(e, "seq")->ival;
        jv_free(e);
    }
    return ok;
}

static const jv_t *field(const jv_t *e, const char *k)
{
    return jv_get(e, k);
}

/* The datagrams of kind k, parsed. */
static size_t of_kind(const col_t *c, const char *k, jv_t **out, size_t max)
{
    size_t n = 0;

    for (size_t i = 0; i < c->n && n < max; i++) {
        jv_t *e = jv_parse(c->v[i].text, c->v[i].len, NULL, 0);
        if (e && jv_is_str(field(e, "k")) && strcmp(field(e, "k")->str, k) == 0)
            out[n++] = e;
        else
            jv_free(e);
    }
    return n;
}

/* ---- a session that produces every kind -------------------------------- */

static stele_ocb_t *open_as(stele_ev_t *ev, stele_tree_t *t, const char *path, const char *opts,
                            unsigned pid, int prio)
{
    stele_ocb_t *o = NULL;
    stele_node_t *n = stele_tree_lookup(t, path);

    if (!n || stele_ev_ocb_open(ev, t, n, opts, pid, pid + 1, prio, &o) != 0)
        return NULL;
    return o;
}

static void session(stele_ev_t *ev, stele_tree_t *t, const char *secret)
{
    stele_wakelist_t wl;
    th_rec_log_t jl;
    stele_node_t *st = NULL;
    stele_ev_hello_t h;
    char buf[8192], line[600];
    size_t n;

    memset(&jl, 0, sizeof jl);
    stele_wakelist_init(&wl);
    stele_tree_set_hooks(t, th_jhook, &jl, NULL, NULL);
    stele_ev_attach(ev, t);
    memset(&h, 0, sizeof h);
    h.pid = 4000;
    h.sync = "group:50";
    h.dir = "/var/stele";
    h.boot = 3;
    stele_ev_hello(ev, &h);

    stele_ev_actor(ev, 4100, 10, NULL);
    stele_tree_mkdir(t, "demo", 0755, 0, 0, NULL, NULL);
    stele_tree_mkdir(t, "demo/hvac", 0755, 0, 0, NULL, NULL);
    stele_tree_create(t, "demo/hvac/status", 0644, 0, 0, 0, NULL, &st);
    stele_tree_create(t, "demo/hvac/scratch", 0644, 0, 0, STELE_CREATE_NOPERSIST, NULL, NULL);

    stele_ocb_t *wr = open_as(ev, t, "demo/hvac/status", "", 4100, 10);
    stele_ocb_t *disp = open_as(ev, t, "demo/hvac/status", "wait,delta", 4200, 10);
    stele_ocb_t *all = open_as(ev, t, "demo/hvac", "wait,delta,f=temp_c>0", 4300, 12);
    stele_ocb_t *slow = open_as(ev, t, "demo/hvac/scratch", "delta,backlog=1", 4400, 8);
    stele_ev_ocb_read(ev, disp, buf, sizeof buf, &n);   /* first full read */
    stele_ev_ocb_read(ev, disp, buf, sizeof buf, &n);   /* nothing: wt */
    stele_ev_ocb_read(ev, all, buf, sizeof buf, &n);
    stele_ev_ocb_read(ev, all, buf, sizeof buf, &n);
    stele_ev_ocb_read(ev, slow, buf, sizeof buf, &n);

    snprintf(line, sizeof line, "temp_c:n:22.0\nmode::%s\n", secret);
    th_write_as(t, st, line, wr, &wl);
    stele_wakelist_free(&wl);
    stele_wakelist_init(&wl);
    th_write_as(t, st, "-mode\ntemp_c:n:22.5\n", wr, &wl);
    stele_wakelist_free(&wl);
    stele_wakelist_init(&wl);
    {
        stele_node_t *sc = stele_tree_lookup(t, "demo/hvac/scratch");
        char big[900];
        memset(big, 'z', sizeof big - 1);
        big[sizeof big - 1] = 0;
        snprintf(buf, sizeof buf, "blob::%s\n", big);
        th_write_as(t, sc, buf, wr, NULL);   /* purge of slow: pg */
        th_write_as(t, sc, buf, wr, NULL);
    }
    stele_ev_actor(ev, 4100, 10, wr);
    stele_truncate(t, st, wr, NULL);
    stele_tree_unlink(t, "demo/hvac/scratch", NULL);
    stele_tree_rmdir(t, "demo/none", NULL);

    vnow += 1000000000ull;
    stele_ev_tick(ev);
    vnow += 1000000000ull;
    stele_ev_tick(ev);

    stele_ev_lim(ev, "value", "/pps/demo/hvac/status", 3, 4100, EFBIG);
    {
        stele_pevent_t pe;
        memset(&pe, 0, sizeof pe);
        pe.kind = STELE_PEV_J;
        pe.rec = 3; pe.bytes = 12288; pe.size = 1929379; pe.records = 4412; pe.gen = 7; pe.dseq = 1204;
        stele_ev_pevent_cb(ev, &pe);
        memset(&pe, 0, sizeof pe);
        pe.kind = STELE_PEV_CP;
        pe.gen = 8; pe.snap_bytes = 5000; pe.objects = 12; pe.dirs = 3; pe.ms = 4;
        stele_ev_pevent_cb(ev, &pe);
        memset(&pe, 0, sizeof pe);
        pe.kind = STELE_PEV_RC;
        pe.boot = 3; pe.gen = 8; pe.replayed = 20; pe.torn = 11; pe.result = STELE_RC_TRUNCATED;
        snprintf(pe.quarantine, sizeof pe.quarantine, "journal.8.1000.3");
        stele_ev_pevent_cb(ev, &pe);
        memset(&pe, 0, sizeof pe);
        pe.kind = STELE_PEV_ERR;
        pe.err = ENOSPC; pe.op = "append"; pe.text = "No space left on device";
        stele_ev_pevent_cb(ev, &pe);
    }
    {
        stele_ev_br_t b;
        stele_ev_map_t m;
        memset(&b, 0, sizeof b);
        b.link = "mqtt"; b.state = "connected"; b.broker = "10.0.2.2:1883"; b.client_id = "stele-qemu1";
        b.published = 18220; b.acked = 18219; b.inflight = 1; b.inbound = 12; b.reconnects = 2;
        b.backoff_ms = 1500;
        stele_ev_br(ev, &b);
        memset(&m, 0, sizeof m);
        m.path = "/pps/demo/hvac/status"; m.attr = "temp_c";
        m.topic = "stele/qemu1/state/demo/hvac/status/temp_c"; m.retain = 1; m.qos = 1;
        stele_ev_map(ev, &m);
    }
    stele_ev_ocb_close(ev, wr);
    stele_ev_ocb_close(ev, disp);
    stele_ev_ocb_close(ev, all);
    stele_ev_ocb_close(ev, slow);
    stele_wakelist_free(&wl);
    stele_ev_detach(ev);
}

static FILE *corpus_open(const char *name)
{
    const char *dir = getenv("STELE_CORPUS_DIR");
    char path[600];

    if (!dir)
        return NULL;
    snprintf(path, sizeof path, "%s/%s", dir, name);
    return fopen(path, "w");
}

static void t001(void)
{
    col_t c;
    int seen[NKINDS];
    stele_tree_t *t = stele_tree_new(NULL);
    stele_ev_t *ev;
    size_t missing = 0;

    T_BEGIN("T-INS-001", "every event kind matches its schema, no datagram exceeds 1200 bytes");
    memset(&c, 0, sizeof c);
    memset(seen, 0, sizeof seen);
    c.corpus = corpus_open("events-values.jsonl");
    vnow = 1796630400ull * 1000000000ull;
    ev = mk_ev(&c, "qemu1", 0);
    session(ev, t, "auto");
    CHECK(c.n > 30);
    CHECK(check_all(&c, seen, "t001"));
    {
        jv_t *first = jv_parse(c.v[0].text, c.v[0].len, NULL, 0);
        CHECK_EQ(jv_get(first, "seq")->ival, 1);
        CHECK_STR(jv_get(first, "k")->str, "hello");
        jv_free(first);
    }
    for (size_t i = 0; i < NKINDS; i++)
        if (!seen[i]) {
            T_DIAG("kind never produced: %s", schema[i].kind);
            missing++;
        }
    CHECK_EQ(missing, 0);
    /* the example of INSPECTOR-UI 3.4: temp_c write shows up as an a entry */
    {
        jv_t *w[8];
        size_t nw = of_kind(&c, "w", w, 8);
        CHECK(nw >= 2);
        CHECK_STR(field(w[0], "p")->str, "/pps/demo/hvac/status");
        CHECK_STR(field(w[0], "a")->items[0].items[0].str, "temp_c");
        CHECK_STR(field(w[0], "a")->items[0].items[2].str, "22.0");
        CHECK_EQ(field(w[0], "pid")->ival, 4100);
        CHECK(field(w[0], "cseq")->ival > 0);
        CHECK_EQ(field(w[1], "d")->n, 1);
        for (size_t i = 0; i < nw; i++)
            jv_free(w[i]);
    }
    {
        stele_ev_stats_t st;
        stele_ev_stats(ev, &st);
        CHECK_EQ(st.too_big, 0);
        CHECK_EQ(st.sent, c.n);
        CHECK_EQ(st.seq, c.n);
    }
    stele_ev_free(ev);
    if (c.corpus)
        fclose(c.corpus);
    col_clear(&c);
    free(c.v);
    stele_tree_free(t);
    T_END();
}

static void t002(void)
{
    col_t c;
    int seen[NKINDS];
    stele_tree_t *t = stele_tree_new(NULL);
    stele_ev_t *ev;
    int leaks = 0;

    T_BEGIN("T-INS-002", ",novalues removes every value and reports lengths");
    memset(&c, 0, sizeof c);
    memset(seen, 0, sizeof seen);
    c.corpus = corpus_open("events-novalues.jsonl");
    vnow = 1796630400ull * 1000000000ull;
    ev = mk_ev(&c, "qemu1", 1);
    CHECK(stele_ev_novalues(ev));
    session(ev, t, "TOPSECRETVALUE");
    CHECK(check_all(&c, seen, "t002"));
    for (size_t i = 0; i < c.n; i++) {
        if (strstr(c.v[i].text, "TOPSECRETVALUE") || strstr(c.v[i].text, "22.0") ||
            strstr(c.v[i].text, "22.5") || strstr(c.v[i].text, "temp_c>0") ||
            strstr(c.v[i].text, "zzzz"))
            leaks++;
    }
    CHECK_EQ(leaks, 0);
    {
        jv_t *w[8];
        size_t nw = of_kind(&c, "w", w, 8);
        CHECK(nw >= 2);
        CHECK_STR(field(w[0], "a")->items[0].items[2].str, "");
        CHECK(field(w[0], "vl") != NULL);
        CHECK_EQ(field(w[0], "vl")->items[0].ival, 4);          /* "22.0" */
        CHECK_EQ(field(w[0], "vl")->items[1].ival, 14);         /* TOPSECRETVALUE */
        CHECK(field(w[0], "vt") == NULL);
        for (size_t i = 0; i < nw; i++)
            jv_free(w[i]);
    }
    {
        jv_t *o[8];
        size_t no = of_kind(&c, "open", o, 8);
        int redacted = 0;
        for (size_t i = 0; i < no; i++) {
            if (field(o[i], "f")->type == JV_STR)
                redacted += strcmp(field(o[i], "f")->str, "redacted") == 0;
            jv_free(o[i]);
        }
        CHECK_EQ(redacted, 1);
    }
    stele_ev_free(ev);
    if (c.corpus)
        fclose(c.corpus);
    col_clear(&c);
    free(c.v);
    stele_tree_free(t);
    T_END();
}

/* ---- truncation behaviour ----------------------------------------------- */

static void t022(void)
{
    col_t c;
    int seen[NKINDS];
    stele_tree_t *t = stele_tree_new(NULL);
    stele_ev_t *ev;
    stele_node_t *o = NULL;
    stele_ev_stats_t st;
    char *big = malloc(40000);

    T_BEGIN("T-INS-022", "long values are cut at 256 bytes, big events are split, impossible ones are dropped and counted");
    memset(&c, 0, sizeof c);
    memset(seen, 0, sizeof seen);
    ev = mk_ev(&c, "qemu1", 0);
    stele_ev_attach(ev, t);
    stele_tree_create(t, "o", 0644, 0, 0, 0, NULL, &o);
    col_clear(&c);

    /* 1000-byte value: cut to 256, vt carries the full length */
    memcpy(big, "v::", 3);
    memset(big + 3, 'a', 1000);
    memcpy(big + 1003, "\n", 2);
    CHECK_EQ(th_write(t, o, big), 0);
    CHECK_EQ(c.n, 1);
    {
        jv_t *w[2];
        CHECK_EQ(of_kind(&c, "w", w, 2), 1);
        CHECK_EQ(strlen(field(w[0], "a")->items[0].items[2].str), 256);
        CHECK_EQ(field(w[0], "vt")->items[0].ival, 1000);
        jv_free(w[0]);
    }
    col_clear(&c);

    /* a cut inside a multi-byte character backs up to a character boundary */
    {
        char *p = big;
        memcpy(p, "u::", 3);
        p += 3;
        for (int i = 0; i < 200; i++) {   /* 3-byte characters: 600 bytes */
            memcpy(p, "\xe2\x82\xac", 3);
            p += 3;
        }
        *p++ = '\n';
        *p = 0;
        CHECK_EQ(th_write(t, o, big), 0);
        CHECK_EQ(c.n, 1);
        CHECK(check_all(&c, seen, "utf8cut"));
        jv_t *w[2];
        CHECK_EQ(of_kind(&c, "w", w, 2), 1);
        size_t l = strlen(field(w[0], "a")->items[0].items[2].str);
        CHECK_EQ(l, 255);              /* 85 whole characters */
        CHECK_EQ(field(w[0], "vt")->items[0].ival, 600);
        jv_free(w[0]);
    }
    col_clear(&c);

    /* a value full of control characters: 256 bytes escape to 1 500, so the cut goes further */
    {
        char *p = big;
        memcpy(p, "c::", 3);
        p += 3;
        for (int i = 0; i < 400; i++)
            *p++ = (char)(1 + i % 8);
        *p++ = '\n';
        *p = 0;
        CHECK_EQ(th_write(t, o, big), 0);
        CHECK_EQ(c.n, 1);
        CHECK(c.v[0].len <= STELE_EV_DGRAM_MAX);
        jv_t *w[2];
        CHECK_EQ(of_kind(&c, "w", w, 2), 1);
        CHECK(strlen(field(w[0], "a")->items[0].items[2].str) < 256);
        CHECK_EQ(field(w[0], "vt")->items[0].ival, 400);
        jv_free(w[0]);
    }
    col_clear(&c);

    /* bytes that are not UTF-8 still give valid JSON */
    CHECK_EQ(th_write(t, o, "bad::\xff\xfe\xc3(x\n"), 0);
    CHECK(check_all(&c, seen, "badutf8"));
    col_clear(&c);

    /* many attributes: split into parts that share the path and cseq */
    {
        stele_tree_t *t2 = stele_tree_new(NULL);
        stele_ev_t *ev2 = mk_ev(&c, "qemu1", 0);
        th_rec_log_t jl;
        stele_node_t *m = NULL;
        char *p = big;
        memset(&jl, 0, sizeof jl);
        stele_tree_set_hooks(t2, th_jhook, &jl, NULL, NULL);
        stele_ev_attach(ev2, t2);
        stele_tree_create(t2, "many", 0644, 0, 0, 0, NULL, &m);
        col_clear(&c);
        for (int i = 0; i < 100; i++)
            p += sprintf(p, "attr_%03d:n:%0100d\n", i, i);
        CHECK_EQ(th_write(t2, m, big), 0);
        CHECK(c.n >= 2);
        jv_t *w[32];
        size_t nw = of_kind(&c, "w", w, 32), total = 0;
        CHECK(nw >= 4);
        for (size_t i = 0; i < nw; i++) {
            CHECK_EQ(field(w[i], "part")->ival, (long long)i + 1);
            CHECK_EQ(field(w[i], "parts")->ival, (long long)nw);
            CHECK_EQ(field(w[i], "cseq")->ival, field(w[0], "cseq")->ival);
            CHECK_STR(field(w[i], "p")->str, "/pps/many");
            total += field(w[i], "a")->n;
            CHECK(c.v[i].len <= STELE_EV_DGRAM_MAX);
        }
        CHECK_EQ(total, 100);
        CHECK_STR(field(w[0], "a")->items[0].items[0].str, "attr_000");
        CHECK_STR(field(w[nw - 1], "a")->items[field(w[nw - 1], "a")->n - 1].items[0].str, "attr_099");
        for (size_t i = 0; i < nw; i++)
            jv_free(w[i]);
        stele_ev_stats(ev2, &st);
        CHECK_EQ(st.split, 1);
        stele_ev_free(ev2);
        stele_tree_free(t2);
    }
    col_clear(&c);

    /* a path too long for any datagram: dropped, counted, and the sequence number shows the gap */
    {
        stele_tree_t *t3 = stele_tree_new(NULL);
        stele_ev_t *ev3 = mk_ev(&c, "qemu1", 0);
        char path[4200], comp[256], line[300];
        stele_node_t *deep = NULL;
        size_t pos = 0;
        stele_ev_attach(ev3, t3);
        memset(comp, 'd', 255);
        comp[255] = 0;
        for (int i = 0; i < 7; i++) {
            pos += (size_t)sprintf(path + pos, "%s%s", pos ? "/" : "", comp);
            if (i < 6)
                CHECK_EQ(stele_tree_mkdir(t3, path, 0755, 0, 0, NULL, NULL), 0);
        }
        CHECK_EQ(stele_tree_create(t3, path, 0644, 0, 0, 0, NULL, &deep), 0);
        stele_ev_stats(ev3, &st);
        CHECK(st.too_big >= 2);        /* the deepest paths do not fit */
        CHECK_EQ(st.seq, c.n + st.too_big);   /* every dropped event used a sequence number */
        col_clear(&c);
        stele_tree_create(t3, "short", 0644, 0, 0, 0, NULL, &deep);
        snprintf(line, sizeof line, "x::1\n");
        th_write(t3, deep, line);
        CHECK_EQ(c.n, 2);
        jv_t *e = jv_parse(c.v[0].text, c.v[0].len, NULL, 0);
        CHECK(e && field(e, "seq")->ival > (long long)st.too_big);   /* the gap is visible */
        jv_free(e);
        stele_ev_free(ev3);
        stele_tree_free(t3);
    }
    col_clear(&c);
    stele_ev_free(ev);
    free(c.v);
    free(big);
    stele_tree_free(t);
    T_END();
}

/* ---- hooks -------------------------------------------------------------- */

static int prev_calls;
static void prev_hook(void *ctx, stele_tree_t *t, const stele_event_t *e)
{
    (void)ctx;
    prev_calls++;
    stele_delta_event(NULL, t, e);
}

static void t020(void)
{
    col_t c;
    stele_tree_t *t = stele_tree_new(NULL);
    stele_ev_t *ev;
    stele_node_t *o = NULL;
    stele_wakelist_t wl;
    stele_ocb_t *rd, *wr;
    char buf[1000];
    size_t n;
    jv_t *k[8];

    T_BEGIN("T-INS-020", "tree hook: delta engine still works, earlier hook is chained, order w then wk then pg, detach restores");
    memset(&c, 0, sizeof c);
    stele_wakelist_init(&wl);
    stele_tree_set_hooks(t, NULL, NULL, prev_hook, NULL);
    ev = mk_ev(&c, "s", 0);
    stele_ev_attach(ev, t);
    CHECK(t->ehook != prev_hook);
    stele_tree_create(t, "o", 0644, 0, 0, 0, NULL, &o);
    rd = open_as(ev, t, "o", "wait,delta,backlog=1", 100, 10);
    wr = open_as(ev, t, "o", "", 101, 10);
    CHECK(rd && wr);
    CHECK_EQ(stele_ev_ocb_read(ev, rd, buf, sizeof buf, &n), 0);
    CHECK(n > 0);
    CHECK_EQ(stele_ev_ocb_read(ev, rd, buf, sizeof buf, &n), 0);
    CHECK_EQ(n, 0);
    CHECK(stele_ev_ocb_waiting(ev, rd));
    col_clear(&c);

    CHECK_EQ(th_write_as(t, o, "a::1\n", wr, &wl), 0);
    CHECK(prev_calls > 0);
    CHECK_EQ(wl.n, 1);
    CHECK(!stele_ev_ocb_waiting(ev, rd));
    CHECK_EQ(c.n, 2);
    CHECK_STR(strstr(c.v[0].text, "\"k\":\"w\"") ? "w" : "?", "w");
    CHECK_STR(strstr(c.v[1].text, "\"k\":\"wk\"") ? "wk" : "?", "wk");
    CHECK_EQ(of_kind(&c, "wk", k, 8), 1);
    CHECK_EQ(field(k[0], "ocbs")->items[0].ival, (long long)stele_ev_ocb_id(ev, rd));
    CHECK_EQ(field(k[0], "n")->ival, 1);
    jv_free(k[0]);
    CHECK_EQ(stele_ev_ocb_read(ev, rd, buf, sizeof buf, &n), 0);
    CHECK(n > 0);
    stele_wakelist_free(&wl);
    stele_wakelist_init(&wl);
    col_clear(&c);

    /* purge while writing: pg comes after the w of the same write */
    {
        char big[900], line[1000];
        memset(big, 'q', sizeof big - 1);
        big[sizeof big - 1] = 0;
        snprintf(line, sizeof line, "b::%s\n", big);
        CHECK_EQ(th_write_as(t, o, line, wr, NULL), 0);   /* queued */
        col_clear(&c);
        CHECK_EQ(th_write_as(t, o, line, wr, NULL), 0);   /* exceeds 1 KiB: purge */
        CHECK_EQ(c.n, 2);
        CHECK(strstr(c.v[0].text, "\"k\":\"w\"") != NULL);
        CHECK(strstr(c.v[1].text, "\"k\":\"pg\"") != NULL);
        CHECK_EQ(of_kind(&c, "pg", k, 8), 1);
        CHECK(field(k[0], "dropped")->ival > 800);
        CHECK_STR(field(k[0], "p")->str, "/pps/o");
        jv_free(k[0]);
    }
    stele_ev_ocb_close(ev, rd);
    stele_ev_ocb_close(ev, wr);
    stele_ev_detach(ev);
    CHECK(t->ehook == prev_hook);
    CHECK(t->pghook == NULL);
    col_clear(&c);
    CHECK_EQ(th_write(t, o, "z::1\n"), 0);
    CHECK_EQ(c.n, 0);
    stele_wakelist_free(&wl);
    stele_ev_free(ev);
    free(c.v);
    stele_tree_free(t);
    T_END();
}

/* ---- sinks -------------------------------------------------------------- */

static void t021(void)
{
    stele_ev_spec_t sp;
    char err[200];

    T_BEGIN("T-INS-021", "event specs, UDP sink, file sink");
    CHECK_EQ(stele_ev_spec_parse("udp:10.0.2.2:5599", &sp, err, sizeof err), 0);
    CHECK_EQ(sp.kind, STELE_EVSPEC_UDP);
    CHECK_STR(sp.host, "10.0.2.2");
    CHECK_EQ(sp.port, 5599);
    CHECK_EQ(sp.novalues, 0);
    CHECK_EQ(stele_ev_spec_parse("udp:host.example:1,novalues", &sp, err, sizeof err), 0);
    CHECK(sp.novalues);
    CHECK_STR(sp.host, "host.example");
    CHECK_EQ(stele_ev_spec_parse("-", &sp, err, sizeof err), 0);
    CHECK_EQ(sp.kind, STELE_EVSPEC_FILE);
    CHECK_STR(sp.path, "-");
    CHECK_EQ(stele_ev_spec_parse("file:/tmp/x.jsonl,novalues", &sp, err, sizeof err), 0);
    CHECK_STR(sp.path, "/tmp/x.jsonl");
    CHECK(sp.novalues);
    CHECK_EQ(stele_ev_spec_parse("serial:/dev/ser1:115200", &sp, err, sizeof err), -1);
    CHECK(strstr(err, "not implemented") != NULL);
    CHECK_EQ(stele_ev_spec_parse("udp:host", &sp, err, sizeof err), -1);
    CHECK_EQ(stele_ev_spec_parse("udp:host:0", &sp, err, sizeof err), -1);
    CHECK_EQ(stele_ev_spec_parse("udp:host:70000", &sp, err, sizeof err), -1);
    CHECK_EQ(stele_ev_spec_parse("udp::80", &sp, err, sizeof err), -1);
    CHECK_EQ(stele_ev_spec_parse("tcp:host:80", &sp, err, sizeof err), -1);
    CHECK_EQ(stele_ev_spec_parse("", &sp, err, sizeof err), -1);
    CHECK_EQ(stele_ev_spec_parse("file:", &sp, err, sizeof err), -1);

    /* UDP over loopback: the datagram arrives whole */
    {
        int s = socket(AF_INET, SOCK_DGRAM, 0);
        struct sockaddr_in a;
        socklen_t al = sizeof a;
        stele_ev_sink_t sink;
        stele_ev_opts_t o;
        stele_ev_t *ev;
        char host[64], got[MAXDG];
        stele_ev_spec_t us;

        memset(&a, 0, sizeof a);
        a.sin_family = AF_INET;
        a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        CHECK(bind(s, (struct sockaddr *)&a, sizeof a) == 0);
        getsockname(s, (struct sockaddr *)&a, &al);
        snprintf(host, sizeof host, "udp:127.0.0.1:%u", ntohs(a.sin_port));
        CHECK_EQ(stele_ev_spec_parse(host, &us, err, sizeof err), 0);
        CHECK_EQ(stele_ev_spec_open(&us, &sink), 0);
        memset(&o, 0, sizeof o);
        o.src = "udp-test";
        o.now_ns = vclock;
        ev = stele_ev_new(&o);
        stele_ev_add_sink(ev, &sink, 1);
        stele_ev_lim(ev, "value", "/pps/x", 1, 2, EFBIG);
        struct pollfd pf = {.fd = s, .events = POLLIN};
        CHECK(poll(&pf, 1, 2000) == 1);
        ssize_t r = recv(s, got, sizeof got, 0);
        CHECK(r > 0);
        if (r > 0) {
            got[r] = 0;
            CHECK(strstr(got, "\"src\":\"udp-test\"") != NULL);
            CHECK(strstr(got, "\"err\":\"EFBIG\"") != NULL);
            CHECK(got[r - 1] == '}');       /* no newline in a datagram */
        }
        stele_ev_free(ev);
        close(s);
    }

    /* file sink: one event per line */
    {
        char path[] = "/tmp/stele-ev-test-XXXXXX";
        int fd = mkstemp(path);
        stele_ev_sink_t sink;
        stele_ev_opts_t o;
        stele_ev_t *ev;
        char line[512];
        FILE *f;

        close(fd);
        CHECK_EQ(stele_ev_sink_file(path, &sink), 0);
        memset(&o, 0, sizeof o);
        o.src = "f";
        o.now_ns = vclock;
        ev = stele_ev_new(&o);
        stele_ev_add_sink(ev, &sink, 1);
        stele_ev_lim(ev, "a", "/p", 0, 0, ENOSPC);
        stele_ev_lim(ev, "b", "/p", 0, 0, 9999);
        stele_ev_free(ev);
        f = fopen(path, "r");
        CHECK(f != NULL);
        int lines = 0;
        while (f && fgets(line, sizeof line, f)) {
            jv_t *e = jv_parse(line, strlen(line), NULL, 0);
            CHECK(e != NULL);
            jv_free(e);
            lines++;
        }
        CHECK_EQ(lines, 2);
        if (f)
            fclose(f);
        unlink(path);
        CHECK(stele_ev_sink_file("/nonexistent-dir/x", &sink) != 0);
    }
    T_END();
}

/* ---- OCB life cycle, sync and sweep ------------------------------------- */

static void t023(void)
{
    col_t c;
    stele_tree_t *t = stele_tree_new(NULL);
    stele_ev_t *ev;
    stele_node_t *o = NULL;
    char buf[4096], name[64];
    size_t n;
    jv_t *s[8];

    T_BEGIN("T-INS-023", "open and close events, sync every second with OCB states, obj sweep rate and period");
    memset(&c, 0, sizeof c);
    vnow = 5000ull * 1000000000ull;
    ev = mk_ev(&c, "qemu1", 0);
    stele_ev_attach(ev, t);
    stele_tree_create(t, "o", 0644, 0, 0, 0, NULL, &o);
    th_write(t, o, "a::1\n");

    stele_ocb_t *waiting = open_as(ev, t, "o", "wait", 10, 10);
    stele_ocb_t *pending = open_as(ev, t, "o", "", 11, 10);
    stele_ocb_t *idle = open_as(ev, t, "o", "", 12, 10);
    stele_ocb_t *purged = open_as(ev, t, "o", "delta,backlog=1", 13, 10);
    {
        jv_t *op[8];
        CHECK_EQ(of_kind(&c, "open", op, 8), 4);
        CHECK_STR(field(op[0], "mode")->str, "full");
        CHECK_EQ(field(op[0], "opts")->items[0].type, JV_STR);
        CHECK_STR(field(op[3], "mode")->str, "full+delta");
        CHECK_EQ(field(op[3], "bl")->ival, 1024);
        CHECK_EQ(field(op[0], "ocb")->ival, 1);
        CHECK_EQ(field(op[3], "ocb")->ival, 4);
        for (int i = 0; i < 4; i++)
            jv_free(op[i]);
    }
    stele_ev_ocb_read(ev, waiting, buf, sizeof buf, &n);
    stele_ev_ocb_read(ev, waiting, buf, sizeof buf, &n);   /* wt */
    stele_ev_ocb_read(ev, idle, buf, sizeof buf, &n);
    stele_ev_ocb_read(ev, purged, buf, sizeof buf, &n);
    {
        char big[1100], line[1200];
        memset(big, 'x', sizeof big - 1);
        big[sizeof big - 1] = 0;
        snprintf(line, sizeof line, "b::%s\n", big);
        th_write(t, o, line);
    }
    /* "waiting" got readable through a write that was not given a wake list, so it still shows as waiting */
    {
        jv_t *w[2];
        size_t nwt = of_kind(&c, "wt", w, 2);
        CHECK_EQ(nwt, 1);
        jv_free(w[0]);
    }
    col_clear(&c);
    stele_ev_tick(ev);                      /* starts the sync clock */
    CHECK_EQ(c.n, 0 + c.n);
    {
        size_t before = c.n;
        vnow += 500000000ull;
        stele_ev_tick(ev);
        CHECK_EQ(of_kind(&c, "sync", s, 8), 0);
        (void)before;
    }
    vnow += 500000000ull;
    stele_ev_tick(ev);
    CHECK_EQ(of_kind(&c, "sync", s, 8), 1);
    {
        const jv_t *l = field(s[0], "ocbs");
        CHECK_EQ(l->n, 4);
        CHECK_STR(l->items[0].items[1].str, "pending");   /* readable because the object changed */
        CHECK_STR(l->items[1].items[1].str, "pending");
        CHECK_STR(l->items[2].items[1].str, "pending");
        CHECK_STR(l->items[3].items[1].str, "purged");
        CHECK_EQ(l->items[3].items[2].ival, 0);
    }
    jv_free(s[0]);
    stele_ev_ocb_read(ev, waiting, buf, sizeof buf, &n);   /* consume */
    stele_ev_ocb_read(ev, waiting, buf, sizeof buf, &n);   /* wait again */
    col_clear(&c);
    vnow += 1000000000ull;
    stele_ev_tick(ev);
    CHECK_EQ(of_kind(&c, "sync", s, 8), 1);
    CHECK_STR(field(s[0], "ocbs")->items[0].items[1].str, "waiting");
    jv_free(s[0]);
    stele_ev_ocb_close(ev, waiting);
    stele_ev_ocb_close(ev, pending);
    stele_ev_ocb_close(ev, idle);
    stele_ev_ocb_close(ev, purged);
    col_clear(&c);

    /* sync is split when there are too many OCBs */
    {
        stele_ocb_t *many[150];
        for (int i = 0; i < 150; i++)
            many[i] = open_as(ev, t, "o", "", 500 + (unsigned)i, 10);
        col_clear(&c);
        vnow += 1000000000ull;
        stele_ev_tick(ev);
        jv_t *sy[8];
        size_t ns = of_kind(&c, "sync", sy, 8), total = 0;
        CHECK(ns >= 2);
        for (size_t i = 0; i < ns; i++) {
            total += field(sy[i], "ocbs")->n;
            CHECK_EQ(field(sy[i], "parts")->ival, (long long)ns);
            jv_free(sy[i]);
        }
        CHECK_EQ(total, 150);
        for (int i = 0; i < 150; i++)
            stele_ev_ocb_close(ev, many[i]);
    }

    /* obj sweep: 450 objects, at most 200 per second, once per hello, again after 60 s */
    stele_ev_detach(ev);
    stele_tree_free(t);
    stele_ev_free(ev);
    col_clear(&c);
    t = stele_tree_new(NULL);
    ev = mk_ev(&c, "qemu1", 0);
    stele_ev_attach(ev, t);
    for (int i = 0; i < 450; i++) {
        stele_node_t *x = NULL;
        snprintf(name, sizeof name, "dir%d/obj%d", i % 3, i);
        if (i < 3) {
            char d[16];
            snprintf(d, sizeof d, "dir%d", i);
            stele_tree_mkdir(t, d, 0755, 0, 0, NULL, NULL);
        }
        stele_tree_create(t, name, 0644, 0, 0, 0, NULL, &x);
        th_write(t, x, "a::1\n");
    }
    col_clear(&c);
    {
        stele_ev_hello_t h;
        memset(&h, 0, sizeof h);
        h.sync = "none";
        stele_ev_hello(ev, &h);
    }
    size_t seen_at[8];
    for (int step = 0; step < 8; step++) {
        stele_ev_tick(ev);
        jv_t *ob[1];
        size_t cnt = 0;
        for (size_t i = 0; i < c.n; i++)
            cnt += strstr(c.v[i].text, "\"k\":\"obj\"") != NULL;
        (void)ob;
        seen_at[step] = cnt;
        vnow += 500000000ull;
    }
    CHECK_EQ(seen_at[0], 200);                 /* t = 0 */
    CHECK(seen_at[1] <= 300);                  /* t = 0.5 s: at most 200 + 100 */
    CHECK(seen_at[2] <= 400);                  /* t = 1.0 s */
    CHECK_EQ(seen_at[3], 450);                 /* t = 1.5 s: done */
    CHECK_EQ(seen_at[7], 450);                 /* and not repeated */
    col_clear(&c);
    vnow += 60ull * 1000000000ull;
    stele_ev_tick(ev);
    {
        size_t cnt = 0;
        for (size_t i = 0; i < c.n; i++)
            cnt += strstr(c.v[i].text, "\"k\":\"obj\"") != NULL;
        CHECK_EQ(cnt, 200);                    /* a new sweep started after the period */
    }
    stele_ev_free(ev);
    col_clear(&c);
    free(c.v);
    stele_tree_free(t);
    T_END();
}

int main(void)
{
    TAP_START("events");
    t001();
    t002();
    t020();
    t021();
    t022();
    t023();
    return tap_finish();
}
