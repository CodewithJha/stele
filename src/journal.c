/* SPDX-License-Identifier: Apache-2.0 */
#define _POSIX_C_SOURCE 200809L
#include "stele/journal.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

/* ---- CRC32 -------------------------------------------------------------- */

static uint32_t crc_table[256];
static int crc_ready;

static void crc_init(void)
{
    for (uint32_t i = 0; i < 256; i++) {
        uint32_t c = i;
        for (int k = 0; k < 8; k++)
            c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
        crc_table[i] = c;
    }
    crc_ready = 1;
}

uint32_t stele_crc32_update(uint32_t crc, const void *data, size_t n)
{
    const uint8_t *p = data;
    if (!crc_ready)
        crc_init();
    crc = ~crc;
    while (n--)
        crc = crc_table[(crc ^ *p++) & 0xFF] ^ (crc >> 8);
    return ~crc;
}

uint32_t stele_crc32(const void *data, size_t n)
{
    return stele_crc32_update(0, data, n);
}

/* ---- headers ------------------------------------------------------------ */

static const char JMAGIC[8] = {'S', 'T', 'E', 'L', 'E', 'J', 'N', 'L'};
static const char SMAGIC[8] = {'S', 'T', 'E', 'L', 'E', 'S', 'N', 'P'};
static const char EMAGIC[8] = {'S', 'T', 'E', 'L', 'E', 'E', 'N', 'D'};
static const char RMAGIC[4] = {'S', 'R', 'E', 'C'};

void stele_jhdr_encode(uint8_t out[STELE_JHDR_SIZE], uint64_t gen, uint64_t base_seq)
{
    memset(out, 0, STELE_JHDR_SIZE);
    memcpy(out, JMAGIC, 8);
    stele_put_u16(out + 8, 1);
    stele_put_u64(out + 16, gen);
    stele_put_u64(out + 24, base_seq);
    stele_put_u32(out + 36, stele_crc32(out, 36));
}

int stele_jhdr_decode(const uint8_t *in, uint64_t *gen, uint64_t *base_seq)
{
    static const uint8_t zero[8];
    if (memcmp(in, JMAGIC, 8) != 0 || stele_get_u16(in + 8) != 1)
        return EBADMSG;
    if (stele_get_u16(in + 10) != 0 || stele_get_u32(in + 12) != 0 ||
        memcmp(in + 32, zero, 4) != 0)
        return EBADMSG;
    if (stele_get_u32(in + 36) != stele_crc32(in, 36))
        return EBADMSG;
    *gen = stele_get_u64(in + 16);
    *base_seq = stele_get_u64(in + 24);
    return 0;
}

void stele_shdr_encode(uint8_t out[STELE_SHDR_SIZE], uint64_t gen, uint64_t last_seq,
                       uint32_t nobjects, uint32_t ndirs)
{
    memset(out, 0, STELE_SHDR_SIZE);
    memcpy(out, SMAGIC, 8);
    stele_put_u16(out + 8, 1);
    stele_put_u64(out + 16, gen);
    stele_put_u64(out + 24, last_seq);
    stele_put_u32(out + 32, nobjects);
    stele_put_u32(out + 36, ndirs);
    stele_put_u32(out + 44, stele_crc32(out, 44));
}

int stele_shdr_decode(const uint8_t *in, uint64_t *gen, uint64_t *last_seq,
                      uint32_t *nobjects, uint32_t *ndirs)
{
    if (memcmp(in, SMAGIC, 8) != 0 || stele_get_u16(in + 8) != 1)
        return EBADMSG;
    if (stele_get_u16(in + 10) != 0 || stele_get_u32(in + 12) != 0 ||
        stele_get_u32(in + 40) != 0)
        return EBADMSG;
    if (stele_get_u32(in + 44) != stele_crc32(in, 44))
        return EBADMSG;
    *gen = stele_get_u64(in + 16);
    *last_seq = stele_get_u64(in + 24);
    *nobjects = stele_get_u32(in + 32);
    *ndirs = stele_get_u32(in + 36);
    return *gen >= 1 ? 0 : EBADMSG;
}

void stele_strl_encode(uint8_t out[STELE_STRL_SIZE], uint64_t records, uint32_t body_crc)
{
    memset(out, 0, STELE_STRL_SIZE);
    memcpy(out, EMAGIC, 8);
    stele_put_u64(out + 8, records);
    stele_put_u32(out + 16, body_crc);
    stele_put_u32(out + 20, stele_crc32(out, 20));
}

int stele_strl_decode(const uint8_t *in, uint64_t *records, uint32_t *body_crc)
{
    if (memcmp(in, EMAGIC, 8) != 0 || stele_get_u32(in + 20) != stele_crc32(in, 20))
        return EBADMSG;
    *records = stele_get_u64(in + 8);
    *body_crc = stele_get_u32(in + 16);
    return 0;
}

/* ---- record encoding ---------------------------------------------------- */

static int put16(stele_sbuf_t *sb, uint16_t v)
{
    uint8_t b[2];
    stele_put_u16(b, v);
    return stele_sbuf_append(sb, b, 2);
}

static int put32(stele_sbuf_t *sb, uint32_t v)
{
    uint8_t b[4];
    stele_put_u32(b, v);
    return stele_sbuf_append(sb, b, 4);
}

static int put_path(stele_sbuf_t *sb, const char *path)
{
    size_t n = strlen(path);
    if (n == 0 || n > 0xFFFF)
        return EINVAL;
    put16(sb, (uint16_t)n);
    return stele_sbuf_append(sb, path, n);
}

static int put_op(stele_sbuf_t *sb, const stele_op_t *op, int with_kind)
{
    size_t nl = strlen(op->name), el = strlen(op->enc);
    int del = op->kind == STELE_OP_DEL;
    if (nl == 0 || nl > 0xFFFF || el > STELE_ENC_MAX || op->vlen > 0xFFFFFFFFu)
        return EINVAL;
    if (with_kind)
        stele_sbuf_putc(sb, (char)op->kind);
    put16(sb, (uint16_t)nl);
    stele_sbuf_append(sb, op->name, nl);
    stele_sbuf_putc(sb, (char)(del ? 0 : el));
    if (!del)
        stele_sbuf_append(sb, op->enc, el);
    put32(sb, del ? 0 : (uint32_t)op->vlen);
    if (!del)
        stele_sbuf_append(sb, op->val, op->vlen);
    return 0;
}

