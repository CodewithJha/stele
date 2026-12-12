/* SPDX-License-Identifier: Apache-2.0 */
#ifndef STELE_TREE_H
#define STELE_TREE_H

#include <stddef.h>
#include <stdint.h>

#include "stele/attr.h"
#include "stele/limits.h"

/* The in-memory object tree. All functions return 0 or an errno value
 * (ARCHITECTURE section 13). Nothing here locks: the caller serialises
 * access (the QNX layer holds tree_lock). */

struct stele_ocb;
typedef struct stele_ocb stele_ocb_t;
typedef struct stele_tree stele_tree_t;
typedef struct stele_node stele_node_t;

struct stele_node {
    char *name;                 /* "" for the root */
    stele_node_t *parent;
    int is_dir;
    int deleted;                /* detached, kept alive while OCBs use it */
    unsigned nopersist;         /* object qualifier [n] */
    unsigned depth;             /* components from the root */
    uint32_t mode, uid, gid;
    uint64_t version;           /* incremented on every change */
    uint64_t mtime_ns;
    uint64_t last_seq;

    /* directory */
    stele_node_t *first_child, *last_child;
    stele_node_t *next, *prev;  /* sibling list in insertion order */
    stele_node_t **buckets;     /* hash table by name */
    size_t nbuckets;
    stele_node_t *hnext;
    size_t nchildren;

    /* object */
    stele_attr_t *attrs;        /* insertion order */
    size_t nattrs, cattrs;
    uint64_t data_bytes;        /* serialised size of the attribute lines */

    /* open control blocks attached to this node (delta.c) */
    stele_ocb_t *subs;
    size_t nsubs;
    /* ?opens (PPS-COMPAT C-35): descriptors by access mode, and how many of
     * the OCBs were opened with ?opens. Never persisted. */
    unsigned opens_r, opens_w, nopens_sub;
};

/* OCBs that became readable during one call, highest client priority first. */
typedef struct stele_wakelist {
    stele_ocb_t **ocb;
    size_t n, cap;
} stele_wakelist_t;

void stele_wakelist_init(stele_wakelist_t *w);
void stele_wakelist_free(stele_wakelist_t *w);
int stele_wakelist_add(stele_wakelist_t *w, stele_ocb_t *o);

/* Persistent-projection records (PERSISTENCE section 3.3). The tree builds
 * them, journal.c encodes and decodes them. */
enum {
    STELE_R_OBJ_CREATE = 1,
    STELE_R_OBJ_DELETE = 2,
    STELE_R_DIR_CREATE = 3,
    STELE_R_DIR_DELETE = 4,
    STELE_R_WRITE = 5,
    STELE_R_TRUNCATE = 6,
    STELE_R_OBJ_NOPERSIST = 7,
    STELE_R_OBJ_IMAGE = 8
};

typedef struct stele_jrec {
    int type;
    char *path;
    uint32_t mode, uid, gid;
    stele_wbatch_t batch;   /* WRITE operations or OBJ_IMAGE attributes (SET) */
} stele_jrec_t;

void stele_jrec_free(stele_jrec_t *r);

enum {
    STELE_EV_CREATE = 1,
    STELE_EV_MKDIR,
    STELE_EV_UNLINK,
    STELE_EV_RMDIR,
    STELE_EV_WRITE,
    STELE_EV_TRUNCATE
};

typedef struct stele_event {
    int kind;
    stele_node_t *node;
    stele_node_t *dir;                /* parent directory of node */
    const stele_attrchg_t *chg;       /* EV_WRITE: changed attributes */
    size_t nchg;
    stele_ocb_t *writer;              /* OCB that made the change, or NULL */
    uint64_t v0, v1;                  /* object version before and after */
    stele_wakelist_t *wake;
} stele_event_t;

/* Called before a persistent change is applied. It must make the record
 * durable per the sync policy (journal.c), assign *seq and return 0, or
 * return an errno, in which case nothing is changed. */
typedef int (*stele_jhook_fn)(void *ctx, stele_tree_t *t, const stele_jrec_t *rec,
                              uint64_t *seq);
/* Called after a change has been applied (delta fan-out, delta.c). */
typedef void (*stele_ehook_fn)(void *ctx, stele_tree_t *t, const stele_event_t *ev);

