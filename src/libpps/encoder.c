/* SPDX-License-Identifier: Apache-2.0 */
/* PPS encoder. Text rules (Stele's reading of the public documentation):
 *  - PPS mode: a top-level object whose name starts with '@' becomes an
 *    "@name" header line; attributes become "name:enc:value" lines; every
 *    other object or array (inside a header object, or started at top level
 *    under a plain name) becomes a "name:json:..." attribute.
 *  - JSON mode: everything is written inside one implicit outer object.
 *  - Strings that cannot sit on one PPS line unescaped are written as
 *    "name:json:\"...\"". Null is written as "name:json:null".
 */
#include <errno.h>
#include <inttypes.h>
#include <locale.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "internal.h"

enum { K_ROOT_PPS = 0, K_PPS_OBJ, K_OBJ, K_ARR };

static bool line_level(int kind)
{
    return kind == K_ROOT_PPS || kind == K_PPS_OBJ;
}

pps_encoder_error_t pps_encoder_fail(pps_encoder_t *e, pps_encoder_error_t err)
{
    if (e->status == PPS_ENCODER_OK)
        e->status = err;
    return e->status;
}

static void put(pps_encoder_t *e, const char *s, size_t n)
{
    if (e->status != PPS_ENCODER_OK)
        return;
    if (n > e->cap - e->len || e->cap - e->len - n < 1) {
        size_t want = e->len + n + 1;
        size_t cap = e->cap ? e->cap : 128;
        char *nb;
        if (want < e->len)
            goto nomem;
        while (cap < want) {
            if (cap > SIZE_MAX / 2)
                goto nomem;
            cap *= 2;
        }
        nb = realloc(e->buf, cap);
        if (!nb)
            goto nomem;
        e->buf = nb;
        e->cap = cap;
    }
    memcpy(e->buf + e->len, s, n);
    e->len += n;
    e->buf[e->len] = '\0';
    return;
nomem:
    pps_encoder_fail(e, PPS_ENCODER_NO_MEM);
}

static void puts_(pps_encoder_t *e, const char *s)
{
    put(e, s, strlen(s));
}

static void putc_(pps_encoder_t *e, char c)
{
    put(e, &c, 1);
}

static void put_json_string(pps_encoder_t *e, const char *s)
{
    static const char hex[] = "0123456789abcdef";
    const char *run = s;
    putc_(e, '"');
    for (const char *p = s;; p++) {
        unsigned char c = (unsigned char)*p;
        if (c >= 0x20 && c != 0x7f && c != '"' && c != '\\' && c != 0)
            continue;
        put(e, run, (size_t)(p - run));
        if (c == 0)
            break;
        run = p + 1;
        switch (c) {
        case '"': puts_(e, "\\\""); break;
        case '\\': puts_(e, "\\\\"); break;
        case '\n': puts_(e, "\\n"); break;
        case '\r': puts_(e, "\\r"); break;
        case '\t': puts_(e, "\\t"); break;
        case '\b': puts_(e, "\\b"); break;
        case '\f': puts_(e, "\\f"); break;
        default: {
            char u[7] = {'\\', 'u', '0', '0', hex[c >> 4], hex[c & 15], 0};
            puts_(e, u);
        }
        }
    }
    putc_(e, '"');
}

/* A string can follow "name::" only if the PPS reader returns it unchanged. */
static bool plain_string(const char *s)
{
    for (; *s; s++)
        if ((unsigned char)*s < 0x20 || *s == 0x7f)
            return false;
    return true;
}

static bool name_ok(const char *n)
{
    if (!*n || strchr("@-+#*|%[", *n))
        return false;
    for (; *n; n++)
        if (*n == ':' || *n == '\n' || *n == '\r')
            return false;
    return true;
}

void pps_encoder_reset(pps_encoder_t *e)
{
    e->status = PPS_ENCODER_OK;
    e->len = 0;
    if (e->buf)
        e->buf[0] = '\0';
    e->root_open = false;
    e->closed = false;
    e->top = 0;
    e->frame[0].kind = e->json ? K_OBJ : K_ROOT_PPS;
    e->frame[0].count = 0;
}

void pps_encoder_initialize(pps_encoder_t *e, bool encodeJSON)
{
    memset(e, 0, sizeof *e);
    e->json = encodeJSON;
    pps_encoder_reset(e);
}

void pps_encoder_cleanup(pps_encoder_t *e)
{
    free(e->buf);
    memset(e, 0, sizeof *e);
}

