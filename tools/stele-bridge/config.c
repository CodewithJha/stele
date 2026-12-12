/* SPDX-License-Identifier: Apache-2.0 */
#define _POSIX_C_SOURCE 200809L
#include "config.h"

#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "mqtt.h"
#include "stele/attr.h"
#include "stele/opts.h"

enum {
    K_MOUNT = 1ul << 0, K_LABEL = 1ul << 1, K_EVENTS = 1ul << 2, K_ENABLED = 1ul << 3,
    K_BROKER = 1ul << 4, K_CLIENT = 1ul << 5, K_PREFIX = 1ul << 6, K_QOS = 1ul << 7,
    K_RETAIN = 1ul << 8, K_PAYLOAD = 1ul << 9, K_OBJTOP = 1ul << 10, K_KEEPALIVE = 1ul << 11,
    K_USER = 1ul << 12, K_PWFILE = 1ul << 13, K_QENABLED = 1ul << 14, K_QROOT = 1ul << 15,
    K_QMOUNT = 1ul << 16
};

static void seterr(char *err, size_t cap, int line, const char *fmt, ...)
    __attribute__((format(printf, 4, 5)));

static void seterr(char *err, size_t cap, int line, const char *fmt, ...)
{
    va_list ap;
    int n = 0;

    if (!err || !cap)
        return;
    if (line > 0)
        n = snprintf(err, cap, "line %d: ", line);
    if (n < 0 || (size_t)n >= cap)
        return;
    va_start(ap, fmt);
    vsnprintf(err + n, cap - (size_t)n, fmt, ap);
    va_end(ap);
}

void sb_cfg_init(sb_config_t *c)
{
    char host[64];
    size_t k = 0;

    memset(c, 0, sizeof *c);
    snprintf(c->mount, sizeof c->mount, "/pps");
    snprintf(c->label, sizeof c->label, "stele");
    if (gethostname(host, sizeof host) == 0) {
        host[sizeof host - 1] = '\0';
        for (size_t i = 0; host[i] && k < 32; i++) {
            unsigned char ch = (unsigned char)host[i];
            c->label[k++] = (isalnum(ch) || ch == '_' || ch == '.' || ch == '-') ? (char)ch : '-';
        }
        if (k)
            c->label[k] = '\0';
    }
    c->mqtt_enabled = 1;
    c->qos = 1;
    c->retain = 1;
    c->keepalive = 30;
    snprintf(c->qpp_root, sizeof c->qpp_root, "/dev/qpp/stele");
    snprintf(c->qpp_mount, sizeof c->qpp_mount, "/dev/qpp");
}

/* ---- small validators ---------------------------------------------------- */

static int label_ok(const char *s)
{
    size_t n = strlen(s);
    if (n == 0 || n > 32)
        return 0;
    for (size_t i = 0; i < n; i++)
        if (!isalnum((unsigned char)s[i]) && s[i] != '_' && s[i] != '.' && s[i] != '-')
            return 0;
    return 1;
}

static int client_id_ok(const char *s)
{
    size_t n = strlen(s);
    if (n == 0 || n > SB_CLIENT_ID_MAX)
        return 0;
    for (size_t i = 0; i < n; i++)
        if (!isalnum((unsigned char)s[i]) && s[i] != '_' && s[i] != '.' && s[i] != '-')
            return 0;
    return 1;
}

static int prefix_ok(const char *s)
{
    size_t n = strlen(s);
    if (n == 0 || n > 200 || s[0] == '/' || s[n - 1] == '/' || strstr(s, "//"))
        return 0;
    for (size_t i = 0; i < n; i++) {
        unsigned char ch = (unsigned char)s[i];
        if (ch < 0x20 || ch == 0x7f || ch == '+' || ch == '#')
            return 0;
    }
    return sb_mqtt_utf8_ok((const uint8_t *)s, n);
}

