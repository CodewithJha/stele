/* SPDX-License-Identifier: Apache-2.0 */
/* PPS decoder. The parser works in place: names and string values are
 * pointers into the caller's buffer, which gets NUL bytes written into it.
 *
 * Assumptions where the public documentation is silent (see docs/LIBPPS.md):
 *  - The tree root is a list. After parse_pps_str its children are the
 *    "@name" objects (attributes that precede any header are children of the
 *    root); after parse_json_str its single child is the JSON value.
 *  - A header node's name is stored without the '@'; lookups accept either.
 *  - A named get_* does not move the current position; an unnamed one does.
 *  - A line prefix of '+', '-', '#' or '*' sets PPS_CREATED, PPS_DELETED,
 *    PPS_TRUNCATED or PPS_PURGED. '[...]' qualifiers are skipped, '|' is
 *    accepted without a flag, and lines starting with '%' are ignored.
 *  - Malformed PPS text gives PPS_DECODER_PARSE_ERROR, like malformed JSON.
 */
#include <errno.h>
#include <limits.h>
#include <locale.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "internal.h"

#define NIL (-1)
#define JSON_MAX_DEPTH 32

struct pps_node {
    const char *name;
    int type;
    bool is_int;
    int flags;
    union {
        bool b;
        int64_t i;
        double d;
        const char *s;
    } v;
    int parent, first, last, next, count;
};

static struct pps_node *N(const pps_decoder_t *d, int i)
{
    return &d->nodes[i];
}

static pps_decoder_error_t fail(pps_decoder_t *d, pps_decoder_error_t err)
{
    if (d->status == PPS_DECODER_OK)
        d->status = err;
    return err;
}

static int new_node(pps_decoder_t *d, int parent, const char *name, int type)
{
    struct pps_node *n;
    int i;
    if (d->count == d->cap) {
        int cap = d->cap ? d->cap * 2 : 32;
        struct pps_node *nn;
        if (d->cap > INT_MAX / 4 || (nn = realloc(d->nodes, (size_t)cap * sizeof *nn)) == NULL)
            return NIL;
        d->nodes = nn;
        d->cap = cap;
    }
    i = d->count++;
    n = N(d, i);
    memset(n, 0, sizeof *n);
    n->name = name;
    n->type = type;
    n->parent = parent;
    n->first = n->last = n->next = NIL;
    if (parent != NIL) {
        struct pps_node *p = N(d, parent);
        if (p->last == NIL)
            p->first = i;
        else
            N(d, p->last)->next = i;
        p->last = i;
        p->count++;
    }
    return i;
}

static void reset_tree(pps_decoder_t *d)
{
    d->count = 0;
    d->status = PPS_DECODER_OK;
    new_node(d, NIL, NULL, PPS_TYPE_ARRAY);
    d->container = 0;
    d->cur = NIL;
}

static pps_decoder_error_t begin_parse(pps_decoder_t *d)
{
    d->count = 0;
    if (new_node(d, NIL, NULL, PPS_TYPE_ARRAY) != 0)
        return PPS_DECODER_NO_MEM;
    d->container = 0;
    d->cur = NIL;
    return PPS_DECODER_OK;
}

static pps_decoder_error_t finish_parse(pps_decoder_t *d, pps_decoder_error_t rc)
{
    if (rc != PPS_DECODER_OK) {
        if (d->nodes)
            reset_tree(d);
        d->status = rc;
        return rc;
    }
    d->status = PPS_DECODER_OK;
    d->container = 0;
    d->cur = N(d, 0)->first;
    return PPS_DECODER_OK;
}

pps_decoder_error_t pps_decoder_parse_pps_str(pps_decoder_t *d, char *str);

pps_decoder_error_t pps_decoder_initialize(pps_decoder_t *d, char *str)
{
    memset(d, 0, sizeof *d);
    d->cur = NIL;
    if (begin_parse(d) != PPS_DECODER_OK)
        return d->status = PPS_DECODER_NO_MEM;
    return str ? pps_decoder_parse_pps_str(d, str) : PPS_DECODER_OK;
}

void pps_decoder_cleanup(pps_decoder_t *d)
{
    free(d->nodes);
    memset(d, 0, sizeof *d);
    d->cur = NIL;
}