/* Checks the name against the current container and writes whatever precedes
 * the value: "name" for a PPS line, or the comma and key for JSON text. */
static pps_encoder_error_t begin(pps_encoder_t *e, const char *name, bool *line)
{
    int kind = e->frame[e->top].kind;
    if (e->status != PPS_ENCODER_OK)
        return e->status;
    if (e->closed) {
        e->len--;
        e->buf[e->len] = '\0';
        e->closed = false;
    }
    if (line_level(kind)) {
        if (!name || !*name)
            return pps_encoder_fail(e, PPS_ENCODER_MISSING_ATTRIBUTE_NAME);
        if (!name_ok(name))
            return pps_encoder_fail(e, PPS_ENCODER_INVALID_VALUE);
        puts_(e, name);
        *line = true;
        return e->status;
    }
    if (kind == K_OBJ && !name)
        return pps_encoder_fail(e, PPS_ENCODER_MISSING_ATTRIBUTE_NAME);
    if (kind == K_ARR && name)
        return pps_encoder_fail(e, PPS_ENCODER_INVALID_VALUE);
    if (e->top == 0 && !e->root_open) {
        putc_(e, '{');
        e->root_open = true;
    }
    if (e->frame[e->top].count++ > 0)
        putc_(e, ',');
    if (kind == K_OBJ) {
        put_json_string(e, name);
        putc_(e, ':');
    }
    *line = false;
    return e->status;
}

static pps_encoder_error_t add_scalar(pps_encoder_t *e, const char *name, const char *enc,
                                      const char *text)
{
    bool line = false;
    if (begin(e, name, &line) != PPS_ENCODER_OK)
        return e->status;
    if (line) {
        putc_(e, ':');
        puts_(e, enc);
        putc_(e, ':');
        puts_(e, text);
        putc_(e, '\n');
    } else {
        puts_(e, text);
    }
    return e->status;
}

pps_encoder_error_t pps_encoder_add_bool(pps_encoder_t *e, const char *name, bool value)
{
    return add_scalar(e, name, "b", value ? "true" : "false");
}

pps_encoder_error_t pps_encoder_add_int64(pps_encoder_t *e, const char *name, int64_t value)
{
    char tmp[32];
    snprintf(tmp, sizeof tmp, "%" PRId64, value);
    return add_scalar(e, name, "n", tmp);
}

pps_encoder_error_t pps_encoder_add_int(pps_encoder_t *e, const char *name, int value)
{
    return pps_encoder_add_int64(e, name, value);
}

pps_encoder_error_t pps_encoder_add_double(pps_encoder_t *e, const char *name, double value)
{
    char tmp[40];
    if (!isfinite(value))
        return pps_encoder_fail(e, PPS_ENCODER_INVALID_VALUE);
    /* Shortest of 15, 16 and 17 digits that reads back to the same double. */
    for (int prec = 15; prec <= 17; prec++) {
        snprintf(tmp, sizeof tmp, "%.*g", prec, value);
        if (prec == 17 || strtod(tmp, NULL) == value)
            break;
    }
    /* "-0" would decode as the integer 0 and lose the sign. */
    if (strcmp(tmp, "-0") == 0)
        strcpy(tmp, "-0.0");
    const struct lconv *lc = localeconv();
    if (lc && lc->decimal_point && lc->decimal_point[0] && lc->decimal_point[0] != '.' &&
        lc->decimal_point[1] == '\0') {
        char *p = strchr(tmp, lc->decimal_point[0]);
        if (p)
            *p = '.';
    }
    return add_scalar(e, name, "n", tmp);
}

pps_encoder_error_t pps_encoder_add_null(pps_encoder_t *e, const char *name)
{
    return add_scalar(e, name, "json", "null");
}

pps_encoder_error_t pps_encoder_add_string(pps_encoder_t *e, const char *name, const char *value)
{
    bool line = false;
    if (!value)
        return pps_encoder_fail(e, PPS_ENCODER_INVALID_VALUE);
    if (begin(e, name, &line) != PPS_ENCODER_OK)
        return e->status;
    if (!line) {
        put_json_string(e, value);
    } else if (plain_string(value)) {
        puts_(e, "::");
        puts_(e, value);
        putc_(e, '\n');
    } else {
        puts_(e, ":json:");
        put_json_string(e, value);
        putc_(e, '\n');
    }
    return e->status;
}

