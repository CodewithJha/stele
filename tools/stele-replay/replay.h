/* SPDX-License-Identifier: Apache-2.0 */
#ifndef STELE_REPLAY_REPLAY_H
#define STELE_REPLAY_REPLAY_H

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#include "rec.h"
#include "stele/tree.h"

/* Replaying a .stelerec file (docs/INSPECTOR-UI.md section 7.2). The target
 * is behind a small table: the tests use an in-process Stele tree, the
 * command line program uses a mounted /pps through plain POSIX calls. */

typedef struct srec_target {
    void *ctx;
    /* All paths are absolute, including the mount point. Every call
     * returns 0 or an errno value. */
    int (*create)(void *ctx, const char *path, int is_dir);   /* O_CREAT */
    int (*remove)(void *ctx, const char *path, int is_dir);   /* unlink/rmdir */
    int (*truncate)(void *ctx, const char *path);             /* O_TRUNC */
    /* One write(): the attributes of l->a plus the deletions of l->d. */
    int (*write)(void *ctx, const char *path, const srec_line_t *l);
} srec_target_t;

/* A target on an in-process tree (host builds, tests). mount is the path
 * prefix that is stripped before lookups ("/pps"). */
int srec_target_tree(stele_tree_t *t, const char *mount, srec_target_t *out);
/* A target on real files (a mounted /pps on the target). */
int srec_target_posix(const char *unused, srec_target_t *out);

typedef struct srec_remap {
    char from[512];
    char to[512];
} srec_remap_t;

typedef struct srec_replay_opts {
    double speed;                  /* 1 is real time, 0 as fast as possible */
    unsigned loops;                /* 0 means forever */
    int dry;                       /* -n: print the writes, do not perform them */
    FILE *out;                     /* dry-run output (stdout when NULL) */
    srec_remap_t *remaps;
    size_t nremaps;
    /* Clock and sleep, CLOCK_MONOTONIC based when NULL. */
    uint64_t (*mono_ns)(void *ctx);
    void *mono_ctx;
    /* Sleep until the absolute time on the mono clock. */
    int (*sleep_until)(void *ctx, uint64_t abs_ns);
    void *sleep_ctx;
} srec_replay_opts_t;

typedef struct srec_replay_stats {
    size_t applied;        /* cr, rm, tr and w lines performed (or printed) */
    size_t ignored;        /* event kinds replay does not use */
    size_t skipped;        /* w lines with cut (vt) or redacted (vl) values */
    size_t late;           /* lines started more than 10 ms after their slot */
    int err;               /* errno of the first failed operation, 0 if none */
    size_t err_line;
} srec_replay_stats_t;

#define SREC_LATE_NS (10ull * 1000 * 1000)

/* Replays f. Returns 0, or 2 when a write failed (stats.err/err_line say
 * which). Lines are applied in file order; a failure does not stop the
 * replay. Timing errors do not accumulate: each line aims at
 * start + dt / speed on the monotonic clock. */
int srec_replay(const srec_file_t *f, srec_target_t *t, const srec_replay_opts_t *o,
                srec_replay_stats_t *st);

/* Rewrites path by the first matching remap. Returns a static-per-call
 * buffer. */
const char *srec_remap_path(const srec_replay_opts_t *o, const char *path, char *buf,
                            size_t cap);

/* The wall clock as seconds (CLOCK_REALTIME), for record mode. */
uint64_t srec_mono_ns(void);
uint64_t srec_real_ns(void);

#endif
