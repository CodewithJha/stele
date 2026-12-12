/* SPDX-License-Identifier: Apache-2.0 */
#include "helpers.h"

#include <stdio.h>
#include <string.h>

int th_write_as(stele_tree_t *t, stele_node_t *obj, const char *text, stele_ocb_t *w,
                stele_wakelist_t *wake)
{
    stele_wbatch_t b;
    int rc = stele_parse_write(text, strlen(text), &t->lim, &b);
    if (rc)
        return rc;
    rc = stele_apply(t, obj, &b, w, wake);
    stele_wbatch_free(&b);
    return rc;
}

int th_write(stele_tree_t *t, stele_node_t *obj, const char *text)
{
    return th_write_as(t, obj, text, NULL, NULL);
}

const char *th_render(const stele_node_t *obj)
{
    static char buf[4][70000];
    static int k;
    char *b = buf[k++ & 3];
    size_t n = stele_render_full(obj, b, 69999);
    if (n > 69999)
        n = 0;
    b[n] = '\0';
    return b;
}

const char *th_attr(const stele_node_t *obj, const char *name)
{
    const stele_attr_t *a = stele_node_attr(obj, name);
    return a ? a->value : NULL;
}

void th_rec_str(const stele_jrec_t *rec, char *out, size_t cap)
{
    static const char *const names[] = {"?", "OBJ_CREATE", "OBJ_DELETE", "DIR_CREATE",
                                        "DIR_DELETE", "WRITE", "TRUNCATE",
                                        "OBJ_NOPERSIST", "OBJ_IMAGE"};
    size_t pos = (size_t)snprintf(out, cap, "%s %s", names[rec->type], rec->path);
    for (size_t i = 0; i < rec->batch.n && pos < cap; i++) {
        const stele_op_t *op = &rec->batch.ops[i];
        static const char kc[] = "?SDAR";
        if (op->kind == STELE_OP_DEL)
            pos += (size_t)snprintf(out + pos, cap - pos, " [D %s]", op->name);
        else
            pos += (size_t)snprintf(out + pos, cap - pos, " [%c %s:%s:%.*s]",
                                    kc[op->kind], op->name, op->enc, (int)op->vlen,
                                    op->val);
    }
}

int th_jhook(void *ctx, stele_tree_t *t, const stele_jrec_t *rec, uint64_t *seq)
{
    th_rec_log_t *l = ctx;
    (void)t;
    if (l->fail_with)
        return l->fail_with;
    if (l->n < 256)
        th_rec_str(rec, l->lines[l->n], sizeof l->lines[0]);
    l->n++;
    *seq = ++l->next_seq;
    return 0;
}

uint64_t th_clock(void *ctx)
{
    uint64_t *v = ctx;
    return *v += 1000;
}
