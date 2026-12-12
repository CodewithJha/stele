/* SPDX-License-Identifier: Apache-2.0 */
#ifndef STELED_H
#define STELED_H

/* QNX layer of steled (ARCHITECTURE sections 2, 3, 6 and 7). This directory is
 * built only by "make qnx" with qcc. It has never been compiled for the host
 * (D-57). */

#ifndef __QNXNTO__
#error "src/qnx is QNX only: build it with qcc (make qnx)"
#endif

struct sr_ocb;
#define RESMGR_OCB_T struct sr_ocb
#define THREAD_POOL_PARAM_T dispatch_context_t

#include <pthread.h>
#include <stdint.h>
#include <sys/dispatch.h>
#include <sys/iofunc.h>
#include <sys/neutrino.h>

#include "stele/delta.h"
#include "stele/events.h"
#include "stele/journal.h"
#include "stele/tree.h"

enum { SR_DIR = 1, SR_OBJ, SR_ALL, SR_NOTIFY };

struct sr_group;

/* One open() on the mount. hdr must stay first (iofunc_ocb_t extension). */
typedef struct sr_ocb {
    iofunc_ocb_t hdr;
    iofunc_attr_t *attr;          /* per-open copy of the node's attributes */
    int kind;
    char *path;                   /* DIR: path below the mount, "" for the root */
    stele_ocb_t *core;            /* OBJ, ALL */
    iofunc_notify_t notify[3];    /* ionotify() arming, per descriptor */
    /* a held read (ARCHITECTURE 6.3) */
    int waiting;
    rcvid_t rcvid;
    size_t wsize;
    int wprio;
    /* .notify groups */
    struct sr_group *group;       /* NOTIFY: the group this descriptor owns */
    struct sr_group *member;      /* OBJ, ALL: group named by ?notify= */
    char mvalue[256];
    int first_done;               /* NOTIFY: group id already returned */
    struct sr_ocb *next, *prev;
} sr_ocb_t;

typedef struct sr_group {
    unsigned id;
    sr_ocb_t *owner;
    char *q;
    size_t qlen, qcap;
} sr_group_t;

typedef struct steled_cfg {
    const char *mount;
    const char *dir;
    int sync;
    unsigned group_ms;
    uid_t uid;
    gid_t gid;
    int drop;                     /* -U given or defaulted */
    stele_limits_t lim;
    int threads;
    int dynamic_pool;             /* -d: grow and shrink the pool (lo 2, hi 4) instead of a fixed size */
    unsigned stack_kb;            /* -k: stack of each pool thread in KiB, 0 = system default */
    int persist_prio;
    const char *evspec;
    const char *label;
    int rescue;
    int foreground;
    int verbose;
} steled_cfg_t;

typedef struct steled {
    steled_cfg_t cfg;
    stele_tree_t *tree;
    stele_ev_t *ev;
    pthread_mutex_t lock;         /* tree_lock, priority inheritance */
    dispatch_t *dpp;
    int resmgr_id;
    sr_ocb_t *ocbs;
    size_t ngroups;
    unsigned next_group;
    volatile int stopping;
} steled_t;

extern steled_t G;

void sr_log(int level, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static inline void sr_lock(void) { pthread_mutex_lock(&G.lock); }
static inline void sr_unlock(void) { pthread_mutex_unlock(&G.lock); }

/* Replies that are sent after tree_lock is released. */
typedef struct sr_reply {
    rcvid_t rcvid;
    int err;                      /* 0: reply with buf */
    size_t len;
    char *buf;
} sr_reply_t;

typedef struct sr_batch {
    sr_reply_t *r;
    size_t n, cap;
} sr_batch_t;

void sr_batch_flush(sr_batch_t *b);

/* resmgr.c */
int sr_resmgr_attach(void);
void sr_resmgr_stop(void);             /* detach, reply EINTR to held reads */
void sr_after_change(sr_batch_t *b, stele_wakelist_t *w);   /* tree_lock held */
int sr_batch_add(sr_batch_t *b, rcvid_t rcvid, int err, char *buf, size_t len);
void sr_serve_waiter(sr_ocb_t *o, sr_batch_t *b);          /* tree_lock held */

/* notify.c */
int sr_io_notify(resmgr_context_t *ctp, io_notify_t *msg, sr_ocb_t *ocb);
int sr_readable(sr_ocb_t *o);
void sr_notify_trigger(sr_ocb_t *o);                        /* tree_lock held */
sr_group_t *sr_group_new(sr_ocb_t *owner);                  /* tree_lock held */
sr_group_t *sr_group_find(const char *id, size_t len);
void sr_group_free(sr_group_t *g);                          /* tree_lock held */
void sr_group_member_ready(sr_ocb_t *m, sr_batch_t *b);     /* became readable */
void sr_group_member_gone(sr_ocb_t *m, sr_batch_t *b);
void sr_group_member_attach(sr_ocb_t *m, sr_group_t *g, const char *value, sr_batch_t *b);
int sr_group_read(sr_ocb_t *o, char *buf, size_t cap, size_t *len);

#endif
