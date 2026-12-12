/* SPDX-License-Identifier: Apache-2.0 */
#define _POSIX_C_SOURCE 200809L
#include "qpp.h"

#include <errno.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "stele/attr.h"
#include "stele/limits.h"
#include "stele/util.h"

#define QPLEN SB_CFG_PATH_MAX
#define Q_BUCKETS 1024
#define Q_WBUF (160u * 1024u)
#define Q_MAX_DIRS 1024
#define Q_WRITES_PER_STEP 64
#define Q_OBJS_PER_STEP 16
#define Q_BLOCKS_PER_STEP 256
#define Q_WAIT_RETRY_MS 5000u          /* QPP absent: look again (design 3.3) */
#define Q_ALIVE_MS 2000u               /* QPP present: make sure it is still there */

enum { W_NONE = 0, W_DELTA, W_FULL };

typedef struct qobj qobj_t;

typedef struct qattr {
    char *name, *val;
    size_t vlen;
    int type;
    int bad;                           /* QPP will not take this name; counted once */
    int dirty;                         /* on the write queue */
    int exists;                        /* the value file was written in this QPP session */
    int mapped;                        /* map event sent */
    int seen;                          /* resync bookkeeping */
    int fails, retyped;
    qobj_t *obj;
    struct qattr *next, *dnext;
} qattr_t;

struct qobj {
    char *path;                        /* absolute PPS path */
    int dir_ok;                        /* QPP directory exists in this session */
    int seen;
    qattr_t *attrs;
    struct qobj *hnext, *next, *prev;
};

typedef struct qdir {
    char path[QPLEN];
    void *h;
} qdir_t;

struct sb_qpp {
    const sb_config_t *cfg;
    sb_pps_t pps;
    sb_qpp_io_t io;
    sb_event_fn on_event;
    void *event_user;
    sb_log_fn log;
    void *log_user;
    uint64_t now;

    int up, pps_ok, resync_req, root_seen;
    uint64_t next_check, next_alive, pps_retry, next_rescan;
    uint64_t written, rejected, type_conflicts, stale, resyncs;
    char last_error[160];

    qdir_t *dirs;
    size_t ndirs, rr;

    qobj_t *buckets[Q_BUCKETS];
    qobj_t *objs;
    size_t nattrs;
    qattr_t *dq_head, *dq_tail;

    char *wbuf;
    size_t wlen;
    char wdir[QPLEN], cur_path[QPLEN], full_path[QPLEN];
    int wmode;

    char **rs_paths;
    size_t rs_n, rs_i;
    int rs_active;

    uint64_t last_br, last_sum;
    const char *last_state;
};

/* ---- helpers --------------------------------------------------------------- */

static void qlog(sb_qpp_t *q, int level, const char *fmt, ...) __attribute__((format(printf, 3, 4)));

static void qlog(sb_qpp_t *q, int level, const char *fmt, ...)
{
    char msg[512];
    va_list ap;

    if (!q->log)
        return;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof msg, fmt, ap);
    va_end(ap);
    q->log(q->log_user, level, msg);
}

static void set_err(sb_qpp_t *q, const char *fmt, ...) __attribute__((format(printf, 2, 3)));

static void set_err(sb_qpp_t *q, const char *fmt, ...)
{
    va_list ap;

    va_start(ap, fmt);
    vsnprintf(q->last_error, sizeof q->last_error, fmt, ap);
    va_end(ap);
}

static uint64_t fnv(const char *s)
{
    uint64_t h = 1469598103934665603ull;

    for (; *s; s++) {
        h ^= (unsigned char)*s;
        h *= 1099511628211ull;
    }
    return h;
}

static const char *state_name(const sb_qpp_t *q)
{
    if (!q->up)
        return "waiting";
    return q->pps_ok ? "connected" : "pps_lost";
}

static uint64_t counter_sum(const sb_qpp_t *q)
{
    return q->written + q->rejected + q->type_conflicts + q->stale + q->resyncs;
}

static void emit_br(sb_qpp_t *q)
{
    sb_event_t ev;

    q->last_br = q->now;
    q->last_state = state_name(q);
    q->last_sum = counter_sum(q);
    if (!q->on_event)
        return;
    memset(&ev, 0, sizeof ev);
    ev.kind = SB_EV_BR;
    ev.t_ms = q->now;
    ev.link = "qpp";
    ev.state = q->last_state;
    ev.root = q->cfg->qpp_root;
    ev.published = q->written;
    ev.rejected = q->rejected;
    ev.type_conflicts = q->type_conflicts;
    ev.stale = q->stale;
    ev.last_error = q->last_error[0] ? q->last_error : NULL;
    q->on_event(q->event_user, &ev);
}

/* ---- types and names ---------------------------------------------------------- */

const char *sb_qpp_type_name(sb_qpp_type_t t)
{
    switch (t) {
    case SB_QT_DOUBLE:
        return "double";
    case SB_QT_BOOL:
        return "boolean";      /* the README says "bool", the source accepts "boolean" only */
    case SB_QT_STRING:
        return "string";
    default:
        return NULL;
    }
}

