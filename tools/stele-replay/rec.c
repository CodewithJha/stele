/* SPDX-License-Identifier: Apache-2.0 */
#define _POSIX_C_SOURCE 200809L
#include "rec.h"

#include <errno.h>
#include <math.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "jsonv.h"
#include "stele/journal.h"
#include "stele/tree.h"

#define FILE_MAX ((size_t)1 << 30)

static void seterr(char *err, size_t cap, const char *fmt, ...)
{
    va_list ap;

    if (!err || !cap)
        return;
    va_start(ap, fmt);
    vsnprintf(err, cap, fmt, ap);
    va_end(ap);
}

static const char *const KINDS[] = {"hello", "obj", "w", "cr", "rm", "tr", "open", "close", "wt",
                                    "wk", "sync", "pg", "lim", "j", "cp", "rc",
                                    "journal_error", "br", "map", NULL};

static int known_kind(const char *k)
{
    for (int i = 0; KINDS[i]; i++)
        if (strcmp(KINDS[i], k) == 0)
            return 1;
    return 0;
}

static const jv_t *need(const jv_t *o, const char *key, int type, char *err, size_t cap)
{
    const jv_t *v = jv_get(o, key);

    if (!v) {
        seterr(err, cap, "missing field \"%s\"", key);
        return NULL;
    }
    if (v->type != type) {
        seterr(err, cap, "field \"%s\" has the wrong type", key);
        return NULL;
    }
    return v;
}

/* ---- header ------------------------------------------------------------ */

static int copy_str(char *dst, size_t cap, const jv_t *o, const char *key, char *err, size_t ecap)
{
    const jv_t *v = need(o, key, JV_STR, err, ecap);

    if (!v)
        return -1;
    if (v->slen >= cap || memchr(v->str, 0, v->slen)) {
        seterr(err, ecap, "field \"%s\" is too long", key);
        return -1;
    }
    memcpy(dst, v->str, v->slen);
    dst[v->slen] = '\0';
    return 0;
}

int srec_parse_header(const char *s, size_t n, srec_header_t *h, char *err, size_t errcap)
{
    char jerr[96];
    jv_t *v = jv_parse(s, n, jerr, sizeof jerr);
    const jv_t *x;
    int rc = -1;

    if (!v) {
        seterr(err, errcap, "header is not valid JSON (%s)", jerr);
        return -1;
    }
    if (v->type != JV_OBJ) {
        seterr(err, errcap, "header is not a JSON object");
        goto out;
    }
    x = jv_get(v, "stelerec");
    if (!x) {
        seterr(err, errcap, "not a .stelerec file: header has no \"stelerec\" member");
        goto out;
    }
    if (!jv_is_int(x) || x->ival != 1) {
        seterr(err, errcap, "unsupported .stelerec version (this program reads version 1)");
        goto out;
    }
    memset(h, 0, sizeof *h);
    if (copy_str(h->label, sizeof h->label, v, "label", err, errcap) ||
        copy_str(h->created, sizeof h->created, v, "created", err, errcap) ||
        copy_str(h->source, sizeof h->source, v, "source", err, errcap))
        goto out;
    x = need(v, "t0", JV_NUM, err, errcap);
    if (!x)
        goto out;
    if (!(x->num >= 0) || x->num > 1e12) {
        seterr(err, errcap, "header t0 is out of range");
        goto out;
    }
    h->t0 = x->num;
    rc = 0;
out:
    jv_free(v);
    return rc;
}

/* ---- lines -------------------------------------------------------------- */

void srec_line_free(srec_line_t *l)
{
    for (size_t i = 0; i < l->na; i++) {
        stele_free(l->a[i].name);
        stele_free(l->a[i].val);
    }
    stele_free(l->a);
    for (size_t i = 0; i < l->nd; i++)
        stele_free(l->d[i]);
    stele_free(l->d);
    stele_free(l->path);
    memset(l, 0, sizeof *l);
}

static int valid_qual(const char *q)
{
    static const char *const ok[] = {"", "n", "i", "-i", "n,i", "n,-i"};

    for (size_t i = 0; i < sizeof ok / sizeof ok[0]; i++)
        if (strcmp(q, ok[i]) == 0)
            return 1;
    return 0;
}

