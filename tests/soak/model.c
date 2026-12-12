/* SPDX-License-Identifier: Apache-2.0 */
/* Independent model of the soak workload: built only from the write log. */
#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "soak.h"

typedef struct m_attr {
    char name[48];
    char *val;
    int nopersist;
} m_attr_t;

typedef struct m_ent {
    char path[SK_PATHMAX];
    int is_dir;
    m_attr_t *a;
    size_t na, ca;
} m_ent_t;

typedef struct model {
    m_ent_t *e;
    size_t n, c;
} model_t;

static m_ent_t *m_find(model_t *m, const char *p)
{
    for (size_t i = 0; i < m->n; i++)
        if (strcmp(m->e[i].path, p) == 0)
            return &m->e[i];
    return NULL;
}

static m_ent_t *m_add(model_t *m, const char *p, int dir)
{
    m_ent_t *e = m_find(m, p);

    if (e)
        return e;
    if (m->n == m->c) {
        m->c = m->c ? m->c * 2 : 64;
        m->e = realloc(m->e, m->c * sizeof *m->e);
        if (!m->e)
            abort();
    }
    e = &m->e[m->n++];
    memset(e, 0, sizeof *e);
    snprintf(e->path, sizeof e->path, "%s", p);
    e->is_dir = dir;
    return e;
}

static void e_clear(m_ent_t *e)
{
    for (size_t i = 0; i < e->na; i++)
        free(e->a[i].val);
    e->na = 0;
}

static void m_del(model_t *m, const char *p)
{
    for (size_t i = 0; i < m->n; i++)
        if (strcmp(m->e[i].path, p) == 0) {
            e_clear(&m->e[i]);
            free(m->e[i].a);
            m->e[i] = m->e[--m->n];
            return;
        }
}

static void e_set(m_ent_t *e, const char *name, const char *val, int np)
{
    for (size_t i = 0; i < e->na; i++)
        if (strcmp(e->a[i].name, name) == 0) {
            free(e->a[i].val);
            e->a[i].val = strdup(val);
            e->a[i].nopersist = np;
            return;
        }
    if (e->na == e->ca) {
        e->ca = e->ca ? e->ca * 2 : 8;
        e->a = realloc(e->a, e->ca * sizeof *e->a);
        if (!e->a)
            abort();
    }
    snprintf(e->a[e->na].name, sizeof e->a[e->na].name, "%s", name);
    e->a[e->na].val = strdup(val);
    e->a[e->na].nopersist = np;
    e->na++;
}

static const m_attr_t *e_get(const m_ent_t *e, const char *name)
{
    for (size_t i = 0; i < e->na; i++)
        if (strcmp(e->a[i].name, name) == 0)
            return &e->a[i];
    return NULL;
}

/* Log lines: M<TAB>path | C<TAB>path | D<TAB>path | W<TAB>path<TAB>n|p<TAB>name<TAB>value */
static int load_log(model_t *m, const char *logpath, sk_verify_result_t *r)
{
    FILE *f = fopen(logpath, "r");
    char line[1024];

    if (!f)
        return -1;
    while (fgets(line, sizeof line, f)) {
        char *nl = strchr(line, '\n'), *f1, *f2, *f3, *f4;

        if (!nl) {
            snprintf(r->first_error, sizeof r->first_error, "log line too long or torn");
            fclose(f);
            return -1;
        }
        *nl = 0;
        f1 = strchr(line, '\t');
        if (!f1)
            continue;
        *f1++ = 0;
        switch (line[0]) {
        case 'M': m_add(m, f1, 1); break;
        case 'C': e_clear(m_add(m, f1, 0)); break;
        case 'D': m_del(m, f1); break;
        case 'W':
            f2 = strchr(f1, '\t');
            f3 = f2 ? strchr(f2 + 1, '\t') : NULL;
            f4 = f3 ? strchr(f3 + 1, '\t') : NULL;
            if (!f4)
                continue;
            *f2 = *f3 = *f4 = 0;
            {
                m_ent_t *e = m_find(m, f1);

                if (e)
                    e_set(e, f3 + 1, f4 + 1, f2[1] == 'n');
            }
            break;
        default: break;
        }
    }
    fclose(f);
    return 0;
}

static void note(sk_verify_result_t *r, const char *fmt, const char *a, const char *b)
{
    if (!r->first_error[0])
        snprintf(r->first_error, sizeof r->first_error, fmt, a, b ? b : "");
}

