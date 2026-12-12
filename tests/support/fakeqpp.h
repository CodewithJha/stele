/* SPDX-License-Identifier: Apache-2.0 */
/* FAKE QPP. An in-memory stand-in for the QPP file interface, used by the host tests of
 * the QPP mirror. It is not QPP and proves nothing about QPP. It follows what the QPP
 * source (docs/design/qpp-mirror.md section 1) says about names, datatypes and text, so the
 * mirror's logic can be tested without a QNX guest; the real service is covered by the
 * guest tests in docs/evidence/qpp/. */
#ifndef STELE_TEST_FAKEQPP_H
#define STELE_TEST_FAKEQPP_H

#include <stddef.h>

#include "qpp_io.h"

typedef struct fq fq_t;

fq_t *fq_new(const char *mount);
void fq_free(fq_t *f);
sb_qpp_io_t fq_io(fq_t *f);

/* The mount appears or disappears. Going down loses everything, like a restarted QPP. */
void fq_set_up(fq_t *f, int up);
/* Next n put() calls fail with err (0 clears). */
void fq_fail_puts(fq_t *f, int n, int err);
/* Every remove_file() fails with err (0 clears). */
void fq_fail_unlink(fq_t *f, int err);
/* Creates a value file directly (parents must exist). */
int fq_preload(fq_t *f, const char *path, const char *datatype, const char *text);

int fq_is_dir(const fq_t *f, const char *path);
/* 1 and the datatype and text when the value file exists; the text is valid until the next change. */
int fq_get(const fq_t *f, const char *path, const char **datatype, const char **text);
int fq_n_puts(const fq_t *f);       /* successful put() calls */
int fq_n_put_calls(const fq_t *f);  /* all put() calls */
int fq_n_files(const fq_t *f);

#endif
