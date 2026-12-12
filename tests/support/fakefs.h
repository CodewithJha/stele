/* SPDX-License-Identifier: Apache-2.0 */
/* In-memory file system with fault injection for the persistence tests.
 *
 * Every file has a current content and a durable content. fsync() makes the
 * current content of a file durable; fsync_dir() makes the directory entries
 * of that directory durable. ffs_clone() builds the state a restart would
 * see: after a kill (everything written survives) or after a power cut
 * (only what was made durable survives). */
#ifndef STELE_TEST_FAKEFS_H
#define STELE_TEST_FAKEFS_H

#include <stddef.h>
#include <stdint.h>

#include "stele/journal.h"

typedef struct ffs ffs_t;

enum {
    FFS_KILL = 1,        /* the process died: all written data is there */
    FFS_POWER,           /* power cut: only durable data and entries survive */
    FFS_POWER_TORN       /* power cut, and a random part of the unsynced tail of each file survived */
};

enum { FFS_OP_WRITE = 1, FFS_OP_FSYNC, FFS_OP_RENAME, FFS_OP_OPEN, FFS_OP_FTRUNCATE,
       FFS_OP_FSYNC_DIR, FFS_OP_UNLINK, FFS_OP_MKDIR };

ffs_t *ffs_new(void);
void ffs_free(ffs_t *f);
const stele_fs_ops_t *ffs_ops(ffs_t *f);

/* Copy of the state after a restart. seed drives FFS_POWER_TORN. */
ffs_t *ffs_clone(const ffs_t *f, int mode, uint64_t seed);

/* Counts every mutating call (open for writing, write, fsync, fsync_dir,
 * rename, unlink, ftruncate, mkdir). The n-th call counted from now
 * completes, then the file system is "crashed": every later call fails with
 * EIO and changes nothing. */
void ffs_crash_after(ffs_t *f, long n);
int ffs_crashed(const ffs_t *f);
long ffs_calls(const ffs_t *f);          /* mutating calls since the last ffs_crash_after / reset */
void ffs_reset_calls(ffs_t *f);

/* Fail the nth next call of op (1 = the next one) with err, `times` calls in
 * a row. For writes, partial bytes are stored before the error is returned. */
void ffs_inject(ffs_t *f, int op, long nth, int err, size_t partial, long times);
void ffs_clear_faults(ffs_t *f);

/* Direct access for test setup and checks (paths are full paths). */
int ffs_exists(const ffs_t *f, const char *path);
/* Current content; returns 0 and a malloc'ed copy, or -1 when absent. */
int ffs_get(const ffs_t *f, const char *path, uint8_t **data, size_t *len);
void ffs_put(ffs_t *f, const char *path, const void *data, size_t len);   /* durable */
void ffs_remove(ffs_t *f, const char *path);
void ffs_mkdirs(ffs_t *f, const char *path);
/* Number of files whose full path starts with prefix (a directory path plus '/'). */
int ffs_count(const ffs_t *f, const char *prefix);
/* Full path of the i-th file under prefix, or NULL. */
const char *ffs_nth(const ffs_t *f, const char *prefix, int i);
/* Current size of a file, or -1. */
long ffs_size(const ffs_t *f, const char *path);
/* Total bytes written through write() since creation. */
uint64_t ffs_bytes_written(const ffs_t *f);
/* Corrupt a stored file (current and durable content). */
void ffs_flip_bit(ffs_t *f, const char *path, size_t byte, int bit);
void ffs_truncate_file(ffs_t *f, const char *path, size_t len);

#endif