static int is_number(const char *s, size_t n)
{
    char buf[64], *end = NULL;
    size_t i = 0, digits = 0;
    double d;

    if (n == 0 || n >= sizeof buf)
        return 0;
    if (s[i] == '-' || s[i] == '+')
        i++;
    while (i < n && s[i] >= '0' && s[i] <= '9')
        i++, digits++;
    if (i < n && s[i] == '.') {
        i++;
        while (i < n && s[i] >= '0' && s[i] <= '9')
            i++, digits++;
    }
    if (!digits)
        return 0;
    if (i < n && (s[i] == 'e' || s[i] == 'E')) {
        size_t ed = 0;

        i++;
        if (i < n && (s[i] == '-' || s[i] == '+'))
            i++;
        while (i < n && s[i] >= '0' && s[i] <= '9')
            i++, ed++;
        if (!ed)
            return 0;
    }
    if (i != n)
        return 0;
    memcpy(buf, s, n);
    buf[n] = '\0';
    errno = 0;
    d = strtod(buf, &end);
    return errno == 0 && end == buf + n && isfinite(d);
}

static int is_bool(const char *s, size_t n)
{
    return (n == 4 && memcmp(s, "true", 4) == 0) || (n == 5 && memcmp(s, "false", 5) == 0);
}

int sb_qpp_fits(sb_qpp_type_t t, const char *val, size_t n)
{
    switch (t) {
    case SB_QT_DOUBLE:
        return is_number(val, n);
    case SB_QT_BOOL:
        return is_bool(val, n);
    case SB_QT_STRING:
        return 1;
    default:
        return 0;
    }
}

sb_qpp_type_t sb_qpp_pick_type(const char *enc, const char *val, size_t n)
{
    if (strcmp(enc, "n") == 0 && is_number(val, n))
        return SB_QT_DOUBLE;
    if (strcmp(enc, "b") == 0 && is_bool(val, n))
        return SB_QT_BOOL;
    return SB_QT_STRING;
}

static int name_ok(const char *s, size_t n, int allow_slash)
{
    if (n == 0)
        return 0;
    for (size_t i = 0; i < n; i++)
        if (s[i] == '.' || s[i] == '?' || (!allow_slash && s[i] == '/'))
            return 0;
    return 1;
}

int sb_qpp_map_path(const sb_config_t *cfg, const char *objpath, const char *attr, char *out,
                    size_t cap)
{
    size_t ml = strlen(cfg->mount);
    const char *rel;
    int n;

    if (strncmp(objpath, cfg->mount, ml) != 0 || objpath[ml] != '/')
        return EINVAL;
    rel = objpath + ml + 1;
    if (!name_ok(rel, strlen(rel), 1) || !name_ok(attr, strlen(attr), 0))
        return EINVAL;
    n = snprintf(out, cap, "%s/%s/%s", cfg->qpp_root, rel, attr);
    return n < 0 || (size_t)n >= cap ? ENAMETOOLONG : 0;
}

/* ---- object and attribute table --------------------------------------------------- */

static qobj_t *obj_find(sb_qpp_t *q, const char *path)
{
    for (qobj_t *o = q->buckets[fnv(path) % Q_BUCKETS]; o; o = o->hnext)
        if (strcmp(o->path, path) == 0)
            return o;
    return NULL;
}

static qobj_t *obj_get(sb_qpp_t *q, const char *path)
{
    qobj_t *o = obj_find(q, path);
    uint64_t h = fnv(path) % Q_BUCKETS;

    if (o)
        return o;
    o = stele_calloc(sizeof *o);
    if (!o)
        return NULL;
    o->path = stele_strndup(path, strlen(path));
    if (!o->path) {
        stele_free(o);
        return NULL;
    }
    o->hnext = q->buckets[h];
    q->buckets[h] = o;
    o->next = q->objs;
    if (q->objs)
        q->objs->prev = o;
    q->objs = o;
    return o;
}

static void obj_free(sb_qpp_t *q, qobj_t *o)
{
    qobj_t **pp = &q->buckets[fnv(o->path) % Q_BUCKETS];

    while (*pp != o)
        pp = &(*pp)->hnext;
    *pp = o->hnext;
    if (o->prev)
        o->prev->next = o->next;
    else
        q->objs = o->next;
    if (o->next)
        o->next->prev = o->prev;
    stele_free(o->path);
    stele_free(o);
}

static qattr_t *attr_find(const qobj_t *o, const char *name)
{
    for (qattr_t *a = o->attrs; a; a = a->next)
        if (strcmp(a->name, name) == 0)
            return a;
    return NULL;
}

static void dq_remove(sb_qpp_t *q, qattr_t *a)
{
    qattr_t *prev = NULL;

    if (!a->dirty)
        return;
    for (qattr_t *p = q->dq_head; p; prev = p, p = p->dnext)
        if (p == a) {
            if (prev)
                prev->dnext = a->dnext;
            else
                q->dq_head = a->dnext;
            if (q->dq_tail == a)
                q->dq_tail = prev;
            break;
        }
    a->dirty = 0;
    a->dnext = NULL;
}

