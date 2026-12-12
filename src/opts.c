/* SPDX-License-Identifier: Apache-2.0 */
#include "stele/opts.h"

#include <errno.h>
#include <string.h>

int stele_parse_int(const char *s, size_t len, long long *out)
{
    size_t i = 0;
    int neg = 0;
    if (len == 0)
        return EINVAL;
    if (s[0] == '+' || s[0] == '-') {
        neg = s[0] == '-';
        i = 1;
    }
    if (i >= len)
        return EINVAL;
    unsigned long long limit = neg ? 9223372036854775808ull : 9223372036854775807ull;
    unsigned long long v = 0;
    int overflow = 0;
    for (; i < len; i++) {
        if (s[i] < '0' || s[i] > '9')
            return EINVAL;
        unsigned d = (unsigned)(s[i] - '0');
        if (v > (limit - d) / 10)
            overflow = 1;
        else
            v = v * 10 + d;
    }
    if (overflow)
        return ERANGE;
    if (neg)
        *out = v == 9223372036854775808ull ? (-9223372036854775807ll - 1) : -(long long)v;
    else
        *out = (long long)v;
    return 0;
}

void stele_filter_free(stele_filter_t *f)
{
    if (!f)
        return;
    for (size_t i = 0; i < f->n; i++) {
        stele_free(f->spec[i].name);
        stele_free(f->spec[i].sval);
    }
    stele_free(f->spec);
    stele_free(f);
}

static int is_name_char(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
           c == '_' || c == '.';
}

/* attrspec = ["-"] name [ op value ];  op = "<" "<=" ">" ">=" "=" "==" "!=".
 * In a value, "\\+" is a plus and "\\\\" a backslash. */
static int parse_spec(const char *s, size_t len, size_t *posp, stele_fspec_t *sp)
{
    size_t pos = *posp;
    memset(sp, 0, sizeof *sp);
    if (pos < len && s[pos] == '-') {
        sp->del = 1;
        pos++;
    }
    size_t ns = pos;
    while (pos < len && is_name_char(s[pos]))
        pos++;
    size_t nl = pos - ns;
    if (!stele_name_valid_attr(s + ns, nl))
        return EINVAL;

    if (pos < len && s[pos] != '+') {
        char c = s[pos];
        char c2 = pos + 1 < len ? s[pos + 1] : '\0';
        size_t oplen = 1;
        if (c == '<') {
            sp->cmp = STELE_CMP_LT;
            if (c2 == '=') {
                sp->cmp = STELE_CMP_LE;
                oplen = 2;
            }
        } else if (c == '>') {
            sp->cmp = STELE_CMP_GT;
            if (c2 == '=') {
                sp->cmp = STELE_CMP_GE;
                oplen = 2;
            }
        } else if (c == '=') {
            sp->cmp = STELE_CMP_EQ;
            if (c2 == '=')
                oplen = 2;
        } else if (c == '!' && c2 == '=') {
            sp->cmp = STELE_CMP_NE;
            oplen = 2;
        } else {
            return EINVAL;
        }
        if (sp->del)
            return EINVAL;   /* "-attr" takes no comparison */
        pos += oplen;

        stele_sbuf_t v;
        stele_sbuf_init(&v);
        while (pos < len && s[pos] != '+') {
            if (s[pos] == '\\') {
                if (pos + 1 >= len || (s[pos + 1] != '+' && s[pos + 1] != '\\')) {
                    stele_sbuf_free(&v);
                    return EINVAL;
                }
                pos++;
            }
            stele_sbuf_putc(&v, s[pos++]);
        }
        if (v.err) {
            stele_sbuf_free(&v);
            return ENOMEM;
        }
        sp->slen = v.len;
        sp->sval = v.p ? v.p : stele_strndup("", 0);
        if (!sp->sval)
            return ENOMEM;
        sp->is_int = stele_parse_int(sp->sval, sp->slen, &sp->ival) == 0;
        if (sp->cmp != STELE_CMP_EQ && sp->cmp != STELE_CMP_NE && !sp->is_int) {
            stele_free(sp->sval);
            sp->sval = NULL;
            return EINVAL;   /* ordering needs an integer that fits long long */
        }
    }
    sp->name = stele_strndup(s + ns, nl);
    if (!sp->name) {
        stele_free(sp->sval);
        sp->sval = NULL;
        return ENOMEM;
    }
    *posp = pos;
    return 0;
}

int stele_filter_parse(const char *s, size_t len, stele_filter_t **out)
{
    *out = NULL;
    if (len == 0 || memchr(s, '\0', len))
        return EINVAL;
    stele_filter_t *f = stele_calloc(sizeof *f);
    if (!f)
        return ENOMEM;
    size_t pos = 0;
    for (;;) {
        stele_fspec_t sp;
        int rc = parse_spec(s, len, &pos, &sp);
        if (rc) {
            stele_filter_free(f);
            return rc;
        }
        stele_fspec_t *arr = stele_realloc(f->spec, (f->n + 1) * sizeof *arr);
        if (!arr) {
            stele_free(sp.name);
            stele_free(sp.sval);
            stele_filter_free(f);
            return ENOMEM;
        }
        f->spec = arr;
        f->spec[f->n++] = sp;
        if (pos >= len)
            break;
        pos++;                 /* the '+' between attrspecs */
        if (pos >= len) {      /* trailing '+' */
            stele_filter_free(f);
            return EINVAL;
        }
    }
    *out = f;
    return 0;
}

static int cmp_int(int cmp, long long a, long long b)
{
    switch (cmp) {
    case STELE_CMP_LT: return a < b;
    case STELE_CMP_LE: return a <= b;
    case STELE_CMP_GT: return a > b;
    case STELE_CMP_GE: return a >= b;
    case STELE_CMP_EQ: return a == b;
    case STELE_CMP_NE: return a != b;
    default: return 0;
    }
}