static int parse_yesno(const char *v, int *out)
{
    if (strcmp(v, "yes") == 0)
        *out = 1;
    else if (strcmp(v, "no") == 0)
        *out = 0;
    else
        return -1;
    return 0;
}

static int host_ok(const char *h)
{
    size_t n = strlen(h);
    if (n == 0 || n > 253)
        return 0;
    for (size_t i = 0; i < n; i++)
        if (!isalnum((unsigned char)h[i]) && h[i] != '.' && h[i] != '-' && h[i] != '_')
            return 0;
    return 1;
}

static int split_host_port(const char *v, char *host, size_t hcap, unsigned *port)
{
    const char *colon = strrchr(v, ':');
    long long p;
    size_t hl;

    if (!colon || colon == v)
        return -1;
    hl = (size_t)(colon - v);
    if (hl >= hcap)
        return -1;
    if (stele_parse_int(colon + 1, strlen(colon + 1), &p) != 0 || p < 1 || p > 65535)
        return -1;
    memcpy(host, v, hl);
    host[hl] = '\0';
    if (!host_ok(host))
        return -1;
    *port = (unsigned)p;
    return 0;
}

int sb_events_parse(const char *spec, sb_events_spec_t *out, char *err, size_t errcap)
{
    char buf[300];
    char *comma;
    const char *rest;

    memset(out, 0, sizeof *out);
    if (!spec[0])
        return 0;
    if (strlen(spec) >= sizeof buf) {
        seterr(err, errcap, 0, "event spec too long");
        return -1;
    }
    strcpy(buf, spec);
    comma = strchr(buf, ',');
    if (comma) {
        if (strcmp(comma + 1, "novalues") != 0) {
            seterr(err, errcap, 0, "unknown event option '%s'", comma + 1);
            return -1;
        }
        *comma = '\0';
        out->novalues = 1;
    }
    if (strncmp(buf, "udp:", 4) == 0) {
        rest = buf + 4;
        out->kind = SB_EVENTS_UDP;
        if (split_host_port(rest, out->host, sizeof out->host, &out->port) != 0) {
            seterr(err, errcap, 0, "event spec must be udp:<host>:<port>");
            memset(out, 0, sizeof *out);
            return -1;
        }
    } else if (strncmp(buf, "serial:", 7) == 0) {
        const char *colon, *dev = buf + 7;
        long long baud;
        colon = strrchr(dev, ':');
        if (!colon || colon == dev || (size_t)(colon - dev) >= sizeof out->host ||
            stele_parse_int(colon + 1, strlen(colon + 1), &baud) != 0 || baud < 50 ||
            baud > 4000000) {
            seterr(err, errcap, 0, "event spec must be serial:<device>:<baud>");
            memset(out, 0, sizeof *out);
            return -1;
        }
        out->kind = SB_EVENTS_SERIAL;
        memcpy(out->host, dev, (size_t)(colon - dev));
        out->port = (unsigned)baud;
    } else if (strcmp(buf, "-") == 0) {
        out->kind = SB_EVENTS_FILE;
        strcpy(out->host, "-");
    } else if (strncmp(buf, "file:", 5) == 0) {
        if (!buf[5] || strlen(buf + 5) >= sizeof out->host) {
            seterr(err, errcap, 0, "event spec file: needs a path of under 256 characters");
            memset(out, 0, sizeof *out);
            return -1;
        }
        out->kind = SB_EVENTS_FILE;
        strcpy(out->host, buf + 5);
    } else {
        seterr(err, errcap, 0, "event spec must start with udp:, file: or serial:, or be -");
        memset(out, 0, sizeof *out);
        return -1;
    }
    return 0;
}

/* ---- path specs ---------------------------------------------------------- */

