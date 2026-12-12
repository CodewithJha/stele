/* SPDX-License-Identifier: Apache-2.0 */
#define _POSIX_C_SOURCE 200809L
#include "fakefs.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>

typedef struct fbuf {
    uint8_t *d;
    size_t len, cap;
} fbuf_t;

typedef struct fino {
    fbuf_t cur, dur;
    int lock_fd;       /* descriptor holding the lock, or -1 */
} fino_t;

typedef struct fent {
    char *path;
    int ino;
} fent_t;

typedef struct ffd {
    int used, ino, rw, append;
    uint64_t pos;
} ffd_t;

#define MAXFD 64

struct ffs {
    fino_t *ino;
    int nino, cino;
    fent_t *cur, *dur;
    int ncur, ndur, ccur, cdur;
    char **dirs;
    int ndirs, cdirs;
    ffd_t fd[MAXFD];
    stele_fs_ops_t ops;
    long calls, crash_after;
    int crashed;
    uint64_t written;
    struct {
        int op;
        long nth, times;
        int err;
        size_t partial;
    } fault[4];
    int hit;               /* slot that fired last */
};

/* ---- helpers ------------------------------------------------------------ */

static void fbuf_set(fbuf_t *b, const uint8_t *d, size_t n)
{
    if (n > b->cap) {
        b->d = realloc(b->d, n);
        b->cap = n;
    }
    if (n)
        memcpy(b->d, d, n);
    b->len = n;
}

static void fbuf_resize(fbuf_t *b, size_t n)
{
    if (n > b->cap) {
        size_t cap = b->cap ? b->cap : 256;
        while (cap < n)
            cap *= 2;
        b->d = realloc(b->d, cap);
        b->cap = cap;
    }
    if (n > b->len)
        memset(b->d + b->len, 0, n - b->len);
    b->len = n;
}

static int new_ino(ffs_t *f)
{
    if (f->nino == f->cino) {
        f->cino = f->cino ? f->cino * 2 : 16;
        f->ino = realloc(f->ino, (size_t)f->cino * sizeof *f->ino);
    }
    memset(&f->ino[f->nino], 0, sizeof f->ino[0]);
    f->ino[f->nino].lock_fd = -1;
    return f->nino++;
}

static int ns_find(fent_t *v, int n, const char *path)
{
    for (int i = 0; i < n; i++)
        if (strcmp(v[i].path, path) == 0)
            return i;
    return -1;
}

static void ns_set(fent_t **v, int *n, int *cap, const char *path, int ino)
{
    int i = ns_find(*v, *n, path);
    if (i >= 0) {
        (*v)[i].ino = ino;
        return;
    }
    if (*n == *cap) {
        *cap = *cap ? *cap * 2 : 16;
        *v = realloc(*v, (size_t)*cap * sizeof **v);
    }
    (*v)[*n].path = strdup(path);
    (*v)[*n].ino = ino;
    (*n)++;
}

static void ns_del(fent_t *v, int *n, const char *path)
{
    int i = ns_find(v, *n, path);
    if (i < 0)
        return;
    free(v[i].path);
    v[i] = v[--*n];
}

static void parent_of(const char *path, char *out, size_t cap)
{
    const char *s = strrchr(path, '/');
    size_t n = s ? (size_t)(s - path) : 0;
    if (n >= cap)
        n = cap - 1;
    memcpy(out, path, n);
    out[n] = '\0';
}

static int dir_exists(const ffs_t *f, const char *d)
{
    for (int i = 0; i < f->ndirs; i++)
        if (strcmp(f->dirs[i], d) == 0)
            return 1;
    return 0;
}

/* Returns 0 when the call may proceed. Counts mutating calls and applies
 * the crash and the fault rules. */
static int gate(ffs_t *f, int mutating, int op)
{
    (void)op;
    if (f->crashed)
        return -EIO;
    if (!mutating)
        return 0;
    f->calls++;
    if (f->crash_after > 0 && f->calls == f->crash_after) {
        f->crashed = 1;
        return 1;     /* this call completes, later ones fail */
    }
    return 0;
}

