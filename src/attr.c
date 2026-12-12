/* SPDX-License-Identifier: Apache-2.0 */
#include "stele/attr.h"

#include <errno.h>
#include <string.h>

static int is_alpha(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}

static int is_digit(char c)
{
    return c >= '0' && c <= '9';
}

int stele_name_valid_attr(const char *s, size_t n)
{
    if (n == 0 || n > STELE_NAME_MAX)
        return 0;
    for (size_t i = 0; i < n; i++) {
        char c = s[i];
        if (is_alpha(c) || c == '_')
            continue;
        if (i > 0 && (is_digit(c) || c == '.'))
            continue;
        return 0;
    }
    return 1;
}

int stele_name_valid_obj(const char *s, size_t n)
{
    if (n == 0 || n > STELE_NAME_MAX || s[0] == '.')
        return 0;
    for (size_t i = 0; i < n; i++) {
        char c = s[i];
        if (c == '@' || c == '?' || c == '/' || c == '\n' || c == '\0')
            return 0;
    }
    return 1;
}

int stele_enc_valid(const char *s, size_t n)
{
    if (n > STELE_ENC_MAX)
        return 0;
    for (size_t i = 0; i < n; i++)
        if (!((s[i] >= 'a' && s[i] <= 'z') || is_digit(s[i])))
            return 0;
    return 1;
}

int stele_qual_parse(const char *s, size_t len, size_t *used, unsigned *set,
                     unsigned *clr)
{
    if (len < 3 || s[0] != '[')
        return EINVAL;
    size_t i = 1;
    unsigned st = 0, cl = 0;
    for (;;) {
        int neg = 0;
        if (i < len && s[i] == '-') {
            neg = 1;
            i++;
        }
        if (i >= len)
            return EINVAL;
        unsigned bit;
        if (s[i] == 'n')
            bit = STELE_Q_N;
        else if (s[i] == 'i')
            bit = STELE_Q_I;
        else
            return EINVAL;
        if ((st | cl) & bit)
            return EINVAL;
        if (neg)
            cl |= bit;
        else
            st |= bit;
        i++;
        if (i >= len)
            return EINVAL;
        if (s[i] == ',') {
            i++;
            continue;
        }
        if (s[i] == ']') {
            i++;
            break;
        }
        return EINVAL;
    }
    *used = i;
    *set = st;
    *clr = cl;
    return 0;
}

int stele_line_parse(const char *s, size_t len, const stele_limits_t *lim,
                     stele_line_t *out)
{
    size_t vmax = lim ? lim->value : 32768;
    memset(out, 0, sizeof *out);
    if (len == 0 || memchr(s, '\0', len) || memchr(s, '\n', len))
        return EINVAL;

    size_t pos = 0;
    unsigned qset = 0, qclr = 0;
    if (s[0] == '[') {
        size_t used;
        int rc = stele_qual_parse(s, len, &used, &qset, &qclr);
        if (rc)
            return rc;
        pos = used;
    }
    if (pos >= len)
        return EINVAL;

    if (s[pos] == '-') {
        size_t n = len - pos - 1;
        if (qset || qclr)
            return EINVAL;
        if (n > STELE_NAME_MAX)
            return ENAMETOOLONG;
        if (!stele_name_valid_attr(s + pos + 1, n))
            return EINVAL;
        if (n == 6 && memcmp(s + pos + 1, "_opens", 6) == 0)
            return EPERM;
        out->kind = STELE_LINE_DEL;
        out->name = s + pos + 1;
        out->name_len = n;
        return 0;
    }

    if (s[pos] == '@') {
        size_t n = len - pos - 1;
        if (qset & STELE_Q_I || qclr & STELE_Q_I)
            return EINVAL;
        if (n > STELE_NAME_MAX)
            return ENAMETOOLONG;
        if (!stele_name_valid_obj(s + pos + 1, n))
            return EINVAL;
        out->kind = STELE_LINE_OBJ;
        out->qset = qset;
        out->qclr = qclr;
        out->name = s + pos + 1;
        out->name_len = n;
        return 0;
    }

    const char *p = s + pos;
    size_t rest = len - pos;
    const char *c1 = memchr(p, ':', rest);
    if (!c1)
        return EINVAL;
    size_t nlen = (size_t)(c1 - p);
    if (nlen > STELE_NAME_MAX)
        return ENAMETOOLONG;
    if (!stele_name_valid_attr(p, nlen))
        return EINVAL;
    if (nlen == 6 && memcmp(p, "_opens", 6) == 0)
        return EPERM;   /* maintained by steled, D-19 */
    const char *e = c1 + 1;
    size_t erest = rest - nlen - 1;
    const char *c2 = erest ? memchr(e, ':', erest) : NULL;
    if (!c2)
        return EINVAL;
    size_t elen = (size_t)(c2 - e);
    if (!stele_enc_valid(e, elen))
        return EINVAL;
    const char *v = c2 + 1;
    size_t vlen = erest - elen - 1;
    if (vlen > vmax)
        return EFBIG;

    out->kind = STELE_LINE_ATTR;
    out->qset = qset;
    out->qclr = qclr;
    out->name = p;
    out->name_len = nlen;
    out->enc = e;
    out->enc_len = elen;
    out->val = v;
    out->val_len = vlen;
    return 0;
}