/* ---- numbers ---------------------------------------------------------- */

/* Parses a decimal text with strtod, independent of the C locale's point. */
static bool to_double(const char *s, size_t n, double *out)
{
    char tmp[512];
    char *end;
    const struct lconv *lc;
    if (n == 0 || n >= sizeof tmp)
        return false;
    memcpy(tmp, s, n);
    tmp[n] = '\0';
    lc = localeconv();
    if (lc && lc->decimal_point && lc->decimal_point[0] && lc->decimal_point[0] != '.' &&
        lc->decimal_point[1] == '\0') {
        char *p = strchr(tmp, '.');
        if (p)
            *p = lc->decimal_point[0];
    }
    errno = 0;
    *out = strtod(tmp, &end);
    return *end == '\0' && isfinite(*out);
}

/* text must already be limited to [0-9+-.eE]. */
static bool set_number(struct pps_node *n, const char *s, size_t len)
{
    bool integer = true;
    char tmp[32];
    for (size_t i = 0; i < len; i++)
        if (s[i] == '.' || s[i] == 'e' || s[i] == 'E')
            integer = false;
    n->type = PPS_TYPE_NUMBER;
    if (integer && len > 0 && len < sizeof tmp) {
        char *end;
        memcpy(tmp, s, len);
        tmp[len] = '\0';
        errno = 0;
        long long v = strtoll(tmp, &end, 10);
        if (errno == 0 && *end == '\0') {
            n->is_int = true;
            n->v.i = v;
            return true;
        }
    }
    n->is_int = false;
    return to_double(s, len, &n->v.d);
}

/* ---- JSON ------------------------------------------------------------- */

static char *skip_ws(char *p)
{
    while (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r')
        p++;
    return p;
}

static int hex_digit(char c)
{
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'a' && c <= 'f')
        return c - 'a' + 10;
    if (c >= 'A' && c <= 'F')
        return c - 'A' + 10;
    return -1;
}

static int hex4(const char *p)
{
    int v = 0;
    for (int i = 0; i < 4; i++) {
        int h = hex_digit(p[i]);
        if (h < 0)
            return -1;
        v = v * 16 + h;
    }
    return v;
}

static char *put_utf8(char *dst, unsigned cp)
{
    if (cp < 0x80) {
        *dst++ = (char)cp;
    } else if (cp < 0x800) {
        *dst++ = (char)(0xC0 | (cp >> 6));
        *dst++ = (char)(0x80 | (cp & 0x3F));
    } else if (cp < 0x10000) {
        *dst++ = (char)(0xE0 | (cp >> 12));
        *dst++ = (char)(0x80 | ((cp >> 6) & 0x3F));
        *dst++ = (char)(0x80 | (cp & 0x3F));
    } else {
        *dst++ = (char)(0xF0 | (cp >> 18));
        *dst++ = (char)(0x80 | ((cp >> 12) & 0x3F));
        *dst++ = (char)(0x80 | ((cp >> 6) & 0x3F));
        *dst++ = (char)(0x80 | (cp & 0x3F));
    }
    return dst;
}

/* *pp points at the opening quote. The decoded text is written over the
 * source (it is never longer) and *pp moves past the closing quote. */
static bool json_string(char **pp, char **out)
{
    char *src = *pp + 1;
    char *dst = src;
    *out = src;
    for (;;) {
        unsigned char c = (unsigned char)*src;
        if (c == '"') {
            *pp = src + 1;
            *dst = '\0';
            return true;
        }
        if (c == 0 || c < 0x20)
            return false;
        if (c != '\\') {
            *dst++ = *src++;
            continue;
        }
        src++;
        switch (*src) {
        case '"': case '\\': case '/': *dst++ = *src++; break;
        case 'b': *dst++ = '\b'; src++; break;
        case 'f': *dst++ = '\f'; src++; break;
        case 'n': *dst++ = '\n'; src++; break;
        case 'r': *dst++ = '\r'; src++; break;
        case 't': *dst++ = '\t'; src++; break;
        case 'u': {
            int cp = hex4(src + 1);
            if (cp <= 0)
                return false;
            src += 5;
            if (cp >= 0xD800 && cp <= 0xDBFF) {
                int lo;
                if (src[0] != '\\' || src[1] != 'u' || (lo = hex4(src + 2)) < 0xDC00 || lo > 0xDFFF)
                    return false;
                cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                src += 6;
            } else if (cp >= 0xDC00 && cp <= 0xDFFF) {
                return false;
            }
            dst = put_utf8(dst, (unsigned)cp);
            break;
        }
        default:
            return false;
        }
    }
}