int stele_rec_encode(const stele_jrec_t *r, uint64_t seq, uint64_t time_ns,
                     stele_sbuf_t *out)
{
    stele_sbuf_t pl;
    int rc = 0;
    stele_sbuf_init(&pl);
    if (r->type < STELE_R_OBJ_CREATE || r->type > STELE_R_OBJ_IMAGE)
        return EINVAL;
    rc = put_path(&pl, r->path);
    if (rc)
        goto done;
    switch (r->type) {
    case STELE_R_OBJ_CREATE:
    case STELE_R_DIR_CREATE:
        put32(&pl, r->mode);
        put32(&pl, r->uid);
        put32(&pl, r->gid);
        break;
    case STELE_R_WRITE:
        if (r->batch.n > 0xFFFF) {
            rc = EINVAL;
            goto done;
        }
        put16(&pl, (uint16_t)r->batch.n);
        for (size_t i = 0; i < r->batch.n && !rc; i++)
            rc = put_op(&pl, &r->batch.ops[i], 1);
        break;
    case STELE_R_OBJ_IMAGE:
        if (r->batch.n > 0xFFFF) {
            rc = EINVAL;
            goto done;
        }
        put32(&pl, r->mode);
        put32(&pl, r->uid);
        put32(&pl, r->gid);
        put16(&pl, (uint16_t)r->batch.n);
        for (size_t i = 0; i < r->batch.n && !rc; i++)
            rc = put_op(&pl, &r->batch.ops[i], 0);
        break;
    default:
        break;
    }
    if (rc)
        goto done;
    if (pl.err) {
        rc = pl.err;
        goto done;
    }
    if (pl.len > STELE_REC_PAYLOAD_MAX) {
        rc = EFBIG;
        goto done;
    }
    {
        uint8_t h[STELE_REC_HDR_SIZE];
        size_t start = out->len;
        memcpy(h, RMAGIC, 4);
        h[4] = 1;
        h[5] = (uint8_t)r->type;
        stele_put_u16(h + 6, 0);
        stele_put_u32(h + 8, (uint32_t)pl.len);
        stele_put_u64(h + 12, seq);
        stele_put_u64(h + 20, time_ns);
        stele_sbuf_append(out, h, sizeof h);
        stele_sbuf_append(out, pl.p, pl.len);
        if (out->err) {
            rc = out->err;
            goto done;
        }
        put32(out, stele_crc32(out->p + start, sizeof h + pl.len));
        rc = out->err;
    }
done:
    stele_sbuf_free(&pl);
    return rc;
}

int stele_rec_parse_header(const uint8_t *h, stele_rec_hdr_t *out)
{
    if (memcmp(h, RMAGIC, 4) != 0 || h[4] != 1 || stele_get_u16(h + 6) != 0)
        return EBADMSG;
    if (h[5] < STELE_R_OBJ_CREATE || h[5] > STELE_R_OBJ_IMAGE)
        return EBADMSG;
    uint32_t len = stele_get_u32(h + 8);
    if (len > STELE_REC_PAYLOAD_MAX)
        return EBADMSG;
    out->type = h[5];
    out->payload_len = len;
    out->seq = stele_get_u64(h + 12);
    out->time_ns = stele_get_u64(h + 20);
    return 0;
}

/* ---- record decoding ---------------------------------------------------- */

typedef struct cur {
    const uint8_t *p;
    size_t n;
    int bad;
} cur_t;

static const uint8_t *take(cur_t *c, size_t n)
{
    if (c->bad || n > c->n) {
        c->bad = 1;
        return NULL;
    }
    const uint8_t *r = c->p;
    c->p += n;
    c->n -= n;
    return r;
}

static uint32_t take_u(cur_t *c, int bytes)
{
    const uint8_t *p = take(c, (size_t)bytes);
    if (!p)
        return 0;
    return bytes == 1 ? p[0] : bytes == 2 ? stele_get_u16(p) : stele_get_u32(p);
}

static int path_ok(const char *s, size_t n)
{
    if (n == 0 || s[0] == '/' || s[n - 1] == '/')
        return 0;
    for (size_t i = 0; i < n; i++) {
        if (s[i] == '\0')
            return 0;
        if (s[i] == '/' && s[i + 1] == '/')
            return 0;
    }
    return 1;
}

static int take_path(cur_t *c, stele_jrec_t *r)
{
    size_t n = take_u(c, 2);
    const uint8_t *p = take(c, n);
    if (!p || !path_ok((const char *)p, n))
        return EBADMSG;
    r->path = stele_strndup((const char *)p, n);
    return r->path ? 0 : ENOMEM;
}

static int take_op(cur_t *c, stele_jrec_t *r, int with_kind)
{
    int kind = STELE_OP_SET;
    if (with_kind) {
        kind = (int)take_u(c, 1);
        if (kind < STELE_OP_SET || kind > STELE_OP_ITEM_DEL)
            return EBADMSG;
    }
    size_t nl = take_u(c, 2);
    const uint8_t *name = take(c, nl);
    size_t el = take_u(c, 1);
    const uint8_t *enc = take(c, el);
    size_t vl = take_u(c, 4);
    const uint8_t *val = take(c, vl);
    if (c->bad)
        return EBADMSG;
    if (!stele_name_valid_attr((const char *)name, nl))
        return EBADMSG;
    if (el > STELE_ENC_MAX || (el && !stele_enc_valid((const char *)enc, el)))
        return EBADMSG;
    if (kind == STELE_OP_DEL && (el || vl))
        return EBADMSG;
    int rc = stele_wbatch_add(&r->batch, kind, (const char *)name, nl,
                              (const char *)enc, el, (const char *)val, vl, 0, 0);
    return rc == EINVAL ? EBADMSG : rc;
}

int stele_rec_decode_payload(int type, const uint8_t *p, size_t n, stele_jrec_t *out)
{
    cur_t c = {p, n, 0};
    int rc;
    memset(out, 0, sizeof *out);
    stele_wbatch_init(&out->batch);
    out->type = type;
    rc = take_path(&c, out);
    if (rc)
        goto fail;
    switch (type) {
    case STELE_R_OBJ_CREATE:
    case STELE_R_DIR_CREATE:
        out->mode = take_u(&c, 4);
        out->uid = take_u(&c, 4);
        out->gid = take_u(&c, 4);
        break;
    case STELE_R_OBJ_DELETE:
    case STELE_R_DIR_DELETE:
    case STELE_R_TRUNCATE:
    case STELE_R_OBJ_NOPERSIST:
        break;
    case STELE_R_WRITE: {
        size_t cnt = take_u(&c, 2);
        for (size_t i = 0; i < cnt && !rc; i++)
            rc = take_op(&c, out, 1);
        break;
    }
    case STELE_R_OBJ_IMAGE: {
        out->mode = take_u(&c, 4);
        out->uid = take_u(&c, 4);
        out->gid = take_u(&c, 4);
        size_t cnt = take_u(&c, 2);
        for (size_t i = 0; i < cnt && !rc; i++)
            rc = take_op(&c, out, 0);
        break;
    }
    default:
        rc = EBADMSG;
    }
    if (rc == 0 && (c.bad || c.n != 0))
        rc = EBADMSG;
    if (rc)
        goto fail;
    return 0;
fail:
    stele_jrec_free(out);
    return rc;
}

/* ---- POSIX file operations ---------------------------------------------- */

static int posix_open(void *ctx, const char *path, unsigned flags, unsigned mode)
{
    int f = (flags & STELE_FS_RDWR) ? O_RDWR : O_RDONLY;
    (void)ctx;
    if (flags & STELE_FS_CREAT)
        f |= O_CREAT;
    if (flags & STELE_FS_TRUNC)
        f |= O_TRUNC;
    if (flags & STELE_FS_APPEND)
        f |= O_APPEND;
    if (flags & STELE_FS_EXCL)
        f |= O_EXCL;
    int fd = open(path, f | O_CLOEXEC, (mode_t)mode);
    return fd < 0 ? -errno : fd;
}

static int posix_close(void *ctx, int fd)
{
    (void)ctx;
    return close(fd) < 0 ? -errno : 0;
}

static long posix_pread(void *ctx, int fd, void *buf, size_t n, uint64_t off)
{
    (void)ctx;
    for (;;) {
        ssize_t r = pread(fd, buf, n, (off_t)off);
        if (r >= 0)
            return (long)r;
        if (errno != EINTR)
            return -errno;
    }
}

static long posix_write(void *ctx, int fd, const void *buf, size_t n)
{
    (void)ctx;
    for (;;) {
        ssize_t r = write(fd, buf, n);
        if (r >= 0)
            return (long)r;
        if (errno != EINTR)
            return -errno;
    }
}

static int posix_fsync(void *ctx, int fd)
{
    (void)ctx;
    return fsync(fd) < 0 ? -errno : 0;
}