static int fault_hit(ffs_t *f, int op)
{
    for (int i = 0; i < 4; i++) {
        if (f->fault[i].op != op || f->fault[i].times <= 0)
            continue;
        if (--f->fault[i].nth > 0)
            continue;
        f->fault[i].times--;
        f->hit = i;
        return 1;
    }
    return 0;
}

/* ---- operations --------------------------------------------------------------- */

static int op_open(void *ctx, const char *path, unsigned flags, unsigned mode)
{
    ffs_t *f = ctx;
    char par[1024];
    (void)mode;
    int writing = (flags & (STELE_FS_CREAT | STELE_FS_TRUNC)) != 0;
    int g = gate(f, writing, FFS_OP_OPEN);
    if (g < 0)
        return g;
    if (writing && fault_hit(f, FFS_OP_OPEN))
        return -f->fault[f->hit].err;
    parent_of(path, par, sizeof par);
    if (par[0] && !dir_exists(f, par))
        return -ENOENT;
    int e = ns_find(f->cur, f->ncur, path);
    if (e < 0) {
        if (!(flags & STELE_FS_CREAT))
            return -ENOENT;
        int ino = new_ino(f);
        ns_set(&f->cur, &f->ncur, &f->ccur, path, ino);
        e = ns_find(f->cur, f->ncur, path);
    } else if ((flags & STELE_FS_CREAT) && (flags & STELE_FS_EXCL)) {
        return -EEXIST;
    }
    int ino = f->cur[e].ino;
    if (flags & STELE_FS_TRUNC)
        f->ino[ino].cur.len = 0;
    int fd = -1;
    for (int i = 3; i < MAXFD; i++)
        if (!f->fd[i].used) {
            fd = i;
            break;
        }
    if (fd < 0)
        return -EMFILE;
    f->fd[fd].used = 1;
    f->fd[fd].ino = ino;
    f->fd[fd].rw = (flags & STELE_FS_RDWR) != 0;
    f->fd[fd].append = (flags & STELE_FS_APPEND) != 0;
    f->fd[fd].pos = 0;
    return fd;
}

static ffd_t *getfd(ffs_t *f, int fd)
{
    return (fd >= 0 && fd < MAXFD && f->fd[fd].used) ? &f->fd[fd] : NULL;
}

static int op_close(void *ctx, int fd)
{
    ffs_t *f = ctx;
    ffd_t *d = getfd(f, fd);
    if (!d)
        return -EBADF;
    if (f->ino[d->ino].lock_fd == fd)
        f->ino[d->ino].lock_fd = -1;
    d->used = 0;
    return 0;
}

static long op_pread(void *ctx, int fd, void *buf, size_t n, uint64_t off)
{
    ffs_t *f = ctx;
    if (f->crashed)
        return -EIO;
    ffd_t *d = getfd(f, fd);
    if (!d)
        return -EBADF;
    fbuf_t *b = &f->ino[d->ino].cur;
    if (off >= b->len)
        return 0;
    size_t k = b->len - off < n ? b->len - (size_t)off : n;
    memcpy(buf, b->d + off, k);
    return (long)k;
}

static long op_write(void *ctx, int fd, const void *buf, size_t n)
{
    ffs_t *f = ctx;
    int g = gate(f, 1, FFS_OP_WRITE);
    if (g < 0)
        return g;
    ffd_t *d = getfd(f, fd);
    if (!d || !d->rw)
        return -EBADF;
    fbuf_t *b = &f->ino[d->ino].cur;
    size_t keep = n;
    int err = 0;
    if (fault_hit(f, FFS_OP_WRITE)) {
        keep = f->fault[f->hit].partial < n ? f->fault[f->hit].partial : n;
        err = f->fault[f->hit].err;
    }
    uint64_t pos = d->append ? b->len : d->pos;
    if (keep) {
        if (pos + keep > b->len)
            fbuf_resize(b, (size_t)pos + keep);
        memcpy(b->d + pos, buf, keep);
        d->pos = pos + keep;
        f->written += keep;
    }
    return err ? -err : (long)keep;
}