static void put_quals(stele_out_t *o, unsigned qset, unsigned qclr)
{
    if (!qset && !qclr)
        return;
    int first = 1;
    stele_out_putc(o, '[');
    static const struct {
        unsigned bit;
        char c;
    } letters[] = {{STELE_Q_N, 'n'}, {STELE_Q_I, 'i'}};
    for (size_t k = 0; k < 2; k++) {
        if (qset & letters[k].bit) {
            if (!first)
                stele_out_putc(o, ',');
            stele_out_putc(o, letters[k].c);
            first = 0;
        }
        if (qclr & letters[k].bit) {
            if (!first)
                stele_out_putc(o, ',');
            stele_out_putc(o, '-');
            stele_out_putc(o, letters[k].c);
            first = 0;
        }
    }
    stele_out_putc(o, ']');
}

size_t stele_line_render(const stele_line_t *l, char *buf, size_t cap)
{
    stele_out_t o = {buf, cap, 0};
    switch (l->kind) {
    case STELE_LINE_DEL:
        stele_out_putc(&o, '-');
        stele_out_put(&o, l->name, l->name_len);
        break;
    case STELE_LINE_OBJ:
        put_quals(&o, l->qset, l->qclr);
        stele_out_putc(&o, '@');
        stele_out_put(&o, l->name, l->name_len);
        break;
    default:
        put_quals(&o, l->qset, l->qclr);
        stele_out_put(&o, l->name, l->name_len);
        stele_out_putc(&o, ':');
        stele_out_put(&o, l->enc, l->enc_len);
        stele_out_putc(&o, ':');
        stele_out_put(&o, l->val, l->val_len);
        break;
    }
    stele_out_putc(&o, '\n');
    return o.pos;
}

size_t stele_attr_render(const stele_attr_t *a, char *buf, size_t cap)
{
    stele_out_t o = {buf, cap, 0};
    put_quals(&o, a->qual & STELE_Q_N, 0);
    stele_out_put(&o, a->name, strlen(a->name));
    stele_out_putc(&o, ':');
    stele_out_put(&o, a->enc, strlen(a->enc));
    stele_out_putc(&o, ':');
    stele_out_put(&o, a->value, a->vlen);
    stele_out_putc(&o, '\n');
    return o.pos;
}

size_t stele_chg_render(const stele_attrchg_t *c, char *buf, size_t cap)
{
    stele_out_t o = {buf, cap, 0};
    if (c->deleted) {
        stele_out_putc(&o, '-');
        stele_out_put(&o, c->name, strlen(c->name));
    } else {
        put_quals(&o, c->qual & STELE_Q_N, 0);
        stele_out_put(&o, c->name, strlen(c->name));
        stele_out_putc(&o, ':');
        stele_out_put(&o, c->enc, strlen(c->enc));
        stele_out_putc(&o, ':');
        stele_out_put(&o, c->value, c->vlen);
    }
    stele_out_putc(&o, '\n');
    return o.pos;
}

void stele_wbatch_init(stele_wbatch_t *b)
{
    memset(b, 0, sizeof *b);
}

void stele_wbatch_free(stele_wbatch_t *b)
{
    for (size_t i = 0; i < b->n; i++) {
        stele_free(b->ops[i].name);
        stele_free(b->ops[i].val);
    }
    stele_free(b->ops);
    stele_free(b->obj_name);
    stele_wbatch_init(b);
}

