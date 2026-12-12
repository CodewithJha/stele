/* SPDX-License-Identifier: Apache-2.0 */
#include "jsonv.h"

#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "stele/util.h"

typedef struct jp {
    const char *s;
    size_t n, pos;
    char *err;
    size_t errcap;
} jp_t;

static int fail(jp_t *p, const char *msg)
{
    if (p->err && p->errcap)
        snprintf(p->err, p->errcap, "offset %zu: %s", p->pos, msg);
    return -1;
}

static void ws(jp_t *p)
{
    while (p->pos < p->n &&
           (p->s[p->pos] == ' ' || p->s[p->pos] == '\t' || p->s[p->pos] == '\n' ||
            p->s[p->pos] == '\r'))
        p->pos++;
}

static void jv_clear(jv_t *v)
{
    if (!v)
        return;
    if (v->type == JV_STR)
        stele_free(v->str);
    for (size_t i = 0; i < v->n; i++) {
        if (v->items)
            jv_clear(&v->items[i]);
        if (v->keys)
            stele_free(v->keys[i]);
    }
    stele_free(v->items);
    stele_free(v->keys);
    v->items = NULL;
    v->keys = NULL;
    v->n = 0;
}

void jv_free(jv_t *v)
{
    if (!v)
        return;
    jv_clear(v);
    stele_free(v);
}

