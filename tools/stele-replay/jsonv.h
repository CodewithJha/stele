/* SPDX-License-Identifier: Apache-2.0 */
#ifndef STELE_REPLAY_JSONV_H
#define STELE_REPLAY_JSONV_H

#include <stddef.h>

/* A small strict JSON reader (RFC 8259) for .stelerec lines and for the
 * tests of the event serialiser. Not a general-purpose library: depth is
 * limited and duplicate object keys are errors. */

typedef enum jv_type { JV_NULL, JV_BOOL, JV_NUM, JV_STR, JV_ARR, JV_OBJ } jv_type_t;

typedef struct jv {
    int type;
    int b;
    double num;
    int is_int;          /* number without fraction or exponent that fits long long */
    long long ival;
    char *str;           /* JV_STR, NUL terminated, may contain NUL bytes (slen tells) */
    size_t slen;
    struct jv *items;    /* JV_ARR, JV_OBJ */
    char **keys;         /* JV_OBJ, parallel to items */
    size_t n;
} jv_t;

#define JV_MAX_DEPTH 32

/* Returns a tree (free with jv_free) or NULL with "offset N: message" in err. */
jv_t *jv_parse(const char *s, size_t n, char *err, size_t errcap);
void jv_free(jv_t *v);
/* Member of an object, or NULL. */
const jv_t *jv_get(const jv_t *obj, const char *key);
int jv_is_str(const jv_t *v);
int jv_is_int(const jv_t *v);

#endif