/* Splits text into mount-relative form. Returns 0 or -1 with a reason. */
static int spec_resolve(const char *mount, sb_path_spec_t *s, const char **why)
{
    char tmp[SB_CFG_PATH_MAX];
    size_t n = strlen(s->text), ml = strlen(mount);
    const char *p;
    unsigned depth = 0;

    memcpy(tmp, s->text, n + 1);
    s->subtree = 0;
    if (n >= 3 && strcmp(tmp + n - 3, "/**") == 0) {
        s->subtree = 1;
        n -= 3;
        tmp[n] = '\0';
    }
    if (strncmp(tmp, mount, ml) != 0 || (tmp[ml] != '/' && tmp[ml] != '\0')) {
        *why = "path is not below the mount point";
        return -1;
    }
    p = tmp + ml;
    s->rel[0] = '\0';
    if (*p == '\0')
        return 0;
    /* components */
    {
        size_t pos = 0;
        p++;
        while (*p) {
            const char *e = strchr(p, '/');
            size_t cl = e ? (size_t)(e - p) : strlen(p);
            if (!stele_name_valid_obj(p, cl)) {
                *why = "invalid path component";
                return -1;
            }
            if (++depth > SB_PATH_DEPTH_MAX) {
                *why = "path is too deep";
                return -1;
            }
            if (pos + cl + 2 >= sizeof s->rel) {
                *why = "path is too long";
                return -1;
            }
            if (pos)
                s->rel[pos++] = '/';
            memcpy(s->rel + pos, p, cl);
            pos += cl;
            s->rel[pos] = '\0';
            p += cl;
            if (*p == '/') {
                p++;
                if (*p == '\0') {
                    *why = "trailing '/'";
                    return -1;
                }
            }
        }
    }
    return 0;
}

static int under(const char *a, const char *b)   /* a strictly below directory b */
{
    size_t bl = strlen(b);
    if (bl == 0)
        return a[0] != '\0';
    return strncmp(a, b, bl) == 0 && a[bl] == '/';
}

static void parent_of(const char *rel, char *out)
{
    const char *sl = strrchr(rel, '/');
    if (!sl) {
        out[0] = '\0';
        return;
    }
    memcpy(out, rel, (size_t)(sl - rel));
    out[sl - rel] = '\0';
}

static int dir_in_cover(const sb_path_spec_t *e, const char *dir)
{
    if (strcmp(e->rel, dir) == 0)
        return 1;
    return e->subtree && under(dir, e->rel);
}

/* Can an inbound entry write into an object that an export publishes? */
static int overlaps(const sb_path_spec_t *e, const sb_path_spec_t *in)
{
    char par[SB_CFG_PATH_MAX];

    if (e->object)
        return in->subtree ? under(e->rel, in->rel) : strcmp(e->rel, in->rel) == 0;
    if (!in->subtree) {
        parent_of(in->rel, par);
        return dir_in_cover(e, par);
    }
    if (strcmp(e->rel, in->rel) == 0 || under(e->rel, in->rel))
        return 1;
    return e->subtree && under(in->rel, e->rel);
}

static const char *rel_of(const char *mount, const char *p, char *buf, size_t cap)
{
    size_t ml = strlen(mount);
    const char *rel;

    if (strncmp(p, mount, ml) != 0 || (p[ml] != '/' && p[ml] != '\0'))
        return NULL;
    rel = p + ml + (p[ml] == '/' ? 1 : 0);
    if (strlen(rel) >= cap)
        return NULL;
    strcpy(buf, rel);
    return buf;
}

int sb_export_covers_dir(const sb_path_spec_t *s, const char *mount, const char *dir)
{
    char buf[SB_CFG_PATH_MAX];
    const char *rel = rel_of(mount, dir, buf, sizeof buf);
    return rel && !s->object && dir_in_cover(s, rel);
}

int sb_export_covers_obj(const sb_config_t *c, const char *obj)
{
    char buf[SB_CFG_PATH_MAX], par[SB_CFG_PATH_MAX];
    const char *rel = rel_of(c->mount, obj, buf, sizeof buf);

    if (!rel || !rel[0])
        return 0;
    parent_of(rel, par);
    for (size_t i = 0; i < c->nexports; i++) {
        const sb_path_spec_t *e = &c->exports[i];

        if (e->object ? strcmp(rel, e->rel) == 0 : dir_in_cover(e, par))
            return 1;
    }
    return 0;
}