int stele_wbatch_add(stele_wbatch_t *b, int kind, const char *name,
                     size_t name_len, const char *enc, size_t enc_len,
                     const char *val, size_t val_len, unsigned qset,
                     unsigned qclr)
{
    if (enc_len > STELE_ENC_MAX)
        return EINVAL;
    if (b->n == b->cap) {
        size_t cap = b->cap ? b->cap * 2 : 8;
        stele_op_t *ops = stele_realloc(b->ops, cap * sizeof *ops);
        if (!ops)
            return ENOMEM;
        b->ops = ops;
        b->cap = cap;
    }
    stele_op_t *op = &b->ops[b->n];
    memset(op, 0, sizeof *op);
    op->kind = kind;
    op->name = stele_strndup(name, name_len);
    op->val = stele_strndup(val ? val : "", val_len);
    if (!op->name || !op->val) {
        stele_free(op->name);
        stele_free(op->val);
        return ENOMEM;
    }
    if (enc_len)
        memcpy(op->enc, enc, enc_len);
    op->vlen = val_len;
    op->qset = qset & STELE_Q_N;
    op->qclr = qclr & STELE_Q_N;
    b->n++;
    return 0;
}

int stele_parse_write(const char *buf, size_t len, const stele_limits_t *lim,
                      stele_wbatch_t *out)
{
    size_t wmax = lim ? lim->write : 65536;
    int rc = 0;
    stele_wbatch_init(out);
    if (len > wmax)
        return EFBIG;
    if (len && memchr(buf, '\0', len))
        return EINVAL;
    out->bytes = len;

    size_t pos = 0;
    while (pos < len) {
        const char *nl = memchr(buf + pos, '\n', len - pos);
        size_t eol = nl ? (size_t)(nl - buf) : len;
        stele_line_t l;
        rc = stele_line_parse(buf + pos, eol - pos, lim, &l);
        if (rc)
            goto fail;
        if (l.kind == STELE_LINE_OBJ) {
            if (out->has_obj) {
                rc = EINVAL;
                goto fail;
            }
            out->obj_name = stele_strndup(l.name, l.name_len);
            if (!out->obj_name) {
                rc = ENOMEM;
                goto fail;
            }
            out->has_obj = 1;
            out->oqset = l.qset;
            out->oqclr = l.qclr;
        } else if (l.kind == STELE_LINE_DEL) {
            rc = stele_wbatch_add(out, STELE_OP_DEL, l.name, l.name_len, "", 0,
                                  "", 0, 0, 0);
            if (rc)
                goto fail;
        } else {
            int kind = STELE_OP_SET;
            if (l.qset & STELE_Q_I)
                kind = STELE_OP_ITEM_ADD;
            else if (l.qclr & STELE_Q_I)
                kind = STELE_OP_ITEM_DEL;
            if (kind != STELE_OP_SET && l.val_len == 0) {
                rc = EINVAL;
                goto fail;
            }
            rc = stele_wbatch_add(out, kind, l.name, l.name_len, l.enc,
                                  l.enc_len, l.val, l.val_len, l.qset, l.qclr);
            if (rc)
                goto fail;
        }
        pos = eol + 1;
    }
    return 0;

fail:
    stele_wbatch_free(out);
    return rc;
}

int stele_item_apply(int kind, const char *cur, size_t curlen,
                     const char *item, size_t itemlen, stele_sbuf_t *out,
                     int *changed)
{
    if (itemlen == 0)
        return EINVAL;
    char sep = item[itemlen - 1];
    size_t ilen = itemlen - 1;
    if (ilen && memchr(item, sep, ilen))
        return EINVAL;

    int found = 0;
    for (size_t start = 0; start < curlen;) {
        const char *e = memchr(cur + start, sep, curlen - start);
        size_t seg = e ? (size_t)(e - (cur + start)) : curlen - start;
        if (seg == ilen && (ilen == 0 || memcmp(cur + start, item, ilen) == 0))
            found = 1;
        start += seg + (e ? 1 : 0);
    }

    *changed = 0;
    if ((kind == STELE_OP_ITEM_ADD && found) ||
        (kind == STELE_OP_ITEM_DEL && !found)) {
        stele_sbuf_append(out, cur, curlen);
        return out->err;
    }

    for (size_t start = 0; start < curlen;) {
        const char *e = memchr(cur + start, sep, curlen - start);
        size_t seg = e ? (size_t)(e - (cur + start)) : curlen - start;
        int same = seg == ilen && (ilen == 0 || memcmp(cur + start, item, ilen) == 0);
        if (!(kind == STELE_OP_ITEM_DEL && same)) {
            stele_sbuf_append(out, cur + start, seg);
            stele_sbuf_putc(out, sep);
        }
        start += seg + (e ? 1 : 0);
    }
    if (kind == STELE_OP_ITEM_ADD)
        stele_sbuf_append(out, item, itemlen);
    *changed = 1;
    return out->err;
}
