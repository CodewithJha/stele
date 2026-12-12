/* SPDX-License-Identifier: Apache-2.0 */
/* T-PPS-ENC-001 to T-PPS-ENC-015: libstelepps encoder */
#include <float.h>
#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include <sys/pps.h>

#include "../tap.h"

static void enc_001(void)
{
    pps_encoder_t e;
    T_BEGIN("T-PPS-ENC-001", "documented gps example encodes as PPS text");
    pps_encoder_initialize(&e, false);
    CHECK_EQ(pps_encoder_start_object(&e, "@gps"), PPS_ENCODER_OK);
    CHECK_EQ(pps_encoder_add_double(&e, "speed", 65.412), PPS_ENCODER_OK);
    CHECK_EQ(pps_encoder_add_string(&e, "city", "Ottawa"), PPS_ENCODER_OK);
    CHECK_EQ(pps_encoder_start_object(&e, "position"), PPS_ENCODER_OK);
    CHECK_EQ(pps_encoder_add_double(&e, "longitude", -75.9041), PPS_ENCODER_OK);
    CHECK_EQ(pps_encoder_add_double(&e, "latitude", 45.6512), PPS_ENCODER_OK);
    CHECK_EQ(pps_encoder_end_object(&e), PPS_ENCODER_OK);
    CHECK_EQ(pps_encoder_end_object(&e), PPS_ENCODER_OK);
    CHECK_STR(pps_encoder_buffer(&e),
              "@gps\nspeed:n:65.412\ncity::Ottawa\n"
              "position:json:{\"longitude\":-75.9041,\"latitude\":45.6512}\n");
    CHECK_EQ(pps_encoder_length(&e), (int)strlen(pps_encoder_buffer(&e)));
    pps_encoder_cleanup(&e);
    T_END();
}

static void enc_002(void)
{
    pps_encoder_t e;
    T_BEGIN("T-PPS-ENC-002", "each scalar type at top level");
    pps_encoder_initialize(&e, false);
    pps_encoder_add_bool(&e, "t", true);
    pps_encoder_add_bool(&e, "f", false);
    pps_encoder_add_int(&e, "i", -42);
    pps_encoder_add_int64(&e, "big", INT64_MIN);
    pps_encoder_add_double(&e, "d", 0.1);
    pps_encoder_add_string(&e, "s", "");
    pps_encoder_add_null(&e, "z");
    CHECK_STR(pps_encoder_buffer(&e),
              "t:b:true\nf:b:false\ni:n:-42\nbig:n:-9223372036854775808\n"
              "d:n:0.1\ns::\nz:json:null\n");
    pps_encoder_cleanup(&e);
    T_END();
}

static void enc_003(void)
{
    pps_encoder_t e;
    T_BEGIN("T-PPS-ENC-003", "arrays, including nested arrays and objects in arrays");
    pps_encoder_initialize(&e, false);
    pps_encoder_start_object(&e, "@o");
    pps_encoder_start_array(&e, "a");
    pps_encoder_add_int(&e, NULL, 1);
    pps_encoder_add_string(&e, NULL, "two");
    pps_encoder_start_array(&e, NULL);
    pps_encoder_add_bool(&e, NULL, true);
    pps_encoder_end_array(&e);
    pps_encoder_start_object(&e, NULL);
    pps_encoder_add_null(&e, "k");
    pps_encoder_end_object(&e);
    pps_encoder_end_array(&e);
    pps_encoder_add_int(&e, "after", 7);
    pps_encoder_end_object(&e);
    CHECK_STR(pps_encoder_buffer(&e), "@o\na:json:[1,\"two\",[true],{\"k\":null}]\nafter:n:7\n");
    pps_encoder_cleanup(&e);
    T_END();
}

static void enc_004(void)
{
    pps_encoder_t e;
    T_BEGIN("T-PPS-ENC-004", "top-level array and plain-named object are json attributes; '@' names give headers");
    pps_encoder_initialize(&e, false);
    pps_encoder_start_array(&e, "urls");
    pps_encoder_add_string(&e, NULL, "u1");
    pps_encoder_end_array(&e);
    pps_encoder_start_object(&e, "a");
    pps_encoder_add_int(&e, "x", 1);
    pps_encoder_end_object(&e);
    pps_encoder_start_object(&e, "@b");
    pps_encoder_add_int(&e, "y", 2);
    pps_encoder_end_object(&e);
    pps_encoder_start_object(&e, "@c");
    pps_encoder_end_object(&e);
    CHECK_STR(pps_encoder_buffer(&e), "urls:json:[\"u1\"]\na:json:{\"x\":1}\n@b\ny:n:2\n@c\n");
    pps_encoder_cleanup(&e);
    T_END();
}

