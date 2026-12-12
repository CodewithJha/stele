/* SPDX-License-Identifier: Apache-2.0 */
#ifndef STELE_OPTS_H
#define STELE_OPTS_H

#include <stddef.h>
#include <stdint.h>

#include "stele/attr.h"

/* Open options ("?wait,delta,f=temp_c<20") and ?f= filter expressions
 * (PPS-COMPAT C-36 to C-45, ARCHITECTURE section 13). */

typedef enum stele_cmp {
    STELE_CMP_NONE = 0,   /* attribute named, no comparison */
    STELE_CMP_LT,
    STELE_CMP_LE,
    STELE_CMP_GT,
    STELE_CMP_GE,
    STELE_CMP_EQ,         /* '=' and '==' */
    STELE_CMP_NE
} stele_cmp_t;

typedef struct stele_fspec {
    char *name;
    int del;              /* "-attr": matches a deletion of attr */
    int cmp;
    int is_int;           /* right side is a long long: integer comparison */
    long long ival;
    char *sval;           /* right side as text (escapes resolved) */
    size_t slen;
} stele_fspec_t;

typedef struct stele_filter {
    stele_fspec_t *spec;
    size_t n;
} stele_filter_t;

typedef struct stele_open_opts {
    unsigned wait, delta, deltadir, reflect, opens, nopersist;
    int has_verbose;
    int verbose;                  /* 0..9, 1 when given without a value */
    unsigned backlog_kb;          /* 0: use the limit default */
    int has_notify;
    char notify_id[STELE_NOTIFY_ID_MAX + 1];
    char notify_value[256];
    stele_filter_t *filter;       /* NULL when no f= was given */
} stele_open_opts_t;

/* Strict long long parse: optional '+' or '-', then decimal digits only.
 * Returns 0, EINVAL (syntax) or ERANGE (does not fit in long long). */
int stele_parse_int(const char *s, size_t len, long long *out);

/* Parse the text after the '?' of an open path. Returns 0, EINVAL (unknown
 * or malformed option) or ENOTSUP (documented but unsupported option:
 * crypt, server, flow, cred, hiwater, critical). On error *out is zeroed. */
int stele_parse_opts(const char *suffix, stele_open_opts_t *out);
void stele_open_opts_free(stele_open_opts_t *o);

/* Split "name?opts" at the first '?'. Returns a pointer to the option text
 * (possibly empty) or NULL when there is no '?'. *path_len is the length of
 * the part before the '?'. */
const char *stele_split_open_path(const char *path, size_t *path_len);

int stele_filter_parse(const char *s, size_t len, stele_filter_t **out);
void stele_filter_free(stele_filter_t *f);
/* Does this one change pass the filter? */
int stele_filter_match_chg(const stele_filter_t *f, const stele_attrchg_t *c);
/* Does any of the n changes pass the filter? */
int stele_filter_match(const stele_filter_t *f, const stele_attrchg_t *chg, size_t n);

#endif
