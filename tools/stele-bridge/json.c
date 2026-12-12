/* SPDX-License-Identifier: Apache-2.0 */
#include "json.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>

#include "mqtt.h"


/* Well-formed UTF-8; NUL is fine here (it is escaped anyway). */
static int utf8_ok(const uint8_t *s, size_t n)
{
    size_t i = 0;

    while (i < n) {
        size_t k = i;
        while (k < n && s[k] != 0)
            k++;
        if (!sb_mqtt_utf8_ok(s + i, k - i))
            return 0;
        i = k + 1;
    }
    return 1;
}

int sb_json_escape(stele_sbuf_t *out, const char *s, size_t n)
{
    int latin = !utf8_ok((const uint8_t *)s, n);
    char tmp[8];

    for (size_t i = 0; i < n; i++) {
        unsigned char c = (unsigned char)s[i];

        if (c == '"' || c == '\\') {
            tmp[0] = '\\';
            tmp[1] = (char)c;
            stele_sbuf_append(out, tmp, 2);
        } else if (c < 0x20 || (latin && c >= 0x80)) {
            snprintf(tmp, sizeof tmp, "\\u%04x", c);
            stele_sbuf_append(out, tmp, 6);
        } else {
            stele_sbuf_putc(out, (char)c);
        }
    }
    return out->err;
}

typedef struct jp {
    const char *p, *e;
} jp_t;

static void ws(jp_t *j)
{
    while (j->p < j->e && (*j->p == ' ' || *j->p == '\t' || *j->p == '\n' || *j->p == '\r'))
        j->p++;
}