static int load_w(const jv_t *v, srec_line_t *l, char *err, size_t cap)
{
    const jv_t *a = need(v, "a", JV_ARR, err, cap);
    const jv_t *d = a ? need(v, "d", JV_ARR, err, cap) : NULL;

    if (!a || !d)
        return -1;
    if (jv_get(v, "vt") || jv_get(v, "vl"))
        l->unreplayable = 1;
    if (a->n) {
        l->a = stele_calloc(a->n * sizeof *l->a);
        if (!l->a)
            return -1;
    }
    for (size_t i = 0; i < a->n; i++) {
        const jv_t *e = &a->items[i];
        srec_attr_t *t = &l->a[l->na];

        if (e->type != JV_ARR || e->n != 4 || e->items[0].type != JV_STR ||
            e->items[1].type != JV_STR || e->items[2].type != JV_STR ||
            e->items[3].type != JV_STR) {
            seterr(err, cap, "a[%zu] is not [name, enc, value, qualifier]", i);
            return -1;
        }
        if (!stele_name_valid_attr(e->items[0].str, e->items[0].slen)) {
            seterr(err, cap, "a[%zu]: invalid attribute name", i);
            return -1;
        }
        if (e->items[1].slen > STELE_ENC_MAX ||
            (e->items[1].slen && !stele_enc_valid(e->items[1].str, e->items[1].slen))) {
            seterr(err, cap, "a[%zu]: invalid encoding", i);
            return -1;
        }
        if (e->items[3].slen >= sizeof t->qual || !valid_qual(e->items[3].str)) {
            seterr(err, cap, "a[%zu]: invalid qualifier", i);
            return -1;
        }
        if (memchr(e->items[2].str, 0, e->items[2].slen) ||
            memchr(e->items[2].str, '\n', e->items[2].slen)) {
            seterr(err, cap, "a[%zu]: value holds a NUL or newline", i);
            return -1;
        }
        t->name = stele_strndup(e->items[0].str, e->items[0].slen);
        t->val = stele_strndup(e->items[2].str, e->items[2].slen);
        if (!t->name || !t->val) {
            stele_free(t->name);
            stele_free(t->val);
            return -1;
        }
        t->vlen = e->items[2].slen;
        memcpy(t->enc, e->items[1].str, e->items[1].slen);
        memcpy(t->qual, e->items[3].str, e->items[3].slen);
        l->na++;
    }
    if (d->n) {
        l->d = stele_calloc(d->n * sizeof *l->d);
        if (!l->d)
            return -1;
    }
    for (size_t i = 0; i < d->n; i++) {
        const jv_t *e = &d->items[i];

        if (e->type != JV_STR || !stele_name_valid_attr(e->str, e->slen)) {
            seterr(err, cap, "d[%zu] is not an attribute name", i);
            return -1;
        }
        l->d[l->nd] = stele_strndup(e->str, e->slen);
        if (!l->d[l->nd])
            return -1;
        l->nd++;
    }
    return 0;
}

