#define _POSIX_C_SOURCE 200809L
#include "stele/journal.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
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
    int fd = open(dir, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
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