int sb_inbound_match(const sb_config_t *c, const char *obj)
{
    char buf[SB_CFG_PATH_MAX];
    const char *rel = rel_of(c->mount, obj, buf, sizeof buf);

    if (!rel || !rel[0])
        return -1;
    for (size_t i = 0; i < c->nallow; i++) {
        const sb_path_spec_t *s = &c->allow[i];
        if (s->subtree ? under(rel, s->rel) : strcmp(rel, s->rel) == 0)
            return (int)i;
    }
    return -1;
}

/* ---- parser -------------------------------------------------------------- */

static char *trim(char *s)
{
    char *e;
    while (*s == ' ' || *s == '\t')
        s++;
    e = s + strlen(s);
    while (e > s && (e[-1] == ' ' || e[-1] == '\t' || e[-1] == '\r'))
        e--;
    *e = '\0';
    return s;
}

static int copy_str(char *dst, size_t cap, const char *v)
{
    if (strlen(v) >= cap)
        return -1;
    strcpy(dst, v);
    return 0;
}

static int add_path(sb_path_spec_t *arr, size_t *n, const char *v, int line)
{
    if (*n >= SB_CFG_MAX_PATHS || strlen(v) >= SB_CFG_PATH_MAX)
        return -1;
    memset(&arr[*n], 0, sizeof arr[*n]);
    strcpy(arr[*n].text, v);
    arr[*n].line = line;
    (*n)++;
    return 0;
}