static pps_decoder_error_t json_value(pps_decoder_t *d, char **pp, int parent, const char *name,
                                      int depth)
{
    char *p = skip_ws(*pp);
    int idx;
    if (depth > JSON_MAX_DEPTH)
        return PPS_DECODER_PARSE_ERROR;
    if (*p == '"') {
        char *s;
        if (!json_string(&p, &s))
            return PPS_DECODER_PARSE_ERROR;
        if ((idx = new_node(d, parent, name, PPS_TYPE_STRING)) == NIL)
            return PPS_DECODER_NO_MEM;
        N(d, idx)->v.s = s;
    } else if (*p == '{' || *p == '[') {
        bool obj = *p == '{';
        char close = obj ? '}' : ']';
        p++;
        if ((idx = new_node(d, parent, name, obj ? PPS_TYPE_OBJECT : PPS_TYPE_ARRAY)) == NIL)
            return PPS_DECODER_NO_MEM;
        p = skip_ws(p);
        if (*p == close) {
            p++;
        } else {
            for (;;) {
                const char *key = NULL;
                pps_decoder_error_t rc;
                p = skip_ws(p);
                if (obj) {
                    char *k;
                    if (*p != '"' || !json_string(&p, &k))
                        return PPS_DECODER_PARSE_ERROR;
                    key = k;
                    p = skip_ws(p);
                    if (*p++ != ':')
                        return PPS_DECODER_PARSE_ERROR;
                }
                rc = json_value(d, &p, idx, key, depth + 1);
                if (rc != PPS_DECODER_OK)
                    return rc;
                p = skip_ws(p);
                if (*p == ',') {
                    p++;
                    continue;
                }
                if (*p != close)
                    return PPS_DECODER_PARSE_ERROR;
                p++;
                break;
            }
        }
    } else if (strncmp(p, "true", 4) == 0 || strncmp(p, "false", 5) == 0) {
        bool v = *p == 't';
        p += v ? 4 : 5;
        if ((idx = new_node(d, parent, name, PPS_TYPE_BOOL)) == NIL)
            return PPS_DECODER_NO_MEM;
        N(d, idx)->v.b = v;
    } else if (strncmp(p, "null", 4) == 0) {
        p += 4;
        if ((idx = new_node(d, parent, name, PPS_TYPE_NULL)) == NIL)
            return PPS_DECODER_NO_MEM;
    } else {
        char *start = p;
        if (*p == '-')
            p++;
        if (*p == '0')
            p++;
        else if (*p >= '1' && *p <= '9')
            while (*p >= '0' && *p <= '9')
                p++;
        else
            return PPS_DECODER_PARSE_ERROR;
        if (*p == '.') {
            p++;
            if (!(*p >= '0' && *p <= '9'))
                return PPS_DECODER_PARSE_ERROR;
            while (*p >= '0' && *p <= '9')
                p++;
        }
        if (*p == 'e' || *p == 'E') {
            p++;
            if (*p == '+' || *p == '-')
                p++;
            if (!(*p >= '0' && *p <= '9'))
                return PPS_DECODER_PARSE_ERROR;
            while (*p >= '0' && *p <= '9')
                p++;
        }
        if ((idx = new_node(d, parent, name, PPS_TYPE_NUMBER)) == NIL)
            return PPS_DECODER_NO_MEM;
        if (!set_number(N(d, idx), start, (size_t)(p - start)))
            return PPS_DECODER_PARSE_ERROR;
    }
    *pp = p;
    return PPS_DECODER_OK;
}