static void dq_push(sb_qpp_t *q, qattr_t *a)
{
    if (a->dirty)
        return;                        /* the queued write will carry the newest value */
    a->dirty = 1;
    a->dnext = NULL;
    if (q->dq_tail)
        q->dq_tail->dnext = a;
    else
        q->dq_head = a;
    q->dq_tail = a;
}

/* ---- QPP side ------------------------------------------------------------------------ */

static int qdir_of(const sb_qpp_t *q, const qobj_t *o, char *out, size_t cap)
{
    size_t ml = strlen(q->cfg->mount);
    int n;

    if (strncmp(o->path, q->cfg->mount, ml) != 0 || o->path[ml] != '/')
        return EINVAL;
    n = snprintf(out, cap, "%s/%s", q->cfg->qpp_root, o->path + ml + 1);
    return n < 0 || (size_t)n >= cap ? ENAMETOOLONG : 0;
}

/* Creates every directory level below the QPP mount. mkdir -p cannot be used: QPP
 * answers EINVAL when asked to create its own mount point. */
static int ensure_dirs(sb_qpp_t *q, const char *dir)
{
    char path[QPLEN];
    size_t len = strlen(dir), i = strlen(q->cfg->qpp_mount);

    if (len >= sizeof path)
        return ENAMETOOLONG;
    while (i < len) {
        int rc;

        i++;                           /* skip the '/' */
        while (i < len && dir[i] != '/')
            i++;
        memcpy(path, dir, i);
        path[i] = '\0';
        rc = q->io.ops->mkdir(q->io.ctx, path);
        if (rc && rc != EEXIST)
            return rc;
    }
    return 0;
}

static void close_dirs(sb_qpp_t *q)
{
    while (q->ndirs) {
        q->ndirs--;
        if (q->dirs[q->ndirs].h)
            q->pps.ops->close(q->pps.ctx, q->dirs[q->ndirs].h);
    }
}

static void abort_work(sb_qpp_t *q)
{
    q->wlen = 0;
    q->wmode = W_NONE;
    q->cur_path[0] = '\0';
    q->rs_active = 0;
    for (size_t i = 0; i < q->rs_n; i++)
        stele_free(q->rs_paths[i]);
    stele_free(q->rs_paths);
    q->rs_paths = NULL;
    q->rs_n = q->rs_i = 0;
}

/* QPP went away (a restarted QPP is empty): forget what was written, drop the PPS
 * handles, and start again with a resync when it is back. */
static void go_down(sb_qpp_t *q)
{
    q->up = 0;
    q->root_seen = 0;
    q->next_check = q->now + Q_WAIT_RETRY_MS;
    q->pps_ok = 0;
    close_dirs(q);
    abort_work(q);
    for (qobj_t *o = q->objs; o; o = o->next) {
        o->dir_ok = 0;
        for (qattr_t *a = o->attrs; a; a = a->next) {
            a->exists = 0;
            a->dirty = 0;
            a->dnext = NULL;
            a->fails = 0;
        }
    }
    q->dq_head = q->dq_tail = NULL;
    set_err(q, "QPP not available at %s", q->cfg->qpp_mount);
    qlog(q, 0, "QPP at %s is gone; waiting", q->cfg->qpp_mount);
}

static void emit_map(sb_qpp_t *q, const qobj_t *o, const qattr_t *a, const char *qpath)
{
    sb_event_t ev;

    if (!q->on_event)
        return;
    memset(&ev, 0, sizeof ev);
    ev.kind = SB_EV_MAP;
    ev.t_ms = q->now;
    ev.path = o->path;
    ev.attr = a->name;
    ev.topic = qpath;
    ev.qpp_type = sb_qpp_type_name((sb_qpp_type_t)a->type);
    q->on_event(q->event_user, &ev);
}

static void drop_value(sb_qpp_t *q, qattr_t *a, const char *why, int rc)
{
    q->rejected++;
    a->fails = 0;
    set_err(q, "%s: %s", why, strerror(rc));
}

/* Writes the queued value of one attribute. */
static void flush_one(sb_qpp_t *q, qattr_t *a)
{
    qobj_t *o = a->obj;
    char dir[QPLEN], path[QPLEN];
    int rc;

    if (qdir_of(q, o, dir, sizeof dir) || sb_qpp_map_path(q->cfg, o->path, a->name, path, sizeof path)) {
        drop_value(q, a, "path too long", ENAMETOOLONG);
        return;
    }
    rc = o->dir_ok ? 0 : ensure_dirs(q, dir);
    if (rc == 0) {
        o->dir_ok = 1;
        rc = q->io.ops->put(q->io.ctx, path, sb_qpp_type_name((sb_qpp_type_t)a->type), a->val,
                            a->vlen);
    }
    if (rc == 0) {
        q->root_seen = 1;
        q->written++;
        a->exists = 1;
        a->fails = 0;
        if (!a->mapped) {
            a->mapped = 1;
            emit_map(q, o, a, path);
        }
        return;
    }
    if (q->io.ops->mount_up(q->io.ctx, q->cfg->qpp_mount) != 0) {
        go_down(q);
        return;
    }
    if (rc == ENOENT && ++a->fails < 2) {
        o->dir_ok = 0;                 /* someone removed the directory: create it again */
        dq_push(q, a);
        return;
    }
    if (rc == EINVAL && !a->retyped) {
        /* An older file of the same name has another datatype. The mirror root belongs to
         * the bridge, so replace it once. */
        a->retyped = 1;
        q->io.ops->remove_file(q->io.ctx, path);
        dq_push(q, a);
        return;
    }
    if (rc == EINVAL) {
        a->bad = 1;
        if (!a->exists)
            qlog(q, 0, "QPP rejected %s", path);
    }
    drop_value(q, a, rc == EBADMSG ? "QPP refused a value" : "QPP write failed", rc);
}