static pps_encoder_error_t start(pps_encoder_t *e, const char *name, int kind, bool attribute)
{
    bool line = false;
    if (e->status != PPS_ENCODER_OK)
        return e->status;
    if (e->top + 1 >= PPS_ENCODER_MAX_DEPTH)
        return pps_encoder_fail(e, PPS_ENCODER_BAD_NESTING);
    if (kind == K_OBJ && !attribute && e->frame[e->top].kind == K_ROOT_PPS && name &&
        name[0] == '@') {
        if (!name[1])
            return pps_encoder_fail(e, PPS_ENCODER_MISSING_ATTRIBUTE_NAME);
        name++;
        if (!name_ok(name))
            return pps_encoder_fail(e, PPS_ENCODER_INVALID_VALUE);
        putc_(e, '@');
        puts_(e, name);
        putc_(e, '\n');
        kind = K_PPS_OBJ;
    } else {
        if (begin(e, name, &line) != PPS_ENCODER_OK)
            return e->status;
        if (line)
            puts_(e, ":json:");
        putc_(e, kind == K_OBJ ? '{' : '[');
    }
    e->top++;
    e->frame[e->top].kind = (unsigned char)kind;
    e->frame[e->top].count = 0;
    return e->status;
}

static pps_encoder_error_t end(pps_encoder_t *e, int kind)
{
    int k;
    if (e->status != PPS_ENCODER_OK)
        return e->status;
    k = e->frame[e->top].kind;
    if (e->top == 0 || (k != kind && !(kind == K_OBJ && k == K_PPS_OBJ)))
        return pps_encoder_fail(e, PPS_ENCODER_BAD_NESTING);
    if (k != K_PPS_OBJ)
        putc_(e, kind == K_OBJ ? '}' : ']');
    e->top--;
    if (k != K_PPS_OBJ && line_level(e->frame[e->top].kind))
        putc_(e, '\n');
    return e->status;
}

pps_encoder_error_t pps_encoder_start_object(pps_encoder_t *e, const char *name)
{
    return start(e, name, K_OBJ, false);
}

pps_encoder_error_t pps_encoder_start_value(pps_encoder_t *e, const char *name, bool object)
{
    return start(e, name, object ? K_OBJ : K_ARR, true);
}

pps_encoder_error_t pps_encoder_end_object(pps_encoder_t *e)
{
    return end(e, K_OBJ);
}

pps_encoder_error_t pps_encoder_start_array(pps_encoder_t *e, const char *name)
{
    return start(e, name, K_ARR, false);
}

pps_encoder_error_t pps_encoder_end_array(pps_encoder_t *e)
{
    return end(e, K_ARR);
}

pps_encoder_error_t pps_encoder_add_json(pps_encoder_t *e, const char *name, const char *value)
{
    pps_decoder_t d;
    size_t n;
    char *copy;
    pps_encoder_error_t rc;
    if (e->status != PPS_ENCODER_OK)
        return e->status;
    if (!value)
        return pps_encoder_fail(e, PPS_ENCODER_INVALID_VALUE);
    n = strlen(value);
    copy = malloc(n + 1);
    if (!copy)
        return pps_encoder_fail(e, PPS_ENCODER_NO_MEM);
    memcpy(copy, value, n + 1);
    pps_decoder_initialize(&d, NULL);
    switch (pps_decoder_parse_json_str(&d, copy)) {
    case PPS_DECODER_OK:
        rc = pps_encoder_add_from_decoder(e, name, &d, NULL);
        break;
    case PPS_DECODER_NO_MEM:
        rc = pps_encoder_fail(e, PPS_ENCODER_NO_MEM);
        break;
    default:
        rc = pps_encoder_fail(e, PPS_ENCODER_INVALID_VALUE);
    }
    pps_decoder_cleanup(&d);
    free(copy);
    return rc;
}

static void finalize(pps_encoder_t *e)
{
    if (!e->json || e->closed)
        return;
    if (!e->root_open) {
        putc_(e, '{');
        e->root_open = true;
    }
    putc_(e, '}');
    e->closed = true;
}

const char *pps_encoder_buffer(pps_encoder_t *e)
{
    if (e->status != PPS_ENCODER_OK || e->top != 0)
        return NULL;
    finalize(e);
    if (e->status != PPS_ENCODER_OK)
        return NULL;
    return e->buf ? e->buf : "";
}

int pps_encoder_length(pps_encoder_t *e)
{
    if (e->status == PPS_ENCODER_OK && e->top == 0)
        finalize(e);
    return (int)e->len;
}