static int posix_fsync_dir(void *ctx, const char *dir)
{
    (void)ctx;
    /* No O_DIRECTORY: on QNX 8.0 (qnx6) fsync() of an O_DIRECTORY descriptor fails with
     * EINVAL while a plain read-only open of the directory works (D-58). */
    int fd = open(dir, O_RDONLY | O_CLOEXEC);
    if (fd < 0)
        return -errno;
    int rc = fsync(fd) < 0 ? -errno : 0;
    close(fd);
    return rc;
}

static int posix_rename(void *ctx, const char *from, const char *to)
{
    (void)ctx;
    return rename(from, to) < 0 ? -errno : 0;
}

static int posix_unlink(void *ctx, const char *path)
{
    (void)ctx;
    return unlink(path) < 0 ? -errno : 0;
}

static int posix_ftruncate(void *ctx, int fd, uint64_t len)
{
    (void)ctx;
    return ftruncate(fd, (off_t)len) < 0 ? -errno : 0;
}

static int posix_mkdir(void *ctx, const char *path, unsigned mode)
{
    (void)ctx;
    return mkdir(path, (mode_t)mode) < 0 ? -errno : 0;
}

static int posix_size(void *ctx, int fd, uint64_t *size)
{
    struct stat st;
    (void)ctx;
    if (fstat(fd, &st) < 0)
        return -errno;
    *size = (uint64_t)st.st_size;
    return 0;
}

static int posix_lock(void *ctx, int fd)
{
    struct flock fl;
    (void)ctx;
    memset(&fl, 0, sizeof fl);
    fl.l_type = F_WRLCK;
    fl.l_whence = SEEK_SET;
    return fcntl(fd, F_SETLK, &fl) < 0 ? -errno : 0;
}

const stele_fs_ops_t stele_fs_posix = {
    NULL,        posix_open,      posix_close,  posix_pread,
    posix_write, posix_fsync,     posix_fsync_dir, posix_rename,
    posix_unlink, posix_ftruncate, posix_mkdir,  posix_size,
    posix_lock,
};

/* ---- persistence engine ------------------------------------------------ */

#define PATHMAX 1024
#define WIN_SIZE 65536
#define SNAP_CHUNK 65536
#define RETRY_NS (30ull * 1000000000ull)

enum { ST_IDLE = 0, ST_BEGUN, ST_SNAP_DONE, ST_RENAMED };

typedef struct stele_journal {
    stele_tree_t *t;
    stele_persist_opts_t o;
    const stele_fs_ops_t *fs;
    char dir[512];
    uint64_t boot;
    int lockfd;

    int fd;                  /* file receiving appends */
    int tmp_active;          /* ... and it is journal.tmp */
    uint64_t jgen;           /* generation of that file */
    uint64_t sgen;           /* generation of the installed snapshot */
    uint64_t jsize, jrecords;
    uint64_t appended_seq, durable_seq;
    uint64_t unsynced_recs, unsynced_bytes;
    uint64_t last_sync_ns, tick_ns, retry_at_ns;
    int failed;
    stele_sbuf_t enc;        /* reusable record buffer */

    int stage;
    stele_sbuf_t snap;       /* snapshot body of the compaction in progress */
    uint64_t snap_gen, snap_last;
    uint32_t snap_nobj, snap_ndir, snap_crc;
    uint64_t cp_start_ns;
    uint64_t compactions;

    stele_recovery_t *info;
} stele_journal_t;

static void emit(stele_journal_t *j, const stele_pevent_t *ev)
{
    if (j->o.on_event)
        j->o.on_event(j->o.event_ctx, ev);
}

static void emit_err(stele_journal_t *j, int err, const char *op, const char *text)
{
    stele_pevent_t ev;
    memset(&ev, 0, sizeof ev);
    ev.kind = STELE_PEV_ERR;
    ev.err = err;
    ev.op = op;
    ev.text = text;
    emit(j, &ev);
}

static void set_failed(stele_journal_t *j, int err, const char *op, const char *text)
{
    j->failed = 1;
    emit_err(j, err, op, text);
}

static void path_of(const stele_journal_t *j, char *buf, const char *name)
{
    snprintf(buf, PATHMAX, "%s/%s", j->dir, name);
}

static int ensure_dir(stele_journal_t *j, const char *path)
{
    int r = j->fs->mkdir(j->fs->ctx, path, 0700);
    return (r < 0 && r != -EEXIST) ? -r : 0;
}

static int write_all(stele_journal_t *j, int fd, const void *buf, size_t n)
{
    const uint8_t *p = buf;
    while (n) {
        long r = j->fs->write(j->fs->ctx, fd, p, n);
        if (r < 0)
            return (int)-r;
        if (r == 0)
            return ENOSPC;
        p += r;
        n -= (size_t)r;
    }
    return 0;
}

/* ---- windowed reader ---------------------------------------------------- */

typedef struct rd {
    const stele_fs_ops_t *fs;
    int fd;
    uint64_t size;
    uint8_t *win;
    uint64_t woff;
    size_t wlen;
} rd_t;

static int rd_init(rd_t *r, const stele_fs_ops_t *fs, int fd)
{
    memset(r, 0, sizeof *r);
    r->fs = fs;
    r->fd = fd;
    int rc = fs->size(fs->ctx, fd, &r->size);
    if (rc < 0)
        return -rc;
    r->win = stele_alloc(WIN_SIZE);
    return r->win ? 0 : ENOMEM;
}

static void rd_free(rd_t *r)
{
    stele_free(r->win);
    r->win = NULL;
}

static int pread_full(rd_t *r, uint64_t off, uint8_t *dst, size_t n)
{
    size_t got = 0;
    while (got < n) {
        long k = r->fs->pread(r->fs->ctx, r->fd, dst + got, n - got, off + got);
        if (k < 0)
            return (int)-k;
        if (k == 0)
            return EIO;
        got += (size_t)k;
    }
    return 0;
}

static int rd_at(rd_t *r, uint64_t off, void *dst, size_t n)
{
    if (n == 0)
        return 0;
    if (off + n > r->size)
        return EIO;
    if (n >= WIN_SIZE)
        return pread_full(r, off, dst, n);
    if (!(r->wlen && off >= r->woff && off + n <= r->woff + r->wlen)) {
        uint64_t left = r->size - off;
        size_t want = left < WIN_SIZE ? (size_t)left : WIN_SIZE;
        int rc = pread_full(r, off, r->win, want);
        if (rc) {
            r->wlen = 0;
            return rc;
        }
        r->woff = off;
        r->wlen = want;
    }
    memcpy(dst, r->win + (off - r->woff), n);
    return 0;
}

typedef struct recbuf {
    uint8_t hdr[STELE_REC_HDR_SIZE];
    uint8_t crc[4];
    uint8_t *pl;
    size_t cap;
    stele_rec_hdr_t h;
} recbuf_t;

enum { RR_OK = 0, RR_BAD = 1 };

/* Reads and validates (magic, lengths, CRC) the record at pos. Anything
 * short or damaged is RR_BAD; a storage error sets *ioerr as well. The
 * payload buffer never grows past the 131040-byte limit, because the
 * length field is checked before it is used. */