pps_decoder_error_t pps_decoder_parse_json_str(pps_decoder_t *d, char *str)
{
    pps_decoder_error_t rc = begin_parse(d);
    char *p = str;
    if (rc == PPS_DECODER_OK) {
        rc = json_value(d, &p, 0, NULL, 0);
        if (rc == PPS_DECODER_OK && *skip_ws(p) != '\0')
            rc = PPS_DECODER_PARSE_ERROR;
    }
    return finish_parse(d, rc);
}

/* ---- PPS text --------------------------------------------------------- */

static void unescape_c(char *s)
{
    char *dst = s;
    while (*s) {
        if (*s != '\\' || !s[1]) {
            *dst++ = *s++;
            continue;
        }
        s++;
        switch (*s) {
        case 'n': *dst++ = '\n'; s++; break;
        case 't': *dst++ = '\t'; s++; break;
        case 'r': *dst++ = '\r'; s++; break;
        case 'a': *dst++ = '\a'; s++; break;
        case 'b': *dst++ = '\b'; s++; break;
        case 'f': *dst++ = '\f'; s++; break;
        case 'v': *dst++ = '\v'; s++; break;
        case 'x': {
            int hi = hex_digit(s[1]);
            int lo = hi >= 0 ? hex_digit(s[2]) : -1;
            if (hi >= 0 && lo >= 0 && (hi | lo) != 0) {
                *dst++ = (char)(hi * 16 + lo);
                s += 3;
            } else {
                *dst++ = 'x';
                s++;
            }
            break;
        }
        default:
            if (*s >= '0' && *s <= '7') {
                int v = 0, k = 0;
                while (k < 3 && *s >= '0' && *s <= '7') {
                    v = v * 8 + (*s++ - '0');
                    k++;
                }
                *dst++ = (char)v;
            } else {
                *dst++ = *s++;
            }
        }
    }
    *dst = '\0';
}

static bool number_chars(const char *s)
{
    if (!*s)
        return false;
    for (; *s; s++)
        if (!strchr("0123456789+-.eE", *s))
            return false;
    return true;
}

static pps_decoder_error_t pps_line(pps_decoder_t *d, char *q, int *obj)
{
    int flags = 0, idx;
    bool del = false;
    char *c1, *c2, *val;
    if (*q == '[') {
        char *r = strchr(q, ']');
        if (!r)
            return PPS_DECODER_PARSE_ERROR;
        q = r + 1;
    }
    if (*q == '%')
        return PPS_DECODER_OK;
    switch (*q) {
    case '+': flags = PPS_CREATED; q++; break;
    case '-': flags = PPS_DELETED; del = true; q++; break;
    case '#': flags = PPS_TRUNCATED; q++; break;
    case '*': flags = PPS_PURGED; q++; break;
    case '|': q++; break;
    default: break;
    }
    if (*q == '@') {
        q++;
        if (!*q)
            return PPS_DECODER_PARSE_ERROR;
        if ((idx = new_node(d, 0, q, del ? PPS_TYPE_DELETED : PPS_TYPE_OBJECT)) == NIL)
            return PPS_DECODER_NO_MEM;
        N(d, idx)->flags = flags;
        *obj = idx;
        return PPS_DECODER_OK;
    }
    if (del) {
        if (!*q || strchr(q, ':'))
            return PPS_DECODER_PARSE_ERROR;
        if ((idx = new_node(d, *obj, q, PPS_TYPE_DELETED)) == NIL)
            return PPS_DECODER_NO_MEM;
        N(d, idx)->flags = flags;
        return PPS_DECODER_OK;
    }
    if (flags)
        return PPS_DECODER_PARSE_ERROR;
    c1 = strchr(q, ':');
    if (!c1 || c1 == q)
        return PPS_DECODER_PARSE_ERROR;
    *c1 = '\0';
    c2 = strchr(c1 + 1, ':');
    if (!c2)
        return PPS_DECODER_PARSE_ERROR;
    *c2 = '\0';
    val = c2 + 1;
    if (strcmp(c1 + 1, "json") == 0) {
        char *p = val;
        pps_decoder_error_t rc = json_value(d, &p, *obj, q, 0);
        if (rc == PPS_DECODER_OK && *skip_ws(p) != '\0')
            rc = PPS_DECODER_PARSE_ERROR;
        return rc;
    }
    if ((idx = new_node(d, *obj, q, PPS_TYPE_UNKNOWN)) == NIL)
        return PPS_DECODER_NO_MEM;
    {
        struct pps_node *n = N(d, idx);
        const char *enc = c1 + 1;
        if (!*enc || strcmp(enc, "c") == 0) {
            if (*enc)
                unescape_c(val);
            n->type = PPS_TYPE_STRING;
            n->v.s = val;
        } else if (strcmp(enc, "b") == 0) {
            if (strcmp(val, "true") == 0 || strcmp(val, "false") == 0) {
                n->type = PPS_TYPE_BOOL;
                n->v.b = val[0] == 't';
            }
        } else if (strcmp(enc, "n") == 0) {
            if (number_chars(val) && !set_number(n, val, strlen(val)))
                n->type = PPS_TYPE_UNKNOWN;
        }
    }
    return PPS_DECODER_OK;
}

