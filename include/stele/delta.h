/* SPDX-License-Identifier: Apache-2.0 */
#ifndef STELE_DELTA_H
#define STELE_DELTA_H

#include <stddef.h>
#include <stdint.h>

#include "stele/opts.h"
#include "stele/tree.h"

/* Per-OCB delta queues (ARCHITECTURE section 5.2, 6.1). The delta engine is
 * installed as the tree's event hook when the first OCB is opened. */

typedef enum stele_ocb_kind {
    STELE_OCB_OBJ = 1,   /* open on an object */
    STELE_OCB_ALL        /* open on a directory's ".all" */
} stele_ocb_kind_t;

typedef enum stele_ocb_state {
    STELE_OCB_IDLE = 0,
    STELE_OCB_PENDING,   /* something can be read */
    STELE_OCB_PURGED     /* queue was dropped; the next read resynchronises */
} stele_ocb_state_t;

typedef struct stele_dblock {
    struct stele_dblock *next;
    size_t len;
    size_t charged;      /* bytes counted against the backlog */
    int fullref;         /* data is the name of a child to render in full */
    char data[];
} stele_dblock_t;

struct stele_ocb {
    stele_tree_t *tree;
    stele_node_t *node;          /* object, or directory for ".all" */
    int kind;
    stele_open_opts_t opts;
    uint64_t seen_version;       /* last object version this OCB is up to date with */
    unsigned acc_r, acc_w;       /* counted in node->opens_r / opens_w */
    int opens_first;             /* ?opens: first read starts with "%@name.r,w" */
    int need_full;               /* first read or after a purge */
    int purged;
    stele_dblock_t *head, *tail;
    size_t dq_bytes;
    size_t backlog;              /* bytes */
    int prio;                    /* client priority, used to order wake-ups */
    void *user;                  /* for the QNX layer */
    uint64_t purge_count;
    stele_ocb_t *node_next;
    stele_ocb_t *tree_next, *tree_prev;
};

/* Opens an OCB on node (a directory means ".all"). Takes ownership of
 * opts->filter on success. Errors: ENOENT (node deleted), ENFILE (opens per
 * object or total OCB limit), ENOMEM. */
int stele_ocb_open(stele_tree_t *t, stele_node_t *node, stele_open_opts_t *opts,
                   stele_ocb_t **out);
void stele_ocb_close(stele_ocb_t *ocb);
/* ?opens: records the access mode of an object OCB (rd for O_RDONLY and
 * O_RDWR, wr for O_WRONLY and O_RDWR) and queues "%@name.r,w" for the other
 * OCBs of the object that were opened with ?opens. An OCB opened with ?opens
 * also gets the line for its own open, as the first thing its first read
 * returns (the full object follows on the next read). Call once, after open. */
void stele_ocb_set_access(stele_ocb_t *ocb, int rd, int wr, stele_wakelist_t *wake);
/* Like stele_ocb_close(), and wakes the readers that get a notification. */
void stele_ocb_close_w(stele_ocb_t *ocb, stele_wakelist_t *wake);

/* Would a read return data now? */
int stele_ocb_readable(const stele_ocb_t *ocb);
stele_ocb_state_t stele_ocb_state(const stele_ocb_t *ocb);

/* Drain as many complete queued blocks as fit in cap. *len gets the bytes
 * written. Returns EMSGSIZE, leaving the queue intact, if the first block
 * does not fit. An empty queue returns 0 with *len = 0. */
int stele_render_delta(stele_ocb_t *ocb, char *buf, size_t cap, size_t *len);

/* The read() rules of ARCHITECTURE section 6.1 for object and ".all" OCBs.
 * Returns 0 (possibly with *len = 0) or EMSGSIZE; on EMSGSIZE nothing is
 * consumed. */
int stele_ocb_read(stele_ocb_t *ocb, char *buf, size_t cap, size_t *len);

/* The tree event hook. */
void stele_delta_event(void *ctx, stele_tree_t *t, const stele_event_t *ev);

#endif