static int read_rec(rd_t *r, uint64_t pos, uint64_t limit, recbuf_t *b, int *ioerr)
{
    int rc;
    if (limit - pos < STELE_REC_OVERHEAD)
        return RR_BAD;
    if ((rc = rd_at(r, pos, b->hdr, sizeof b->hdr)) != 0) {
        *ioerr = rc;
        return RR_BAD;
    }
    if (stele_rec_parse_header(b->hdr, &b->h) != 0)
        return RR_BAD;
    if ((uint64_t)b->h.payload_len + STELE_REC_OVERHEAD > limit - pos)
        return RR_BAD;
    if (b->h.payload_len > b->cap) {
        size_t cap = b->h.payload_len < 256 ? 256 : b->h.payload_len;
        uint8_t *np = stele_realloc(b->pl, cap);
        if (!np) {
            *ioerr = ENOMEM;
            return RR_BAD;
        }
        b->pl = np;
        b->cap = cap;
    }
    if ((rc = rd_at(r, pos + STELE_REC_HDR_SIZE, b->pl, b->h.payload_len)) != 0 ||
        (rc = rd_at(r, pos + STELE_REC_HDR_SIZE + b->h.payload_len, b->crc, 4)) != 0) {
        *ioerr = rc;
        return RR_BAD;
    }
    uint32_t c = stele_crc32_update(0, b->hdr, sizeof b->hdr);
    c = stele_crc32_update(c, b->pl, b->h.payload_len);
    return c == stele_get_u32(b->crc) ? RR_OK : RR_BAD;
}

static int apply_rec(stele_tree_t *t, const recbuf_t *b)
{
    stele_jrec_t rec;
    int rc = stele_rec_decode_payload(b->h.type, b->pl, b->h.payload_len, &rec);
    if (rc)
        return rc;
    rc = stele_tree_replay(t, &rec, b->h.seq, b->h.time_ns);
    stele_jrec_free(&rec);
    return rc;
}

/* ---- quarantine ----------------------------------------------------------- */

static void note_quarantine(stele_journal_t *j, const char *name)
{
    snprintf(j->info->quarantine, sizeof j->info->quarantine, "%s", name);
}

static int quarantine_dir(stele_journal_t *j, char *qdir)
{
    path_of(j, qdir, "quarantine");
    int rc = ensure_dir(j, qdir);
    if (rc)
        return rc;
    j->fs->fsync_dir(j->fs->ctx, j->dir);
    return 0;
}

/* Moves a whole file into quarantine/. */
static int quarantine_whole(stele_journal_t *j, const char *name, uint64_t gen)
{
    char qdir[PATHMAX], from[PATHMAX], to[PATHMAX], qn[160];
    int rc = quarantine_dir(j, qdir);
    if (rc)
        return rc;
    snprintf(qn, sizeof qn, "%s.%llu.0.%llu", name, (unsigned long long)gen,
             (unsigned long long)j->boot);
    path_of(j, from, name);
    snprintf(to, sizeof to, "%s/quarantine/%s", j->dir, qn);
    int r = j->fs->rename(j->fs->ctx, from, to);
    if (r < 0)
        return -r;
    if ((r = j->fs->fsync_dir(j->fs->ctx, qdir)) < 0 ||
        (r = j->fs->fsync_dir(j->fs->ctx, j->dir)) < 0)
        return -r;
    note_quarantine(j, qn);
    return 0;
}

/* Copies bytes [from, size) of fd into quarantine/, then cuts the file back
 * to from. Without a copy nothing is truncated, unless -R. */
static int quarantine_tail(stele_journal_t *j, int fd, const char *name, uint64_t gen,
                           uint64_t from, uint64_t size)
{
    char qdir[PATHMAX], qpath[PATHMAX], qn[160];
    const stele_fs_ops_t *fs = j->fs;
    int rc = quarantine_dir(j, qdir);
    int qfd = -1;
    if (!rc) {
        snprintf(qn, sizeof qn, "%s.%llu.%llu.%llu", name, (unsigned long long)gen,
                 (unsigned long long)from, (unsigned long long)j->boot);
        snprintf(qpath, sizeof qpath, "%s/quarantine/%s", j->dir, qn);
        qfd = fs->open(fs->ctx, qpath, STELE_FS_RDWR | STELE_FS_CREAT | STELE_FS_TRUNC, 0600);
        if (qfd < 0)
            rc = -qfd;
    }
    if (!rc) {
        rd_t r;
        rc = rd_init(&r, fs, fd);
        if (!rc) {
            uint8_t *buf = stele_alloc(SNAP_CHUNK);
            if (!buf)
                rc = ENOMEM;
            for (uint64_t off = from; !rc && off < size;) {
                size_t n = size - off < SNAP_CHUNK ? (size_t)(size - off) : SNAP_CHUNK;
                rc = pread_full(&r, off, buf, n);
                if (!rc)
                    rc = write_all(j, qfd, buf, n);
                off += n;
            }
            stele_free(buf);
            rd_free(&r);
        }
        if (!rc && fs->fsync(fs->ctx, qfd) < 0)
            rc = EIO;
        if (!rc && (fs->fsync_dir(fs->ctx, qdir) < 0 || fs->fsync_dir(fs->ctx, j->dir) < 0))
            rc = EIO;
    }
    if (qfd >= 0)
        fs->close(fs->ctx, qfd);
    if (rc && !j->o.rescue)
        return rc;
    if (!rc)
        note_quarantine(j, qn);
    int r = fs->ftruncate(fs->ctx, fd, from);
    if (r < 0)
        return -r;
    if ((r = fs->fsync(fs->ctx, fd)) < 0 || (r = fs->fsync_dir(fs->ctx, j->dir)) < 0)
        return -r;
    return 0;
}

/* ---- replay ------------------------------------------------------------- */

typedef struct replay_out {
    uint64_t records;
    uint64_t end;          /* offset after the last good record */
    int bad;               /* stopped before the end of the file */
} replay_out_t;

/* Applies the records of a journal file, stopping at the first bad one
 * (PERSISTENCE.md 5.2). Returns 0 or an I/O errno. */
static int replay_journal(stele_journal_t *j, int fd, uint64_t base_seq, replay_out_t *out)
{
    rd_t r;
    recbuf_t b;
    int ioerr = 0;
    uint64_t pos = STELE_JHDR_SIZE, expect = base_seq + 1;
    int rc = rd_init(&r, j->fs, fd);
    if (rc)
        return rc;
    memset(&b, 0, sizeof b);
    memset(out, 0, sizeof *out);
    while (pos < r.size) {
        if (read_rec(&r, pos, r.size, &b, &ioerr) != RR_OK || b.h.seq != expect)
            break;
        uint64_t before = j->t->last_seq;
        if (apply_rec(j->t, &b) != 0) {
            j->t->last_seq = before;
            break;
        }
        pos += STELE_REC_OVERHEAD + b.h.payload_len;
        expect++;
        out->records++;
    }
    out->end = pos;
    out->bad = pos < r.size;
    stele_free(b.pl);
    rd_free(&r);
    return ioerr;
}