int stele_filter_match_chg(const stele_filter_t *f, const stele_attrchg_t *c)
{
    for (size_t i = 0; i < f->n; i++) {
        const stele_fspec_t *sp = &f->spec[i];
        if (strcmp(sp->name, c->name) != 0)
            continue;
        if (sp->del) {
            if (c->deleted)
                return 1;
            continue;
        }
        if (c->deleted)
            continue;
        if (sp->cmp == STELE_CMP_NONE)
            return 1;
        if (sp->is_int) {
            long long v;
            if (stele_parse_int(c->value, c->vlen, &v) != 0)
                continue;   /* not an integer: never matches */
            if (cmp_int(sp->cmp, v, sp->ival))
                return 1;
        } else {
            int eq = c->vlen == sp->slen && (sp->slen == 0 || memcmp(c->value, sp->sval, sp->slen) == 0);
            if (sp->cmp == STELE_CMP_EQ ? eq : !eq)
                return 1;
        }
    }
    return 0;
}

int stele_filter_match(const stele_filter_t *f, const stele_attrchg_t *chg, size_t n)
{
    for (size_t i = 0; i < n; i++)
        if (stele_filter_match_chg(f, &chg[i]))
            return 1;
    return 0;
}

void stele_open_opts_free(stele_open_opts_t *o)
{
    stele_filter_free(o->filter);
    memset(o, 0, sizeof *o);
}

const char *stele_split_open_path(const char *path, size_t *path_len)
{
    const char *q = strchr(path, '?');
    *path_len = q ? (size_t)(q - path) : strlen(path);
    return q ? q + 1 : NULL;
}

static int is_name(const char *s, size_t n, const char *lit)
{
    return strlen(lit) == n && memcmp(s, lit, n) == 0;
}

static int parse_flag(unsigned *flag, int has_val)
{
    if (has_val || *flag)
        return EINVAL;
    *flag = 1;
    return 0;
}

int stele_parse_opts(const char *suffix, stele_open_opts_t *out)
{
    memset(out, 0, sizeof *out);
    if (!suffix || !*suffix)
        return 0;
    int rc = 0;
    const char *p = suffix;
    for (;;) {
        const char *e = strchr(p, ',');
        size_t tlen = e ? (size_t)(e - p) : strlen(p);
        if (tlen == 0) {
            rc = EINVAL;
            break;
        }
        const char *eq = memchr(p, '=', tlen);
        size_t nlen = eq ? (size_t)(eq - p) : tlen;
        const char *val = eq ? eq + 1 : NULL;
        size_t vlen = eq ? tlen - nlen - 1 : 0;
        int hv = eq != NULL;

        if (is_name(p, nlen, "wait")) rc = parse_flag(&out->wait, hv);
        else if (is_name(p, nlen, "delta")) rc = parse_flag(&out->delta, hv);
        else if (is_name(p, nlen, "deltadir")) rc = parse_flag(&out->deltadir, hv);
        else if (is_name(p, nlen, "reflect")) rc = parse_flag(&out->reflect, hv);
        else if (is_name(p, nlen, "opens")) rc = parse_flag(&out->opens, hv);
        else if (is_name(p, nlen, "nopersist")) rc = parse_flag(&out->nopersist, hv);
        else if (is_name(p, nlen, "verbose")) {
            long long lv = 1;
            if (out->has_verbose)
                rc = EINVAL;
            else if (hv && (stele_parse_int(val, vlen, &lv) != 0 || lv < 0 || lv > 9 ||
                            val[0] == '+' || val[0] == '-'))
                rc = EINVAL;
            else {
                out->has_verbose = 1;
                out->verbose = (int)lv;
            }
        } else if (is_name(p, nlen, "backlog")) {
            long long lv;
            if (out->backlog_kb || !hv || val[0] == '+' || val[0] == '-' ||
                stele_parse_int(val, vlen, &lv) != 0 || lv < 1 || lv > 4096)
                rc = EINVAL;
            else
                out->backlog_kb = (unsigned)lv;
        } else if (is_name(p, nlen, "notify")) {
            const char *colon = hv ? memchr(val, ':', vlen) : NULL;
            size_t idl = colon ? (size_t)(colon - val) : 0;
            size_t vl = colon ? vlen - idl - 1 : 0;
            int digits = idl > 0;
            for (size_t i = 0; i < idl; i++)
                if (val[i] < '0' || val[i] > '9')
                    digits = 0;
            if (out->has_notify || !colon || !digits || idl > STELE_NOTIFY_ID_MAX ||
                vl == 0 || vl >= sizeof out->notify_value)
                rc = EINVAL;
            else {
                memcpy(out->notify_id, val, idl);
                memcpy(out->notify_value, colon + 1, vl);
                out->has_notify = 1;
            }
        } else if (is_name(p, nlen, "f")) {
            if (out->filter || !hv)
                rc = EINVAL;
            else
                rc = stele_filter_parse(val, vlen, &out->filter);
        } else if (is_name(p, nlen, "crypt") || is_name(p, nlen, "server") ||
                   is_name(p, nlen, "flow") || is_name(p, nlen, "cred") ||
                   is_name(p, nlen, "hiwater") || is_name(p, nlen, "critical")) {
            rc = ENOTSUP;
        } else {
            rc = EINVAL;
        }
        if (rc || !e)
            break;
        p = e + 1;
    }
    if (!rc && out->delta && out->deltadir)
        rc = EINVAL;
    if (rc)
        stele_open_opts_free(out);
    return rc;
}
