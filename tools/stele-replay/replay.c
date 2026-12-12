/* SPDX-License-Identifier: Apache-2.0 */
#define _POSIX_C_SOURCE 200809L
#include "replay.h"

#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/stat.h>

#include "stele/attr.h"
#include "stele/delta.h"
#include "stele/util.h"

uint64_t srec_mono_ns(void)
{
    struct timespec ts;

    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}

uint64_t srec_real_ns(void)
{
    struct timespec ts;

    clock_gettime(CLOCK_REALTIME, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}

static uint64_t mono_of(const srec_replay_opts_t *o)
{
    return o->mono_ns ? o->mono_ns(o->mono_ctx) : srec_mono_ns();
}

static int sleep_of(const srec_replay_opts_t *o, uint64_t abs_ns)
{
    struct timespec ts;

    if (o->sleep_until)
        return o->sleep_until(o->sleep_ctx, abs_ns);
    ts.tv_sec = (time_t)(abs_ns / 1000000000ull);
    ts.tv_nsec = (long)(abs_ns % 1000000000ull);
    for (;;) {
        if (clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &ts, NULL) == 0)
            return 0;
    }
}

/* ---- in-process tree target --------------------------------------------- */

typedef struct tree_target {
    stele_tree_t *t;
    char mount[256];
} tree_target_t;

static const char *rel_of(tree_target_t *tt, const char *path)
{
    size_t ml = strlen(tt->mount);

    if (strncmp(path, tt->mount, ml) != 0 || (path[ml] != '/' && path[ml] != '\0'))
        return NULL;
    return path + ml + (path[ml] == '/' ? 1 : 0);
}

/* Create every missing parent directory: the in-process tree starts empty,
 * while a real /pps mount already holds the directories a recording was made
 * in (docs/DECISIONS.md). */
static int tt_parents(tree_target_t *tt, const char *rel)
{
    char buf[1100];
    stele_node_t *out;

    if (strlen(rel) >= sizeof buf)
        return ENAMETOOLONG;
    strcpy(buf, rel);
    for (char *p = buf; *p; p++) {
        if (*p != '/')
            continue;
        *p = '\0';
        if (buf[0]) {
            int rc = stele_tree_mkdir(tt->t, buf, 0755, 0, 0, NULL, &out);
            if (rc && rc != EEXIST)
                return rc;
            if (!rc)
                stele_node_release(tt->t, out);
        }
        *p = '/';
    }
    return 0;
}

static int tt_create(void *ctx, const char *path, int is_dir)
{
    tree_target_t *tt = ctx;
    const char *r = rel_of(tt, path);
    stele_wakelist_t wake;
    stele_node_t *out;
    int rc;

    if (!r)
        return ENOENT;
    rc = tt_parents(tt, r);
    if (rc)
        return rc;
    stele_wakelist_init(&wake);
    rc = is_dir ? stele_tree_mkdir(tt->t, r, 0755, 0, 0, &wake, &out)
                : stele_tree_create(tt->t, r, 0644, 0, 0, 0, &wake, &out);
    stele_wakelist_free(&wake);
    if (!rc)
        stele_node_release(tt->t, out);
    return rc == EEXIST ? 0 : rc;
}

static int tt_remove(void *ctx, const char *path, int is_dir)
{
    tree_target_t *tt = ctx;
    const char *r = rel_of(tt, path);
    stele_wakelist_t wake;
    int rc;

    if (!r)
        return ENOENT;
    stele_wakelist_init(&wake);
    rc = is_dir ? stele_tree_rmdir(tt->t, r, &wake) : stele_tree_unlink(tt->t, r, &wake);
    stele_wakelist_free(&wake);
    return rc;
}

static stele_node_t *tt_lookup(tree_target_t *tt, const char *path)
{
    const char *r = rel_of(tt, path);
    stele_node_t *n;

    if (!r)
        return NULL;
    n = stele_tree_lookup(tt->t, r);
    if (!n || n->deleted || n->is_dir)
        return NULL;
    return n;
}

static int tt_truncate(void *ctx, const char *path)
{
    tree_target_t *tt = ctx;
    stele_node_t *n = tt_lookup(tt, path);
    stele_wakelist_t wake;
    int rc;

    if (!n)
        return ENOENT;
    stele_wakelist_init(&wake);
    rc = stele_truncate(tt->t, n, NULL, &wake);
    stele_wakelist_free(&wake);
    return rc;
}