/* Returns 0, EBADMSG (not a valid snapshot) or an I/O errno. */
static int load_snapshot(stele_journal_t *j, int fd, uint64_t *gen, uint64_t *last)
{
    rd_t r;
    recbuf_t b;
    uint8_t hdr[STELE_SHDR_SIZE], tr[STELE_STRL_SIZE];
    uint32_t nobj, ndir, body_crc, crc = 0, nobj_seen = 0, ndir_seen = 0;
    uint64_t trec, pos, end, seen = 0;
    int ioerr = 0, rc = rd_init(&r, j->fs, fd);
    if (rc)
        return rc;
    memset(&b, 0, sizeof b);
    if (r.size < STELE_SHDR_SIZE + STELE_STRL_SIZE) {
        rc = EBADMSG;
        goto out;
    }
    if ((rc = rd_at(&r, 0, hdr, sizeof hdr)) != 0 ||
        (rc = rd_at(&r, r.size - STELE_STRL_SIZE, tr, sizeof tr)) != 0)
        goto out;
    if (stele_shdr_decode(hdr, gen, last, &nobj, &ndir) != 0 ||
        stele_strl_decode(tr, &trec, &body_crc) != 0 || trec != (uint64_t)nobj + ndir) {
        rc = EBADMSG;
        goto out;
    }
    pos = STELE_SHDR_SIZE;
    end = r.size - STELE_STRL_SIZE;
    while (pos < end) {
        if (read_rec(&r, pos, end, &b, &ioerr) != RR_OK || b.h.seq != *last ||
            (b.h.type != STELE_R_DIR_CREATE && b.h.type != STELE_R_OBJ_IMAGE) ||
            apply_rec(j->t, &b) != 0) {
            rc = ioerr ? ioerr : EBADMSG;
            goto out;
        }
        crc = stele_crc32_update(crc, b.hdr, sizeof b.hdr);
        crc = stele_crc32_update(crc, b.pl, b.h.payload_len);
        crc = stele_crc32_update(crc, b.crc, 4);
        if (b.h.type == STELE_R_DIR_CREATE)
            ndir_seen++;
        else
            nobj_seen++;
        pos += STELE_REC_OVERHEAD + b.h.payload_len;
        seen++;
    }
    rc = (pos == end && seen == trec && nobj_seen == nobj && ndir_seen == ndir &&
          crc == body_crc) ? 0 : EBADMSG;
out:
    stele_free(b.pl);
    rd_free(&r);
    return rc;
}

/* ---- meta and lock -------------------------------------------------------- */

static int write_meta(stele_journal_t *j, int clean)
{
    char tmp[PATHMAX], fin[PATHMAX], text[96];
    const stele_fs_ops_t *fs = j->fs;
    path_of(j, tmp, "meta.tmp");
    path_of(j, fin, "meta");
    int n = snprintf(text, sizeof text, "boot=%llu\nclean=%d\n",
                     (unsigned long long)j->boot, clean);
    int fd = fs->open(fs->ctx, tmp, STELE_FS_RDWR | STELE_FS_CREAT | STELE_FS_TRUNC, 0600);
    if (fd < 0)
        return -fd;
    int rc = write_all(j, fd, text, (size_t)n);
    if (!rc && fs->fsync(fs->ctx, fd) < 0)
        rc = EIO;
    fs->close(fs->ctx, fd);
    if (rc) {
        fs->unlink(fs->ctx, tmp);
        return rc;
    }
    int r = fs->rename(fs->ctx, tmp, fin);
    if (r < 0)
        return -r;
    r = fs->fsync_dir(fs->ctx, j->dir);
    return r < 0 ? -r : 0;
}

/* Returns 1 when a meta file was found. */
static int read_meta(stele_journal_t *j, uint64_t *boot, int *clean)
{
    char path[PATHMAX], buf[256];
    const stele_fs_ops_t *fs = j->fs;
    path_of(j, path, "meta");
    *boot = 0;
    *clean = 0;
    int fd = fs->open(fs->ctx, path, 0, 0);
    if (fd < 0)
        return 0;
    long n = fs->pread(fs->ctx, fd, buf, sizeof buf - 1, 0);
    fs->close(fs->ctx, fd);
    if (n < 0)
        n = 0;
    buf[n] = '\0';
    for (char *line = buf; *line;) {
        char *e = strchr(line, '\n');
        if (e)
            *e = '\0';
        if (strncmp(line, "boot=", 5) == 0)
            *boot = strtoull(line + 5, NULL, 10);
        else if (strncmp(line, "clean=", 6) == 0)
            *clean = line[6] == '1' && line[7] == '\0';
        if (!e)
            break;
        line = e + 1;
    }
    return 1;
}

/* ---- serialising the persistent projection ------------------------------- */

static int emit_node(stele_journal_t *j, const stele_node_t *n, int type)
{
    char path[STELE_NAME_MAX * 20 + 8];
    stele_jrec_t rec;
    stele_op_t *ops = NULL;
    int rc;
    memset(&rec, 0, sizeof rec);
    if (stele_node_path(n, path, sizeof path) >= sizeof path)
        return ENAMETOOLONG;
    rec.type = type;
    rec.path = path;
    rec.mode = n->mode;
    rec.uid = n->uid;
    rec.gid = n->gid;
    if (type == STELE_R_OBJ_IMAGE) {
        size_t k = 0;
        ops = stele_alloc((n->nattrs + 1) * sizeof *ops);
        if (!ops)
            return ENOMEM;
        for (size_t i = 0; i < n->nattrs; i++) {
            const stele_attr_t *a = &n->attrs[i];
            if (a->qual & STELE_Q_N)
                continue;
            stele_op_t *op = &ops[k++];
            memset(op, 0, sizeof *op);
            op->kind = STELE_OP_SET;
            op->name = a->name;
            memcpy(op->enc, a->enc, sizeof op->enc);
            op->val = a->value;
            op->vlen = a->vlen;
        }
        rec.batch.ops = ops;
        rec.batch.n = k;
    }
    rc = stele_rec_encode(&rec, j->snap_last, n->mtime_ns, &j->snap);
    stele_free(ops);
    if (rc == 0 && type == STELE_R_DIR_CREATE)
        j->snap_ndir++;
    else if (rc == 0)
        j->snap_nobj++;
    return rc;
}

static int walk(stele_journal_t *j, const stele_node_t *dir, int objects)
{
    for (const stele_node_t *c = dir->first_child; c; c = c->next) {
        int rc = 0;
        if (c->is_dir) {
            if (!objects)
                rc = emit_node(j, c, STELE_R_DIR_CREATE);
            if (!rc)
                rc = walk(j, c, objects);
        } else if (objects && !c->nopersist) {
            rc = emit_node(j, c, STELE_R_OBJ_IMAGE);
        }
        if (rc)
            return rc;
    }
    return 0;
}

static int serialise(stele_journal_t *j)
{
    stele_sbuf_free(&j->snap);
    j->snap_nobj = j->snap_ndir = 0;
    j->snap_last = j->t->last_seq;
    int rc = walk(j, j->t->root, 0);
    if (!rc)
        rc = walk(j, j->t->root, 1);
    if (rc) {
        stele_sbuf_free(&j->snap);
        return rc;
    }
    j->snap_crc = stele_crc32(j->snap.p ? j->snap.p : "", j->snap.len);
    return 0;
}

/* ---- sync ----------------------------------------------------------------- */

static int do_sync(stele_journal_t *j)
{
    if (j->failed)
        return EIO;
    if (j->fd < 0)
        return 0;
    int r = j->fs->fsync(j->fs->ctx, j->fd);
    if (r < 0) {
        set_failed(j, -r, "fsync", "fsync of the journal failed");
        return -r;
    }
    stele_pevent_t ev;
    memset(&ev, 0, sizeof ev);
    ev.kind = STELE_PEV_J;
    ev.rec = j->unsynced_recs;
    ev.bytes = j->unsynced_bytes;
    ev.size = j->jsize;
    ev.records = j->jrecords;
    ev.gen = j->jgen;
    ev.dseq = j->appended_seq;
    j->durable_seq = j->appended_seq;
    j->unsynced_recs = j->unsynced_bytes = 0;
    j->last_sync_ns = j->tick_ns;
    if (ev.rec)
        emit(j, &ev);
    return 0;
}

/* ---- append (the tree's journal hook) ------------------------------------- */

