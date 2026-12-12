/* SPDX-License-Identifier: Apache-2.0 */
/* Shared helpers for the persistence and power-cut tests. */
#ifndef STELE_TEST_PT_H
#define STELE_TEST_PT_H

#include <stddef.h>
#include <stdint.h>

#include "fakefs.h"
#include "model.h"
#include "stele/journal.h"

#define PT_DIR "/p"

/* The 71-byte worked example of PERSISTENCE.md section 3.6. */
extern const uint8_t pt_worked_example[71];

typedef struct evlog {
    int j, cp, rc, err;
    stele_pevent_t last_rc, last_cp, last_err;
    char last_err_op[16];
    uint64_t clock;
} evlog_t;

void pt_event(void *ctx, const stele_pevent_t *ev);
uint64_t pt_clock(void *ctx);

void pt_opts(stele_persist_opts_t *o, ffs_t *f, evlog_t *ev, int sync);
/* Opens the tree in PT_DIR on f. rescue: -R. */
int pt_open(ffs_t *f, int sync, int rescue, evlog_t *ev, stele_tree_t **t,
            stele_recovery_t *info);

/* Journal boundaries seen while a workload runs: end[k] is the size of the
 * journal file after the k-th record, proj[k] the number of acknowledged
 * changes that produced the first k records. */
typedef struct jlog {
    long end[16384];
    int proj[16384];
    int n;
} jlog_t;

/* Runs the workload until it has n more acknowledged changes. Returns the
 * number of failed attempts (0 when everything succeeded). */
int pt_steps(wl_t *w, stele_tree_t *t, ffs_t *f, int n, jlog_t *jl);

/* Recovers a copy of f in the given restart mode and returns its dump text
 * (malloc'ed), or NULL when the open failed (then *err is set). */
char *pt_recover_dump(const ffs_t *f, int mode, uint64_t seed, int sync, int rescue,
                      stele_recovery_t *info, int *err);

/* Index i in 0..max such that wl_proj(w, i) equals text, or -1. */
int pt_find_proj(const wl_t *w, const char *text, int lo, int hi);

#endif