pps_decoder_error_t pps_decoder_parse_pps_str(pps_decoder_t *d, char *str)
{
    pps_decoder_error_t rc = begin_parse(d);
    int obj = 0;
    char *p = str;
    while (rc == PPS_DECODER_OK && *p) {
        char *line = p;
        char *nl = strchr(p, '\n');
        size_t n;
        if (nl) {
            *nl = '\0';
            p = nl + 1;
            n = (size_t)(nl - line);
        } else {
            n = strlen(line);
            p = line + n;
        }
        if (n && line[n - 1] == '\r')
            line[n - 1] = '\0';
        if (*line)
            rc = pps_line(d, line, &obj);
    }
    return finish_parse(d, rc);
}

/* ---- navigation ------------------------------------------------------- */

static int find_child(const pps_decoder_t *d, int container, const char *name)
{
    int found = NIL;
    for (int i = N(d, container)->first; i != NIL; i = N(d, i)->next) {
        const char *nm = N(d, i)->name;
        if (nm && (strcmp(nm, name) == 0 || (name[0] == '@' && strcmp(nm, name + 1) == 0)))
            found = i;
    }
    return found;
}

static int resolve(const pps_decoder_t *d, const char *name)
{
    if (name)
        return find_child(d, d->container, name);
    return d->cur;
}

static pps_decoder_error_t checked(pps_decoder_t *d, const char *name, int *idx)
{
    *idx = resolve(d, name);
    if (*idx == NIL)
        return fail(d, PPS_DECODER_NOT_FOUND);
    if (N(d, *idx)->type == PPS_TYPE_DELETED)
        return fail(d, PPS_DECODER_DELETED);
    return PPS_DECODER_OK;
}

static void advance(pps_decoder_t *d, const char *name, int idx)
{
    if (!name)
        d->cur = N(d, idx)->next;
}

static pps_decoder_error_t push_kind(pps_decoder_t *d, const char *name, bool array_only)
{
    int idx;
    int t;
    pps_decoder_error_t rc = checked(d, name, &idx);
    if (rc != PPS_DECODER_OK)
        return rc;
    t = N(d, idx)->type;
    if (array_only ? t != PPS_TYPE_ARRAY : (t != PPS_TYPE_ARRAY && t != PPS_TYPE_OBJECT))
        return fail(d, PPS_DECODER_BAD_TYPE);
    d->container = idx;
    d->cur = N(d, idx)->first;
    return PPS_DECODER_OK;
}

pps_decoder_error_t pps_decoder_push(pps_decoder_t *d, const char *name)
{
    return push_kind(d, name, false);
}

pps_decoder_error_t pps_decoder_push_array(pps_decoder_t *d, const char *name)
{
    return push_kind(d, name, true);
}

pps_decoder_error_t pps_decoder_pop(pps_decoder_t *d)
{
    int c = d->container;
    if (c == 0)
        return fail(d, PPS_DECODER_POP_AT_ROOT);
    d->container = N(d, c)->parent;
    d->cur = N(d, c)->next;
    return PPS_DECODER_OK;
}

pps_decoder_error_t pps_decoder_next(pps_decoder_t *d)
{
    if (d->cur == NIL || N(d, d->cur)->next == NIL)
        return PPS_DECODER_NOT_FOUND;
    d->cur = N(d, d->cur)->next;
    return PPS_DECODER_OK;
}