static int journal_hook(void *ctx, stele_tree_t *t, const stele_jrec_t *rec, uint64_t *seq)
{
    stele_journal_t *j = ctx;
    const stele_fs_ops_t *fs = j->fs;
    uint64_t s = t->last_seq + 1;
    int rc;

    if (j->failed)
        return EIO;
    j->enc.len = 0;
    j->enc.err = 0;
    rc = stele_rec_encode(rec, s, stele_tree_now(t), &j->enc);
    if (rc)
        return rc;
    long w = fs->write(fs->ctx, j->fd, j->enc.p, j->enc.len);
    if (w < 0 || (size_t)w != j->enc.len) {
        int err = w < 0 ? (int)-w : ENOSPC;
        int tr = fs->ftruncate(fs->ctx, j->fd, j->jsize);
        if (tr < 0) {
            set_failed(j, -tr, "truncate", "could not remove a partial journal record");
            return EIO;
        }
        emit_err(j, err, "append", "journal append failed, record removed");
        return err;
    }
    j->jsize += j->enc.len;
    j->jrecords++;
    j->appended_seq = s;
    j->unsynced_recs++;
    j->unsynced_bytes += j->enc.len;
    *seq = s;
    if (j->o.sync == STELE_SYNC_ALWAYS) {
        rc = do_sync(j);
        if (rc)
            return EIO;
    }
    return 0;
}

/* ---- compaction ------------------------------------------------------------ */

static void compact_abort_begin(stele_journal_t *j, int fd)
{
    char tmp[PATHMAX];
    path_of(j, tmp, "journal.tmp");
    j->fs->close(j->fs->ctx, fd);
    j->fs->unlink(j->fs->ctx, tmp);
    stele_sbuf_free(&j->snap);
}

static int compact_begin(stele_journal_t *j)
{
    char tmp[PATHMAX];
    uint8_t hdr[STELE_JHDR_SIZE];
    const stele_fs_ops_t *fs = j->fs;
    int rc, r;

    if (j->failed)
        return EIO;
    if (j->stage != ST_IDLE)
        return EBUSY;
    j->cp_start_ns = stele_tree_now(j->t);
    rc = serialise(j);
    if (rc) {
        emit_err(j, rc, "compact", "could not serialise the tree");
        return rc;
    }
    /* Everything up to the freeze point must be durable before appends move on. */
    rc = do_sync(j);
    if (rc) {
        stele_sbuf_free(&j->snap);
        return rc;
    }
    path_of(j, tmp, "journal.tmp");
    int tfd = fs->open(fs->ctx, tmp,
                       STELE_FS_RDWR | STELE_FS_CREAT | STELE_FS_TRUNC | STELE_FS_APPEND, 0600);
    if (tfd < 0) {
        emit_err(j, -tfd, "compact", "cannot create journal.tmp");
        stele_sbuf_free(&j->snap);
        return -tfd;
    }
    stele_jhdr_encode(hdr, j->jgen + 1, j->snap_last);
    rc = write_all(j, tfd, hdr, sizeof hdr);
    if (!rc && (r = fs->fsync(fs->ctx, tfd)) < 0)
        rc = -r;
    if (!rc && (r = fs->fsync_dir(fs->ctx, j->dir)) < 0)
        rc = -r;
    if (rc) {
        emit_err(j, rc, "compact", "cannot write journal.tmp header");
        compact_abort_begin(j, tfd);
        return rc;
    }
    fs->close(fs->ctx, j->fd);
    j->fd = tfd;
    j->tmp_active = 1;
    j->jgen++;
    j->jsize = STELE_JHDR_SIZE;
    j->jrecords = 0;
    j->unsynced_recs = j->unsynced_bytes = 0;
    j->snap_gen = j->jgen;
    j->stage = ST_BEGUN;
    return 0;
}

static int write_snapshot_tmp(stele_journal_t *j, const char *path)
{
    const stele_fs_ops_t *fs = j->fs;
    uint8_t hdr[STELE_SHDR_SIZE], tr[STELE_STRL_SIZE];
    int fd = fs->open(fs->ctx, path, STELE_FS_RDWR | STELE_FS_CREAT | STELE_FS_TRUNC, 0600);
    if (fd < 0)
        return -fd;
    stele_shdr_encode(hdr, j->snap_gen, j->snap_last, j->snap_nobj, j->snap_ndir);
    stele_strl_encode(tr, (uint64_t)j->snap_nobj + j->snap_ndir, j->snap_crc);
    int rc = write_all(j, fd, hdr, sizeof hdr);
    for (size_t off = 0; !rc && off < j->snap.len;) {
        size_t n = j->snap.len - off < SNAP_CHUNK ? j->snap.len - off : SNAP_CHUNK;
        rc = write_all(j, fd, j->snap.p + off, n);
        off += n;
    }
    if (!rc)
        rc = write_all(j, fd, tr, sizeof tr);
    if (!rc && fs->fsync(fs->ctx, fd) < 0)
        rc = EIO;
    fs->close(fs->ctx, fd);
    return rc;
}

static int compact_finish(stele_journal_t *j)
{
    char stmp[PATHMAX], snap[PATHMAX], jtmp[PATHMAX], jnl[PATHMAX];
    const stele_fs_ops_t *fs = j->fs;
    int r;

    if (j->stage == ST_IDLE)
        return 0;
    if (j->failed)
        return EIO;
    path_of(j, stmp, "snapshot.tmp");
    path_of(j, snap, "snapshot");
    path_of(j, jtmp, "journal.tmp");
    path_of(j, jnl, "journal");

    if (j->stage == ST_BEGUN) {
        int rc = write_snapshot_tmp(j, stmp);
        if (!rc && (r = fs->rename(fs->ctx, stmp, snap)) < 0)
            rc = -r;
        if (!rc && (r = fs->fsync_dir(fs->ctx, j->dir)) < 0)
            rc = -r;
        if (rc) {
            fs->unlink(fs->ctx, stmp);
            emit_err(j, rc, "compact", "could not install the snapshot");
            return rc;
        }
        j->stage = ST_SNAP_DONE;
    }
    if (j->stage == ST_SNAP_DONE) {
        if ((r = fs->rename(fs->ctx, jtmp, jnl)) < 0) {
            emit_err(j, -r, "compact", "could not install the journal");
            return -r;
        }
        j->stage = ST_RENAMED;
    }
    if ((r = fs->fsync_dir(fs->ctx, j->dir)) < 0) {
        emit_err(j, -r, "compact", "could not sync the directory");
        return -r;
    }
    stele_pevent_t ev;
    memset(&ev, 0, sizeof ev);
    ev.kind = STELE_PEV_CP;
    ev.gen = j->snap_gen;
    ev.snap_bytes = STELE_SHDR_SIZE + j->snap.len + STELE_STRL_SIZE;
    ev.objects = j->snap_nobj;
    ev.dirs = j->snap_ndir;
    ev.ms = (stele_tree_now(j->t) - j->cp_start_ns) / 1000000u;
    j->sgen = j->snap_gen;
    j->tmp_active = 0;
    j->stage = ST_IDLE;
    j->compactions++;
    j->retry_at_ns = 0;
    stele_sbuf_free(&j->snap);
    emit(j, &ev);
    return 0;
}

int stele_compact_begin(stele_tree_t *t)
{
    return t->journal ? compact_begin(t->journal) : 0;
}

int stele_compact_finish(stele_tree_t *t)
{
    return t->journal ? compact_finish(t->journal) : 0;
}

int stele_compact(stele_tree_t *t)
{
    stele_journal_t *j = t->journal;
    if (!j)
        return 0;
    int rc = j->stage == ST_IDLE ? compact_begin(j) : 0;
    return rc ? rc : compact_finish(j);
}

/* ---- public runtime calls --------------------------------------------------- */

int stele_journal_sync(stele_tree_t *t)
{
    stele_journal_t *j = t->journal;
    if (!j)
        return 0;
    return do_sync(j);
}