static void del_attr(sb_qpp_t *q, qobj_t *o, qattr_t **pp)
{
    qattr_t *a = *pp;

    dq_remove(q, a);
    if (a->exists) {
        char path[QPLEN];
        int rc = sb_qpp_map_path(q->cfg, o->path, a->name, path, sizeof path);

        if (rc == 0)
            rc = q->io.ops->remove_file(q->io.ctx, path);
        if (rc && rc != ENOENT) {
            q->stale++;
            set_err(q, "QPP unlink failed, value left: %s", strerror(rc));
        }
    }
    *pp = a->next;
    q->nattrs--;
    stele_free(a->name);
    stele_free(a->val);
    stele_free(a);
}

/* Removes the value files of an object, and its directory when remove is set. */
static void clear_obj(sb_qpp_t *q, qobj_t *o, int remove)
{
    while (o->attrs)
        del_attr(q, o, &o->attrs);
    if (remove) {
        char dir[QPLEN];

        if (o->dir_ok && qdir_of(q, o, dir, sizeof dir) == 0) {
            int rc = q->io.ops->remove_dir(q->io.ctx, dir);

            if (rc && rc != ENOENT) {
                q->stale++;
                set_err(q, "QPP rmdir failed, directory left: %s", strerror(rc));
            }
        }
        obj_free(q, o);
    }
}

static void set_attr(sb_qpp_t *q, const char *objpath, const stele_line_t *l, int full)
{
    char name[STELE_NAME_MAX + 1], enc[STELE_ENC_MAX + 1], probe[QPLEN];
    qobj_t *o;
    qattr_t *a;
    char *copy;

    if (l->enc_len > STELE_ENC_MAX)
        return;
    memcpy(name, l->name, l->name_len);
    name[l->name_len] = '\0';
    memcpy(enc, l->enc, l->enc_len);
    enc[l->enc_len] = '\0';
    o = obj_get(q, objpath);
    if (!o)
        return;
    a = attr_find(o, name);
    if (!a) {
        if (q->nattrs >= SB_MAX_ATTRS) {
            q->rejected++;
            set_err(q, "mirrored attribute limit reached");
            return;
        }
        a = stele_calloc(sizeof *a);
        if (a)
            a->name = stele_strndup(name, strlen(name));
        if (!a || !a->name) {
            stele_free(a);
            return;
        }
        a->obj = o;
        a->type = sb_qpp_pick_type(enc, l->val, l->val_len);
        a->next = o->attrs;
        o->attrs = a;
        q->nattrs++;
        if (sb_qpp_map_path(q->cfg, objpath, name, probe, sizeof probe) != 0) {
            a->bad = 1;
            q->rejected++;
            set_err(q, "QPP does not accept the name %.100s/%.100s", objpath, name);
            qlog(q, 0, "not mirrored, name not accepted by QPP: %s %s", objpath, name);
        }
    } else if (!a->bad && !sb_qpp_fits((sb_qpp_type_t)a->type, l->val, l->val_len)) {
        q->type_conflicts++;
        if (full)
            a->seen = 1;
        return;
    }
    if (full)
        a->seen = 1;
    if (a->bad)
        return;
    if (full && a->exists && !a->dirty && a->vlen == l->val_len &&
        memcmp(a->val, l->val, l->val_len) == 0)
        return;                        /* a resync does not rewrite what QPP already holds */
    copy = stele_strndup(l->val, l->val_len);
    if (!copy)
        return;
    stele_free(a->val);
    a->val = copy;
    a->vlen = l->val_len;
    dq_push(q, a);
}

static void finish_full(sb_qpp_t *q, const char *path)
{
    qobj_t *o = obj_find(q, path);

    if (!o)
        return;
    for (qattr_t **pp = &o->attrs; *pp;) {
        if ((*pp)->seen)
            pp = &(*pp)->next;
        else
            del_attr(q, o, pp);
    }
}

/* ---- PPS text ------------------------------------------------------------------------------ */

static int join_path(char *out, size_t cap, const char *dir, const char *name, size_t nlen)
{
    int n = snprintf(out, cap, "%s/%.*s", dir, (int)nlen, name);

    return n < 0 || (size_t)n >= cap ? -1 : 0;
}