int srec_parse_line(const char *s, size_t n, srec_line_t *out, char *err, size_t errcap)
{
    char jerr[96];
    jv_t *v = jv_parse(s, n, jerr, sizeof jerr);
    const jv_t *x;
    int rc = -1;

    memset(out, 0, sizeof *out);
    if (!v) {
        seterr(err, errcap, "not valid JSON (%s)", jerr);
        return -1;
    }
    if (v->type != JV_OBJ) {
        seterr(err, errcap, "not a JSON object");
        goto out;
    }
    if (!(x = need(v, "dt", JV_NUM, err, errcap)))
        goto out;
    if (!(x->num >= 0) || x->num > 1e9) {
        seterr(err, errcap, "dt must be a number from 0 to 1e9");
        goto out;
    }
    out->dt = x->num;
    if (!(x = need(v, "k", JV_STR, err, errcap)))
        goto out;
    if (memchr(x->str, 0, x->slen) || !known_kind(x->str)) {
        seterr(err, errcap, "unknown event kind \"%.20s\"", x->str);
        goto out;
    }
    if (strcmp(x->str, "w") == 0)
        out->kind = SREC_W;
    else if (strcmp(x->str, "cr") == 0)
        out->kind = SREC_CR;
    else if (strcmp(x->str, "rm") == 0)
        out->kind = SREC_RM;
    else if (strcmp(x->str, "tr") == 0)
        out->kind = SREC_TR;
    else
        out->kind = SREC_OTHER;
    if (out->kind != SREC_OTHER) {
        if (!(x = need(v, "p", JV_STR, err, errcap)))
            goto out;
        if (x->slen < 2 || x->str[0] != '/' || memchr(x->str, 0, x->slen)) {
            seterr(err, errcap, "p must be an absolute path");
            goto out;
        }
        out->path = stele_strndup(x->str, x->slen);
        if (!out->path)
            goto out;
    }
    if (out->kind == SREC_CR || out->kind == SREC_RM) {
        if (!(x = need(v, "type", JV_STR, err, errcap)))
            goto out;
        if (strcmp(x->str, "obj") != 0 && strcmp(x->str, "dir") != 0) {
            seterr(err, errcap, "type must be \"obj\" or \"dir\"");
            goto out;
        }
        out->is_dir = x->str[0] == 'd';
    } else if (out->kind == SREC_W) {
        if (load_w(v, out, err, errcap))
            goto out;
    }
    rc = 0;
out:
    jv_free(v);
    if (rc)
        srec_line_free(out);
    return rc;
}

/* ---- files -------------------------------------------------------------- */

void srec_file_free(srec_file_t *f)
{
    for (size_t i = 0; i < f->n; i++)
        srec_line_free(&f->lines[i]);
    stele_free(f->lines);
    memset(f, 0, sizeof *f);
}

int srec_load_buf(const char *buf, size_t len, srec_file_t *f, size_t *errline, char *err,
                  size_t errcap)
{
    size_t pos = 0, lineno = 0, cap = 0;
    double last = 0;

    memset(f, 0, sizeof *f);
    *errline = 0;
    while (pos < len) {
        const char *nl = memchr(buf + pos, '\n', len - pos);
        size_t ll = nl ? (size_t)(nl - (buf + pos)) : len - pos;
        const char *line = buf + pos;

        pos += ll + (nl ? 1 : 0);
        lineno++;
        if (ll && line[ll - 1] == '\r')
            ll--;
        if (ll == 0) {
            seterr(err, errcap, "empty line");
            goto bad;
        }
        if (lineno == 1) {
            if (srec_parse_header(line, ll, &f->h, err, errcap))
                goto bad;
            continue;
        }
        if (f->n == cap) {
            size_t nc = cap ? cap * 2 : 64;
            srec_line_t *nl2 = stele_realloc(f->lines, nc * sizeof *nl2);

            if (!nl2) {
                seterr(err, errcap, "out of memory");
                goto bad;
            }
            f->lines = nl2;
            cap = nc;
        }
        if (srec_parse_line(line, ll, &f->lines[f->n], err, errcap))
            goto bad;
        f->lines[f->n].lineno = lineno;
        if (f->lines[f->n].dt < last) {
            seterr(err, errcap, "dt goes backwards (%.3f after %.3f)", f->lines[f->n].dt, last);
            srec_line_free(&f->lines[f->n]);
            goto bad;
        }
        last = f->lines[f->n].dt;
        f->n++;
    }
    if (lineno == 0) {
        seterr(err, errcap, "empty file, a .stelerec file starts with a header line");
        *errline = 1;
        return -1;
    }
    return 0;
bad:
    *errline = lineno ? lineno : 1;
    srec_file_free(f);
    return -1;
}

