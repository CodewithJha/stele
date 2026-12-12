/* SPDX-License-Identifier: Apache-2.0 */
/* FAKE QPP, see fakeqpp.h. */
#define _POSIX_C_SOURCE 200809L
#include "fakeqpp.h"

#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define FQ_MAX 4096

typedef struct fq_ent {
    char *path;
    int dir;
    char *type, *text;
} fq_ent_t;

struct fq {
    char mount[256];
    int up;
    fq_ent_t e[FQ_MAX];
    int n;
    int fail_n, fail_err, unlink_err;
    int puts, put_calls;
};

static fq_ent_t *find(const fq_t *f, const char *path)
{
    for (int i = 0; i < f->n; i++)
        if (strcmp(f->e[i].path, path) == 0)
            return (fq_ent_t *)&f->e[i];
    return NULL;
}

static void drop(fq_t *f, fq_ent_t *e)
{
    free(e->path);
    free(e->type);
    free(e->text);
    *e = f->e[--f->n];
}

static void clear(fq_t *f)
{
    while (f->n)
        drop(f, &f->e[0]);
}

/* QPP refuses '.' and '?' anywhere in a path below its mount. */
static int name_ok(const fq_t *f, const char *path)
{
    size_t ml = strlen(f->mount);

    return strncmp(path, f->mount, ml) == 0 && path[ml] == '/' && path[ml + 1] &&
           !strpbrk(path + ml, ".?");
}

static int parent_ok(const fq_t *f, const char *path)
{
    char par[512];
    const char *sl = strrchr(path, '/');

    snprintf(par, sizeof par, "%.*s", (int)(sl - path), path);
    if (strcmp(par, f->mount) == 0)
        return 1;
    fq_ent_t *p = find(f, par);
    return p && p->dir;
}

static int mount_up(void *ctx, const char *mount)
{
    fq_t *f = ctx;

    const fq_ent_t *e;

    if (!f->up)
        return ENOENT;
    if (strcmp(mount, f->mount) == 0)
        return 0;
    e = find(f, mount);
    return e && e->dir ? 0 : ENOENT;
}

static int do_mkdir(void *ctx, const char *path)
{
    fq_t *f = ctx;

    if (!f->up)
        return ENOENT;
    if (strcmp(path, f->mount) == 0 || !name_ok(f, path))
        return EINVAL;
    if (find(f, path))
        return EEXIST;
    if (!parent_ok(f, path))
        return ENOENT;
    if (f->n >= FQ_MAX)
        return ENOSPC;
    f->e[f->n].path = strdup(path);
    f->e[f->n].dir = 1;
    f->e[f->n].type = f->e[f->n].text = NULL;
    f->n++;
    return 0;
}

static int text_ok(const char *type, const char *t)
{
    char *end;

    if (strcmp(type, "string") == 0)
        return 1;
    if (strcmp(type, "boolean") == 0)
        return !strcmp(t, "true") || !strcmp(t, "false") || !strcmp(t, "1") || !strcmp(t, "0") ||
               !strcmp(t, "True") || !strcmp(t, "False");
    if (strcmp(type, "double") == 0) {
        double d = strtod(t, &end);

        return end != t && *end == '\0' && isfinite(d);
    }
    return 0;
}

static int store(fq_t *f, const char *path, const char *type, const char *text, size_t len)
{
    fq_ent_t *e = find(f, path);
    char *t;

    if (strcmp(type, "string") && strcmp(type, "boolean") && strcmp(type, "double"))
        return EINVAL;
    if (e && (e->dir || strcmp(e->type, type) != 0))
        return EINVAL;
    if (!e && f->n >= FQ_MAX)
        return ENOSPC;
    t = strndup(text, len);
    if (!text_ok(type, t)) {
        free(t);
        return EBADMSG;
    }
    if (!e) {
        e = &f->e[f->n++];
        e->path = strdup(path);
        e->dir = 0;
        e->type = strdup(type);
        e->text = NULL;
    }
    free(e->text);
    e->text = t;
    return 0;
}

static int do_put(void *ctx, const char *path, const char *type, const char *text, size_t len)
{
    fq_t *f = ctx;
    int rc;

    f->put_calls++;
    if (!f->up)
        return ENOENT;
    if (f->fail_n > 0) {
        f->fail_n--;
        return f->fail_err;
    }
    if (!name_ok(f, path))
        return EINVAL;
    if (!parent_ok(f, path))
        return ENOENT;
    rc = store(f, path, type, text, len);
    if (rc == 0)
        f->puts++;
    return rc;
}

static int do_unlink(void *ctx, const char *path)
{
    fq_t *f = ctx;
    fq_ent_t *e;

    if (!f->up)
        return ENOENT;
    if (f->unlink_err)
        return f->unlink_err;
    e = find(f, path);
    if (!e)
        return ENOENT;
    if (e->dir)
        return EPERM;
    drop(f, e);
    return 0;
}

static int do_rmdir(void *ctx, const char *path)
{
    fq_t *f = ctx;
    fq_ent_t *e;
    size_t pl = strlen(path);

    if (!f->up)
        return ENOENT;
    e = find(f, path);
    if (!e)
        return ENOENT;
    if (!e->dir)
        return ENOTDIR;
    for (int i = 0; i < f->n; i++)
        if (strncmp(f->e[i].path, path, pl) == 0 && f->e[i].path[pl] == '/')
            return ENOTEMPTY;
    drop(f, e);
    return 0;
}

static const sb_qpp_ops_t fq_ops = {mount_up, do_mkdir, do_put, do_unlink, do_rmdir};

fq_t *fq_new(const char *mount)
{
    fq_t *f = calloc(1, sizeof *f);

    snprintf(f->mount, sizeof f->mount, "%s", mount);
    f->up = 1;
    return f;
}

void fq_free(fq_t *f)
{
    clear(f);
    free(f);
}

sb_qpp_io_t fq_io(fq_t *f)
{
    sb_qpp_io_t io = {&fq_ops, f};

    return io;
}

void fq_set_up(fq_t *f, int up)
{
    if (!up)
        clear(f);
    f->up = up;
}

void fq_fail_puts(fq_t *f, int n, int err)
{
    f->fail_n = n;
    f->fail_err = err;
}

void fq_fail_unlink(fq_t *f, int err)
{
    f->unlink_err = err;
}

int fq_preload(fq_t *f, const char *path, const char *datatype, const char *text)
{
    return store(f, path, datatype, text, strlen(text));
}

int fq_is_dir(const fq_t *f, const char *path)
{
    fq_ent_t *e = find(f, path);

    return e && e->dir;
}

int fq_get(const fq_t *f, const char *path, const char **datatype, const char **text)
{
    fq_ent_t *e = find(f, path);

    if (!e || e->dir)
        return 0;
    if (datatype)
        *datatype = e->type;
    if (text)
        *text = e->text;
    return 1;
}

int fq_n_puts(const fq_t *f)
{
    return f->puts;
}

int fq_n_put_calls(const fq_t *f)
{
    return f->put_calls;
}

int fq_n_files(const fq_t *f)
{
    int n = 0;

    for (int i = 0; i < f->n; i++)
        n += !f->e[i].dir;
    return n;
}