static void handle_line(sb_qpp_t *q, const char *line, size_t len)
{
    char path[QPLEN];
    stele_line_t l;
    qobj_t *o;

    if (line[0] == '|') {
        if (q->wmode == W_DELTA)
            q->resync_req = 1;         /* steled dropped deltas this reader missed */
        return;
    }
    if (len > 2 && line[1] == '@' && (line[0] == '+' || line[0] == '-' || line[0] == '#')) {
        if (len - 2 > STELE_NAME_MAX || !stele_name_valid_obj(line + 2, len - 2) ||
            join_path(path, sizeof path, q->wdir, line + 2, len - 2) != 0 || q->wmode != W_DELTA)
            return;
        if (!sb_export_covers_obj(q->cfg, path)) {
            q->cur_path[0] = '\0';
            return;
        }
        if (line[0] == '-') {
            if ((o = obj_find(q, path)) != NULL)
                clear_obj(q, o, 1);
            return;
        }
        snprintf(q->cur_path, sizeof q->cur_path, "%s", path);
        if (line[0] == '#' && (o = obj_find(q, path)) != NULL)
            clear_obj(q, o, 0);
        return;
    }
    if (stele_line_parse(line, len, NULL, &l) != 0)
        return;
    switch (l.kind) {
    case STELE_LINE_OBJ:
        q->cur_path[0] = '\0';
        if (!stele_name_valid_obj(l.name, l.name_len) ||
            join_path(q->cur_path, sizeof q->cur_path, q->wdir, l.name, l.name_len) != 0) {
            q->cur_path[0] = '\0';
            return;
        }
        if (!sb_export_covers_obj(q->cfg, q->cur_path)) {
            q->cur_path[0] = '\0';
            return;
        }
        if (q->wmode == W_FULL && (o = obj_find(q, q->cur_path)) != NULL)
            for (qattr_t *a = o->attrs; a; a = a->next)
                a->seen = 0;
        return;
    case STELE_LINE_ATTR:
        if (q->cur_path[0])
            set_attr(q, q->cur_path, &l, q->wmode == W_FULL);
        return;
    case STELE_LINE_DEL: {
        char name[STELE_NAME_MAX + 1];

        if (!q->cur_path[0] || !(o = obj_find(q, q->cur_path)))
            return;
        memcpy(name, l.name, l.name_len);
        name[l.name_len] = '\0';
        for (qattr_t **pp = &o->attrs; *pp; pp = &(*pp)->next)
            if (strcmp((*pp)->name, name) == 0) {
                del_attr(q, o, pp);
                break;
            }
        return;
    }
    default:
        return;
    }
}

static void process(sb_qpp_t *q, int mode)
{
    size_t pos = 0;

    q->wmode = mode;
    q->cur_path[0] = '\0';
    while (pos < q->wlen) {
        const char *line = q->wbuf + pos;
        const char *nl = memchr(line, '\n', q->wlen - pos);
        size_t ll = nl ? (size_t)(nl - line) : q->wlen - pos;

        if (ll > 0)
            handle_line(q, line, ll);
        pos += ll + (nl ? 1 : 0);
    }
    if (mode == W_FULL) {
        qobj_t *o = obj_find(q, q->full_path);

        if (o)
            o->seen = 1;
        finish_full(q, q->full_path);
    }
    q->wlen = 0;
    q->wmode = W_NONE;
    q->cur_path[0] = '\0';
}

/* ---- PPS handles ------------------------------------------------------------------------------- */

typedef struct dirlist {
    char (*p)[QPLEN];
    int *root;
    size_t n;
} dirlist_t;

static void dirlist_add(dirlist_t *d, const char *path, int root)
{
    for (size_t i = 0; i < d->n; i++)
        if (strcmp(d->p[i], path) == 0) {
            d->root[i] |= root;
            return;
        }
    if (d->n >= Q_MAX_DIRS)
        return;
    snprintf(d->p[d->n], QPLEN, "%s", path);
    d->root[d->n++] = root;
}

typedef struct subs {
    char names[64][STELE_NAME_MAX + 1];
    size_t n;
} subs_t;

static void sub_cb(void *user, const char *name, int is_dir)
{
    subs_t *s = user;

    if (is_dir && s->n < 64)
        snprintf(s->names[s->n++], sizeof s->names[0], "%s", name);
}

static void walk_dirs(sb_qpp_t *q, dirlist_t *d, const char *dir, unsigned depth)
{
    subs_t *s;

    if (depth >= SB_PATH_DEPTH_MAX || d->n >= Q_MAX_DIRS)
        return;
    s = stele_calloc(sizeof *s);
    if (!s)
        return;
    if (q->pps.ops->list(q->pps.ctx, dir, sub_cb, s) == 0)
        for (size_t i = 0; i < s->n; i++) {
            char sub[QPLEN];

            if ((size_t)snprintf(sub, sizeof sub, "%s/%s", dir, s->names[i]) >= sizeof sub)
                continue;
            dirlist_add(d, sub, 0);
            walk_dirs(q, d, sub, depth + 1);
        }
    stele_free(s);
}