static int set_key(sb_config_t *c, const char *sec, const char *key, char *val, int line,
                   char *err, size_t cap)
{
    long long n;
    unsigned long bit = 0;
    int ok = 0;

#define KEY(s, k, b) (strcmp(sec, s) == 0 && strcmp(key, k) == 0 && (bit = (b), 1))
    if (strcmp(sec, "export") == 0 && strcmp(key, "path") == 0) {
        if (!val[0] || add_path(c->exports, &c->nexports, val, line) != 0) {
            seterr(err, cap, line, "invalid or too many export paths");
            return -1;
        }
        return 0;
    }
    if (strcmp(sec, "export") == 0 && strcmp(key, "object") == 0) {
        if (!val[0] || add_path(c->exports, &c->nexports, val, line) != 0) {
            seterr(err, cap, line, "invalid or too many export paths");
            return -1;
        }
        c->exports[c->nexports - 1].object = 1;
        return 0;
    }
    if (strcmp(sec, "inbound") == 0 && strcmp(key, "allow") == 0) {
        char *sp = val, *enc = NULL;
        while (*sp && *sp != ' ' && *sp != '\t')
            sp++;
        if (*sp) {
            *sp++ = '\0';
            enc = trim(sp);
        }
        if (!val[0] || add_path(c->allow, &c->nallow, val, line) != 0) {
            seterr(err, cap, line, "invalid or too many inbound entries");
            return -1;
        }
        if (enc && enc[0]) {
            const char *e;
            if (strncmp(enc, "enc=", 4) != 0) {
                seterr(err, cap, line, "unknown inbound option '%s' (expected enc=<encoding>)", enc);
                return -1;
            }
            e = enc + 4;
            if (e[0] && !stele_enc_valid(e, strlen(e))) {
                seterr(err, cap, line, "invalid encoding '%s'", e);
                return -1;
            }
            strcpy(c->allow[c->nallow - 1].enc, e);
        }
        return 0;
    }
    if (KEY("bridge", "mount", K_MOUNT)) {
        ok = val[0] == '/' && copy_str(c->mount, sizeof c->mount, val) == 0;
    } else if (KEY("bridge", "label", K_LABEL)) {
        ok = label_ok(val) && copy_str(c->label, sizeof c->label, val) == 0;
    } else if (KEY("bridge", "events", K_EVENTS)) {
        char msg[120] = "";
        if (sb_events_parse(val, &c->events, msg, sizeof msg) != 0) {
            seterr(err, cap, line, "events: %s", msg);
            return -1;
        }
        ok = copy_str(c->events_text, sizeof c->events_text, val) == 0;
    } else if (KEY("mqtt", "enabled", K_ENABLED)) {
        ok = parse_yesno(val, &c->mqtt_enabled) == 0;
    } else if (KEY("mqtt", "broker", K_BROKER)) {
        unsigned port;
        ok = split_host_port(val, c->broker_host, sizeof c->broker_host, &port) == 0 &&
             copy_str(c->broker, sizeof c->broker, val) == 0;
        if (ok)
            c->broker_port = (uint16_t)port;
    } else if (KEY("mqtt", "client_id", K_CLIENT)) {
        ok = client_id_ok(val) && copy_str(c->client_id, sizeof c->client_id, val) == 0;
        if (!ok) {
            seterr(err, cap, line, "client_id must be 1 to %d characters of [A-Za-z0-9_.-]",
                   SB_CLIENT_ID_MAX);
            return -1;
        }
    } else if (KEY("mqtt", "prefix", K_PREFIX)) {
        ok = prefix_ok(val) && copy_str(c->prefix, sizeof c->prefix, val) == 0;
    } else if (KEY("mqtt", "qos", K_QOS)) {
        ok = stele_parse_int(val, strlen(val), &n) == 0 && (n == 0 || n == 1);
        if (ok)
            c->qos = (int)n;
    } else if (KEY("mqtt", "retain", K_RETAIN)) {
        ok = parse_yesno(val, &c->retain) == 0;
    } else if (KEY("mqtt", "payload", K_PAYLOAD)) {
        ok = strcmp(val, "raw") == 0 || strcmp(val, "json") == 0;
        c->json = strcmp(val, "json") == 0;
    } else if (KEY("mqtt", "object_topics", K_OBJTOP)) {
        ok = parse_yesno(val, &c->object_topics) == 0;
    } else if (KEY("mqtt", "keepalive", K_KEEPALIVE)) {
        ok = stele_parse_int(val, strlen(val), &n) == 0 && n >= 5 && n <= 600;
        if (ok)
            c->keepalive = (unsigned)n;
    } else if (KEY("mqtt", "username", K_USER)) {
        ok = strlen(val) <= 128;
        for (size_t i = 0; ok && val[i]; i++)
            if ((unsigned char)val[i] < 0x20 || val[i] == 0x7f)
                ok = 0;
        if (ok)
            strcpy(c->username, val);
    } else if (KEY("mqtt", "password_file", K_PWFILE)) {
        ok = (val[0] == '\0' || val[0] == '/') && copy_str(c->password_file, sizeof c->password_file, val) == 0;
    } else if (KEY("qpp", "enabled", K_QENABLED)) {
        ok = parse_yesno(val, &c->qpp_enabled) == 0;
    } else if (KEY("qpp", "mount", K_QMOUNT)) {
        ok = val[0] == '/' && copy_str(c->qpp_mount, sizeof c->qpp_mount, val) == 0;
    } else if (KEY("qpp", "root", K_QROOT)) {
        ok = val[0] == '/' && copy_str(c->qpp_root, sizeof c->qpp_root, val) == 0;
    } else {
        seterr(err, cap, line, "unknown key '%s' in section [%s]", key, sec);
        return -1;
    }
#undef KEY
    if (!ok) {
        seterr(err, cap, line, "invalid value for '%s'", key);
        return -1;
    }
    if (c->seen & bit) {
        seterr(err, cap, line, "duplicate key '%s'", key);
        return -1;
    }
    c->seen |= bit;
    return 0;
}