static int op_fsync(void *ctx, int fd)
{
    ffs_t *f = ctx;
    int g = gate(f, 1, FFS_OP_FSYNC);
    if (g < 0)
        return g;
    ffd_t *d = getfd(f, fd);
    if (!d)
        return -EBADF;
    if (fault_hit(f, FFS_OP_FSYNC))
        return -f->fault[f->hit].err;
    fbuf_set(&f->ino[d->ino].dur, f->ino[d->ino].cur.d, f->ino[d->ino].cur.len);
    return 0;
}

static int op_fsync_dir(void *ctx, const char *dir)
{
    ffs_t *f = ctx;
    char par[1024];
    int g = gate(f, 1, FFS_OP_FSYNC_DIR);
    if (g < 0)
        return g;
    if (fault_hit(f, FFS_OP_FSYNC_DIR))
        return -f->fault[f->hit].err;
    /* durable entries of this directory := current entries */
    for (int i = f->ndur - 1; i >= 0; i--) {
        parent_of(f->dur[i].path, par, sizeof par);
        if (strcmp(par, dir) == 0 && ns_find(f->cur, f->ncur, f->dur[i].path) < 0)
            ns_del(f->dur, &f->ndur, f->dur[i].path);
    }
    for (int i = 0; i < f->ncur; i++) {
        parent_of(f->cur[i].path, par, sizeof par);
        if (strcmp(par, dir) == 0)
            ns_set(&f->dur, &f->ndur, &f->cdur, f->cur[i].path, f->cur[i].ino);
    }
    return 0;
}

static int op_rename(void *ctx, const char *from, const char *to)
{
    ffs_t *f = ctx;
    int g = gate(f, 1, FFS_OP_RENAME);
    if (g < 0)
        return g;
    if (fault_hit(f, FFS_OP_RENAME))
        return -f->fault[f->hit].err;
    int e = ns_find(f->cur, f->ncur, from);
    if (e < 0)
        return -ENOENT;
    int ino = f->cur[e].ino;
    ns_del(f->cur, &f->ncur, from);
    ns_set(&f->cur, &f->ncur, &f->ccur, to, ino);
    return 0;
}

static int op_unlink(void *ctx, const char *path)
{
    ffs_t *f = ctx;
    int g = gate(f, 1, FFS_OP_UNLINK);
    if (g < 0)
        return g;
    if (fault_hit(f, FFS_OP_UNLINK))
        return -f->fault[f->hit].err;
    if (ns_find(f->cur, f->ncur, path) < 0)
        return -ENOENT;
    ns_del(f->cur, &f->ncur, path);
    return 0;
}

static int op_ftruncate(void *ctx, int fd, uint64_t len)
{
    ffs_t *f = ctx;
    int g = gate(f, 1, FFS_OP_FTRUNCATE);
    if (g < 0)
        return g;
    ffd_t *d = getfd(f, fd);
    if (!d)
        return -EBADF;
    if (fault_hit(f, FFS_OP_FTRUNCATE))
        return -f->fault[f->hit].err;
    fbuf_resize(&f->ino[d->ino].cur, (size_t)len);
    return 0;
}

static int op_mkdir(void *ctx, const char *path, unsigned mode)
{
    ffs_t *f = ctx;
    (void)mode;
    int g = gate(f, 1, FFS_OP_MKDIR);
    if (g < 0)
        return g;
    if (fault_hit(f, FFS_OP_MKDIR))
        return -f->fault[f->hit].err;
    if (dir_exists(f, path))
        return -EEXIST;
    if (f->ndirs == f->cdirs) {
        f->cdirs = f->cdirs ? f->cdirs * 2 : 8;
        f->dirs = realloc(f->dirs, (size_t)f->cdirs * sizeof *f->dirs);
    }
    f->dirs[f->ndirs++] = strdup(path);
    return 0;
}