static int tt_write(void *ctx, const char *path, const srec_line_t *l)
{
    tree_target_t *tt = ctx;
    stele_node_t *n = tt_lookup(tt, path);
    stele_wbatch_t b;
    stele_wakelist_t wake;
    unsigned qs, qc;
    int rc = 0;

    if (!n)
        return ENOENT;
    stele_wbatch_init(&b);
    for (size_t i = 0; i < l->na && !rc; i++) {
        const srec_attr_t *a = &l->a[i];
        int kind = STELE_OP_SET;

        qs = strchr(a->qual, 'n') ? STELE_Q_N : 0;
        qc = 0;
        if (strchr(a->qual, 'i'))
            kind = a->qual[0] == '-' || strchr(a->qual, '-') ? STELE_OP_ITEM_DEL
                                                             : STELE_OP_ITEM_ADD;
        rc = stele_wbatch_add(&b, kind, a->name, strlen(a->name), a->enc, strlen(a->enc),
                              a->val, a->vlen, qs, qc);
    }
    for (size_t i = 0; i < l->nd && !rc; i++)
        rc = stele_wbatch_add(&b, STELE_OP_DEL, l->d[i], strlen(l->d[i]), "", 0, "", 0, 0, 0);
    if (!rc && (b.n || l->na + l->nd == 0)) {
        stele_wakelist_init(&wake);
        rc = b.n ? stele_apply(tt->t, n, &b, NULL, &wake) : 0;
        stele_wakelist_free(&wake);
    }
    stele_wbatch_free(&b);
    return rc;
}

int srec_target_tree(stele_tree_t *t, const char *mount, srec_target_t *out)
{
    tree_target_t *tt = stele_calloc(sizeof *tt);

    if (!tt)
        return ENOMEM;
    tt->t = t;
    snprintf(tt->mount, sizeof tt->mount, "%s", mount && mount[0] ? mount : "/pps");
    out->ctx = tt;
    out->create = tt_create;
    out->remove = tt_remove;
    out->truncate = tt_truncate;
    out->write = tt_write;
    return 0;
}

/* ---- POSIX target (a mounted /pps) --------------------------------------- */

/* mkdir -p for the directories above path. The first component below "/" is never
 * created: it is the mount point, and creating it would make a plain directory
 * where steled is not running. */
static int px_parents(const char *path)
{
    char buf[1100];
    size_t len = strlen(path);

    if (len >= sizeof buf)
        return ENAMETOOLONG;
    memcpy(buf, path, len + 1);
    for (char *p = buf + 1; *p; p++) {
        if (*p != '/')
            continue;
        *p = '\0';
        if (strchr(buf + 1, '/') && mkdir(buf, 0755) && errno != EEXIST)
            return errno;
        *p = '/';
    }
    return 0;
}

static int px_create(void *ctx, const char *path, int is_dir)
{
    int fd, rc;

    (void)ctx;
    rc = px_parents(path);
    if (rc)
        return rc;
    if (is_dir)
        return mkdir(path, 0755) ? errno : 0;
    fd = open(path, O_WRONLY | O_CREAT | O_CLOEXEC, 0644);
    if (fd < 0)
        return errno;
    close(fd);
    return 0;
}

static int px_remove(void *ctx, const char *path, int is_dir)
{
    (void)ctx;
    if (is_dir)
        return rmdir(path) ? errno : 0;
    return unlink(path) ? errno : 0;
}

static int px_truncate(void *ctx, const char *path)
{
    int fd;

    (void)ctx;
    fd = open(path, O_WRONLY | O_TRUNC | O_CLOEXEC);
    if (fd < 0)
        return errno;
    close(fd);
    return 0;
}

static int px_write(void *ctx, const char *path, const srec_line_t *l)
{
    stele_sbuf_t sb;
    int fd, rc = 0;
    size_t off = 0;

    (void)ctx;
    stele_sbuf_init(&sb);
    for (size_t i = 0; i < l->na; i++) {
        const srec_attr_t *a = &l->a[i];

        if (a->qual[0]) {
            stele_sbuf_putc(&sb, '[');
            stele_sbuf_append(&sb, a->qual, strlen(a->qual));
            stele_sbuf_putc(&sb, ']');
        }
        stele_sbuf_append(&sb, a->name, strlen(a->name));
        stele_sbuf_putc(&sb, ':');
        stele_sbuf_append(&sb, a->enc, strlen(a->enc));
        stele_sbuf_putc(&sb, ':');
        stele_sbuf_append(&sb, a->val, a->vlen);
        stele_sbuf_putc(&sb, '\n');
    }
    for (size_t i = 0; i < l->nd; i++) {
        stele_sbuf_putc(&sb, '-');
        stele_sbuf_append(&sb, l->d[i], strlen(l->d[i]));
        stele_sbuf_putc(&sb, '\n');
    }
    if (sb.err) {
        stele_sbuf_free(&sb);
        return ENOMEM;
    }
    fd = open(path, O_WRONLY | O_CLOEXEC);
    if (fd < 0) {
        stele_sbuf_free(&sb);
        return errno;
    }
    while (off < sb.len) {
        ssize_t n = write(fd, sb.p + off, sb.len - off);

        if (n < 0) {
            if (errno == EINTR)
                continue;
            rc = errno;
            break;
        }
        off += (size_t)n;
    }
    close(fd);
    stele_sbuf_free(&sb);
    return rc;
}

