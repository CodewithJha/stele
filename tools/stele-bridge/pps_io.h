/* SPDX-License-Identifier: Apache-2.0 */
#ifndef STELE_BRIDGE_PPS_IO_H
#define STELE_BRIDGE_PPS_IO_H

#include <stddef.h>
#include <stdint.h>

/* The bridge's view of /pps. Everything the bridge does to PPS goes through
 * this table, so the logic does not depend on a mounted /pps. Paths are
 * absolute, including the mount point ("/pps/demo/hvac/status"). Every call
 * returns 0 or an errno value.
 *
 * Implementations: pps_posix.c (real file descriptors, for /pps) and
 * pps_mem.c (in-process on top of libstelecore, for tests and simulators). */

typedef struct sb_pps_ops {
    /* Open an object, or a directory's ".all" (path ends in "/.all"), with
     * open options such as "delta" ("" for none). Opens never block. */
    int (*open)(void *ctx, const char *path, const char *opts, void **h);
    /* Reads what is available now. *len = 0 means nothing to read. EMSGSIZE:
     * cap is smaller than the next unit. Any other error: the handle is
     * unusable (for example steled restarted). */
    int (*read)(void *ctx, void *h, char *buf, size_t cap, size_t *len);
    void (*close)(void *ctx, void *h);
    /* Would read() return data now? */
    int (*ready)(void *ctx, void *h);
    /* File descriptor for poll(), or -1 when the implementation has none. */
    int (*fd)(void *ctx, void *h);
    /* Writes "<attr>:<enc>:<value>\n" as one write() to an existing object.
     * Never creates objects (ENOENT). */
    int (*write_attr)(void *ctx, const char *path, const char *attr, const char *enc,
                      const char *val, size_t vlen);
    /* Lists the children of a directory except names starting with '.'. */
    int (*list)(void *ctx, const char *dir,
                void (*cb)(void *user, const char *name, int is_dir), void *user);
    /* Stele change sequence number of an attribute, 0 when not available.
     * Optional (may be NULL): the public /pps text interface does not carry it. */
    uint64_t (*change_seq)(void *ctx, const char *path, const char *attr);
} sb_pps_ops_t;

typedef struct sb_pps {
    const sb_pps_ops_t *ops;
    void *ctx;
} sb_pps_t;

/* Real file descriptors. Written for QNX /pps; only exercised on the host
 * against plain files. Not tested on QNX. */
sb_pps_t sb_pps_posix(void);

#endif