pps_decoder_error_t pps_decoder_goto_index(pps_decoder_t *d, int index)
{
    int i;
    if (index < 0 || index >= N(d, d->container)->count)
        return PPS_DECODER_NOT_FOUND;
    i = N(d, d->container)->first;
    while (index-- > 0)
        i = N(d, i)->next;
    d->cur = i;
    return PPS_DECODER_OK;
}

pps_decoder_error_t pps_decoder_get_bool(pps_decoder_t *d, const char *name, bool *value)
{
    int idx;
    pps_decoder_error_t rc = checked(d, name, &idx);
    if (rc != PPS_DECODER_OK)
        return rc;
    if (N(d, idx)->type != PPS_TYPE_BOOL)
        return fail(d, PPS_DECODER_BAD_TYPE);
    *value = N(d, idx)->v.b;
    advance(d, name, idx);
    return PPS_DECODER_OK;
}

pps_decoder_error_t pps_decoder_get_string(pps_decoder_t *d, const char *name, const char **value)
{
    int idx;
    pps_decoder_error_t rc = checked(d, name, &idx);
    if (rc != PPS_DECODER_OK)
        return rc;
    if (N(d, idx)->type != PPS_TYPE_STRING)
        return fail(d, PPS_DECODER_BAD_TYPE);
    *value = N(d, idx)->v.s;
    advance(d, name, idx);
    return PPS_DECODER_OK;
}

/* Exact conversion of a stored number to int64, or false when it is out of
 * range or has a fractional part. */
static bool as_int64(const struct pps_node *n, int64_t *out)
{
    if (n->is_int) {
        *out = n->v.i;
        return true;
    }
    if (n->v.d != floor(n->v.d) || n->v.d < -9223372036854775808.0 || n->v.d >= 9223372036854775808.0)
        return false;
    *out = (int64_t)n->v.d;
    return true;
}

pps_decoder_error_t pps_decoder_get_int64(pps_decoder_t *d, const char *name, int64_t *value)
{
    int idx;
    int64_t v;
    pps_decoder_error_t rc = checked(d, name, &idx);
    if (rc != PPS_DECODER_OK)
        return rc;
    if (N(d, idx)->type != PPS_TYPE_NUMBER)
        return fail(d, PPS_DECODER_BAD_TYPE);
    if (!as_int64(N(d, idx), &v))
        return fail(d, PPS_DECODER_CONVERSION_FAILED);
    *value = v;
    advance(d, name, idx);
    return PPS_DECODER_OK;
}

pps_decoder_error_t pps_decoder_get_int(pps_decoder_t *d, const char *name, int *value)
{
    int idx;
    int64_t v;
    pps_decoder_error_t rc = checked(d, name, &idx);
    if (rc != PPS_DECODER_OK)
        return rc;
    if (N(d, idx)->type != PPS_TYPE_NUMBER)
        return fail(d, PPS_DECODER_BAD_TYPE);
    if (!as_int64(N(d, idx), &v) || v < INT_MIN || v > INT_MAX)
        return fail(d, PPS_DECODER_CONVERSION_FAILED);
    *value = (int)v;
    advance(d, name, idx);
    return PPS_DECODER_OK;
}

pps_decoder_error_t pps_decoder_get_double(pps_decoder_t *d, const char *name, double *value)
{
    int idx;
    pps_decoder_error_t rc = checked(d, name, &idx);
    const struct pps_node *n;
    if (rc != PPS_DECODER_OK)
        return rc;
    n = N(d, idx);
    if (n->type != PPS_TYPE_NUMBER)
        return fail(d, PPS_DECODER_BAD_TYPE);
    if (n->is_int) {
        double v = (double)n->v.i;
        if (v >= 9223372036854775808.0 || (int64_t)v != n->v.i)
            return fail(d, PPS_DECODER_CONVERSION_FAILED);
        *value = v;
    } else {
        *value = n->v.d;
    }
    advance(d, name, idx);
    return PPS_DECODER_OK;
}

pps_node_type_t pps_decoder_type(pps_decoder_t *d, const char *name)
{
    int idx;
    if (name && name[0] == '.' && !name[1])
        idx = d->container;
    else
        idx = resolve(d, name);
    return idx == NIL ? PPS_TYPE_NONE : (pps_node_type_t)N(d, idx)->type;
}

