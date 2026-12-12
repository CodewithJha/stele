/* SPDX-License-Identifier: Apache-2.0 */
/* T-UNIT-012: journal.c CRC32 and the worked example of PERSISTENCE.md 3.6 */
#include <errno.h>
#include <stdio.h>
#include <string.h>

#include "../tap.h"
#include "stele/journal.h"

/* The 71 bytes of the hex dump in PERSISTENCE.md section 3.6, typed from the
 * document and independent of the encoder. */
static const uint8_t example[71] = {
    0x53, 0x52, 0x45, 0x43, 0x01, 0x05, 0x00, 0x00, 0x27, 0x00, 0x00, 0x00, 0xb4, 0x04, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x15, 0xcd, 0x06, 0x78, 0xd4, 0xe9, 0xee, 0x18, 0x10, 0x00, 0x64, 0x65,
    0x6d, 0x6f, 0x2f, 0x68, 0x76, 0x61, 0x63, 0x2f, 0x73, 0x74, 0x61, 0x74, 0x75, 0x73, 0x01, 0x00,
    0x01, 0x06, 0x00, 0x74, 0x65, 0x6d, 0x70, 0x5f, 0x63, 0x01, 0x6e, 0x04, 0x00, 0x00, 0x00, 0x32,
    0x32, 0x2e, 0x30, 0xed, 0x70, 0x85, 0xf2,
};

static void unit_012(void)
{
    T_BEGIN("T-UNIT-012", "journal.c: CRC32 check value and the worked example byte for byte");

    /* CRC32 */
    CHECK_EQ(stele_crc32("123456789", 9), 0xCBF43926u);
    CHECK_EQ(stele_crc32("", 0), 0);
    CHECK_EQ(stele_crc32("a", 1), 0xE8B7BE43u);
    uint32_t c = stele_crc32_update(0, "1234", 4);
    CHECK_EQ(stele_crc32_update(c, "56789", 5), 0xCBF43926u);   /* incremental */

    /* worked example: encode */
    stele_jrec_t r;
    memset(&r, 0, sizeof r);
    r.type = STELE_R_WRITE;
    r.path = (char *)"demo/hvac/status";
    stele_wbatch_init(&r.batch);
    CHECK_EQ(stele_wbatch_add(&r.batch, STELE_OP_SET, "temp_c", 6, "n", 1, "22.0", 4, 0, 0), 0);
    stele_sbuf_t sb;
    stele_sbuf_init(&sb);
    CHECK_EQ(stele_rec_encode(&r, 1204, 1796630400123456789ull, &sb), 0);
    CHECK_EQ(sb.len, 71);
    CHECK_MEM(sb.p, example, 71);
    CHECK_EQ(stele_get_u32((const uint8_t *)sb.p + 67), 0xF28570EDu);
    CHECK_EQ(stele_crc32(example, 67), 0xF28570EDu);
    stele_wbatch_free(&r.batch);

    /* worked example: decode */
    stele_rec_hdr_t h;
    CHECK_EQ(stele_rec_parse_header(example, &h), 0);
    CHECK_EQ(h.type, STELE_R_WRITE);
    CHECK_EQ(h.payload_len, 39);
    CHECK_EQ(h.seq, 1204);
    CHECK(h.time_ns == 1796630400123456789ull);
    stele_jrec_t d;
    CHECK_EQ(stele_rec_decode_payload(h.type, example + 28, h.payload_len, &d), 0);
    CHECK_STR(d.path, "demo/hvac/status");
    CHECK_EQ(d.batch.n, 1);
    if (d.batch.n == 1) {
        CHECK_EQ(d.batch.ops[0].kind, STELE_OP_SET);
        CHECK_STR(d.batch.ops[0].name, "temp_c");
        CHECK_STR(d.batch.ops[0].enc, "n");
        CHECK_STR(d.batch.ops[0].val, "22.0");
    }
    stele_jrec_free(&d);

    /* strictness: a one-byte change in the header or a trailing byte is rejected */
    uint8_t bad[72];
    memcpy(bad, example, 71);
    bad[0] = 'X';
    CHECK_EQ(stele_rec_parse_header(bad, &h), EBADMSG);
    memcpy(bad, example, 71);
    bad[4] = 2;
    CHECK_EQ(stele_rec_parse_header(bad, &h), EBADMSG);
    memcpy(bad, example, 71);
    bad[6] = 1;
    CHECK_EQ(stele_rec_parse_header(bad, &h), EBADMSG);
    memcpy(bad, example, 71);
    stele_put_u32(bad + 8, 131041);
    CHECK_EQ(stele_rec_parse_header(bad, &h), EBADMSG);
    stele_put_u32(bad + 8, 0xFFFFFFF0u);
    CHECK_EQ(stele_rec_parse_header(bad, &h), EBADMSG);
    stele_put_u32(bad + 8, 131040);
    CHECK_EQ(stele_rec_parse_header(bad, &h), 0);
    memcpy(bad, example, 71);
    bad[5] = 9;
    CHECK_EQ(stele_rec_parse_header(bad, &h), EBADMSG);
    memcpy(bad, example + 28, 39);
    bad[39] = 0;
    CHECK_EQ(stele_rec_decode_payload(STELE_R_WRITE, bad, 40, &d), EBADMSG);
    CHECK_EQ(stele_rec_decode_payload(STELE_R_WRITE, example + 28, 38, &d), EBADMSG);

    /* file headers */
    uint8_t jh[STELE_JHDR_SIZE];
    uint64_t gen, base;
    stele_jhdr_encode(jh, 7, 1234);
    CHECK_MEM(jh, "STELEJNL", 8);
    CHECK_EQ(stele_jhdr_decode(jh, &gen, &base), 0);
    CHECK_EQ(gen, 7);
    CHECK_EQ(base, 1234);
    CHECK_EQ(stele_get_u32(jh + 36), stele_crc32(jh, 36));
    jh[20] ^= 1;
    CHECK_EQ(stele_jhdr_decode(jh, &gen, &base), EBADMSG);

    uint8_t sh[STELE_SHDR_SIZE];
    uint32_t no, nd;
    stele_shdr_encode(sh, 2, 99, 5, 3);
    CHECK_MEM(sh, "STELESNP", 8);
    CHECK_EQ(stele_shdr_decode(sh, &gen, &base, &no, &nd), 0);
    CHECK(gen == 2 && base == 99 && no == 5 && nd == 3);
    CHECK_EQ(stele_get_u32(sh + 44), stele_crc32(sh, 44));
    stele_shdr_encode(sh, 0, 99, 5, 3);   /* generation must be at least 1 */
    CHECK_EQ(stele_shdr_decode(sh, &gen, &base, &no, &nd), EBADMSG);

    uint8_t tr[STELE_STRL_SIZE];
    uint64_t cnt;
    uint32_t bc;
    stele_strl_encode(tr, 8, 0xDEADBEEF);
    CHECK_MEM(tr, "STELEEND", 8);
    CHECK_EQ(stele_strl_decode(tr, &cnt, &bc), 0);
    CHECK(cnt == 8 && bc == 0xDEADBEEFu);
    tr[9] ^= 4;
    CHECK_EQ(stele_strl_decode(tr, &cnt, &bc), EBADMSG);

    stele_sbuf_free(&sb);
    T_END();
}

int main(void)
{
    TAP_START("journal-codec");
    unit_012();
    return tap_finish();
}