static int op_size(void *ctx, int fd, uint64_t *size)
{
    ffs_t *f = ctx;
    if (f->crashed)
        return -EIO;
    ffd_t *d = getfd(f, fd);
    if (!d)
        return -EBADF;
    *size = f->ino[d->ino].cur.len;
    return 0;
}

static int op_lock(void *ctx, int fd)
{
    ffs_t *f = ctx;
    ffd_t *d = getfd(f, fd);
    if (!d)
        return -EBADF;
    if (f->ino[d->ino].lock_fd >= 0 && f->ino[d->ino].lock_fd != fd)
        return -EAGAIN;
    f->ino[d->ino].lock_fd = fd;
    return 0;
}

/* ---- public ----------------------------------------------------------------- */

ffs_t *ffs_new(void)
{
    ffs_t *f = calloc(1, sizeof *f);
    f->ops.ctx = f;
    f->ops.open = op_open;
    f->ops.close = op_close;
    f->ops.pread = op_pread;
    f->ops.write = op_write;
    f->ops.fsync = op_fsync;
    f->ops.fsync_dir = op_fsync_dir;
    f->ops.rename = op_rename;
    f->ops.unlink = op_unlink;
    f->ops.ftruncate = op_ftruncate;
    f->ops.mkdir = op_mkdir;
    f->ops.size = op_size;
    f->ops.lock = op_lock;
    return f;
}

void ffs_free(ffs_t *f)
{
    for (int i = 0; i < f->nino; i++) {
        free(f->ino[i].cur.d);
        free(f->ino[i].dur.d);
    }
    free(f->ino);
    for (int i = 0; i < f->ncur; i++)
        free(f->cur[i].path);
    for (int i = 0; i < f->ndur; i++)
        free(f->dur[i].path);
    free(f->cur);
    free(f->dur);
    for (int i = 0; i < f->ndirs; i++)
        free(f->dirs[i]);
    free(f->dirs);
    free(f);
}

const stele_fs_ops_t *ffs_ops(ffs_t *f)
{
    return &f->ops;
}

static uint64_t rnd(uint64_t *s)
{
    uint64_t x = *s;
    x ^= x << 13;
    x ^= x >> 7;
    x ^= x << 17;
    return *s = x;
}

ffs_t *ffs_clone(const ffs_t *f, int mode, uint64_t seed)
{
    ffs_t *n = ffs_new();
    uint64_t rs = seed ? seed : 88172645463325252ull;
    const fent_t *src = mode == FFS_KILL ? f->cur : f->dur;
    int cnt = mode == FFS_KILL ? f->ncur : f->ndur;
    for (int i = 0; i < f->ndirs; i++)
        ffs_mkdirs(n, f->dirs[i]);
    for (int i = 0; i < cnt; i++) {
        const fino_t *s = &f->ino[src[i].ino];
        int ino = new_ino(n);
        fbuf_t *out = &n->ino[ino].dur;
        if (mode == FFS_KILL) {
            fbuf_set(out, s->cur.d, s->cur.len);
        } else {
            size_t len = s->dur.len;
            fbuf_set(out, s->dur.d, len);
            /* the unsynced tail may have partly reached the disk */
            if (mode == FFS_POWER_TORN && s->cur.len > s->dur.len &&
                (s->dur.len == 0 || memcmp(s->cur.d, s->dur.d, s->dur.len) == 0)) {
                size_t extra = (size_t)(rnd(&rs) % (s->cur.len - s->dur.len + 1));
                fbuf_set(out, s->cur.d, s->dur.len + extra);
            }
        }
        fbuf_set(&n->ino[ino].cur, out->d, out->len);
        ns_set(&n->cur, &n->ncur, &n->ccur, src[i].path, ino);
        ns_set(&n->dur, &n->ndur, &n->cdur, src[i].path, ino);
    }
    return n;
}

void ffs_crash_after(ffs_t *f, long n)
{
    f->calls = 0;
    f->crash_after = n;
    f->crashed = 0;
}

int ffs_crashed(const ffs_t *f)
{
    return f->crashed;
}

