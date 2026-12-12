/* SPDX-License-Identifier: Apache-2.0 */
/* T-PPS-RT-001 to T-PPS-RT-002: seeded random round trips through the encoder and decoder */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include <sys/pps.h>

#include "../tap.h"

static uint64_t rng;

static unsigned rnd(unsigned n)
{
    rng = rng * 6364136223846793005ULL + 1442695040888963407ULL;
    return (unsigned)((rng >> 33) % n);
}

static void rand_string(char *out, size_t max)
{
    static const char alphabet[] = "abcXYZ019 :;,.{}[]\"\\/\t\n\r\x01\x1f\x7f-+#@%*|\xc3\xa9\xe2\x82\xac";
    size_t n = rnd((unsigned)max);
    size_t k = 0;
    while (k < n) {
        size_t pick = rnd((unsigned)sizeof alphabet - 1);
        /* keep the two-byte and three-byte sequences whole */
        if ((unsigned char)alphabet[pick] == 0xc3 && pick + 1 < sizeof alphabet) {
            out[k++] = alphabet[pick];
            out[k++] = alphabet[pick + 1];
        } else if ((unsigned char)alphabet[pick] == 0xe2) {
            out[k++] = alphabet[pick];
            out[k++] = alphabet[pick + 1];
            out[k++] = alphabet[pick + 2];
        } else if ((unsigned char)alphabet[pick] < 0x80) {
            out[k++] = alphabet[pick];
        }
    }
    out[k] = '\0';
}

static void add_value(pps_encoder_t *e, const char *name, int depth)
{
    char str[72];
    switch (rnd(depth >= 3 ? 6 : 8)) {
    case 0: pps_encoder_add_bool(e, name, rnd(2)); break;
    case 1: pps_encoder_add_int(e, name, (int)rnd(2000000) - 1000000); break;
    case 2: pps_encoder_add_int64(e, name, ((int64_t)rnd(1u << 31) << 20) - ((int64_t)1 << 49)); break;
    case 3: pps_encoder_add_double(e, name, ((double)rnd(1u << 30) - (double)(1u << 29)) / 1024.5 + 0.25); break;
    case 4: rand_string(str, 60); pps_encoder_add_string(e, name, str); break;
    case 5: pps_encoder_add_null(e, name); break;
    case 6: {
        unsigned n = rnd(5);
        pps_encoder_start_array(e, name);
        while (n--)
            add_value(e, NULL, depth + 1);
        pps_encoder_end_array(e);
        break;
    }
    default: {
        unsigned n = rnd(5);
        pps_encoder_start_object(e, name);
        for (unsigned i = 0; i < n; i++) {
            char key[32];
            snprintf(key, sizeof key, "k%u_%u", i, rnd(100));
            add_value(e, key, depth + 1);
        }
        pps_encoder_end_object(e);
    }
    }
}

/* Same seed gives the same sequence of calls. */
static void build(pps_encoder_t *e, uint64_t seed, bool header)
{
    unsigned n;
    rng = seed;
    n = 1 + rnd(8);
    if (header)
        pps_encoder_start_object(e, "@obj");
    for (unsigned i = 0; i < n; i++) {
        char key[32];
        snprintf(key, sizeof key, "attr%u", i);
        add_value(e, key, 0);
    }
    if (header)
        pps_encoder_end_object(e);
}

static void rt_001(void)
{
    int bad = 0;
    T_BEGIN("T-PPS-RT-001", "300 random trees: PPS text, decoded, re-encoded as JSON equals direct JSON");
    for (uint64_t seed = 1; seed <= 300; seed++) {
        pps_encoder_t pe, je, re;
        pps_decoder_t d;
        char *text;
        char *jtext;
        pps_encoder_initialize(&pe, false);
        pps_encoder_initialize(&je, true);
        pps_encoder_initialize(&re, true);
        build(&pe, seed, true);
        build(&je, seed, false);
        if (!pps_encoder_buffer(&pe) || !pps_encoder_buffer(&je)) {
            bad++;
            goto next;
        }
        text = malloc((size_t)pps_encoder_length(&pe) + 1);
        memcpy(text, pps_encoder_buffer(&pe), (size_t)pps_encoder_length(&pe) + 1);
        jtext = malloc((size_t)pps_encoder_length(&je) + 1);
        memcpy(jtext, pps_encoder_buffer(&je), (size_t)pps_encoder_length(&je) + 1);

        pps_decoder_initialize(&d, NULL);
        if (pps_decoder_parse_pps_str(&d, text) != PPS_DECODER_OK) {
            bad++;
            T_DIAG("seed %llu: parse failed", (unsigned long long)seed);
        } else {
            /* Copy every attribute of the object, in order, into the JSON encoder. */
            pps_decoder_push(&d, NULL);
            for (int i = 0, len = pps_decoder_length(&d); i < len; i++) {
                const char *nm;
                pps_decoder_goto_index(&d, i);
                nm = pps_decoder_name(&d);
                pps_encoder_add_from_decoder(&re, nm, &d, NULL);
            }
            if (!pps_encoder_buffer(&re) || strcmp(pps_encoder_buffer(&re), jtext) != 0) {
                bad++;
                T_DIAG("seed %llu: mismatch\n#  want %s\n#  got  %s", (unsigned long long)seed, jtext,
                       pps_encoder_buffer(&re) ? pps_encoder_buffer(&re) : "(null)");
            }
        }
        pps_decoder_cleanup(&d);
        free(text);
        free(jtext);
    next:
        pps_encoder_cleanup(&pe);
        pps_encoder_cleanup(&je);
        pps_encoder_cleanup(&re);
    }
    CHECK_EQ(bad, 0);
    T_END();
}

static void rt_002(void)
{
    int bad = 0;
    T_BEGIN("T-PPS-RT-002", "JSON text from the encoder decodes with the JSON parser and re-encodes identically");
    for (uint64_t seed = 1000; seed < 1300; seed++) {
        pps_encoder_t je, re;
        pps_decoder_t d;
        char *text;
        pps_encoder_initialize(&je, true);
        pps_encoder_initialize(&re, true);
        build(&je, seed, false);
        text = malloc((size_t)pps_encoder_length(&je) + 1);
        memcpy(text, pps_encoder_buffer(&je), (size_t)pps_encoder_length(&je) + 1);
        pps_decoder_initialize(&d, NULL);
        if (pps_decoder_parse_json_str(&d, text) != PPS_DECODER_OK) {
            bad++;
        } else {
            pps_encoder_add_from_decoder(&re, "x", &d, NULL);
            /* The root object is wrapped once more under "x". */
            char *want = malloc(strlen(pps_encoder_buffer(&je)) + 16);
            sprintf(want, "{\"x\":%s}", pps_encoder_buffer(&je));
            if (!pps_encoder_buffer(&re) || strcmp(pps_encoder_buffer(&re), want) != 0)
                bad++;
            free(want);
        }
        pps_decoder_cleanup(&d);
        free(text);
        pps_encoder_cleanup(&je);
        pps_encoder_cleanup(&re);
    }
    CHECK_EQ(bad, 0);
    T_END();
}

int main(void)
{
    TAP_START("pps_roundtrip");
    rt_001();
    rt_002();
    return tap_finish();
}
