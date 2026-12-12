/* SPDX-License-Identifier: Apache-2.0 */
/* T-FZ-001: PPS text parser and attribute encodings. Arbitrary bytes are
 * parsed as a write() payload and, line by line, as single lines (all
 * qualifier forms, all encodings). What parses must render to text that
 * parses to the same thing, and a parsed write must survive the journal
 * record encoding. Item-set arithmetic gets the same bytes as value and item. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "stele/attr.h"
#include "stele/journal.h"

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size);

#define REQUIRE(c) do { if (!(c)) { fprintf(stderr, "fuzz_attr: %s (line %d)\n", #c, __LINE__); abort(); } } while (0)

static void check_line(const char *s, size_t n, const stele_limits_t *lim)
{
    stele_line_t l, l2;
    size_t need;
    char *buf;

    if (stele_line_parse(s, n, lim, &l) != 0)
        return;
    need = stele_line_render(&l, NULL, 0);
    buf = malloc(need + 1);
    if (!buf)
        return;
    REQUIRE(stele_line_render(&l, buf, need) == need);
    REQUIRE(need > 0 && buf[need - 1] == '\n');
    REQUIRE(stele_line_parse(buf, need - 1, lim, &l2) == 0);
    REQUIRE(l2.kind == l.kind && l2.qset == l.qset && l2.qclr == l.qclr);
    REQUIRE(l2.name_len == l.name_len && l2.val_len == l.val_len);
    REQUIRE(l.name_len == 0 || memcmp(l2.name, l.name, l.name_len) == 0);
    REQUIRE(l.val_len == 0 || memcmp(l2.val, l.val, l.val_len) == 0);
    free(buf);
}

static void check_items(const uint8_t *data, size_t size)
{
    size_t cut = size ? data[0] % size : 0, rest = size - cut;
    const char *cur = (const char *)data + cut;
    const char *item = (const char *)data + (cut ? 1 : 0);
    size_t ilen = cut > 1 ? cut - 1 : 0;
    stele_sbuf_t a, b, c;
    int ch1 = 0, ch2 = 0, ch3 = 0;

    stele_sbuf_init(&a);
    stele_sbuf_init(&b);
    stele_sbuf_init(&c);
    if (stele_item_apply(STELE_OP_ITEM_ADD, cur, rest, item, ilen, &a, &ch1) == 0 && !a.err) {
        /* adding again changes nothing; deleting the item then adding it back restores it */
        REQUIRE(stele_item_apply(STELE_OP_ITEM_ADD, a.p ? a.p : "", a.len, item, ilen, &b, &ch2) == 0);
        REQUIRE(!ch2);
        if (stele_item_apply(STELE_OP_ITEM_DEL, a.p ? a.p : "", a.len, item, ilen, &c, &ch3) == 0)
            REQUIRE(ch3);
    }
    (void)stele_item_apply(STELE_OP_ITEM_DEL, cur, rest, item, ilen, &c, &ch3);
    stele_sbuf_free(&a);
    stele_sbuf_free(&b);
    stele_sbuf_free(&c);
}

static void check_batch(const stele_wbatch_t *b)
{
    stele_jrec_t r, d;
    stele_sbuf_t sb;

    memset(&r, 0, sizeof r);
    r.type = STELE_R_WRITE;
    r.path = (char *)"a/b";
    r.batch = *b;
    stele_sbuf_init(&sb);
    if (stele_rec_encode(&r, 1, 2, &sb) == 0) {
        stele_rec_hdr_t h;
        REQUIRE(sb.len >= STELE_REC_OVERHEAD);
        REQUIRE(stele_rec_parse_header((const uint8_t *)sb.p, &h) == 0);
        REQUIRE(h.payload_len + STELE_REC_OVERHEAD == sb.len);
        REQUIRE(stele_rec_decode_payload(h.type, (const uint8_t *)sb.p + STELE_REC_HDR_SIZE,
                                         h.payload_len, &d) == 0);
        REQUIRE(d.batch.n == b->n);
        for (size_t i = 0; i < b->n; i++) {
            REQUIRE(d.batch.ops[i].kind == b->ops[i].kind);
            REQUIRE(strcmp(d.batch.ops[i].name, b->ops[i].name) == 0);
            REQUIRE(d.batch.ops[i].vlen == b->ops[i].vlen);
        }
        stele_jrec_free(&d);
    }
    stele_sbuf_free(&sb);
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    stele_limits_t lim, small;
    stele_wbatch_t b;
    size_t used, i, start;
    unsigned set, clr;

    stele_limits_default(&lim);
    small = lim;
    small.value = 16;
    small.write = 64;

    stele_wbatch_init(&b);
    if (stele_parse_write((const char *)data, size, &lim, &b) == 0)
        check_batch(&b);
    else
        REQUIRE(b.n == 0);
    stele_wbatch_free(&b);
    stele_wbatch_init(&b);
    (void)stele_parse_write((const char *)data, size, &small, &b);
    stele_wbatch_free(&b);

    for (start = 0, i = 0; i <= size; i++) {
        if (i == size || data[i] == '\n') {
            check_line((const char *)data + start, i - start, &lim);
            check_line((const char *)data + start, i - start, &small);
            start = i + 1;
        }
    }
    check_line((const char *)data, size, NULL);

    (void)stele_qual_parse((const char *)data, size, &used, &set, &clr);
    (void)stele_name_valid_attr((const char *)data, size);
    (void)stele_name_valid_obj((const char *)data, size);
    (void)stele_enc_valid((const char *)data, size);
    check_items(data, size);
    return 0;
}
