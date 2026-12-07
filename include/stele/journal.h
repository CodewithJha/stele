#ifndef STELE_JOURNAL_H
#define STELE_JOURNAL_H

#include <stddef.h>
#include <stdint.h>

#include "stele/tree.h"
#include "stele/util.h"

/* Journal and snapshot formats, file-system interface (PERSISTENCE.md). */

/* ---- CRC32 (IEEE 802.3, same as zlib crc32()) ------------------------- */

/* crc is the value returned by a previous call, or 0 to start. */
uint32_t stele_crc32_update(uint32_t crc, const void *data, size_t n);
uint32_t stele_crc32(const void *data, size_t n);

/* ---- formats ----------------------------------------------------------- */

#define STELE_JHDR_SIZE 40
#define STELE_SHDR_SIZE 48
#define STELE_STRL_SIZE 24
#define STELE_REC_HDR_SIZE 28
#define STELE_REC_OVERHEAD 32   /* header plus trailing CRC */

typedef struct stele_rec_hdr {
    int type;
    uint32_t payload_len;
    uint64_t seq;
    uint64_t time_ns;
} stele_rec_hdr_t;

/* Appends one complete record (header, payload, CRC) to out. Errors: EFBIG
 * (payload over 131040 bytes), EINVAL (unknown type or field out of range),
 * ENOMEM. */
int stele_rec_encode(const stele_jrec_t *rec, uint64_t seq, uint64_t time_ns,
                     stele_sbuf_t *out);

/* Checks the 28 header bytes: magic, version, flags 0, known type and
 * payload_len within the limit. Returns 0 or EBADMSG. */
int stele_rec_parse_header(const uint8_t *h, stele_rec_hdr_t *out);

/* Decodes a payload that has already passed its CRC. Strict: every length
 * is bounds checked and trailing bytes are an error (EBADMSG). */
int stele_rec_decode_payload(int type, const uint8_t *p, size_t n, stele_jrec_t *out);

void stele_jhdr_encode(uint8_t out[STELE_JHDR_SIZE], uint64_t gen, uint64_t base_seq);
int stele_jhdr_decode(const uint8_t *in, uint64_t *gen, uint64_t *base_seq);

void stele_shdr_encode(uint8_t out[STELE_SHDR_SIZE], uint64_t gen, uint64_t last_seq,
                       uint32_t nobjects, uint32_t ndirs);
int stele_shdr_decode(const uint8_t *in, uint64_t *gen, uint64_t *last_seq,
                      uint32_t *nobjects, uint32_t *ndirs);
void stele_strl_encode(uint8_t out[STELE_STRL_SIZE], uint64_t records, uint32_t body_crc);
int stele_strl_decode(const uint8_t *in, uint64_t *records, uint32_t *body_crc);

/* ---- file-system operations -------------------------------------------- */

/* Everything the journal does to storage goes through this table, so tests
 * can replace it with a fault-injecting version. Calls return 0 or a
 * non-negative result on success and a negative errno on failure. */
#define STELE_FS_RDWR 1u     /* default is read-only */
#define STELE_FS_CREAT 2u
#define STELE_FS_TRUNC 4u
#define STELE_FS_APPEND 8u
#define STELE_FS_EXCL 16u

typedef struct stele_fs_ops {
    void *ctx;
    int (*open)(void *ctx, const char *path, unsigned flags, unsigned mode);
    int (*close)(void *ctx, int fd);
    /* Bytes read (0 at end of file), or negative errno. */
    long (*pread)(void *ctx, int fd, void *buf, size_t n, uint64_t off);
    /* Bytes written (may be short), or negative errno. Appends when the
     * descriptor was opened with APPEND, else at the descriptor position. */
    long (*write)(void *ctx, int fd, const void *buf, size_t n);
    int (*fsync)(void *ctx, int fd);
    int (*fsync_dir)(void *ctx, const char *dir);
    int (*rename)(void *ctx, const char *from, const char *to);
    int (*unlink)(void *ctx, const char *path);
    int (*ftruncate)(void *ctx, int fd, uint64_t len);
    int (*mkdir)(void *ctx, const char *path, unsigned mode);
    int (*size)(void *ctx, int fd, uint64_t *size);
    /* Exclusive advisory lock, held until the descriptor is closed. */
    int (*lock)(void *ctx, int fd);
} stele_fs_ops_t;

extern const stele_fs_ops_t stele_fs_posix;

#endif