static int cross_check(sb_config_t *c, char *err, size_t cap)
{
    const char *why;
    size_t ml = strlen(c->mount);

    if (ml > 1 && c->mount[ml - 1] == '/') {
        seterr(err, cap, 0, "mount must not end in '/'");
        return -1;
    }
    for (size_t i = 0; i < c->nexports; i++) {
        why = "";
        if (spec_resolve(c->mount, &c->exports[i], &why) != 0) {
            seterr(err, cap, c->exports[i].line, "export path '%s': %s", c->exports[i].text, why);
            return -1;
        }
        if (c->exports[i].object && (c->exports[i].subtree || !c->exports[i].rel[0])) {
            seterr(err, cap, c->exports[i].line,
                   "export object '%s': must name one object below the mount point, without /**",
                   c->exports[i].text);
            return -1;
        }
    }
    for (size_t i = 0; i < c->nallow; i++) {
        why = "";
        if (spec_resolve(c->mount, &c->allow[i], &why) == 0 && !c->allow[i].subtree &&
            c->allow[i].rel[0] == '\0')
            why = "path names the mount point itself";
        else if (why[0] == '\0')
            why = NULL;
        if (why) {
            seterr(err, cap, c->allow[i].line, "inbound path '%s': %s", c->allow[i].text, why);
            return -1;
        }
        for (size_t j = 0; j < c->nexports; j++)
            if (overlaps(&c->exports[j], &c->allow[i])) {
                seterr(err, cap, c->allow[i].line,
                       "inbound path '%s' overlaps exported path '%s' (loop prevention)",
                       c->allow[i].text, c->exports[j].text);
                return -1;
            }
    }
    return 0;
}

int sb_cfg_parse(sb_config_t *c, const char *text, size_t len, char *err, size_t errcap)
{
    char line[SB_CFG_LINE_MAX];
    char sec[16] = "";
    size_t pos = 0;
    int lineno = 0;

    if (err && errcap)
        err[0] = '\0';
    if (len > SB_CFG_FILE_MAX) {
        seterr(err, errcap, 0, "configuration file is too large");
        return -1;
    }
    while (pos < len) {
        size_t e = pos, n;
        char *s, *eq;

        while (e < len && text[e] != '\n')
            e++;
        n = e - pos;
        lineno++;
        if (n >= sizeof line) {
            seterr(err, errcap, lineno, "line too long");
            return -1;
        }
        memcpy(line, text + pos, n);
        line[n] = '\0';
        pos = e + 1;
        if (memchr(line, '\0', n) != NULL || strlen(line) != n) {
            seterr(err, errcap, lineno, "NUL byte in line");
            return -1;
        }
        s = trim(line);
        if (!s[0] || s[0] == '#')
            continue;
        if (s[0] == '[') {
            size_t sl = strlen(s);
            if (s[sl - 1] != ']') {
                seterr(err, errcap, lineno, "malformed section header");
                return -1;
            }
            s[sl - 1] = '\0';
            s = trim(s + 1);
            if (strcmp(s, "bridge") && strcmp(s, "export") && strcmp(s, "mqtt") &&
                strcmp(s, "inbound") && strcmp(s, "qpp")) {
                seterr(err, errcap, lineno, "unknown section [%.32s]", s);
                return -1;
            }
            strcpy(sec, s);
            continue;
        }
        eq = strchr(s, '=');
        if (!eq) {
            seterr(err, errcap, lineno, "expected 'key = value'");
            return -1;
        }
        *eq = '\0';
        {
            char *key = trim(s), *val = trim(eq + 1);
            if (!sec[0]) {
                seterr(err, errcap, lineno, "key outside of a section");
                return -1;
            }
            if (!key[0]) {
                seterr(err, errcap, lineno, "empty key");
                return -1;
            }
            if (set_key(c, sec, key, val, lineno, err, errcap) != 0)
                return -1;
        }
    }
    return cross_check(c, err, errcap);
}

