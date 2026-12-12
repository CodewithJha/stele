/* SPDX-License-Identifier: Apache-2.0 */
/* Soak harness (T-SOAK-001): shared declarations. One workload driver, two
 * backends: "fs" talks to a mounted steled through plain POSIX calls (the
 * QNX guest, /pps), "core" runs the portable Stele core in-process (host). */
#ifndef SOAK_H
#define SOAK_H

#include <stddef.h>
#include <stdint.h>

#define SK_PATHMAX 192
#define SK_BUF 8192

typedef struct sk_backend {
    const char *name;
    /* All paths are relative to the mount, with a leading '/'. Every call
     * returns 0 or an errno value. */
    int (*mkdir)(const char *path);
    /* Writes text (attribute lines) to the object, creating it first when
     * create is set. sync asks for an fsync() of the descriptor afterwards. */
    int (*write)(const char *path, const char *text, int create, int sync);
    int (*read)(const char *path, char *buf, size_t cap, size_t *n);
    int (*unlink)(const char *path);
    /* Calls cb(name) for each child of a directory. */
    int (*list)(const char *path, void (*cb)(void *ctx, const char *name), void *ctx);
    /* Subscriber on path?wait,delta (or ?delta when passive: never read). */
    void *(*sub_open)(const char *path, int passive);
    /* Bytes read, 0 on timeout, negative errno. */
    long (*sub_read)(void *sub, char *buf, size_t cap, int timeout_ms);
    void (*sub_close)(void *sub);
} sk_backend_t;

extern const sk_backend_t sk_fs_backend;
extern const sk_backend_t sk_core_backend;

/* fs backend: directory the mount is at */
void sk_fs_set_mount(const char *mnt);

/* core backend */
typedef struct sk_core_cfg {
    const char *persist_dir;
    int sync;                 /* STELE_SYNC_* */
    unsigned group_ms;
} sk_core_cfg_t;
int sk_core_start(const sk_core_cfg_t *cfg);
/* Orderly stop (snapshot) and recover again from the files. */
int sk_core_restart(void);
void sk_core_stop(void);
int sk_core_compact(void);
/* One persist-thread step: group fsync, compaction triggers. */
int sk_core_tick(void);
/* Compactions completed in this process since start. */
uint64_t sk_core_compactions(void);

/* sample.c: process and disk figures for the CSV */
typedef struct sk_proc {
    long rss_kb, fds, threads;   /* -1 when not available */
    long vm_kb, maps;            /* total mapped size and number of mappings, -1 when not available */
} sk_proc_t;
/* proc_cmd: shell command that prints "rss_kb fds threads" (QNX guest); else
 * /proc/<pid> (pid 0: this process). */
void sk_proc_stats(const char *proc_cmd, long pid, sk_proc_t *out);
/* Sizes of "journal" and "snapshot" in dir, the sum of all regular files in
 * it, and the generation in the snapshot header (-1 without one). */
void sk_disk_stats(const char *dir, long long *journal, long long *snapshot, long long *total,
                   long long *snap_gen);

void sk_usleep(long us);

/* model.c: independent check of the write log */
typedef struct sk_verify_result {
    long objects, attrs, bad_objects, missing, extra, bad_attrs;
    long unreadable;
    char first_error[256];
} sk_verify_result_t;

/* Replays the log at logpath into a model and compares every object and
 * directory with the backend. skip_n: attributes written with the [n]
 * qualifier are not expected (after a restart). */
int sk_verify(const sk_backend_t *be, const char *logpath, int skip_n, sk_verify_result_t *r);

#endif