static char *slurp(const char *path, size_t *len, char *err, size_t errcap)
{
    FILE *fp = fopen(path, "rb");
    char *buf = NULL;
    size_t n = 0, cap = 0;

    if (!fp) {
        seterr(err, errcap, "%s: %s", path, strerror(errno));
        return NULL;
    }
    for (;;) {
        size_t got;

        if (cap - n < 65536) {
            char *nb;

            cap = cap ? cap * 2 : 1 << 16;
            nb = stele_realloc(buf, cap + 1);
            if (!nb || cap > FILE_MAX) {
                seterr(err, errcap, "%s: too large or out of memory", path);
                stele_free(nb ? nb : buf);
                fclose(fp);
                return NULL;
            }
            buf = nb;
        }
        got = fread(buf + n, 1, cap - n, fp);
        n += got;
        if (got == 0)
            break;
    }
    if (ferror(fp)) {
        seterr(err, errcap, "%s: read error", path);
        stele_free(buf);
        fclose(fp);
        return NULL;
    }
    fclose(fp);
    if (!buf)
        buf = stele_alloc(1);
    buf[n] = '\0';
    *len = n;
    return buf;
}

int srec_load(const char *path, srec_file_t *f, size_t *errline, char *err, size_t errcap)
{
    size_t len;
    char *buf = slurp(path, &len, err, errcap);
    int rc;

    memset(f, 0, sizeof *f);
    *errline = 0;
    if (!buf)
        return -1;
    rc = srec_load_buf(buf, len, f, errline, err, errcap);
    stele_free(buf);
    return rc;
}

/* ---- writing ------------------------------------------------------------ */