static int export_dir(const sb_qpp_t *q, const sb_path_spec_t *e, char *out, size_t cap)
{
    int n = e->rel[0] ? snprintf(out, cap, "%s/%s", q->cfg->mount, e->rel)
                      : snprintf(out, cap, "%s", q->cfg->mount);
    char *sl;

    if (n < 0 || (size_t)n >= cap)
        return -1;
    if (e->object && (sl = strrchr(out, '/')) != NULL)
        *(sl == out ? sl + 1 : sl) = '\0';
    return 0;
}

static void close_dir(sb_qpp_t *q, size_t i)
{
    if (q->dirs[i].h)
        q->pps.ops->close(q->pps.ctx, q->dirs[i].h);
    q->dirs[i] = q->dirs[--q->ndirs];
}

/* Opens ".all?delta" on every exported directory that has no handle yet and closes
 * handles of directories that are gone. Returns the errno of the first exported root
 * that could not be opened. */
static int sync_handles(sb_qpp_t *q)
{
    dirlist_t want;
    int err = 0;
    char *keep;

    want.p = stele_alloc(sizeof(char[QPLEN]) * Q_MAX_DIRS);
    want.root = stele_alloc(sizeof(int) * Q_MAX_DIRS);
    keep = stele_calloc(Q_MAX_DIRS);
    want.n = 0;
    if (!want.p || !want.root || !keep) {
        stele_free(want.p);
        stele_free(want.root);
        stele_free(keep);
        return ENOMEM;
    }
    for (size_t i = 0; i < q->cfg->nexports; i++) {
        char dir[QPLEN];

        if (export_dir(q, &q->cfg->exports[i], dir, sizeof dir) != 0)
            continue;
        dirlist_add(&want, dir, 1);
        if (q->cfg->exports[i].subtree && !q->cfg->exports[i].object)
            walk_dirs(q, &want, dir, 0);
    }
    for (size_t k = 0; k < want.n; k++) {
        size_t i;
        char all[QPLEN + 8];
        void *h = NULL;
        int rc;

        for (i = 0; i < q->ndirs; i++)
            if (strcmp(q->dirs[i].path, want.p[k]) == 0)
                break;
        if (i < q->ndirs) {
            keep[i] = 1;
            continue;
        }
        snprintf(all, sizeof all, "%s/.all", want.p[k]);
        rc = q->pps.ops->open(q->pps.ctx, all, "delta", &h);
        if (rc) {
            if (want.root[k] && !err)
                err = rc;
            continue;
        }
        if (q->ndirs >= Q_MAX_DIRS) {
            q->pps.ops->close(q->pps.ctx, h);
            continue;
        }
        snprintf(q->dirs[q->ndirs].path, QPLEN, "%s", want.p[k]);
        q->dirs[q->ndirs].h = h;
        keep[q->ndirs++] = 1;
    }
    for (size_t i = q->ndirs; i-- > 0;)
        if (!keep[i])
            close_dir(q, i);
    stele_free(want.p);
    stele_free(want.root);
    stele_free(keep);
    return err;
}

static void pps_fail(sb_qpp_t *q, int err, const char *what)
{
    qlog(q, 0, "QPP mirror: PPS %s failed: %s", what, strerror(err));
    close_dirs(q);
    abort_work(q);
    q->pps_ok = 0;
    q->pps_retry = q->now + SB_PPS_RETRY_MS;
    set_err(q, "pps: %s: %s", what, strerror(err));
}

/* Reads and throws away what is queued; the resync that follows reads the full state. */
static void drain_silent(sb_qpp_t *q)
{
    for (size_t i = 0; i < q->ndirs; i++)
        for (int guard = 0; guard < 1000 && q->pps_ok; guard++) {
            size_t n = 0;
            int rc;

            if (!q->pps.ops->ready(q->pps.ctx, q->dirs[i].h))
                break;
            rc = q->pps.ops->read(q->pps.ctx, q->dirs[i].h, q->wbuf, Q_WBUF, &n);
            if (rc == ENOENT) {
                close_dir(q, i);
                i--;
                break;
            }
            if (rc) {
                pps_fail(q, rc, "read");
                return;
            }
            if (n == 0)
                break;
        }
}

/* ---- resync ---------------------------------------------------------------------------------------- */

typedef struct obj_acc {
    char (*p)[QPLEN];
    size_t n, cap;
    const char *dir;
    const sb_config_t *cfg;
} obj_acc_t;

static void obj_cb(void *user, const char *name, int is_dir)
{
    obj_acc_t *a = user;
    char path[QPLEN];

    if (is_dir || a->n >= a->cap || !stele_name_valid_obj(name, strlen(name)))
        return;
    if (snprintf(path, sizeof path, "%s/%s", a->dir, name) >= (int)sizeof path ||
        !sb_export_covers_obj(a->cfg, path))
        return;
    snprintf(a->p[a->n++], QPLEN, "%s", path);
}