bool pps_decoder_is_integer(pps_decoder_t *d, const char *name)
{
    int idx = resolve(d, name);
    return idx != NIL && N(d, idx)->type == PPS_TYPE_NUMBER && N(d, idx)->is_int;
}

int pps_decoder_flags(pps_decoder_t *d, const char *name)
{
    int idx = resolve(d, name);
    return idx == NIL ? 0 : N(d, idx)->flags;
}

int pps_decoder_length(pps_decoder_t *d)
{
    return N(d, d->container)->count;
}

const char *pps_decoder_name(pps_decoder_t *d)
{
    return d->cur == NIL ? NULL : N(d, d->cur)->name;
}

pps_decoder_error_t pps_decoder_status(pps_decoder_t *d, bool clear)
{
    pps_decoder_error_t s = d->status;
    if (clear)
        d->status = PPS_DECODER_OK;
    return s;
}

static void dump(const pps_decoder_t *d, int idx, int depth, FILE *fp)
{
    static const char *const tn[] = {"null", "bool", "number", "string", "array",
                                     "object", "none", "unknown", "deleted"};
    const struct pps_node *n = N(d, idx);
    fprintf(fp, "%*s%s (%s)", depth * 2, "", n->name ? n->name : "-", tn[n->type]);
    if (n->flags)
        fprintf(fp, " flags=0x%x", (unsigned)n->flags);
    switch (n->type) {
    case PPS_TYPE_BOOL: fprintf(fp, " %s", n->v.b ? "true" : "false"); break;
    case PPS_TYPE_NUMBER:
        if (n->is_int)
            fprintf(fp, " %lld", (long long)n->v.i);
        else
            fprintf(fp, " %.17g", n->v.d);
        break;
    case PPS_TYPE_STRING: fprintf(fp, " \"%s\"", n->v.s); break;
    default: break;
    }
    fputc('\n', fp);
    for (int c = n->first; c != NIL; c = N(d, c)->next)
        dump(d, c, depth + 1, fp);
}

void pps_decoder_dump_tree(pps_decoder_t *d, FILE *fp)
{
    for (int c = N(d, 0)->first; c != NIL; c = N(d, c)->next)
        dump(d, c, 0, fp);
}

/* ---- decoder to encoder ----------------------------------------------- */

static pps_encoder_error_t emit(pps_encoder_t *e, const char *name, const pps_decoder_t *d, int idx)
{
    const struct pps_node *n = N(d, idx);
    switch (n->type) {
    case PPS_TYPE_NULL: return pps_encoder_add_null(e, name);
    case PPS_TYPE_BOOL: return pps_encoder_add_bool(e, name, n->v.b);
    case PPS_TYPE_STRING: return pps_encoder_add_string(e, name, n->v.s);
    case PPS_TYPE_NUMBER:
        return n->is_int ? pps_encoder_add_int64(e, name, n->v.i)
                         : pps_encoder_add_double(e, name, n->v.d);
    case PPS_TYPE_OBJECT:
    case PPS_TYPE_ARRAY: {
        bool obj = n->type == PPS_TYPE_OBJECT;
        if (pps_encoder_start_value(e, name, obj) != PPS_ENCODER_OK)
            return e->status;
        for (int c = n->first; c != NIL; c = N(d, c)->next)
            if (emit(e, obj ? N(d, c)->name : NULL, d, c) != PPS_ENCODER_OK)
                return e->status;
        return obj ? pps_encoder_end_object(e) : pps_encoder_end_array(e);
    }
    default:
        return pps_encoder_fail(e, PPS_ENCODER_INVALID_VALUE);
    }
}

pps_encoder_error_t pps_encoder_add_from_decoder(pps_encoder_t *e, const char *name,
                                                 pps_decoder_t *d, const char *propName)
{
    int idx;
    if (e->status != PPS_ENCODER_OK)
        return e->status;
    idx = resolve(d, propName);
    if (idx == NIL)
        return pps_encoder_fail(e, PPS_ENCODER_NOT_FOUND);
    return emit(e, name, d, idx);
}