static void enc_005(void)
{
    pps_encoder_t e;
    T_BEGIN("T-PPS-ENC-005", "strings that need escaping are written as json");
    pps_encoder_initialize(&e, false);
    pps_encoder_add_string(&e, "plain", "a:b \"q\" \\ end");
    pps_encoder_add_string(&e, "nl", "l1\nl2\ttab");
    pps_encoder_add_string(&e, "ctl", "\x01\x7f");
    CHECK_STR(pps_encoder_buffer(&e),
              "plain::a:b \"q\" \\ end\nnl:json:\"l1\\nl2\\ttab\"\nctl:json:\"\\u0001\\u007f\"\n");
    pps_encoder_cleanup(&e);
    T_END();
}

static void enc_006(void)
{
    pps_encoder_t e;
    T_BEGIN("T-PPS-ENC-006", "json mode wraps everything in one object");
    pps_encoder_initialize(&e, true);
    CHECK_STR(pps_encoder_buffer(&e), "{}");
    pps_encoder_reset(&e);
    pps_encoder_add_string(&e, "msg", "hi\n\"x\"");
    pps_encoder_add_int(&e, "n", 3);
    pps_encoder_start_array(&e, "l");
    pps_encoder_add_double(&e, NULL, 1.5);
    pps_encoder_add_null(&e, NULL);
    pps_encoder_end_array(&e);
    CHECK_STR(pps_encoder_buffer(&e), "{\"msg\":\"hi\\n\\\"x\\\"\",\"n\":3,\"l\":[1.5,null]}");
    CHECK_EQ(pps_encoder_length(&e), (int)strlen(pps_encoder_buffer(&e)));
    /* Adding after reading the buffer continues the same object. */
    pps_encoder_add_bool(&e, "more", true);
    CHECK_STR(pps_encoder_buffer(&e), "{\"msg\":\"hi\\n\\\"x\\\"\",\"n\":3,\"l\":[1.5,null],\"more\":true}");
    pps_encoder_cleanup(&e);
    T_END();
}

static void enc_007(void)
{
    pps_encoder_t e;
    T_BEGIN("T-PPS-ENC-007", "doubles read back exactly and non-finite values are refused");
    static const double vals[] = {0.1, 1.0 / 3.0, 1e300, -1e-300, 123456789.123456789, DBL_MIN,
                                  DBL_MAX, 5e-324, 100.0, -0.5};
    for (size_t i = 0; i < sizeof vals / sizeof *vals; i++) {
        pps_encoder_initialize(&e, true);
        pps_encoder_add_double(&e, "v", vals[i]);
        const char *b = pps_encoder_buffer(&e);
        CHECK(b != NULL);
        if (b) {
            CHECK(strtod(b + 5, NULL) == vals[i]);
        }
        pps_encoder_cleanup(&e);
    }
    pps_encoder_initialize(&e, false);
    CHECK_EQ(pps_encoder_add_double(&e, "nan", NAN), PPS_ENCODER_INVALID_VALUE);
    CHECK(pps_encoder_buffer(&e) == NULL);
    pps_encoder_reset(&e);
    CHECK_EQ(pps_encoder_add_double(&e, "inf", INFINITY), PPS_ENCODER_INVALID_VALUE);
    pps_encoder_cleanup(&e);
    T_END();
}

static void enc_008(void)
{
    pps_encoder_t e;
    T_BEGIN("T-PPS-ENC-008", "buffer is NULL until every object and array is closed");
    pps_encoder_initialize(&e, false);
    pps_encoder_start_object(&e, "@o");
    pps_encoder_start_array(&e, "a");
    CHECK(pps_encoder_buffer(&e) == NULL);
    pps_encoder_end_array(&e);
    pps_encoder_start_object(&e, "n");
    CHECK(pps_encoder_buffer(&e) == NULL);
    pps_encoder_end_object(&e);
    pps_encoder_end_object(&e);
    CHECK(pps_encoder_buffer(&e) != NULL);
    pps_encoder_cleanup(&e);
    T_END();
}

