/* SPDX-License-Identifier: Apache-2.0 */
#ifndef STELE_BRIDGE_QPP_IO_H
#define STELE_BRIDGE_QPP_IO_H

#include <stddef.h>
#include <stdint.h>

/* The only place where the QPP mirror touches QPP (docs/design/qpp-mirror.md).
 * Paths are absolute, below the QPP mount ("/dev/qpp/stele/demo/hvac/status/temp_c").
 * Every call returns 0 or an errno value. The interface facts behind these calls
 * (datatype names, text writes, unlink and rmdir) are those of the QPP source at
 * the commit recorded in the design document.
 *
 * Implementations: qpp_posix.c (real file calls, the adapter for a running QPP)
 * and tests/support/fakeqpp.c (an in-memory stand-in with injected errors). */
typedef struct sb_qpp_ops {
    /* 0 when the directory exists (the QPP mount, or the mirror root once the mirror made it).
     * The mirror never creates the mount. */
    int (*mount_up)(void *ctx, const char *mount);
    /* mkdir of one directory level. EEXIST is not an error for the caller. */
    int (*mkdir)(void *ctx, const char *path);
    /* Writes the text of one value to a value file, creating it with the given QPP
     * datatype name ("double", "boolean", "string") if it does not exist. One
     * open, one write of text plus a terminating NUL, one close. EINVAL: the
     * file exists with another datatype, or the name is not accepted. EBADMSG:
     * QPP refused the text. */
    int (*put)(void *ctx, const char *path, const char *datatype, const char *text, size_t len);
    int (*remove_file)(void *ctx, const char *path);    /* unlink */
    int (*remove_dir)(void *ctx, const char *path);     /* rmdir */
} sb_qpp_ops_t;

typedef struct sb_qpp_io {
    const sb_qpp_ops_t *ops;
    void *ctx;
} sb_qpp_io_t;

/* Real file calls against a mounted QPP. Run on a QNX 8.0 guest against QPP built
 * from the public source (docs/evidence/qpp/). */
sb_qpp_io_t sb_qpp_posix(void);

/* Counters of the mirror, as shown in the "qpp" br event. */
typedef struct sb_qpp_stats {
    const char *state;      /* waiting, connected, pps_lost */
    uint64_t written, rejected, type_conflicts, stale, resyncs;
    size_t attrs;           /* attributes the mirror tracks */
    const char *last_error;
} sb_qpp_stats_t;

#endif