int sb_cfg_load(sb_config_t *c, const char *file, char *err, size_t errcap)
{
    FILE *f = fopen(file, "rb");
    char *buf;
    size_t n;
    int rc;

    if (!f) {
        seterr(err, errcap, 0, "cannot open %s: %s", file, strerror(errno));
        return -1;
    }
    buf = malloc(SB_CFG_FILE_MAX + 2);
    if (!buf) {
        fclose(f);
        seterr(err, errcap, 0, "out of memory");
        return -1;
    }
    n = fread(buf, 1, SB_CFG_FILE_MAX + 1, f);
    fclose(f);
    rc = sb_cfg_parse(c, buf, n, err, errcap);
    free(buf);
    return rc;
}

int sb_cfg_finish(sb_config_t *c, int dry_run, char *err, size_t errcap)
{
    if (!(c->seen & K_LABEL) && !label_ok(c->label))
        snprintf(c->label, sizeof c->label, "stele");
    if (!(c->seen & K_CLIENT))
        snprintf(c->client_id, sizeof c->client_id, "stele-%.*s", SB_CLIENT_ID_MAX - 6,
                 c->label);
    if (!(c->seen & K_PREFIX))
        snprintf(c->prefix, sizeof c->prefix, "stele/%s", c->label);
    if (c->password_file[0] && !c->username[0]) {
        seterr(err, errcap, 0, "password_file needs a username");
        return -1;
    }
    if (c->mqtt_enabled && !dry_run && !c->broker[0]) {
        seterr(err, errcap, 0, "[mqtt] broker is required when MQTT is enabled");
        return -1;
    }
    if (c->qpp_enabled) {
        size_t ml = strlen(c->qpp_mount), rl = strlen(c->qpp_root);

        while (rl > 1 && c->qpp_root[rl - 1] == '/')
            c->qpp_root[--rl] = '\0';
        while (ml > 1 && c->qpp_mount[ml - 1] == '/')
            c->qpp_mount[--ml] = '\0';
        if (strncmp(c->qpp_root, c->qpp_mount, ml) != 0 ||
            (c->qpp_root[ml] != '\0' && c->qpp_root[ml] != '/')) {
            seterr(err, errcap, 0, "[qpp] root must be the QPP mount or a path below it");
            return -1;
        }
        if (strpbrk(c->qpp_root + ml, ".?") != NULL) {
            seterr(err, errcap, 0, "[qpp] root must not contain '.' or '?' below the mount (QPP refuses them)");
            return -1;
        }
    }
    return 0;
}

int sb_cfg_read_password(const sb_config_t *c, char *out, size_t cap, size_t *len, char *err,
                         size_t errcap)
{
    struct stat st;
    int fd;
    ssize_t n;

    *len = 0;
    if (!c->password_file[0])
        return 0;
    fd = open(c->password_file, O_RDONLY | O_NOFOLLOW);
    if (fd < 0) {
        seterr(err, errcap, 0, "cannot open password file: %s", strerror(errno));
        return -1;
    }
    if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode)) {
        close(fd);
        seterr(err, errcap, 0, "password file is not a regular file");
        return -1;
    }
    if ((st.st_mode & 0777) != 0600 || st.st_uid != geteuid()) {
        close(fd);
        seterr(err, errcap, 0, "password file must have mode 0600 and be owned by the bridge user");
        return -1;
    }
    if (st.st_size > 1024 || (size_t)st.st_size >= cap) {
        close(fd);
        seterr(err, errcap, 0, "password file is too large");
        return -1;
    }
    n = read(fd, out, cap - 1);
    close(fd);
    if (n < 0) {
        seterr(err, errcap, 0, "cannot read password file");
        return -1;
    }
    if (n > 0 && out[n - 1] == '\n')
        n--;
    if (n > 0 && out[n - 1] == '\r')
        n--;
    out[n] = '\0';
    *len = (size_t)n;
    return 0;
}
