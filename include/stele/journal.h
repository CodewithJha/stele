/* SPDX-License-Identifier: Apache-2.0 */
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

/* ---- persistence ------------------------------------------------------- */

enum {
    STELE_SYNC_ALWAYS = 1,
    STELE_SYNC_GROUP,
    STELE_SYNC_NONE    /* no journal, no snapshot, no file access at all */
};

enum {
    STELE_RC_OK = 0,
    STELE_RC_TRUNCATED,   /* a torn or corrupt tail, or a stale journal.tmp, was set aside */
    STELE_RC_RESCUED      /* a whole snapshot or journal file was set aside */
};

enum {
    STELE_PEV_J = 1,      /* after an fsync */
    STELE_PEV_CP,         /* after a compaction */
    STELE_PEV_RC,         /* once, at start-up */
    STELE_PEV_ERR         /* journal_error */
};

/* One persistence event (PERSISTENCE.md section 13). Only the fields of the
 * given kind are set. */
typedef struct stele_pevent {
    int kind;
    uint64_t rec, bytes, size, records, gen, dseq;        /* j */
    uint64_t snap_bytes, objects, dirs, ms;                /* cp (gen too) */
    uint64_t boot, replayed, torn;                         /* rc (gen too) */
    int result, clean;
    char quarantine[160];
    int err;                                               /* err */
    const char *op;                                        /* append, truncate, fsync, compact */
    const char *text;
} stele_pevent_t;

typedef void (*stele_pevent_fn)(void *ctx, const stele_pevent_t *ev);

typedef struct stele_persist_opts {
    const char *dir;                 /* persistence directory */
    const stele_fs_ops_t *fs;        /* NULL: stele_fs_posix */
    int sync;                        /* STELE_SYNC_* */
    unsigned group_ms;               /* for GROUP, default 50 */
    int rescue;                      /* -R */
    const stele_limits_t *limits;    /* NULL: defaults */
    uint64_t (*now_ns)(void *);      /* NULL: CLOCK_REALTIME */
    void *now_ctx;
    stele_pevent_fn on_event;
    void *event_ctx;
} stele_persist_opts_t;

typedef struct stele_recovery {
    uint64_t boot;
    uint64_t gen;             /* generation of the snapshot found (0 if none) */
    uint64_t replayed;        /* journal records applied */
    uint64_t torn;            /* bytes set aside */
    int result;               /* STELE_RC_* */
    int clean;                /* previous stop was orderly */
    int compacted;            /* start-up ran a compaction */
    char quarantine[160];     /* last file written to quarantine/, or "" */
} stele_recovery_t;

/* Recover (or create) the tree in o->dir and attach the journal. Errors:
 * EBUSY (LOCK held), EBADMSG (invalid snapshot, no -R), EPROTO (journal does
 * not belong to the snapshot, no -R), EIO and other errno values from the
 * file system. With STELE_SYNC_NONE nothing is read or written. */
int stele_tree_open(const stele_persist_opts_t *o, stele_tree_t **out,
                    stele_recovery_t *info);

/* Orderly stop: snapshot, empty journal, meta clean=1, free the tree. The
 * tree is freed even when an error is returned; the on-disk state is then
 * still recoverable. */
int stele_tree_close(stele_tree_t *t);
/* Free the tree without touching any file (models kill -9). */
void stele_tree_abandon(stele_tree_t *t);

/* Make everything appended so far durable. Client fsync() and the leader of
 * a group commit call this. No-op without a journal. EIO once failed. */
int stele_journal_sync(stele_tree_t *t);

/* Periodic work of the persist thread: the group fsync, compaction triggers
 * and the 30 s compaction retry. now_ns is any monotonic time. */
int stele_journal_tick(stele_tree_t *t, uint64_t now_ns);

/* Compaction (PERSISTENCE.md section 6). begin is step 1 (freeze), finish is
 * steps 2 to 4. Writers may continue between the two. */
int stele_compact_begin(stele_tree_t *t);
int stele_compact_finish(stele_tree_t *t);
int stele_compact(stele_tree_t *t);

typedef struct stele_jinfo {
    uint64_t gen;          /* generation of the file being appended to */
    uint64_t snap_gen;     /* generation of the installed snapshot */
    uint64_t size;         /* bytes in the active journal file */
    uint64_t records;      /* records in it */
    uint64_t durable_seq;  /* last sequence number known to be on stable storage */
    int failed;            /* journal failed state */
    int compacting;        /* between begin and the end of finish */
    int has_tmp;           /* journal.tmp is the active file */
    uint64_t compactions;  /* completed since open */
} stele_jinfo_t;

void stele_journal_info(const stele_tree_t *t, stele_jinfo_t *out);

#endif
