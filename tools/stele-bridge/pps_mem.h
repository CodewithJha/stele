/* SPDX-License-Identifier: Apache-2.0 */
#ifndef STELE_BRIDGE_PPS_MEM_H
#define STELE_BRIDGE_PPS_MEM_H

#include "pps_io.h"
#include "stele/tree.h"

/* In-process PPS access on top of libstelecore: OCBs from delta.c on a tree
 * the caller owns. Used by the tests and meant for a later host simulator. */

typedef struct sb_pps_mem sb_pps_mem_t;

sb_pps_mem_t *sb_pps_mem_new(stele_tree_t *tree, const char *mount);
/* Closes any OCB still open. The tree is not freed. */
void sb_pps_mem_free(sb_pps_mem_t *m);
sb_pps_t sb_pps_mem_iface(sb_pps_mem_t *m);

/* Simulates steled going away: while down, opens fail with ENOENT, and every
 * handle opened before keeps failing with EIO, also after the service is
 * back up (as descriptors of a restarted steled would). */
void sb_pps_mem_set_down(sb_pps_mem_t *m, int down);

unsigned sb_pps_mem_open_count(const sb_pps_mem_t *m);   /* handles currently open */
unsigned sb_pps_mem_write_count(const sb_pps_mem_t *m);  /* successful write_attr calls */

#endif