int stele_journal_tick(stele_tree_t *t, uint64_t now_ns)
{
    stele_journal_t *j = t->journal;
    int rc = 0;
    if (!j)
        return 0;
    j->tick_ns = now_ns;
    if (j->failed)
        return EIO;
    if (j->o.sync == STELE_SYNC_GROUP && j->unsynced_recs &&
        now_ns - j->last_sync_ns >= (uint64_t)j->o.group_ms * 1000000u)
        rc = do_sync(j);
    if (rc || now_ns < j->retry_at_ns)
        return rc;
    if (j->stage != ST_IDLE) {
        rc = compact_finish(j);
    } else if (j->jsize >= t->lim.journal_bytes || j->jrecords >= t->lim.journal_records) {
        rc = compact_begin(j);
        if (!rc)
            rc = compact_finish(j);
    }
    if (rc)
        j->retry_at_ns = now_ns + RETRY_NS;
    return rc;
}

void stele_journal_info(const stele_tree_t *t, stele_jinfo_t *out)
{
    const stele_journal_t *j = t->journal;
    memset(out, 0, sizeof *out);
    if (!j)
        return;
    out->gen = j->jgen;
    out->snap_gen = j->sgen;
    out->size = j->jsize;
    out->records = j->jrecords;
    out->durable_seq = j->durable_seq;
    out->failed = j->failed;
    out->compacting = j->stage != ST_IDLE;
    out->has_tmp = j->tmp_active;
    out->compactions = j->compactions;
}

/* ---- recovery ----------------------------------------------------------------- */

static int new_tree(stele_journal_t *j)
{
    stele_tree_t *t = stele_tree_new(j->o.limits);
    if (!t)
        return ENOMEM;
    if (j->o.now_ns)
        stele_tree_set_clock(t, j->o.now_ns, j->o.now_ctx);
    j->t = t;
    return 0;
}

static int create_journal(stele_journal_t *j, uint64_t gen, uint64_t base, int *fd_out)
{
    char tmp[PATHMAX], jnl[PATHMAX];
    uint8_t hdr[STELE_JHDR_SIZE];
    const stele_fs_ops_t *fs = j->fs;
    int r;
    path_of(j, tmp, "journal.tmp");
    path_of(j, jnl, "journal");
    int fd = fs->open(fs->ctx, tmp,
                      STELE_FS_RDWR | STELE_FS_CREAT | STELE_FS_TRUNC | STELE_FS_APPEND, 0600);
    if (fd < 0)
        return -fd;
    stele_jhdr_encode(hdr, gen, base);
    int rc = write_all(j, fd, hdr, sizeof hdr);
    if (!rc && (r = fs->fsync(fs->ctx, fd)) < 0)
        rc = -r;
    if (!rc && (r = fs->rename(fs->ctx, tmp, jnl)) < 0)
        rc = -r;
    if (!rc && (r = fs->fsync_dir(fs->ctx, j->dir)) < 0)
        rc = -r;
    if (rc) {
        fs->close(fs->ctx, fd);
        return rc;
    }
    *fd_out = fd;
    return 0;
}

/* Opens name; returns 1 and the descriptor, 0 when absent, or a negative errno. */
static int open_existing(stele_journal_t *j, const char *name, int *fd, uint64_t *size)
{
    char path[PATHMAX];
    path_of(j, path, name);
    int f = j->fs->open(j->fs->ctx, path, STELE_FS_RDWR | STELE_FS_APPEND, 0);
    if (f == -ENOENT)
        return 0;
    if (f < 0)
        return f;
    int r = j->fs->size(j->fs->ctx, f, size);
    if (r < 0) {
        j->fs->close(j->fs->ctx, f);
        return r;
    }
    *fd = f;
    return 1;
}

static int read_jhdr(stele_journal_t *j, int fd, uint64_t size, uint64_t *gen, uint64_t *base)
{
    uint8_t hdr[STELE_JHDR_SIZE];
    if (size < STELE_JHDR_SIZE)
        return EBADMSG;
    long n = j->fs->pread(j->fs->ctx, fd, hdr, sizeof hdr, 0);
    if (n < 0)
        return (int)-n;
    if (n != (long)sizeof hdr)
        return EBADMSG;
    return stele_jhdr_decode(hdr, gen, base);
}

/* Replays one journal file and sets aside a bad tail. */
static int replay_and_trim(stele_journal_t *j, int fd, const char *name, uint64_t gen,
                           uint64_t base, uint64_t size, replay_out_t *ro, int *truncated)
{
    int rc = replay_journal(j, fd, base, ro);
    if (rc)
        return rc;
    j->info->replayed += ro->records;
    if (ro->bad) {
        rc = quarantine_tail(j, fd, name, gen, ro->end, size);
        if (rc)
            return rc;
        j->info->torn += size - ro->end;
        *truncated = 1;
    }
    return 0;
}