static int hex4(const char *p, unsigned *v)
{
    unsigned r = 0;

    for (int i = 0; i < 4; i++) {
        char c = p[i];
        r <<= 4;
        if (c >= '0' && c <= '9')
            r |= (unsigned)(c - '0');
        else if (c >= 'a' && c <= 'f')
            r |= (unsigned)(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F')
            r |= (unsigned)(c - 'A' + 10);
        else
            return 0;
    }
    *v = r;
    return 1;
}

static size_t put_utf8(unsigned cp, char *o)
{
    if (cp < 0x80) {
        o[0] = (char)cp;
        return 1;
    }
    if (cp < 0x800) {
        o[0] = (char)(0xc0 | (cp >> 6));
        o[1] = (char)(0x80 | (cp & 0x3f));
        return 2;
    }
    if (cp < 0x10000) {
        o[0] = (char)(0xe0 | (cp >> 12));
        o[1] = (char)(0x80 | ((cp >> 6) & 0x3f));
        o[2] = (char)(0x80 | (cp & 0x3f));
        return 3;
    }
    o[0] = (char)(0xf0 | (cp >> 18));
    o[1] = (char)(0x80 | ((cp >> 12) & 0x3f));
    o[2] = (char)(0x80 | ((cp >> 6) & 0x3f));
    o[3] = (char)(0x80 | (cp & 0x3f));
    return 4;
}

/* Reads a string at j->p (which is at the opening quote) into out (may be
 * NULL to only validate). */
static int read_string(jp_t *j, char *out, size_t cap, size_t *len)
{
    size_t n = 0;
    int overflow = 0;

    if (j->p >= j->e || *j->p != '"')
        return EINVAL;
    j->p++;
    for (;;) {
        char tmp[4];
        size_t k = 1;

        if (j->p >= j->e)
            return EINVAL;
        unsigned char c = (unsigned char)*j->p++;
        if (c == '"')
            break;
        if (c < 0x20)
            return EINVAL;
        tmp[0] = (char)c;
        if (c == '\\') {
            if (j->p >= j->e)
                return EINVAL;
            c = (unsigned char)*j->p++;
            switch (c) {
            case '"': case '\\': case '/': tmp[0] = (char)c; break;
            case 'b': tmp[0] = '\b'; break;
            case 'f': tmp[0] = '\f'; break;
            case 'n': tmp[0] = '\n'; break;
            case 'r': tmp[0] = '\r'; break;
            case 't': tmp[0] = '\t'; break;
            case 'u': {
                unsigned cp, lo;
                if (j->e - j->p < 4 || !hex4(j->p, &cp))
                    return EINVAL;
                j->p += 4;
                if (cp >= 0xd800 && cp <= 0xdbff) {
                    if (j->e - j->p < 6 || j->p[0] != '\\' || j->p[1] != 'u' ||
                        !hex4(j->p + 2, &lo) || lo < 0xdc00 || lo > 0xdfff)
                        return EINVAL;
                    j->p += 6;
                    cp = 0x10000 + ((cp - 0xd800) << 10) + (lo - 0xdc00);
                } else if (cp >= 0xdc00 && cp <= 0xdfff) {
                    return EINVAL;
                }
                k = put_utf8(cp, tmp);
                break;
            }
            default:
                return EINVAL;
            }
        }
        if (out) {
            if (n + k >= cap)
                overflow = 1;
            else
                memcpy(out + n, tmp, k);
        }
        n += k;
    }
    if (out && !overflow)
        out[n] = '\0';
    *len = n;
    return overflow ? EFBIG : 0;
}

static int skip_scalar(jp_t *j)
{
    size_t l;

    if (j->p >= j->e)
        return EINVAL;
    if (*j->p == '"')
        return read_string(j, NULL, 0, &l);
    if (j->e - j->p >= 4 && memcmp(j->p, "true", 4) == 0) {
        j->p += 4;
        return 0;
    }
    if (j->e - j->p >= 5 && memcmp(j->p, "false", 5) == 0) {
        j->p += 5;
        return 0;
    }
    if (j->e - j->p >= 4 && memcmp(j->p, "null", 4) == 0) {
        j->p += 4;
        return 0;
    }
    if (*j->p == '-' || (*j->p >= '0' && *j->p <= '9')) {
        const char *s = j->p;
        while (j->p < j->e && ((*j->p >= '0' && *j->p <= '9') || *j->p == '-' ||
                               *j->p == '+' || *j->p == '.' || *j->p == 'e' || *j->p == 'E'))
            j->p++;
        return j->p > s ? 0 : EINVAL;
    }
    return EINVAL;
}

int sb_json_parse_set(const char *s, size_t n, char *v, size_t vcap, size_t *vlen, char *enc,
                      size_t enccap, int *has_enc)
{
    jp_t j = {s, s + n};
    int have_v = 0, rc;

    *has_enc = 0;
    *vlen = 0;
    ws(&j);
    if (j.p >= j.e || *j.p++ != '{')
        return EINVAL;
    ws(&j);
    if (j.p < j.e && *j.p == '}') {
        return EINVAL;                          /* "v" is required */
    }
    for (;;) {
        char key[16];
        size_t kl;

        ws(&j);
        rc = read_string(&j, key, sizeof key, &kl);
        if (rc == EFBIG) {
            key[0] = '\0';                      /* a long key is never "v" or "enc" */
            kl = 0;
        } else if (rc) {
            return rc;
        }
        ws(&j);
        if (j.p >= j.e || *j.p++ != ':')
            return EINVAL;
        ws(&j);
        if (kl == 1 && key[0] == 'v') {
            if (have_v)
                return EINVAL;
            rc = read_string(&j, v, vcap, vlen);
            if (rc)
                return rc;
            have_v = 1;
        } else if (kl == 3 && memcmp(key, "enc", 3) == 0) {
            size_t el;
            if (*has_enc)
                return EINVAL;
            rc = read_string(&j, enc, enccap, &el);
            if (rc)
                return rc;
            *has_enc = 1;
        } else {
            rc = skip_scalar(&j);
            if (rc)
                return rc;
        }
        ws(&j);
        if (j.p >= j.e)
            return EINVAL;
        if (*j.p == ',') {
            j.p++;
            continue;
        }
        if (*j.p == '}') {
            j.p++;
            break;
        }
        return EINVAL;
    }
    ws(&j);
    if (j.p != j.e || !have_v)
        return EINVAL;
    return 0;
}