/* Called after an OCB's delta queue was purged (backlog exceeded, or the
 * largest queue chosen by backlog_total). dropped is the number of queued
 * bytes that were thrown away. Added for the event stream (docs/DECISIONS.md
 * D-36); the core itself never sets it. */
typedef void (*stele_pghook_fn)(void *ctx, stele_tree_t *t, stele_ocb_t *ocb,
                                size_t dropped);

struct stele_journal;

struct stele_tree {
    stele_limits_t lim;
    stele_node_t *root;
    size_t nobjects, ndirs;
    uint64_t mem_used;
    uint64_t last_seq;                /* last journal sequence number */
    uint64_t (*now_ns)(void *);
    void *now_ctx;
    stele_jhook_fn jhook;
    void *jctx;
    stele_ehook_fn ehook;
    void *ectx;
    stele_pghook_fn pghook;
    void *pgctx;
    stele_ocb_t *ocbs;                /* every open OCB */
    size_t nocbs;
    uint64_t dq_total;                /* bytes queued across all OCBs */
    struct stele_journal *journal;
};

/* lim may be NULL for the defaults. */
stele_tree_t *stele_tree_new(const stele_limits_t *lim);
/* OCBs must be closed first. Does not touch persistent files. */
void stele_tree_free(stele_tree_t *t);
void stele_tree_set_clock(stele_tree_t *t, uint64_t (*now)(void *), void *ctx);
void stele_tree_set_hooks(stele_tree_t *t, stele_jhook_fn jh, void *jctx,
                          stele_ehook_fn eh, void *ectx);
void stele_tree_set_purge_hook(stele_tree_t *t, stele_pghook_fn fn, void *ctx);
uint64_t stele_tree_now(stele_tree_t *t);

stele_node_t *stele_tree_root(stele_tree_t *t);
/* Path is relative to the mount point; a leading '/' is ignored. "" is the
 * root. Returns NULL if any component is missing. */
stele_node_t *stele_tree_lookup(stele_tree_t *t, const char *path);
stele_node_t *stele_node_child(const stele_node_t *dir, const char *name, size_t len);
const stele_attr_t *stele_node_attr(const stele_node_t *obj, const char *name);
/* Path of a node without leading slash; returns the length needed. */
size_t stele_node_path(const stele_node_t *n, char *buf, size_t cap);

int stele_tree_mkdir(stele_tree_t *t, const char *path, uint32_t mode, uint32_t uid,
                     uint32_t gid, stele_wakelist_t *wake, stele_node_t **out);
int stele_tree_rmdir(stele_tree_t *t, const char *path, stele_wakelist_t *wake);

#define STELE_CREATE_EXCL 1u
#define STELE_CREATE_NOPERSIST 2u
/* Creates an object, or returns the existing one unless EXCL is set. */
int stele_tree_create(stele_tree_t *t, const char *path, uint32_t mode, uint32_t uid,
                      uint32_t gid, unsigned flags, stele_wakelist_t *wake,
                      stele_node_t **out);
int stele_tree_unlink(stele_tree_t *t, const char *path, stele_wakelist_t *wake);

/* Apply a parsed write atomically: journal, merge, fan out deltas. On error
 * nothing changed. writer may be NULL. */
int stele_apply(stele_tree_t *t, stele_node_t *obj, const stele_wbatch_t *b,
                stele_ocb_t *writer, stele_wakelist_t *wake);
/* Remove all attributes (O_TRUNC, ftruncate). */
int stele_truncate(stele_tree_t *t, stele_node_t *obj, stele_ocb_t *writer,
                   stele_wakelist_t *wake);
/* ?nopersist at open: same as a write of "[n]@name". */
int stele_tree_set_nopersist(stele_tree_t *t, stele_node_t *obj, int nopersist,
                             stele_ocb_t *writer, stele_wakelist_t *wake);

/* Serialise an object: "[n]@name\n" then one line per attribute. Returns the
 * size needed; bytes are written only if everything fits. 0 for directories. */
size_t stele_render_full(const stele_node_t *obj, char *buf, size_t cap);

/* Apply a decoded journal record without hooks (recovery). seq and time_ns
 * come from the record. Any error means the record is corrupt. */
int stele_tree_replay(stele_tree_t *t, const stele_jrec_t *rec, uint64_t seq,
                      uint64_t time_ns);

/* Drop a reference taken by an OCB; frees a detached node when unused. */
void stele_node_release(stele_tree_t *t, stele_node_t *n);

#endif