static void begin_resync(sb_qpp_t *q)
{
    obj_acc_t acc;
    int rc;

    q->resync_req = 0;
    rc = sync_handles(q);
    if (rc) {
        pps_fail(q, rc, "open");
        q->resync_req = 1;
        return;
    }
    drain_silent(q);
    if (!q->pps_ok) {
        q->resync_req = 1;
        return;
    }
    acc.cap = 4096 + 256;
    acc.n = 0;
    acc.cfg = q->cfg;
    acc.p = stele_alloc(sizeof(char[QPLEN]) * acc.cap);
    if (!acc.p) {
        q->resync_req = 1;
        return;
    }
    for (qobj_t *o = q->objs; o; o = o->next)
        o->seen = 0;
    for (size_t i = 0; i < q->ndirs; i++) {
        acc.dir = q->dirs[i].path;
        rc = q->pps.ops->list(q->pps.ctx, q->dirs[i].path, obj_cb, &acc);
        if (rc && rc != ENOENT) {
            stele_free(acc.p);
            pps_fail(q, rc, "list");
            q->resync_req = 1;
            return;
        }
    }
    q->rs_paths = stele_alloc(sizeof(char *) * (acc.n + 1));
    if (!q->rs_paths) {
        stele_free(acc.p);
        q->resync_req = 1;
        return;
    }
    q->rs_n = 0;
    for (size_t i = 0; i < acc.n; i++) {
        qobj_t *o = obj_find(q, acc.p[i]);

        if (o)
            o->seen = 1;
        q->rs_paths[q->rs_n] = stele_strndup(acc.p[i], strlen(acc.p[i]));
        if (q->rs_paths[q->rs_n])
            q->rs_n++;
    }
    stele_free(acc.p);
    q->rs_i = 0;
    q->rs_active = 1;
    q->resyncs++;
    qlog(q, 1, "QPP mirror: resync of %zu objects", q->rs_n);
}

static void rs_step(sb_qpp_t *q)
{
    for (unsigned done = 0; q->rs_i < q->rs_n && done < Q_OBJS_PER_STEP; done++) {
        char *path = q->rs_paths[q->rs_i++];
        void *h = NULL;
        size_t n = 0;
        const char *sl;
        int rc = q->pps.ops->open(q->pps.ctx, path, "", &h);

        if (rc == ENOENT) {
            qobj_t *o = obj_find(q, path);

            if (o)
                o->seen = 0;
            continue;
        }
        if (rc) {
            pps_fail(q, rc, "open");
            return;
        }
        rc = q->pps.ops->read(q->pps.ctx, h, q->wbuf, Q_WBUF, &n);
        q->pps.ops->close(q->pps.ctx, h);
        if (rc == EMSGSIZE) {
            q->rejected++;
            set_err(q, "object too large for the read buffer: %.100s", path);
            continue;
        }
        if (rc) {
            pps_fail(q, rc, "read");
            return;
        }
        sl = strrchr(path, '/');
        snprintf(q->wdir, sizeof q->wdir, "%.*s", (int)(sl - path), path);
        snprintf(q->full_path, sizeof q->full_path, "%s", path);
        q->wlen = n;
        process(q, W_FULL);
    }
    if (q->rs_i < q->rs_n)
        return;
    for (qobj_t *o = q->objs, *next; o; o = next) {
        next = o->next;
        if (!o->seen)
            clear_obj(q, o, 1);
    }
    abort_work(q);
}

/* ---- main step --------------------------------------------------------------------------------------- */

static int pump_pps(sb_qpp_t *q)
{
    for (size_t k = 0; k < q->ndirs; k++) {
        size_t i = (q->rr + k) % q->ndirs, n = 0;
        int rc;

        if (!q->pps.ops->ready(q->pps.ctx, q->dirs[i].h))
            continue;
        rc = q->pps.ops->read(q->pps.ctx, q->dirs[i].h, q->wbuf, Q_WBUF, &n);
        if (rc == ENOENT) {
            /* The directory or steled is gone. What happened in between is unknown,
             * so read everything again once the stream can be reopened. */
            close_dir(q, i);
            q->resync_req = 1;
            return 1;
        }
        if (rc) {
            pps_fail(q, rc, "read");
            return 1;
        }
        q->rr = i + 1;
        if (n == 0)
            continue;
        snprintf(q->wdir, sizeof q->wdir, "%s", q->dirs[i].path);
        q->wlen = n;
        process(q, W_DELTA);
        return 1;
    }
    return 0;
}