typedef struct lctx {
    model_t *m;
    const char *dir;
    sk_verify_result_t *r;
    char (*seen)[SK_PATHMAX];
    size_t nseen, cseen;
} lctx_t;

static void on_child(void *vc, const char *name)
{
    lctx_t *c = vc;
    char p[SK_PATHMAX];

    if (name[0] == '.')
        return;
    snprintf(p, sizeof p, "%s/%s", c->dir, name);
    if (!m_find(c->m, p)) {
        c->r->extra++;
        note(c->r, "unexpected entry %s%s", p, "");
    }
    c->nseen++;
}

static int parent_is(const char *path, const char *dir)
{
    size_t dl = strlen(dir);
    const char *rest;

    if (strncmp(path, dir, dl) != 0 || path[dl] != '/')
        return 0;
    rest = path + dl + 1;
    return *rest && !strchr(rest, '/');
}

static void check_obj(const sk_backend_t *be, m_ent_t *e, int skip_n, sk_verify_result_t *r)
{
    char buf[SK_BUF];
    size_t n = 0, expect = 0;
    int bad = 0, rc = be->read(e->path, buf, sizeof buf - 1, &n);
    char *p, *save;

    if (rc) {
        r->unreadable++;
        r->missing++;
        note(r, "cannot read %s (errno %s)", e->path, rc == 2 ? "ENOENT" : "other");
        return;
    }
    buf[n] = 0;
    for (size_t i = 0; i < e->na; i++)
        if (!(skip_n && e->a[i].nopersist))
            expect++;
    {
        size_t got = 0;

        for (p = strtok_r(buf, "\n", &save); p; p = strtok_r(NULL, "\n", &save)) {
            char *c1, *c2;
            const m_attr_t *a;

            if (*p == '[')
                p = strchr(p, ']') ? strchr(p, ']') + 1 : p;
            if (*p == '@')
                continue;
            c1 = strchr(p, ':');
            c2 = c1 ? strchr(c1 + 1, ':') : NULL;
            if (!c2) {
                bad++;
                note(r, "malformed line in %s: %s", e->path, p);
                continue;
            }
            *c1 = 0;
            a = e_get(e, p);
            if (!a || (skip_n && a->nopersist)) {
                bad++;
                r->bad_attrs++;
                note(r, "unexpected attribute in %s: %s", e->path, p);
            } else if (strcmp(a->val, c2 + 1) != 0) {
                bad++;
                r->bad_attrs++;
                note(r, "wrong value in %s: attribute %s", e->path, p);
            }
            got++;
        }
        if (got != expect && !bad) {
            bad++;
            r->bad_attrs++;
            note(r, "attribute count differs in %s%s", e->path, "");
        }
    }
    r->attrs += (long)expect;
    if (bad)
        r->bad_objects++;
}

int sk_verify(const sk_backend_t *be, const char *logpath, int skip_n, sk_verify_result_t *r)
{
    model_t m;
    lctx_t c;

    memset(&m, 0, sizeof m);
    memset(r, 0, sizeof *r);
    if (load_log(&m, logpath, r) != 0) {
        if (!r->first_error[0])
            snprintf(r->first_error, sizeof r->first_error, "cannot read write log");
        return -1;
    }
    for (size_t i = 0; i < m.n; i++) {
        m_ent_t *e = &m.e[i];

        if (!e->is_dir) {
            r->objects++;
            check_obj(be, e, skip_n, r);
            continue;
        }
        memset(&c, 0, sizeof c);
        c.m = &m;
        c.dir = e->path;
        c.r = r;
        if (be->list(e->path, on_child, &c) != 0) {
            r->missing++;
            note(r, "cannot list directory %s%s", e->path, "");
            continue;
        }
        {
            size_t want = 0;

            for (size_t j = 0; j < m.n; j++)
                if (parent_is(m.e[j].path, e->path))
                    want++;
            if (c.nseen < want) {
                r->missing += (long)(want - c.nseen);
                note(r, "directory %s lists fewer entries than the log says%s", e->path, "");
            }
        }
    }
    for (size_t i = 0; i < m.n; i++) {
        e_clear(&m.e[i]);
        free(m.e[i].a);
    }
    free(m.e);
    return (r->bad_objects || r->missing || r->extra || r->bad_attrs) ? 1 : 0;
}