static void putf(stele_sbuf_t *sb, const char *fmt, ...)
{
    char tmp[128];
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

void srec_iso8601(double t, char out[32])
{
    time_t s = (time_t)t;
    struct tm tm;

    if (gmtime_r(&s, &tm))
        strftime(out, 32, "%Y-%m-%dT%H:%M:%SZ", &tm);
    else
        strcpy(out, "1970-01-01T00:00:00Z");
}

/* Length of the valid UTF-8 sequence at s, or 0. */
static size_t utf8_len(const unsigned char *s, size_t n)
{
    if (s[0] < 0x80)
        return 1;
    if (s[0] >= 0xC2 && s[0] <= 0xDF && n >= 2 && (s[1] & 0xC0) == 0x80)
        return 2;
    if (s[0] >= 0xE0 && s[0] <= 0xEF && n >= 3 && (s[1] & 0xC0) == 0x80 && (s[2] & 0xC0) == 0x80) {
        unsigned cp = ((unsigned)(s[0] & 0x0F) << 12) | ((unsigned)(s[1] & 0x3F) << 6) | (s[2] & 0x3F);

        return cp >= 0x800 && (cp < 0xD800 || cp > 0xDFFF) ? 3 : 0;
    }
    if (s[0] >= 0xF0 && s[0] <= 0xF4 && n >= 4 && (s[1] & 0xC0) == 0x80 &&
        (s[2] & 0xC0) == 0x80 && (s[3] & 0xC0) == 0x80) {
        unsigned cp = ((unsigned)(s[0] & 0x07) << 18) | ((unsigned)(s[1] & 0x3F) << 12) |
                      ((unsigned)(s[2] & 0x3F) << 6) | (s[3] & 0x3F);

        return cp >= 0x10000 && cp <= 0x10FFFF ? 4 : 0;
    }
    return 0;
}

void srec_put_jstr(stele_sbuf_t *sb, const char *s, size_t n)
{
    stele_sbuf_putc(sb, '"');
    for (size_t i = 0; i < n;) {
        unsigned char c = (unsigned char)s[i];
        size_t u;

        if (c == '"' || c == '\\') {
            stele_sbuf_putc(sb, '\\');
            stele_sbuf_putc(sb, (char)c);
            i++;
        } else if (c < 0x20 || c == 0x7F) {
            putf(sb, "\\u%04x", c);
            i++;
        } else if (c < 0x80) {
            stele_sbuf_putc(sb, (char)c);
            i++;
        } else if ((u = utf8_len((const unsigned char *)s + i, n - i)) != 0) {
            stele_sbuf_append(sb, s + i, u);
            i += u;
        } else {
            putf(sb, "\\u%04x", c);
            i++;
        }
    }
    stele_sbuf_putc(sb, '"');
}

void srec_put_header(stele_sbuf_t *sb, const srec_header_t *h)
{
    puts_(sb, "{\"stelerec\":1,\"label\":");
    srec_put_jstr(sb, h->label, strlen(h->label));
    puts_(sb, ",\"created\":");
    srec_put_jstr(sb, h->created, strlen(h->created));
    puts_(sb, ",\"source\":");
    srec_put_jstr(sb, h->source, strlen(h->source));
    putf(sb, ",\"t0\":%.3f}\n", h->t0);
}

int srec_event_to_line(const char *ev, size_t n, double t0, stele_sbuf_t *out)
{
    char err[96];
    jv_t *v = jv_parse(ev, n, err, sizeof err);
    const jv_t *t, *k;
    const char *kp;
    double dt;
    size_t start = out->len;
    int rc = EINVAL;

    if (!v)
        return EINVAL;
    t = jv_get(v, "t");
    k = jv_get(v, "k");
    if (v->type != JV_OBJ || !t || t->type != JV_NUM || !k || k->type != JV_STR)
        goto out;
    kp = NULL;
    for (size_t i = 0; i + 6 < n; i++) {
        if (memcmp(ev + i, ",\"k\":\"", 6) == 0) {
            kp = ev + i + 1;
            break;
        }
    }
    if (!kp)
        goto out;
    dt = t->num - t0;
    if (dt < 0)
        dt = 0;
    putf(out, "{\"dt\":%.3f,", dt);
    stele_sbuf_append(out, kp, n - (size_t)(kp - ev));
    stele_sbuf_putc(out, '\n');
    rc = 0;
out:
    jv_free(v);
    if (!rc) {
        srec_line_t l;

        if (out->err || srec_parse_line(out->p + start + 0, out->len - start - 1, &l, NULL, 0)) {
            out->len = start;
            rc = EINVAL;
        } else {
            srec_line_free(&l);
        }
    } else {
        out->len = start;
    }
    return rc;
}

/* ---- delta stream to lines ---------------------------------------------- */

typedef struct dkey {
    char *name;
    struct dkey *next;
} dkey_t;

struct srec_delta {
    char *dir;
    srec_emit_fn emit;
    void *ctx;
    dkey_t *known;
    int in_block;
    char *name;
    stele_sbuf_t attrs, dels;
    size_t nattrs, ndels;
    size_t lines, purges, bad;
};

srec_delta_t *srec_delta_new(const char *dir, srec_emit_fn emit, void *ctx)
{
    srec_delta_t *d = stele_calloc(sizeof *d);
    size_t n = strlen(dir);

    if (!d)
        return NULL;
    while (n > 1 && dir[n - 1] == '/')
        n--;
    d->dir = stele_strndup(dir, n);
    d->emit = emit;
    d->ctx = ctx;
    stele_sbuf_init(&d->attrs);
    stele_sbuf_init(&d->dels);
    return d;
}

void srec_delta_free(srec_delta_t *d)
{
    if (!d)
        return;
    while (d->known) {
        dkey_t *k = d->known;

        d->known = k->next;
        stele_free(k->name);
        stele_free(k);
    }
    stele_sbuf_free(&d->attrs);
    stele_sbuf_free(&d->dels);
    stele_free(d->name);
    stele_free(d->dir);
    stele_free(d);
}

size_t srec_delta_lines(const srec_delta_t *d) { return d->lines; }
size_t srec_delta_purges(const srec_delta_t *d) { return d->purges; }
size_t srec_delta_bad(const srec_delta_t *d) { return d->bad; }

static dkey_t **find_known(srec_delta_t *d, const char *name)
{
    dkey_t **pp = &d->known;

    while (*pp && strcmp((*pp)->name, name) != 0)
        pp = &(*pp)->next;
    return pp;
}

static void put_path(srec_delta_t *d, stele_sbuf_t *sb, const char *name)
{
    char *p = stele_alloc(strlen(d->dir) + strlen(name) + 2);

    if (!p)
        return;
    sprintf(p, "%s%s%s", d->dir, d->dir[1] ? "/" : "", name);
    srec_put_jstr(sb, p, strlen(p));
    stele_free(p);
}

static void emit_line(srec_delta_t *d, stele_sbuf_t *sb)
{
    stele_sbuf_putc(sb, '\n');
    if (!sb->err && d->emit)
        d->emit(d->ctx, sb->p, sb->len);
    d->lines++;
}

static void emit_node(srec_delta_t *d, const char *kind, const char *name, double dt)
{
    stele_sbuf_t sb;

    stele_sbuf_init(&sb);
    putf(&sb, "{\"dt\":%.3f,\"k\":\"%s\",\"p\":", dt, kind);
    put_path(d, &sb, name);
    if (kind[0] != 't')
        puts_(&sb, ",\"type\":\"obj\"}");
    else
        puts_(&sb, "}");
    emit_line(d, &sb);
    stele_sbuf_free(&sb);
}

static void flush_block(srec_delta_t *d, double dt)
{
    stele_sbuf_t sb;

    if (!d->in_block)
        return;
    d->in_block = 0;
    if (d->nattrs + d->ndels > 0) {
        stele_sbuf_init(&sb);
        putf(&sb, "{\"dt\":%.3f,\"k\":\"w\",\"p\":", dt);
        put_path(d, &sb, d->name);
        puts_(&sb, ",\"a\":[");
        stele_sbuf_append(&sb, d->attrs.p ? d->attrs.p : "", d->attrs.len);
        puts_(&sb, "],\"d\":[");
        stele_sbuf_append(&sb, d->dels.p ? d->dels.p : "", d->dels.len);
        puts_(&sb, "]}");
        emit_line(d, &sb);
        stele_sbuf_free(&sb);
    }
    d->attrs.len = d->dels.len = 0;
    d->nattrs = d->ndels = 0;
    stele_free(d->name);
    d->name = NULL;
}

static void qual_str(unsigned set, unsigned clr, char out[8])
{
    out[0] = '\0';
    if (set & STELE_Q_N)
        strcat(out, "n");
    if (set & STELE_Q_I)
        strcat(out, out[0] ? ",i" : "i");
    else if (clr & STELE_Q_I)
        strcat(out, out[0] ? ",-i" : "-i");
}

static int obj_line(const char *s, size_t n, size_t *name_at)
{
    size_t i = 0, used;
    unsigned set, clr;

    if (n && s[0] == '[') {
        if (stele_qual_parse(s, n, &used, &set, &clr) != 0)
            return 0;
        i = used;
    }
    if (i < n && s[i] == '@') {
        *name_at = i + 1;
        return 1;
    }
    return 0;
}

int srec_delta_feed(srec_delta_t *d, const char *text, size_t len, double dt)
{
    size_t pos = 0;
    int bad = 0;

    while (pos < len) {
        const char *nl = memchr(text + pos, '\n', len - pos);
        size_t ll = nl ? (size_t)(nl - (text + pos)) : len - pos;
        const char *s = text + pos;
        size_t at;
        char *name;

        pos += ll + (nl ? 1 : 0);
        if (ll == 0)
            continue;
        if ((s[0] == '+' || s[0] == '-' || s[0] == '#' || s[0] == '|') && ll > 2 && s[1] == '@') {
            flush_block(d, dt);
            name = stele_strndup(s + 2, ll - 2);
            if (!name) {
                bad++;
                continue;
            }
            if (s[0] == '+') {
                dkey_t **pp = find_known(d, name);

                if (!*pp) {
                    dkey_t *k = stele_calloc(sizeof *k);

                    if (k) {
                        k->name = stele_strndup(name, strlen(name));
                        *pp = k;
                    }
                }
                emit_node(d, "cr", name, dt);
            } else if (s[0] == '-') {
                dkey_t **pp = find_known(d, name);

                if (*pp) {
                    dkey_t *k = *pp;

                    *pp = k->next;
                    stele_free(k->name);
                    stele_free(k);
                }
                emit_node(d, "rm", name, dt);
            } else if (s[0] == '#') {
                emit_node(d, "tr", name, dt);
            } else {
                d->purges++;
            }
            stele_free(name);
        } else if (obj_line(s, ll, &at)) {
            flush_block(d, dt);
            name = stele_strndup(s + at, ll - at);
            if (!name || !stele_name_valid_obj(name, ll - at)) {
                stele_free(name);
                bad++;
                continue;
            }
            {
                dkey_t **pp = find_known(d, name);
                dkey_t *k = stele_calloc(sizeof *k);

                if (!*pp && k) {
                    k->name = stele_strndup(name, strlen(name));
                    *pp = k;
                    k = NULL;
                    emit_node(d, "cr", name, dt);
                }
                stele_free(k);
            }
            d->name = name;
            d->in_block = 1;
        } else if (d->in_block) {
            stele_line_t l;
            char q[8];
            stele_sbuf_t *sb;

            if (stele_line_parse(s, ll, NULL, &l) != 0 || l.kind == STELE_LINE_OBJ) {
                bad++;
                continue;
            }
            if (l.kind == STELE_LINE_DEL) {
                sb = &d->dels;
                if (d->ndels++)
                    stele_sbuf_putc(sb, ',');
                srec_put_jstr(sb, l.name, l.name_len);
            } else {
                sb = &d->attrs;
                if (d->nattrs++)
                    stele_sbuf_putc(sb, ',');
                qual_str(l.qset, l.qclr, q);
                stele_sbuf_putc(sb, '[');
                srec_put_jstr(sb, l.name, l.name_len);
                stele_sbuf_putc(sb, ',');
                srec_put_jstr(sb, l.enc, l.enc_len);
                stele_sbuf_putc(sb, ',');
                srec_put_jstr(sb, l.val, l.val_len);
                stele_sbuf_putc(sb, ',');
                srec_put_jstr(sb, q, strlen(q));
                stele_sbuf_putc(sb, ']');
            }
        } else {
            bad++;
        }
    }
    flush_block(d, dt);
    d->bad += (size_t)bad;
    return bad ? EINVAL : 0;
}

/* ---- journal to recording ----------------------------------------------- */

int srec_from_journal(const char *path, const char *mount, FILE *out, srec_jstats_t *st)
{
    char err[64];
    size_t len, pos;
    char *buf = slurp(path, &len, err, sizeof err);
    uint64_t gen, base, t_first = 0, t_prev = 0;
    int first = 1;
    stele_sbuf_t sb;
    size_t ml = strlen(mount);

    memset(st, 0, sizeof *st);
    if (!buf)
        return errno ? errno : EIO;
    if (len < STELE_JHDR_SIZE || stele_jhdr_decode((const uint8_t *)buf, &gen, &base) != 0) {
        stele_free(buf);
        return EBADMSG;
    }
    while (ml > 1 && mount[ml - 1] == '/')
        ml--;
    stele_sbuf_init(&sb);
    pos = STELE_JHDR_SIZE;
    while (pos + STELE_REC_OVERHEAD <= len) {
        const uint8_t *h = (const uint8_t *)buf + pos;
        stele_rec_hdr_t rh;
        stele_jrec_t rec;
        uint32_t crc;
        double dt;
        const char *kind = NULL;

        if (stele_rec_parse_header(h, &rh) != 0 ||
            pos + STELE_REC_OVERHEAD + rh.payload_len > len)
            break;
        crc = stele_crc32_update(0, h, STELE_REC_HDR_SIZE);
        crc = stele_crc32_update(crc, h + STELE_REC_HDR_SIZE, rh.payload_len);
        if (crc != stele_get_u32(h + STELE_REC_HDR_SIZE + rh.payload_len))
            break;
        memset(&rec, 0, sizeof rec);
        if (stele_rec_decode_payload(rh.type, h + STELE_REC_HDR_SIZE, rh.payload_len, &rec) != 0)
            break;
        pos += STELE_REC_OVERHEAD + rh.payload_len;
        st->records++;
        if (first) {
            t_first = t_prev = rh.time_ns;
            first = 0;
            sb.len = 0;
        }
        if (rh.time_ns < t_prev)
            rh.time_ns = t_prev;
        t_prev = rh.time_ns;
        dt = (double)(rh.time_ns - t_first) / 1e9;
        sb.len = 0;
        switch (rec.type) {
        case STELE_R_OBJ_CREATE: case STELE_R_DIR_CREATE: kind = "cr"; break;
        case STELE_R_OBJ_DELETE: case STELE_R_DIR_DELETE: kind = "rm"; break;
        case STELE_R_TRUNCATE: kind = "tr"; break;
        case STELE_R_WRITE: case STELE_R_OBJ_IMAGE: kind = "w"; break;
        default: break;
        }
        if (!kind) {
            st->ignored++;
            stele_jrec_free(&rec);
            continue;
        }
        putf(&sb, "{\"dt\":%.9g,\"k\":\"%s\",\"p\":", dt, kind);
        {
            const char *p = rec.path[0] == '/' ? rec.path + 1 : rec.path;
            char *full = stele_alloc(ml + strlen(p) + 2);

            sprintf(full, "%.*s/%s", (int)ml, mount, p);
            srec_put_jstr(&sb, full, strlen(full));
            stele_free(full);
        }
        if (kind[0] == 'c' || kind[0] == 'r')
            puts_(&sb, rec.type == STELE_R_DIR_CREATE || rec.type == STELE_R_DIR_DELETE
                           ? ",\"type\":\"dir\"}" : ",\"type\":\"obj\"}");
        else if (kind[0] == 't')
            puts_(&sb, "}");
        else {
            size_t na = 0, nd = 0;
            stele_sbuf_t dels;

            stele_sbuf_init(&dels);
            puts_(&sb, ",\"a\":[");
            for (size_t i = 0; i < rec.batch.n; i++) {
                const stele_op_t *op = &rec.batch.ops[i];
                char q[8] = "";

                if (op->kind == STELE_OP_DEL) {
                    if (nd++)
                        stele_sbuf_putc(&dels, ',');
                    srec_put_jstr(&dels, op->name, strlen(op->name));
                    continue;
                }
                unsigned qs = op->qset & STELE_Q_N, qc = 0;

                if (op->kind == STELE_OP_ITEM_ADD)
                    qs |= STELE_Q_I;
                else if (op->kind == STELE_OP_ITEM_DEL)
                    qc = STELE_Q_I;
                qual_str(qs, qc, q);
                if (na++)
                    stele_sbuf_putc(&sb, ',');
                stele_sbuf_putc(&sb, '[');
                srec_put_jstr(&sb, op->name, strlen(op->name));
                stele_sbuf_putc(&sb, ',');
                srec_put_jstr(&sb, op->enc, strlen(op->enc));
                stele_sbuf_putc(&sb, ',');
                srec_put_jstr(&sb, op->val ? op->val : "", op->vlen);
                stele_sbuf_putc(&sb, ',');
                srec_put_jstr(&sb, q, strlen(q));
                stele_sbuf_putc(&sb, ']');
            }
            puts_(&sb, "],\"d\":[");
            stele_sbuf_append(&sb, dels.p ? dels.p : "", dels.len);
            puts_(&sb, "]}");
            stele_sbuf_free(&dels);
        }
        stele_sbuf_putc(&sb, '\n');
        stele_jrec_free(&rec);
        if (sb.err) {
            stele_sbuf_free(&sb);
            stele_free(buf);
            return ENOMEM;
        }
        if (st->lines == 0) {
            srec_header_t hd;

            memset(&hd, 0, sizeof hd);
            snprintf(hd.label, sizeof hd.label, "journal");
            snprintf(hd.source, sizeof hd.source, "stele-replay -j");
            hd.t0 = (double)t_first / 1e9;
            srec_iso8601(hd.t0, hd.created);
            stele_sbuf_t hb;

            stele_sbuf_init(&hb);
            srec_put_header(&hb, &hd);
            fwrite(hb.p, 1, hb.len, out);
            stele_sbuf_free(&hb);
        }
        fwrite(sb.p, 1, sb.len, out);
        st->lines++;
    }
    st->torn = len - pos;
    if (st->lines == 0) {
        srec_header_t hd;
        stele_sbuf_t hb;

        memset(&hd, 0, sizeof hd);
        snprintf(hd.label, sizeof hd.label, "journal");
        snprintf(hd.source, sizeof hd.source, "stele-replay -j");
        srec_iso8601(0, hd.created);
        stele_sbuf_init(&hb);
        srec_put_header(&hb, &hd);
        fwrite(hb.p, 1, hb.len, out);
        stele_sbuf_free(&hb);
    }
    stele_sbuf_free(&sb);
    stele_free(buf);
    return 0;
}
