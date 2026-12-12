/* SPDX-License-Identifier: Apache-2.0 */
#ifndef STELE_REPLAY_RECORD_H
#define STELE_REPLAY_RECORD_H

#include <stddef.h>
#include <stdio.h>

#include "pps_io.h"

/* Record mode (docs/INSPECTOR-UI.md section 7.2): subscribe to directories'
 * ".all?delta" streams and write what they report as a .stelerec file. */

typedef struct srec_record_opts {
    sb_pps_t pps;
    /* Absolute paths of directories or of their ".all" ("/pps/demo/hvac"). */
    const char *const *dirs;
    size_t ndirs;
    const char *label;            /* header label (the first dir when NULL) */
    double duration_s;            /* stop after this long; 0 means one pass */
    double t0;                    /* header t0; the current time when 0 */
    /* Called after every read pass, so a test can make changes between
     * passes without a thread. May be NULL. */
    void (*between)(void *ctx, int pass);
    void *between_ctx;
    int max_passes;               /* 0: no limit (duration still applies) */
    /* Clock, CLOCK_REALTIME when NULL. */
    double (*now_s)(void *ctx);
    void *now_ctx;
} srec_record_opts_t;

typedef struct srec_record_stats {
    size_t lines;        /* recording lines written (without the header) */
    size_t purges;       /* purge markers seen */
    size_t bad;          /* malformed delta lines skipped */
    size_t reads;        /* read() calls that returned data */
    int err;             /* first error from the PPS interface, 0 if none */
} srec_record_stats_t;

/* Writes the header and one recording line per delta block to out. Opens
 * each dir with "?delta"; blocks carry the dt of the read that returned
 * them. Returns 0 or an errno value. */
int srec_record(const srec_record_opts_t *o, FILE *out, srec_record_stats_t *st);

#endif