long ffs_calls(const ffs_t *f)
{
    return f->calls;
}

void ffs_reset_calls(ffs_t *f)
{
    f->calls = 0;
}

void ffs_inject(ffs_t *f, int op, long nth, int err, size_t partial, long times)
{
    int slot = 0;
    while (slot < 3 && f->fault[slot].times > 0 && f->fault[slot].op != op)
        slot++;
    f->fault[slot].op = op;
    f->fault[slot].nth = nth;
    f->fault[slot].err = err;
    f->fault[slot].partial = partial;
    f->fault[slot].times = times;
}

void ffs_clear_faults(ffs_t *f)
{
    memset(&f->fault, 0, sizeof f->fault);
}

int ffs_exists(const ffs_t *f, const char *path)
{
    return ns_find(f->cur, f->ncur, path) >= 0;
}

int ffs_get(const ffs_t *f, const char *path, uint8_t **data, size_t *len)
{
    int e = ns_find(f->cur, f->ncur, path);
    if (e < 0)
        return -1;
    const fbuf_t *b = &f->ino[f->cur[e].ino].cur;
    *data = malloc(b->len ? b->len : 1);
    if (b->len)
        memcpy(*data, b->d, b->len);
    *len = b->len;
    return 0;
}

void ffs_put(ffs_t *f, const char *path, const void *data, size_t len)
{
    int ino = new_ino(f);
    fbuf_set(&f->ino[ino].cur, data, len);
    fbuf_set(&f->ino[ino].dur, data, len);
    ns_set(&f->cur, &f->ncur, &f->ccur, path, ino);
    ns_set(&f->dur, &f->ndur, &f->cdur, path, ino);
}

void ffs_remove(ffs_t *f, const char *path)
{
    ns_del(f->cur, &f->ncur, path);
    ns_del(f->dur, &f->ndur, path);
}

void ffs_mkdirs(ffs_t *f, const char *path)
{
    if (dir_exists(f, path))
        return;
    if (f->ndirs == f->cdirs) {
        f->cdirs = f->cdirs ? f->cdirs * 2 : 8;
        f->dirs = realloc(f->dirs, (size_t)f->cdirs * sizeof *f->dirs);
    }
    f->dirs[f->ndirs++] = strdup(path);
}

static int starts(const char *s, const char *prefix)
{
    return strncmp(s, prefix, strlen(prefix)) == 0;
}

int ffs_count(const ffs_t *f, const char *prefix)
{
    int n = 0;
    for (int i = 0; i < f->ncur; i++)
        n += starts(f->cur[i].path, prefix);
    return n;
}

const char *ffs_nth(const ffs_t *f, const char *prefix, int k)
{
    for (int i = 0; i < f->ncur; i++)
        if (starts(f->cur[i].path, prefix) && k-- == 0)
            return f->cur[i].path;
    return NULL;
}

long ffs_size(const ffs_t *f, const char *path)
{
    int e = ns_find(f->cur, f->ncur, path);
    return e < 0 ? -1 : (long)f->ino[f->cur[e].ino].cur.len;
}

uint64_t ffs_bytes_written(const ffs_t *f)
{
    return f->written;
}

void ffs_flip_bit(ffs_t *f, const char *path, size_t byte, int bit)
{
    int e = ns_find(f->cur, f->ncur, path);
    if (e < 0)
        return;
    fino_t *i = &f->ino[f->cur[e].ino];
    if (byte < i->cur.len)
        i->cur.d[byte] ^= (uint8_t)(1u << bit);
    if (byte < i->dur.len)
        i->dur.d[byte] ^= (uint8_t)(1u << bit);
}

void ffs_truncate_file(ffs_t *f, const char *path, size_t len)
{
    int e = ns_find(f->cur, f->ncur, path);
    if (e < 0)
        return;
    fino_t *i = &f->ino[f->cur[e].ino];
    if (len < i->cur.len)
        i->cur.len = len;
    if (len < i->dur.len)
        i->dur.len = len;
}
