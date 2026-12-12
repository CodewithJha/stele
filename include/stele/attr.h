/* SPDX-License-Identifier: Apache-2.0 */
#ifndef STELE_ATTR_H
#define STELE_ATTR_H

#include <stddef.h>
#include <stdint.h>

#include "stele/limits.h"
#include "stele/util.h"

/* Qualifier bits. N: non-persistent. I: item-set operation (never stored as
 * state on read, see docs/DECISIONS.md). */
#define STELE_Q_N 1u
#define STELE_Q_I 2u

/* Stored attribute. The value is NUL terminated for convenience; vlen is the
 * authoritative length. */
typedef struct stele_attr {
    char *name;
    char enc[STELE_ENC_MAX + 1];
    char *value;
    size_t vlen;
    unsigned qual;       /* STELE_Q_N, STELE_Q_I (item set seen) */
    uint64_t last_seq;   /* journal sequence number of the last change */
} stele_attr_t;

/* One attribute change as seen by the delta engine and by filters. */
typedef struct stele_attrchg {
    const char *name;
    const char *enc;
    const char *value;
    size_t vlen;
    int deleted;
    unsigned qual;
} stele_attrchg_t;

typedef enum stele_line_kind {
    STELE_LINE_ATTR = 1,   /* [quals]name:enc:value */
    STELE_LINE_DEL,        /* -name */
    STELE_LINE_OBJ         /* [quals]@name */
} stele_line_kind_t;

/* A parsed line. All pointers refer into the input. */
typedef struct stele_line {
    int kind;
    unsigned qset;   /* qualifiers given without '-' */
    unsigned qclr;   /* qualifiers given with '-' */
    const char *name;
    size_t name_len;
    const char *enc;
    size_t enc_len;
    const char *val;
    size_t val_len;
} stele_line_t;

/* Name rules. Attribute names: [A-Za-z_][A-Za-z0-9_.]*, at most 255 bytes.
 * Object and directory names: no '@', '?', '/', newline, NUL, not empty, not
 * starting with '.', at most 255 bytes. Return 1 when valid. */
int stele_name_valid_attr(const char *s, size_t n);
int stele_name_valid_obj(const char *s, size_t n);
int stele_enc_valid(const char *s, size_t n);

/* Parse "[n]", "[-n]", "[i]", "[-i]" and comma lists such as "[n,-i]" at the
 * start of s. On success *used is the length including the brackets. Unknown
 * letters, empty lists, repeated or contradicting letters give EINVAL. */
int stele_qual_parse(const char *s, size_t len, size_t *used, unsigned *set,
                     unsigned *clr);

/* Parse one line without its newline. Returns 0, EINVAL (malformed, NUL,
 * newline inside), ENAMETOOLONG (name over 255 bytes) or EFBIG (value over
 * lim->value; lim may be NULL for the default). */
int stele_line_parse(const char *s, size_t len, const stele_limits_t *lim,
                     stele_line_t *out);

/* Render a parsed line including the trailing newline. Returns the size
 * needed; bytes are written only when everything fits. */
size_t stele_line_render(const stele_line_t *l, char *buf, size_t cap);

/* Render a stored attribute ("[n]name:enc:value\n"). Same size convention. */
size_t stele_attr_render(const stele_attr_t *a, char *buf, size_t cap);
size_t stele_chg_render(const stele_attrchg_t *c, char *buf, size_t cap);

/* Write batch (result of parsing one write() payload). */
typedef enum stele_op_kind {
    STELE_OP_SET = 1,
    STELE_OP_DEL = 2,
    STELE_OP_ITEM_ADD = 3,
    STELE_OP_ITEM_DEL = 4
} stele_op_kind_t;

typedef struct stele_op {
    int kind;
    char *name;
    char enc[STELE_ENC_MAX + 1];
    char *val;
    size_t vlen;
    unsigned qset;   /* STELE_Q_N only */
    unsigned qclr;   /* STELE_Q_N only */
} stele_op_t;

typedef struct stele_wbatch {
    stele_op_t *ops;
    size_t n;
    size_t cap;
    int has_obj;          /* an "@name" line was present */
    char *obj_name;
    unsigned oqset;       /* object qualifiers */
    unsigned oqclr;
    size_t bytes;         /* size of the payload this batch came from */
} stele_wbatch_t;

void stele_wbatch_init(stele_wbatch_t *b);
void stele_wbatch_free(stele_wbatch_t *b);
int stele_wbatch_add(stele_wbatch_t *b, int kind, const char *name,
                     size_t name_len, const char *enc, size_t enc_len,
                     const char *val, size_t val_len, unsigned qset,
                     unsigned qclr);

/* Parse a whole write() payload. All-or-nothing: on error the batch is empty
 * and the result is EINVAL, ENAMETOOLONG or EFBIG. lim may be NULL. */
int stele_parse_write(const char *buf, size_t len, const stele_limits_t *lim,
                      stele_wbatch_t *out);

/* Item-set arithmetic for [i] and [-i]. item is the written value; its last
 * byte is the separator. cur is the existing value. The result (the new
 * value) is appended to out. *changed tells whether it differs from cur.
 * EINVAL if item is empty or contains its own separator before the end. */
int stele_item_apply(int kind, const char *cur, size_t curlen,
                     const char *item, size_t itemlen, stele_sbuf_t *out,
                     int *changed);

#endif