static int recover(stele_journal_t *j)
{
    const stele_fs_ops_t *fs = j->fs;
    stele_recovery_t *info = j->info;
    char path[PATHMAX];
    uint64_t G = 0, S = 0, size = 0;
    int rc, r, jfd = -1, tfd = -1, have_journal = 0, truncated = 0, tmp_used = 0;
    int clean = 0, had_meta, existed = 0;
    replay_out_t ro;

    rc = ensure_dir(j, j->dir);
    if (rc)
        return rc;
    path_of(j, path, "LOCK");
    j->lockfd = fs->open(fs->ctx, path, STELE_FS_RDWR | STELE_FS_CREAT, 0600);
    if (j->lockfd < 0)
        return -j->lockfd;
    r = fs->lock(fs->ctx, j->lockfd);
    if (r < 0)
        return (r == -EAGAIN || r == -EACCES) ? EBUSY : -r;
    {
        char pid[24];
        int n = snprintf(pid, sizeof pid, "%ld\n", (long)getpid());
        fs->ftruncate(fs->ctx, j->lockfd, 0);
        fs->write(fs->ctx, j->lockfd, pid, (size_t)n);
    }

    had_meta = read_meta(j, &j->boot, &clean);
    j->boot++;
    info->boot = j->boot;
    path_of(j, path, "snapshot.tmp");
    r = fs->unlink(fs->ctx, path);
    if (r < 0 && r != -ENOENT)
        return -r;

    rc = new_tree(j);
    if (rc)
        return rc;

    /* snapshot */
    path_of(j, path, "snapshot");
    int sfd = fs->open(fs->ctx, path, 0, 0);
    if (sfd >= 0) {
        existed = 1;
        rc = load_snapshot(j, sfd, &G, &S);
        fs->close(fs->ctx, sfd);
        if (rc == EBADMSG) {
            if (!j->o.rescue)
                return EBADMSG;
            rc = quarantine_whole(j, "snapshot", 0);
            if (rc)
                return rc;
            stele_tree_free(j->t);
            rc = new_tree(j);
            if (rc)
                return rc;
            G = S = 0;
            info->result = STELE_RC_RESCUED;
        } else if (rc) {
            return rc;
        }
    } else if (sfd != -ENOENT) {
        return -sfd;
    }
    info->gen = G;
    j->sgen = G;

    /* journal */
    r = open_existing(j, "journal", &jfd, &size);
    if (r < 0)
        return -r;
    if (r == 1) {
        uint64_t jg = 0, jb = 0;
        existed = 1;
        if (size == 0) {
            fs->close(fs->ctx, jfd);
            jfd = -1;
        } else if ((rc = read_jhdr(j, jfd, size, &jg, &jb)) != 0) {
            if (rc != EBADMSG)
                return rc;
            fs->close(fs->ctx, jfd);
            jfd = -1;
            rc = quarantine_whole(j, "journal", G);
            if (rc)
                return rc;
            info->torn += size;
            info->result = STELE_RC_RESCUED;
        } else if (jg < G) {
            fs->close(fs->ctx, jfd);
            jfd = -1;
        } else if (jg == G && jb == S) {
            rc = replay_and_trim(j, jfd, "journal", G, S, size, &ro, &truncated);
            if (rc)
                return rc;
            have_journal = 1;
            j->jsize = ro.end;
            j->jrecords = ro.records;
        } else {
            fs->close(fs->ctx, jfd);
            jfd = -1;
            if (!j->o.rescue)
                return EPROTO;
            rc = quarantine_whole(j, "journal", jg);
            if (rc)
                return rc;
            info->torn += size;
            info->result = STELE_RC_RESCUED;
        }
    }

    /* journal.tmp */
    int mode = 0;   /* 1: compaction was cut after step 1, 2: after step 3 */
    uint64_t tgen = 0, tbase = 0;
    r = open_existing(j, "journal.tmp", &tfd, &size);
    if (r < 0)
        return -r;
    if (r == 1) {
        existed = 1;
        if (size == 0) {
            fs->close(fs->ctx, tfd);
            tfd = -1;
            path_of(j, path, "journal.tmp");
            fs->unlink(fs->ctx, path);
        } else {
            rc = read_jhdr(j, tfd, size, &tgen, &tbase);
            if (rc && rc != EBADMSG)
                return rc;
            if (rc == 0 && tgen == G + 1 && tbase == j->t->last_seq)
                mode = 1;
            else if (rc == 0 && tgen == G && tbase == S && !have_journal && j->t->last_seq == S)
                mode = 2;
            if (!mode) {
                fs->close(fs->ctx, tfd);
                tfd = -1;
                rc = quarantine_whole(j, "journal.tmp", rc == 0 ? tgen : 0);
                if (rc)
                    return rc;
                info->torn += size;
                truncated = 1;
            }
        }
    }
    if (mode == 1) {
        /* The snapshot of the interrupted compaction is the state before journal.tmp. */
        j->snap_gen = G + 1;
        j->cp_start_ns = stele_tree_now(j->t);
        rc = serialise(j);
        if (rc)
            return rc;
        rc = replay_and_trim(j, tfd, "journal.tmp", tgen, tbase, size, &ro, &truncated);
        if (rc)
            return rc;
        if (jfd >= 0)
            fs->close(fs->ctx, jfd);
        jfd = tfd;
        j->tmp_active = 1;
        j->jgen = G + 1;
        j->jsize = ro.end;
        j->jrecords = ro.records;
        j->stage = ST_BEGUN;
        tmp_used = 1;
    } else if (mode == 2) {
        rc = replay_and_trim(j, tfd, "journal.tmp", tgen, tbase, size, &ro, &truncated);
        if (rc)
            return rc;
        char jnl[PATHMAX];
        path_of(j, path, "journal.tmp");
        path_of(j, jnl, "journal");
        if ((r = fs->rename(fs->ctx, path, jnl)) < 0 ||
            (r = fs->fsync_dir(fs->ctx, j->dir)) < 0)
            return -r;
        jfd = tfd;
        j->jgen = G;
        j->jsize = ro.end;
        j->jrecords = ro.records;
        tmp_used = 1;
    } else if (have_journal) {
        j->jgen = G;
    } else {
        rc = create_journal(j, G, S, &jfd);
        if (rc)
            return rc;
        j->jgen = G;
        j->jsize = STELE_JHDR_SIZE;
        j->jrecords = 0;
    }
    j->fd = jfd;
    j->appended_seq = j->durable_seq = j->t->last_seq;
    if (truncated && info->result == STELE_RC_OK)
        info->result = STELE_RC_TRUNCATED;
    if (!had_meta && !existed)
        clean = 1;
    info->clean = clean;

    /* step 7: leave a clean snapshot and an empty journal behind */
    if (j->stage != ST_IDLE)
        compact_finish(j);
    if (truncated || tmp_used || !clean || info->result != STELE_RC_OK) {
        if (j->stage == ST_IDLE && compact_begin(j) == 0 && compact_finish(j) == 0)
            info->compacted = 1;
        else if (j->stage == ST_IDLE)
            info->compacted = 0;
    }
    rc = write_meta(j, 0);
    if (rc)
        return rc;
    stele_pevent_t ev;
    memset(&ev, 0, sizeof ev);
    ev.kind = STELE_PEV_RC;
    ev.boot = info->boot;
    ev.gen = j->sgen;
    ev.replayed = info->replayed;
    ev.torn = info->torn;
    ev.result = info->result;
    ev.clean = info->clean;
    snprintf(ev.quarantine, sizeof ev.quarantine, "%s", info->quarantine);
    emit(j, &ev);
    return 0;
}

static void journal_free(stele_journal_t *j)
{
    const stele_fs_ops_t *fs = j->fs;
    if (j->fd >= 0)
        fs->close(fs->ctx, j->fd);
    if (j->lockfd >= 0)
        fs->close(fs->ctx, j->lockfd);
    stele_sbuf_free(&j->enc);
    stele_sbuf_free(&j->snap);
    stele_free(j);
}

int stele_tree_open(const stele_persist_opts_t *o, stele_tree_t **out, stele_recovery_t *info)
{
    stele_recovery_t local;
    if (!info)
        info = &local;
    memset(info, 0, sizeof *info);
    *out = NULL;

    if (o->sync == STELE_SYNC_NONE) {
        stele_tree_t *t = stele_tree_new(o->limits);
        if (!t)
            return ENOMEM;
        if (o->now_ns)
            stele_tree_set_clock(t, o->now_ns, o->now_ctx);
        info->clean = 1;
        *out = t;
        return 0;
    }
    if (!o->dir || strlen(o->dir) >= sizeof((stele_journal_t *)0)->dir)
        return ENAMETOOLONG;
    stele_journal_t *j = stele_calloc(sizeof *j);
    if (!j)
        return ENOMEM;
    j->o = *o;
    if (j->o.sync == STELE_SYNC_GROUP && !j->o.group_ms)
        j->o.group_ms = 50;
    j->fs = o->fs ? o->fs : &stele_fs_posix;
    j->info = info;
    j->fd = j->lockfd = -1;
    snprintf(j->dir, sizeof j->dir, "%s", o->dir);
    stele_sbuf_init(&j->enc);
    stele_sbuf_init(&j->snap);

    int rc = recover(j);
    if (rc) {
        if (j->t)
            stele_tree_free(j->t);
        journal_free(j);
        return rc;
    }
    j->info = NULL;
    stele_tree_set_hooks(j->t, journal_hook, j, j->t->ehook, j->t->ectx);
    j->t->journal = j;
    *out = j->t;
    return 0;
}

int stele_tree_close(stele_tree_t *t)
{
    stele_journal_t *j = t->journal;
    int rc = 0;
    if (j) {
        if (j->failed) {
            rc = EIO;
        } else {
            rc = do_sync(j);
            if (!rc && j->stage != ST_IDLE)
                rc = compact_finish(j);
            if (!rc)
                rc = compact_begin(j);
            if (!rc)
                rc = compact_finish(j);
            if (!rc)
                rc = write_meta(j, 1);
        }
        t->journal = NULL;
        journal_free(j);
    }
    stele_tree_free(t);
    return rc;
}

void stele_tree_abandon(stele_tree_t *t)
{
    stele_journal_t *j = t->journal;
    if (j) {
        t->journal = NULL;
        journal_free(j);
    }
    stele_tree_free(t);
}