int sb_qpp_step(sb_qpp_t *q, uint64_t now_ms)
{
    int progress = 0;

    q->now = now_ms;
    if (!q->up) {
        if (now_ms >= q->next_check) {
            if (q->io.ops->mount_up(q->io.ctx, q->cfg->qpp_mount) == 0) {
                q->up = 1;
                q->next_alive = now_ms + Q_ALIVE_MS;
                q->resync_req = 1;
                q->pps_ok = 0;
                q->pps_retry = now_ms;
                q->last_error[0] = '\0';
                qlog(q, 1, "QPP mirror: QPP found at %s", q->cfg->qpp_mount);
                progress = 1;
            } else {
                q->next_check = now_ms + Q_WAIT_RETRY_MS;
            }
        }
    } else if (now_ms >= q->next_alive) {
        q->next_alive = now_ms + Q_ALIVE_MS;
        /* Once the mirror root exists, probe it instead of the mount: a QPP that was
         * stopped and started again within one probe interval is empty but still mounted. */
        if (q->io.ops->mount_up(q->io.ctx, q->root_seen ? q->cfg->qpp_root : q->cfg->qpp_mount) != 0) {
            go_down(q);
            progress = 1;
        }
    }
    if (q->up && !q->pps_ok && now_ms >= q->pps_retry) {
        int rc = sync_handles(q);

        if (rc) {
            close_dirs(q);
            q->pps_retry = now_ms + SB_PPS_RETRY_MS;
            set_err(q, "pps: open: %s", strerror(rc));
        } else {
            q->pps_ok = 1;
            q->next_rescan = now_ms + SB_RESCAN_MS;
            q->resync_req = 1;
            progress = 1;
        }
    }
    if (q->up && q->pps_ok) {
        if (q->rs_active) {
            rs_step(q);
            progress = 1;
        } else if (q->resync_req) {
            begin_resync(q);
            progress = 1;
        } else {
            /* take everything that is queued before writing, so a burst becomes one write */
            for (unsigned i = 0; i < Q_BLOCKS_PER_STEP && q->pps_ok && pump_pps(q); i++)
                progress = 1;
            if (q->pps_ok && now_ms >= q->next_rescan) {
                int rc;

                q->next_rescan = now_ms + SB_RESCAN_MS;
                rc = sync_handles(q);
                if (rc)
                    pps_fail(q, rc, "open");
            }
        }
    }
    for (unsigned w = 0; q->up && q->dq_head && w < Q_WRITES_PER_STEP; w++) {
        qattr_t *a = q->dq_head;

        q->dq_head = a->dnext;
        if (!q->dq_head)
            q->dq_tail = NULL;
        a->dirty = 0;
        a->dnext = NULL;
        flush_one(q, a);
        progress = 1;
    }
    if (!q->last_state || strcmp(state_name(q), q->last_state) != 0 ||
        (now_ms - q->last_br >= 1000u && counter_sum(q) != q->last_sum))
        emit_br(q);
    return progress;
}

int sb_qpp_wait_ms(const sb_qpp_t *q, uint64_t now_ms)
{
    uint64_t t = 0, best = 1000;

    if (!q->up)
        t = q->next_check;
    else if (!q->pps_ok)
        t = q->pps_retry;
    else
        t = q->next_alive;
    if (q->up && q->dq_head)
        t = now_ms;
    best = t > now_ms ? t - now_ms : 0;
    return best > 1000 ? 1000 : (int)best;
}

size_t sb_qpp_pps_fds(const sb_qpp_t *q, int *fds, size_t cap)
{
    size_t n = 0;

    for (size_t i = 0; q->up && i < q->ndirs && n < cap; i++) {
        int fd = q->pps.ops->fd(q->pps.ctx, q->dirs[i].h);

        if (fd >= 0)
            fds[n++] = fd;
    }
    return n;
}

void sb_qpp_stats(const sb_qpp_t *q, sb_qpp_stats_t *s)
{
    memset(s, 0, sizeof *s);
    s->state = state_name(q);
    s->written = q->written;
    s->rejected = q->rejected;
    s->type_conflicts = q->type_conflicts;
    s->stale = q->stale;
    s->resyncs = q->resyncs;
    s->attrs = q->nattrs;
    s->last_error = q->last_error;
}

sb_qpp_t *sb_qpp_new(const sb_config_t *cfg, sb_pps_t pps, sb_qpp_io_t io, sb_event_fn on_event,
                     void *event_user, sb_log_fn log, void *log_user)
{
    sb_qpp_t *q = stele_calloc(sizeof *q);

    if (!q)
        return NULL;
    q->cfg = cfg;
    q->pps = pps;
    q->io = io;
    q->on_event = on_event;
    q->event_user = event_user;
    q->log = log;
    q->log_user = log_user;
    q->wbuf = stele_alloc(Q_WBUF);
    q->dirs = stele_calloc(sizeof(qdir_t) * Q_MAX_DIRS);
    if (!q->wbuf || !q->dirs) {
        sb_qpp_free(q);
        return NULL;
    }
    return q;
}

void sb_qpp_free(sb_qpp_t *q)
{
    if (!q)
        return;
    if (q->dirs)
        close_dirs(q);
    abort_work(q);
    while (q->objs) {
        qobj_t *o = q->objs;

        while (o->attrs) {
            qattr_t *a = o->attrs;

            o->attrs = a->next;
            stele_free(a->name);
            stele_free(a->val);
            stele_free(a);
        }
        obj_free(q, o);
    }
    stele_free(q->dirs);
    stele_free(q->wbuf);
    stele_free(q);
}