static int hex4(jp_t *p, unsigned *out)
{
    unsigned v = 0;

    if (p->pos + 4 > p->n)
        return fail(p, "short \\u escape");
    for (int i = 0; i < 4; i++) {
        char c = p->s[p->pos++];
        v <<= 4;
        if (c >= '0' && c <= '9')
            v |= (unsigned)(c - '0');
        else if (c >= 'a' && c <= 'f')
            v |= (unsigned)(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F')
            v |= (unsigned)(c - 'A' + 10);
        else
            return fail(p, "bad \\u escape");
    }
    *out = v;
    return 0;
}

static void put_utf8(stele_sbuf_t *sb, unsigned cp)
{
    if (cp < 0x80) {
        stele_sbuf_putc(sb, (char)cp);
    } else if (cp < 0x800) {
        stele_sbuf_putc(sb, (char)(0xC0 | (cp >> 6)));
        stele_sbuf_putc(sb, (char)(0x80 | (cp & 0x3F)));
    } else if (cp < 0x10000) {
        stele_sbuf_putc(sb, (char)(0xE0 | (cp >> 12)));
        stele_sbuf_putc(sb, (char)(0x80 | ((cp >> 6) & 0x3F)));
        stele_sbuf_putc(sb, (char)(0x80 | (cp & 0x3F)));
    } else {
        stele_sbuf_putc(sb, (char)(0xF0 | (cp >> 18)));
        stele_sbuf_putc(sb, (char)(0x80 | ((cp >> 12) & 0x3F)));
        stele_sbuf_putc(sb, (char)(0x80 | ((cp >> 6) & 0x3F)));
        stele_sbuf_putc(sb, (char)(0x80 | (cp & 0x3F)));
    }
}

/* Length of a well-formed UTF-8 sequence, or 0. */
static size_t utf8_len(const unsigned char *s, size_t n)
{
    if (s[0] < 0x80)
        return 1;
    if (s[0] >= 0xC2 && s[0] <= 0xDF && n >= 2 && (s[1] & 0xC0) == 0x80)
        return 2;
    if (s[0] >= 0xE0 && s[0] <= 0xEF && n >= 3 && (s[1] & 0xC0) == 0x80 &&
        (s[2] & 0xC0) == 0x80 && !(s[0] == 0xE0 && s[1] < 0xA0) && !(s[0] == 0xED && s[1] > 0x9F))
        return 3;
    if (s[0] >= 0xF0 && s[0] <= 0xF4 && n >= 4 && (s[1] & 0xC0) == 0x80 &&
        (s[2] & 0xC0) == 0x80 && (s[3] & 0xC0) == 0x80 && !(s[0] == 0xF0 && s[1] < 0x90) &&
        !(s[0] == 0xF4 && s[1] > 0x8F))
        return 4;
    return 0;
}

/* Parses a string starting at the opening quote. */
static int parse_string(jp_t *p, char **out, size_t *olen)
{
    stele_sbuf_t sb;

    stele_sbuf_init(&sb);
    p->pos++;
    for (;;) {
        unsigned char c;
        if (p->pos >= p->n) {
            stele_sbuf_free(&sb);
            return fail(p, "unterminated string");
        }
        c = (unsigned char)p->s[p->pos];
        if (c == '"') {
            p->pos++;
            break;
        }
        if (c < 0x20) {
            stele_sbuf_free(&sb);
            return fail(p, "control character in string");
        }
        if (c == '\\') {
            p->pos++;
            if (p->pos >= p->n) {
                stele_sbuf_free(&sb);
                return fail(p, "unterminated escape");
            }
            char e = p->s[p->pos++];
            switch (e) {
            case '"': case '\\': case '/': stele_sbuf_putc(&sb, e); break;
            case 'b': stele_sbuf_putc(&sb, '\b'); break;
            case 'f': stele_sbuf_putc(&sb, '\f'); break;
            case 'n': stele_sbuf_putc(&sb, '\n'); break;
            case 'r': stele_sbuf_putc(&sb, '\r'); break;
            case 't': stele_sbuf_putc(&sb, '\t'); break;
            case 'u': {
                unsigned cp;
                if (hex4(p, &cp) != 0) {
                    stele_sbuf_free(&sb);
                    return -1;
                }
                if (cp >= 0xD800 && cp <= 0xDBFF) {
                    unsigned lo;
                    if (p->pos + 2 > p->n || p->s[p->pos] != '\\' || p->s[p->pos + 1] != 'u') {
                        stele_sbuf_free(&sb);
                        return fail(p, "lone high surrogate");
                    }
                    p->pos += 2;
                    if (hex4(p, &lo) != 0 || lo < 0xDC00 || lo > 0xDFFF) {
                        stele_sbuf_free(&sb);
                        return fail(p, "bad surrogate pair");
                    }
                    cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                } else if (cp >= 0xDC00 && cp <= 0xDFFF) {
                    stele_sbuf_free(&sb);
                    return fail(p, "lone low surrogate");
                }
                put_utf8(&sb, cp);
                break;
            }
            default:
                stele_sbuf_free(&sb);
                return fail(p, "bad escape");
            }
            continue;
        }
        if (c >= 0x80) {
            size_t l = utf8_len((const unsigned char *)p->s + p->pos, p->n - p->pos);
            if (!l) {
                stele_sbuf_free(&sb);
                return fail(p, "invalid UTF-8");
            }
            stele_sbuf_append(&sb, p->s + p->pos, l);
            p->pos += l;
            continue;
        }
        stele_sbuf_putc(&sb, (char)c);
        p->pos++;
    }
    if (sb.err) {
        stele_sbuf_free(&sb);
        return fail(p, "out of memory");
    }
    *olen = sb.len;
    stele_sbuf_putc(&sb, '\0');
    *out = sb.p;
    return 0;
}

static int parse_value(jp_t *p, jv_t *v, int depth);

static int parse_number(jp_t *p, jv_t *v)
{
    size_t st = p->pos;
    int frac = 0;
    char tmp[64];

    if (p->pos < p->n && p->s[p->pos] == '-')
        p->pos++;
    if (p->pos >= p->n)
        return fail(p, "bad number");
    if (p->s[p->pos] == '0') {
        p->pos++;
    } else if (p->s[p->pos] >= '1' && p->s[p->pos] <= '9') {
        while (p->pos < p->n && p->s[p->pos] >= '0' && p->s[p->pos] <= '9')
            p->pos++;
    } else {
        return fail(p, "bad number");
    }
    if (p->pos < p->n && p->s[p->pos] == '.') {
        frac = 1;
        p->pos++;
        if (p->pos >= p->n || p->s[p->pos] < '0' || p->s[p->pos] > '9')
            return fail(p, "bad fraction");
        while (p->pos < p->n && p->s[p->pos] >= '0' && p->s[p->pos] <= '9')
            p->pos++;
    }
    if (p->pos < p->n && (p->s[p->pos] == 'e' || p->s[p->pos] == 'E')) {
        frac = 1;
        p->pos++;
        if (p->pos < p->n && (p->s[p->pos] == '+' || p->s[p->pos] == '-'))
            p->pos++;
        if (p->pos >= p->n || p->s[p->pos] < '0' || p->s[p->pos] > '9')
            return fail(p, "bad exponent");
        while (p->pos < p->n && p->s[p->pos] >= '0' && p->s[p->pos] <= '9')
            p->pos++;
    }
    if (p->pos - st >= sizeof tmp)
        return fail(p, "number too long");
    memcpy(tmp, p->s + st, p->pos - st);
    tmp[p->pos - st] = '\0';
    v->type = JV_NUM;
    v->num = strtod(tmp, NULL);
    if (!isfinite(v->num))
        return fail(p, "number out of range");
    if (!frac) {
        errno = 0;
        long long l = strtoll(tmp, NULL, 10);
        if (errno == 0) {
            v->is_int = 1;
            v->ival = l;
        }
    }
    return 0;
}

static int grow(jv_t *v, int obj)
{
    jv_t *ni = stele_realloc(v->items, (v->n + 1) * sizeof *ni);

    if (!ni)
        return -1;
    v->items = ni;
    if (obj) {
        char **nk = stele_realloc(v->keys, (v->n + 1) * sizeof *nk);
        if (!nk)
            return -1;
        v->keys = nk;
    }
    return 0;
}

static int parse_value(jp_t *p, jv_t *v, int depth)
{
    memset(v, 0, sizeof *v);
    ws(p);
    if (p->pos >= p->n)
        return fail(p, "unexpected end");
    if (depth > JV_MAX_DEPTH)
        return fail(p, "nesting too deep");
    char c = p->s[p->pos];
    if (c == '"') {
        v->type = JV_STR;
        return parse_string(p, &v->str, &v->slen);
    }
    if (c == '-' || (c >= '0' && c <= '9'))
        return parse_number(p, v);
    if (c == 't' || c == 'f' || c == 'n') {
        static const struct {
            const char *w;
            int type, b;
        } lit[] = {{"true", JV_BOOL, 1}, {"false", JV_BOOL, 0}, {"null", JV_NULL, 0}};
        for (int i = 0; i < 3; i++) {
            size_t l = strlen(lit[i].w);
            if (p->n - p->pos >= l && memcmp(p->s + p->pos, lit[i].w, l) == 0) {
                p->pos += l;
                v->type = lit[i].type;
                v->b = lit[i].b;
                return 0;
            }
        }
        return fail(p, "bad literal");
    }
    if (c == '[') {
        v->type = JV_ARR;
        p->pos++;
        ws(p);
        if (p->pos < p->n && p->s[p->pos] == ']') {
            p->pos++;
            return 0;
        }
        for (;;) {
            if (grow(v, 0) != 0)
                return fail(p, "out of memory");
            if (parse_value(p, &v->items[v->n], depth + 1) != 0) {
                jv_clear(&v->items[v->n]);
                return -1;
            }
            v->n++;
            ws(p);
            if (p->pos < p->n && p->s[p->pos] == ',') {
                p->pos++;
                continue;
            }
            if (p->pos < p->n && p->s[p->pos] == ']') {
                p->pos++;
                return 0;
            }
            return fail(p, "expected , or ]");
        }
    }
    if (c == '{') {
        v->type = JV_OBJ;
        p->pos++;
        ws(p);
        if (p->pos < p->n && p->s[p->pos] == '}') {
            p->pos++;
            return 0;
        }
        for (;;) {
            char *key;
            size_t klen;
            ws(p);
            if (p->pos >= p->n || p->s[p->pos] != '"')
                return fail(p, "expected member name");
            if (parse_string(p, &key, &klen) != 0)
                return -1;
            for (size_t i = 0; i < v->n; i++)
                if (strcmp(v->keys[i], key) == 0) {
                    stele_free(key);
                    return fail(p, "duplicate member name");
                }
            ws(p);
            if (p->pos >= p->n || p->s[p->pos] != ':') {
                stele_free(key);
                return fail(p, "expected :");
            }
            p->pos++;
            if (grow(v, 1) != 0) {
                stele_free(key);
                return fail(p, "out of memory");
            }
            v->keys[v->n] = key;
            if (parse_value(p, &v->items[v->n], depth + 1) != 0) {
                jv_clear(&v->items[v->n]);
                stele_free(key);
                return -1;
            }
            v->n++;
            ws(p);
            if (p->pos < p->n && p->s[p->pos] == ',') {
                p->pos++;
                continue;
            }
            if (p->pos < p->n && p->s[p->pos] == '}') {
                p->pos++;
                return 0;
            }
            return fail(p, "expected , or }");
        }
    }
    return fail(p, "unexpected character");
}

jv_t *jv_parse(const char *s, size_t n, char *err, size_t errcap)
{
    jp_t p = {s, n, 0, err, errcap};
    jv_t *v = stele_calloc(sizeof *v);

    if (!v) {
        if (err && errcap)
            snprintf(err, errcap, "out of memory");
        return NULL;
    }
    if (parse_value(&p, v, 0) != 0) {
        jv_free(v);
        return NULL;
    }
    ws(&p);
    if (p.pos != n) {
        fail(&p, "trailing characters");
        jv_free(v);
        return NULL;
    }
    return v;
}

const jv_t *jv_get(const jv_t *obj, const char *key)
{
    if (!obj || obj->type != JV_OBJ)
        return NULL;
    for (size_t i = 0; i < obj->n; i++)
        if (strcmp(obj->keys[i], key) == 0)
            return &obj->items[i];
    return NULL;
}

int jv_is_str(const jv_t *v)
{
    return v && v->type == JV_STR;
}

int jv_is_int(const jv_t *v)
{
    return v && v->type == JV_NUM && v->is_int;
}