static void enc_009(void)
{
    pps_encoder_t e;
    T_BEGIN("T-PPS-ENC-009", "bad nesting is reported and sticky until reset");
    pps_encoder_initialize(&e, false);
    CHECK_EQ(pps_encoder_end_object(&e), PPS_ENCODER_BAD_NESTING);
    CHECK_EQ(pps_encoder_add_int(&e, "x", 1), PPS_ENCODER_BAD_NESTING);
    CHECK(pps_encoder_buffer(&e) == NULL);
    pps_encoder_reset(&e);
    CHECK_EQ(pps_encoder_add_int(&e, "x", 1), PPS_ENCODER_OK);
    CHECK_STR(pps_encoder_buffer(&e), "x:n:1\n");

    pps_encoder_reset(&e);
    pps_encoder_start_object(&e, "o");
    pps_encoder_start_array(&e, "a");
    CHECK_EQ(pps_encoder_end_object(&e), PPS_ENCODER_BAD_NESTING);
    pps_encoder_reset(&e);
    pps_encoder_start_object(&e, "o");
    pps_encoder_start_object(&e, "n");
    CHECK_EQ(pps_encoder_end_array(&e), PPS_ENCODER_BAD_NESTING);
    pps_encoder_reset(&e);
    pps_encoder_start_array(&e, "a");
    CHECK_EQ(pps_encoder_end_object(&e), PPS_ENCODER_BAD_NESTING);

    pps_encoder_reset(&e);
    for (int i = 0; i < PPS_ENCODER_MAX_DEPTH + 2; i++)
        pps_encoder_start_array(&e, i == 0 ? "a" : NULL);
    CHECK_EQ(e.status, PPS_ENCODER_BAD_NESTING);
    pps_encoder_cleanup(&e);
    T_END();
}

static void enc_010(void)
{
    pps_encoder_t e;
    T_BEGIN("T-PPS-ENC-010", "name rules: required in objects, forbidden in arrays");
    pps_encoder_initialize(&e, false);
    CHECK_EQ(pps_encoder_add_int(&e, NULL, 1), PPS_ENCODER_MISSING_ATTRIBUTE_NAME);
    pps_encoder_reset(&e);
    CHECK_EQ(pps_encoder_add_int(&e, "", 1), PPS_ENCODER_MISSING_ATTRIBUTE_NAME);
    pps_encoder_reset(&e);
    CHECK_EQ(pps_encoder_start_object(&e, NULL), PPS_ENCODER_MISSING_ATTRIBUTE_NAME);
    pps_encoder_reset(&e);
    CHECK_EQ(pps_encoder_start_object(&e, "@"), PPS_ENCODER_MISSING_ATTRIBUTE_NAME);
    pps_encoder_reset(&e);
    pps_encoder_start_array(&e, "a");
    CHECK_EQ(pps_encoder_add_int(&e, "x", 1), PPS_ENCODER_INVALID_VALUE);
    pps_encoder_reset(&e);
    pps_encoder_start_array(&e, "a");
    pps_encoder_start_object(&e, NULL);
    CHECK_EQ(pps_encoder_add_int(&e, NULL, 1), PPS_ENCODER_MISSING_ATTRIBUTE_NAME);
    pps_encoder_reset(&e);
    CHECK_EQ(pps_encoder_add_int(&e, "a:b", 1), PPS_ENCODER_INVALID_VALUE);
    pps_encoder_reset(&e);
    CHECK_EQ(pps_encoder_add_int(&e, "a\nb", 1), PPS_ENCODER_INVALID_VALUE);
    pps_encoder_reset(&e);
    CHECK_EQ(pps_encoder_add_int(&e, "@a", 1), PPS_ENCODER_INVALID_VALUE);
    pps_encoder_reset(&e);
    CHECK_EQ(pps_encoder_add_string(&e, "s", NULL), PPS_ENCODER_INVALID_VALUE);
    pps_encoder_cleanup(&e);
    T_END();
}

static void enc_011(void)
{
    pps_encoder_t e;
    T_BEGIN("T-PPS-ENC-011", "add_json normalises valid json and refuses invalid json");
    pps_encoder_initialize(&e, false);
    CHECK_EQ(pps_encoder_add_json(&e, "dat", " { \"a\" : [1, 2.5,\n true ] , \"s\":\"x\\u0041\" } "), PPS_ENCODER_OK);
    CHECK_EQ(pps_encoder_add_json(&e, "n", "7"), PPS_ENCODER_OK);
    CHECK_EQ(pps_encoder_add_json(&e, "str", "\"hi\""), PPS_ENCODER_OK);
    CHECK_STR(pps_encoder_buffer(&e),
              "dat:json:{\"a\":[1,2.5,true],\"s\":\"xA\"}\nn:n:7\nstr::hi\n");
    pps_encoder_reset(&e);
    CHECK_EQ(pps_encoder_add_json(&e, "bad", "{\"a\":"), PPS_ENCODER_INVALID_VALUE);
    pps_encoder_reset(&e);
    CHECK_EQ(pps_encoder_add_json(&e, "bad", "[1,]"), PPS_ENCODER_INVALID_VALUE);
    pps_encoder_reset(&e);
    CHECK_EQ(pps_encoder_add_json(&e, "bad", "1 2"), PPS_ENCODER_INVALID_VALUE);
    pps_encoder_reset(&e);
    CHECK_EQ(pps_encoder_add_json(&e, "bad", NULL), PPS_ENCODER_INVALID_VALUE);
    pps_encoder_cleanup(&e);
    T_END();
}