int srec_target_posix(const char *unused, srec_target_t *out)
{
    (void)unused;
    out->ctx = NULL;
    out->create = px_create;
    out->remove = px_remove;
    out->truncate = px_truncate;
    out->write = px_write;
    return 0;
}

/* ---- the replay loop ------------------------------------------------------ */

const char *srec_remap_path(const srec_replay_opts_t *o, const char *path, char *buf,
                            size_t cap)
{
    for (size_t i = 0; i < o->nremaps; i++) {
        size_t fl = strlen(o->remaps[i].from);

        if (strncmp(path, o->remaps[i].from, fl) == 0 &&
            (path[fl] == '/' || path[fl] == '\0')) {
            int n = snprintf(buf, cap, "%s%s", o->remaps[i].to, path + fl);

            return n > 0 && (size_t)n < cap ? buf : path;
        }
    }
    return path;
}

static void dry_print(const srec_replay_opts_t *o, const srec_line_t *l, const char *path)
{
    FILE *out = o->out ? o->out : stdout;
    size_t i;

    switch (l->kind) {
    case SREC_CR:
        fprintf(out, "create %s %s\n", l->is_dir ? "dir" : "obj", path);
        break;
    case SREC_RM:
        fprintf(out, "remove %s %s\n", l->is_dir ? "dir" : "obj", path);
        break;
    case SREC_TR:
        fprintf(out, "truncate %s\n", path);
        break;
    case SREC_W:
        fprintf(out, "write %s", path);
        for (i = 0; i < l->na; i++) {
            const srec_attr_t *a2 = &l->a[i];

            fprintf(out, " %s%s%s%s:%s:", a2->qual[0] ? "[" : "", a2->qual,
                    a2->qual[0] ? "]" : "", a2->name, a2->enc);
            fwrite(a2->val, 1, a2->vlen, out);
        }
        for (i = 0; i < l->nd; i++)
            fprintf(out, " -%s", l->d[i]);
        fprintf(out, "\n");
        break;
    default:
        break;
    }
}

static int apply_one(const srec_replay_opts_t *o, srec_target_t *t, const srec_line_t *l)
{
    char buf[1100];
    const char *path = srec_remap_path(o, l->path, buf, sizeof buf);

    switch (l->kind) {
    case SREC_CR: return t->create(t->ctx, path, l->is_dir);
    case SREC_RM: return t->remove(t->ctx, path, l->is_dir);
    case SREC_TR: return t->truncate(t->ctx, path);
    case SREC_W: return t->write(t->ctx, path, l);
    default: return 0;
    }
}

int srec_replay(const srec_file_t *f, srec_target_t *t, const srec_replay_opts_t *o,
                srec_replay_stats_t *st)
{
    unsigned loop = 0;

    memset(st, 0, sizeof *st);
    while (o->loops == 0 || loop < o->loops) {
        uint64_t start = mono_of(o);

        loop++;
        for (size_t i = 0; i < f->n; i++) {
            const srec_line_t *l = &f->lines[i];

            if (l->kind == SREC_OTHER) {
                st->ignored++;
                continue;
            }
            if (l->kind == SREC_W && l->unreplayable) {
                st->skipped++;
                continue;
            }
            if (o->speed > 0) {
                uint64_t due = start + (uint64_t)(l->dt / o->speed * 1e9);
                uint64_t now;

                sleep_of(o, due);
                now = mono_of(o);
                if (now > due && now - due > SREC_LATE_NS)
                    st->late++;
            }
            if (o->dry) {
                dry_print(o, l, l->path);
                st->applied++;
                continue;
            }
            int rc = apply_one(o, t, l);
            if (rc) {
                if (!st->err) {
                    st->err = rc;
                    st->err_line = l->lineno;
                }
            } else {
                st->applied++;
            }
        }
        if (o->loops != 0 && loop >= o->loops)
            break;
    }
    return st->err ? 2 : 0;
}
