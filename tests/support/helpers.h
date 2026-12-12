/* SPDX-License-Identifier: Apache-2.0 */
/* Small helpers shared by the host tests. */
#ifndef STELE_TEST_HELPERS_H
#define STELE_TEST_HELPERS_H

#include <stddef.h>
#include <stdint.h>

#include "stele/tree.h"

/* Parse text as a write payload and apply it to obj. Returns the errno. */
int th_write(stele_tree_t *t, stele_node_t *obj, const char *text);
int th_write_as(stele_tree_t *t, stele_node_t *obj, const char *text, stele_ocb_t *w,
                stele_wakelist_t *wake);

/* Full rendering of an object into a static buffer. */
const char *th_render(const stele_node_t *obj);

/* Value of an attribute or NULL. */
const char *th_attr(const stele_node_t *obj, const char *name);

/* Journal-record capture: a jhook that records a one-line summary of every
 * record and can be told to fail. */
typedef struct th_rec_log {
    char lines[256][512];
    int n;
    int fail_with;     /* errno to return, 0 for success */
    uint64_t next_seq; /* sequence numbers handed out, starting at 1 */
} th_rec_log_t;

int th_jhook(void *ctx, stele_tree_t *t, const stele_jrec_t *rec, uint64_t *seq);
void th_rec_str(const stele_jrec_t *rec, char *out, size_t cap);

/* Fixed clock for deterministic times. */
uint64_t th_clock(void *ctx);

#endif