static void enc_012(void)
{
    pps_encoder_t e;
    pps_decoder_t d;
    char in[] = "@o\nk:json:{\"a\":[1,\"x\"],\"b\":null}\ns::str\nn:n:2.5\n";
    T_BEGIN("T-PPS-ENC-012", "add_from_decoder copies a node and leaves the decoder unmoved");
    CHECK_EQ(pps_decoder_initialize(&d, in), PPS_DECODER_OK);
    pps_decoder_push(&d, NULL);
    pps_encoder_initialize(&e, true);
    CHECK_EQ(pps_encoder_add_from_decoder(&e, "copy", &d, "k"), PPS_ENCODER_OK);
    CHECK_EQ(pps_encoder_add_from_decoder(&e, "s2", &d, "s"), PPS_ENCODER_OK);
    CHECK_EQ(pps_encoder_add_from_decoder(&e, "cur", &d, NULL), PPS_ENCODER_OK);
    CHECK_STR(pps_encoder_buffer(&e),
              "{\"copy\":{\"a\":[1,\"x\"],\"b\":null},\"s2\":\"str\",\"cur\":{\"a\":[1,\"x\"],\"b\":null}}");
    CHECK_STR(pps_decoder_name(&d), "k");
    CHECK_EQ(pps_encoder_add_from_decoder(&e, "gone", &d, "nope"), PPS_ENCODER_NOT_FOUND);
    CHECK_EQ(pps_encoder_add_int(&e, "after", 1), PPS_ENCODER_NOT_FOUND);
    pps_encoder_cleanup(&e);
    pps_decoder_cleanup(&d);
    T_END();
}

static void enc_013(void)
{
    pps_encoder_t e;
    T_BEGIN("T-PPS-ENC-013", "reset reuses the buffer, cleanup is safe twice, big output grows");
    pps_encoder_initialize(&e, false);
    pps_encoder_add_string(&e, "a", "first");
    pps_encoder_reset(&e);
    CHECK_EQ(pps_encoder_length(&e), 0);
    CHECK_STR(pps_encoder_buffer(&e), "");
    pps_encoder_add_string(&e, "b", "second");
    CHECK_STR(pps_encoder_buffer(&e), "b::second\n");
    pps_encoder_reset(&e);
    for (int i = 0; i < 2000; i++) {
        char name[16];
        snprintf(name, sizeof name, "k%d", i);
        pps_encoder_add_int(&e, name, i);
    }
    CHECK(pps_encoder_buffer(&e) != NULL);
    CHECK_EQ(pps_encoder_length(&e), (int)strlen(pps_encoder_buffer(&e)));
    CHECK(strstr(pps_encoder_buffer(&e), "k1999:n:1999\n") != NULL);
    pps_encoder_cleanup(&e);
    pps_encoder_cleanup(&e);
    T_END();
}

static void enc_014(void)
{
    pps_encoder_t e;
    char *big;
    T_BEGIN("T-PPS-ENC-014", "long string value is kept whole");
    big = malloc(100001);
    memset(big, 'x', 100000);
    big[100000] = '\0';
    pps_encoder_initialize(&e, false);
    CHECK_EQ(pps_encoder_add_string(&e, "big", big), PPS_ENCODER_OK);
    CHECK_EQ(pps_encoder_length(&e), 100000 + 5 + 1);
    pps_encoder_cleanup(&e);
    free(big);
    T_END();
}

static void enc_015(void)
{
    pps_encoder_t e;
    pps_decoder_t d;
    char text[64];
    double v = 1.0;
    T_BEGIN("T-PPS-ENC-015", "negative zero keeps its sign through encode and decode (found by fuzz_pps)");
    pps_encoder_initialize(&e, true);
    CHECK_EQ(pps_encoder_add_double(&e, "z", -0.0), PPS_ENCODER_OK);
    CHECK_STR(pps_encoder_buffer(&e), "{\"z\":-0.0}");
    snprintf(text, sizeof text, "%s", pps_encoder_buffer(&e));
    pps_decoder_initialize(&d, NULL);
    CHECK_EQ(pps_decoder_parse_json_str(&d, text), PPS_DECODER_OK);
    CHECK_EQ(pps_decoder_push(&d, NULL), PPS_DECODER_OK);
    CHECK(!pps_decoder_is_integer(&d, "z"));
    CHECK_EQ(pps_decoder_get_double(&d, "z", &v), PPS_DECODER_OK);
    CHECK(v == 0.0 && signbit(v));
    pps_decoder_cleanup(&d);
    pps_encoder_cleanup(&e);
    T_END();
}

int main(void)
{
    TAP_START("pps_encoder");
    enc_001();
    enc_002();
    enc_003();
    enc_004();
    enc_005();
    enc_006();
    enc_007();
    enc_008();
    enc_009();
    enc_010();
    enc_011();
    enc_012();
    enc_013();
    enc_014();
    enc_015();
    return tap_finish();
}
