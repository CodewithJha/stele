/* SPDX-License-Identifier: Apache-2.0 */
/* Reference model for the persistence tests.
 *
 * The workload generator makes random changes, applies each one to a real
 * tree through the public API, and (when the tree accepted it) to a
 * separate, deliberately simple model that keeps the full in-memory state.
 * The model never reads the tree. Its persistent projection after every
 * acknowledged change is the expected state for recovery. */
#ifndef STELE_TEST_MODEL_H
#define STELE_TEST_MODEL_H

#include <stddef.h>
#include <stdint.h>

#include "stele/tree.h"

typedef struct wl wl_t;

wl_t *wl_new(uint64_t seed);
void wl_free(wl_t *w);

/* One random change. Returns the errno of the real tree (0: acknowledged and
 * applied to the model). A change that failed is kept as wl_maybe(). */
int wl_step(wl_t *w, stele_tree_t *t);

int wl_acked(const wl_t *w);
/* Persistent projection after i acknowledged changes (0 is the empty tree). */
const char *wl_proj(const wl_t *w, int i);
/* Projection if the last failed change had been applied, or NULL. */
const char *wl_maybe(const wl_t *w);
/* Canonical text of a real tree: its directories, objects and attributes.
 * A non-persistent attribute or object in the tree makes the text start with
 * "!NONPERSISTENT". The caller frees the result. */
char *tree_dump(const stele_tree_t *t);

/* Small deterministic generator for the tests. */
uint64_t rng_next(uint64_t *s);

#endif
