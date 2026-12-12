/* SPDX-License-Identifier: Apache-2.0 */
/* T-PPS-DEC-001 to T-PPS-DEC-016: libstelepps decoder */
#define _POSIX_C_SOURCE 200809L
#include <limits.h>
#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include <sys/pps.h>

#include "../tap.h"

static void dec_001(void)
{
    char in[] = "@gps\ncity::Ottawa\nspeed:n:65.412\nposition:json:{\"latitude\":45.6512,\"longitude\":-75.9041}\n";
    pps_decoder_t d;
    const char *city = NULL;
    double speed = 0, lat = 0, lon = 0;
    T_BEGIN("T-PPS-DEC-001", "documented gps example decodes in any attribute order");
    pps_decoder_initialize(&d, NULL);
    CHECK_EQ(pps_decoder_parse_pps_str(&d, in), PPS_DECODER_OK);
    CHECK_EQ(pps_decoder_push(&d, NULL), PPS_DECODER_OK);
    CHECK_EQ(pps_decoder_get_double(&d, "speed", &speed), PPS_DECODER_OK);
    CHECK_EQ(pps_decoder_get_string(&d, "city", &city), PPS_DECODER_OK);
    CHECK_EQ(pps_decoder_push(&d, "position"), PPS_DECODER_OK);
    CHECK_EQ(pps_decoder_get_double(&d, "latitude", &lat), PPS_DECODER_OK);
    CHECK_EQ(pps_decoder_get_double(&d, "longitude", &lon), PPS_DECODER_OK);
    CHECK_EQ(pps_decoder_pop(&d), PPS_DECODER_OK);
    CHECK_EQ(pps_decoder_pop(&d), PPS_DECODER_OK);
    CHECK_EQ(pps_decoder_status(&d, false), PPS_DECODER_OK);
    CHECK(speed == 65.412 && lat == 45.6512 && lon == -75.9041);
    CHECK_STR(city, "Ottawa");
    pps_decoder_cleanup(&d);
    T_END();
}

static void dec_002(void)
{
    char in[] = "@o\ns::hello world\nc:c:a\\tb\\x41\\101\\\\\nt:b:true\nf:b:false\ni:n:-12\nd:n:2.5\ne:n:1e3\n"
                "j:json:\"q\\\"\\u00e9\"\nz:json:null\nu:weird:xx\nbadb:b:maybe\nbadn:n:12abc\nempty::\n";
    pps_decoder_t d;
    const char *s;
    bool b;
    T_BEGIN("T-PPS-DEC-002", "each attribute encoding gives the right type and value");
    pps_decoder_initialize(&d, in);
    pps_decoder_push(&d, NULL);
    CHECK_EQ(pps_decoder_type(&d, "s"), PPS_TYPE_STRING);
    CHECK_EQ(pps_decoder_get_string(&d, "s", &s), PPS_DECODER_OK);
    CHECK_STR(s, "hello world");
    CHECK_EQ(pps_decoder_get_string(&d, "c", &s), PPS_DECODER_OK);
    CHECK_STR(s, "a\tbAA\\");
    CHECK_EQ(pps_decoder_get_bool(&d, "t", &b), PPS_DECODER_OK);
    CHECK(b);
    CHECK_EQ(pps_decoder_get_bool(&d, "f", &b), PPS_DECODER_OK);
    CHECK(!b);
    CHECK_EQ(pps_decoder_type(&d, "i"), PPS_TYPE_NUMBER);
    CHECK(pps_decoder_is_integer(&d, "i"));
    CHECK(!pps_decoder_is_integer(&d, "d"));
    CHECK(!pps_decoder_is_integer(&d, "e"));
    CHECK(!pps_decoder_is_integer(&d, "s"));
    CHECK_EQ(pps_decoder_get_string(&d, "j", &s), PPS_DECODER_OK);
    CHECK_STR(s, "q\"\xc3\xa9");
    CHECK_EQ(pps_decoder_type(&d, "z"), PPS_TYPE_NULL);
    CHECK_EQ(pps_decoder_type(&d, "u"), PPS_TYPE_UNKNOWN);
    CHECK_EQ(pps_decoder_type(&d, "badb"), PPS_TYPE_UNKNOWN);
    CHECK_EQ(pps_decoder_type(&d, "badn"), PPS_TYPE_UNKNOWN);
    CHECK_EQ(pps_decoder_type(&d, "missing"), PPS_TYPE_NONE);
    CHECK_EQ(pps_decoder_get_string(&d, "empty", &s), PPS_DECODER_OK);
    CHECK_STR(s, "");
    pps_decoder_cleanup(&d);
    T_END();
}

static void dec_003(void)
{
    char in[] = "@o\nsmall:n:5\nbig:n:3000000000\nneg:n:-2147483648\nhuge:n:9223372036854775807\n"
                "over:n:9223372036854775808\nfrac:n:2.5\nwhole:n:4.0\nexp:n:1e2\ns::x\n";
    pps_decoder_t d;
    int i = 0;
    int64_t l = 0;
    double dv = 0;
    T_BEGIN("T-PPS-DEC-003", "numeric conversions and their failure codes");
    pps_decoder_initialize(&d, in);
    pps_decoder_push(&d, NULL);
    CHECK_EQ(pps_decoder_get_int(&d, "small", &i), PPS_DECODER_OK);
    CHECK_EQ(i, 5);
    CHECK_EQ(pps_decoder_get_int(&d, "big", &i), PPS_DECODER_CONVERSION_FAILED);
    CHECK_EQ(pps_decoder_get_int64(&d, "big", &l), PPS_DECODER_OK);
    CHECK_EQ(l, 3000000000LL);
    CHECK_EQ(pps_decoder_get_int(&d, "neg", &i), PPS_DECODER_OK);
    CHECK_EQ(i, INT_MIN);
    CHECK_EQ(pps_decoder_get_int64(&d, "huge", &l), PPS_DECODER_OK);
    CHECK(l == INT64_MAX);
    CHECK_EQ(pps_decoder_get_int64(&d, "over", &l), PPS_DECODER_CONVERSION_FAILED);
    CHECK_EQ(pps_decoder_get_double(&d, "over", &dv), PPS_DECODER_OK);
    CHECK(dv == 9223372036854775808.0);
    CHECK_EQ(pps_decoder_get_int(&d, "frac", &i), PPS_DECODER_CONVERSION_FAILED);
    CHECK_EQ(pps_decoder_get_int(&d, "whole", &i), PPS_DECODER_OK);
    CHECK_EQ(i, 4);
    CHECK_EQ(pps_decoder_get_int(&d, "exp", &i), PPS_DECODER_OK);
    CHECK_EQ(i, 100);
    CHECK_EQ(pps_decoder_get_double(&d, "small", &dv), PPS_DECODER_OK);
    CHECK(dv == 5.0);
    CHECK_EQ(pps_decoder_get_double(&d, "huge", &dv), PPS_DECODER_CONVERSION_FAILED);
    CHECK_EQ(pps_decoder_get_int(&d, "s", &i), PPS_DECODER_BAD_TYPE);
    CHECK_EQ(pps_decoder_status(&d, true), PPS_DECODER_CONVERSION_FAILED);
    CHECK_EQ(pps_decoder_status(&d, false), PPS_DECODER_OK);
    pps_decoder_cleanup(&d);
    T_END();
}

static void dec_004(void)
{
    char in[] = "@o\ns::x\nn:n:1\nb:b:true\nobj:json:{\"k\":1}\narr:json:[1]\n-gone\n";
    pps_decoder_t d;
    const char *s;
    int i;
    double dv;
    bool b;
    T_BEGIN("T-PPS-DEC-004", "wrong type, missing and deleted attributes give the documented codes");
    pps_decoder_initialize(&d, in);
    pps_decoder_push(&d, NULL);
    CHECK_EQ(pps_decoder_get_string(&d, "n", &s), PPS_DECODER_BAD_TYPE);
    CHECK_EQ(pps_decoder_get_int(&d, "s", &i), PPS_DECODER_BAD_TYPE);
    CHECK_EQ(pps_decoder_get_double(&d, "b", &dv), PPS_DECODER_BAD_TYPE);
    CHECK_EQ(pps_decoder_get_bool(&d, "n", &b), PPS_DECODER_BAD_TYPE);
    CHECK_EQ(pps_decoder_get_string(&d, "obj", &s), PPS_DECODER_BAD_TYPE);
    CHECK_EQ(pps_decoder_push(&d, "s"), PPS_DECODER_BAD_TYPE);
    CHECK_EQ(pps_decoder_push_array(&d, "obj"), PPS_DECODER_BAD_TYPE);
    CHECK_EQ(pps_decoder_push_array(&d, "arr"), PPS_DECODER_OK);
    CHECK_EQ(pps_decoder_pop(&d), PPS_DECODER_OK);
    CHECK_EQ(pps_decoder_get_string(&d, "nope", &s), PPS_DECODER_NOT_FOUND);
    CHECK_EQ(pps_decoder_push(&d, "nope"), PPS_DECODER_NOT_FOUND);
    CHECK_EQ(pps_decoder_get_string(&d, "gone", &s), PPS_DECODER_DELETED);
    CHECK_EQ(pps_decoder_push(&d, "gone"), PPS_DECODER_DELETED);
    CHECK_EQ(pps_decoder_type(&d, "gone"), PPS_TYPE_DELETED);
    CHECK_EQ(pps_decoder_flags(&d, "gone"), PPS_DELETED);
    CHECK_EQ(pps_decoder_flags(&d, "s"), 0);
    CHECK_EQ(pps_decoder_flags(&d, "nope"), 0);
    CHECK_EQ(pps_decoder_status(&d, false), PPS_DECODER_BAD_TYPE);
    pps_decoder_cleanup(&d);
    T_END();
}

static void dec_005(void)
{
    char in[] = "@o\narr:json:[\"a\",2,true,null,[7,8],{\"x\":1}]\n";
    pps_decoder_t d;
    const char *s = NULL;
    int i = 0, k = 0;
    bool b = false;
    T_BEGIN("T-PPS-DEC-005", "array walk: unnamed gets advance, nested containers, pop moves past");
    pps_decoder_initialize(&d, in);
    pps_decoder_push(&d, NULL);
    CHECK_EQ(pps_decoder_type(&d, "arr"), PPS_TYPE_ARRAY);
    CHECK_EQ(pps_decoder_push(&d, "arr"), PPS_DECODER_OK);
    CHECK_EQ(pps_decoder_length(&d), 6);
    CHECK_EQ(pps_decoder_type(&d, "."), PPS_TYPE_ARRAY);
    CHECK_EQ(pps_decoder_get_string(&d, NULL, &s), PPS_DECODER_OK);
    CHECK_STR(s, "a");
    CHECK_EQ(pps_decoder_get_int(&d, NULL, &i), PPS_DECODER_OK);
    CHECK_EQ(i, 2);
    CHECK_EQ(pps_decoder_get_bool(&d, NULL, &b), PPS_DECODER_OK);
    CHECK(b);
    CHECK_EQ(pps_decoder_type(&d, NULL), PPS_TYPE_NULL);
    CHECK_EQ(pps_decoder_next(&d), PPS_DECODER_OK);
    CHECK_EQ(pps_decoder_type(&d, NULL), PPS_TYPE_ARRAY);
    CHECK_EQ(pps_decoder_push(&d, NULL), PPS_DECODER_OK);
    while (pps_decoder_type(&d, NULL) != PPS_TYPE_NONE) {
        int v;
        CHECK_EQ(pps_decoder_get_int(&d, NULL, &v), PPS_DECODER_OK);
        k += v;
    }
    CHECK_EQ(k, 15);
    CHECK_EQ(pps_decoder_pop(&d), PPS_DECODER_OK);
    CHECK_EQ(pps_decoder_type(&d, NULL), PPS_TYPE_OBJECT);
    CHECK_EQ(pps_decoder_push(&d, NULL), PPS_DECODER_OK);
    CHECK_STR(pps_decoder_name(&d), "x");
    CHECK_EQ(pps_decoder_pop(&d), PPS_DECODER_OK);
    CHECK_EQ(pps_decoder_type(&d, NULL), PPS_TYPE_NONE);
    CHECK(pps_decoder_name(&d) == NULL);
    CHECK_EQ(pps_decoder_get_int(&d, NULL, &i), PPS_DECODER_NOT_FOUND);
    pps_decoder_cleanup(&d);
    T_END();
}

static void dec_006(void)
{
    char in[] = "@o\na::1\nb:n:2\nc:b:true\n";
    pps_decoder_t d;
    T_BEGIN("T-PPS-DEC-006", "length, name, next and goto_index in an object");
    pps_decoder_initialize(&d, in);
    CHECK_EQ(pps_decoder_length(&d), 1);
    CHECK_STR(pps_decoder_name(&d), "o");
    pps_decoder_push(&d, NULL);
    CHECK_EQ(pps_decoder_length(&d), 3);
    CHECK_STR(pps_decoder_name(&d), "a");
    CHECK_EQ(pps_decoder_next(&d), PPS_DECODER_OK);
    CHECK_STR(pps_decoder_name(&d), "b");
    CHECK_EQ(pps_decoder_goto_index(&d, 2), PPS_DECODER_OK);
    CHECK_STR(pps_decoder_name(&d), "c");
    CHECK_EQ(pps_decoder_next(&d), PPS_DECODER_NOT_FOUND);
    CHECK_STR(pps_decoder_name(&d), "c");
    CHECK_EQ(pps_decoder_goto_index(&d, 3), PPS_DECODER_NOT_FOUND);
    CHECK_EQ(pps_decoder_goto_index(&d, -1), PPS_DECODER_NOT_FOUND);
    CHECK_EQ(pps_decoder_goto_index(&d, 0), PPS_DECODER_OK);
    CHECK_STR(pps_decoder_name(&d), "a");
    CHECK_EQ(pps_decoder_type(&d, "."), PPS_TYPE_OBJECT);
    pps_decoder_cleanup(&d);
    T_END();
}

static void dec_007(void)
{
    char in[] = "@one\nx:n:1\n@two\nx:n:2\n@three\n";
    pps_decoder_t d;
    int v = 0;
    T_BEGIN("T-PPS-DEC-007", "several objects: pop moves to the next one");
    pps_decoder_initialize(&d, in);
    CHECK_EQ(pps_decoder_length(&d), 3);
    CHECK_EQ(pps_decoder_type(&d, "two"), PPS_TYPE_OBJECT);
    CHECK_EQ(pps_decoder_type(&d, "@two"), PPS_TYPE_OBJECT);
    CHECK_EQ(pps_decoder_push(&d, NULL), PPS_DECODER_OK);
    CHECK_EQ(pps_decoder_get_int(&d, "x", &v), PPS_DECODER_OK);
    CHECK_EQ(v, 1);
    CHECK_EQ(pps_decoder_pop(&d), PPS_DECODER_OK);
    CHECK_STR(pps_decoder_name(&d), "two");
    CHECK_EQ(pps_decoder_push(&d, NULL), PPS_DECODER_OK);
    CHECK_EQ(pps_decoder_get_int(&d, "x", &v), PPS_DECODER_OK);
    CHECK_EQ(v, 2);
    CHECK_EQ(pps_decoder_pop(&d), PPS_DECODER_OK);
    CHECK_EQ(pps_decoder_push(&d, NULL), PPS_DECODER_OK);
    CHECK_EQ(pps_decoder_length(&d), 0);
    CHECK_EQ(pps_decoder_type(&d, NULL), PPS_TYPE_NONE);
    pps_decoder_cleanup(&d);
    T_END();
}

static void dec_008(void)
{
    char in[] = "@o\nx:n:1\n";
    pps_decoder_t d;
    T_BEGIN("T-PPS-DEC-008", "pop at the root fails with POP_AT_ROOT and records it");
    pps_decoder_initialize(&d, in);
    CHECK_EQ(pps_decoder_pop(&d), PPS_DECODER_POP_AT_ROOT);
    CHECK_EQ(pps_decoder_status(&d, true), PPS_DECODER_POP_AT_ROOT);
    pps_decoder_push(&d, NULL);
    CHECK_EQ(pps_decoder_pop(&d), PPS_DECODER_OK);
    CHECK_EQ(pps_decoder_pop(&d), PPS_DECODER_POP_AT_ROOT);
    pps_decoder_cleanup(&d);
    T_END();
}

static void dec_009(void)
{
    char in[] = "+@new\n-@old\n#@cut\n*@purged\n|@flushed\n[n]@q\n%@opens.1,1\n";
    pps_decoder_t d;
    T_BEGIN("T-PPS-DEC-009", "object change prefixes set flags and types");
    pps_decoder_initialize(&d, in);
    CHECK_EQ(pps_decoder_flags(&d, "new"), PPS_CREATED);
    CHECK_EQ(pps_decoder_flags(&d, "old"), PPS_DELETED);
    CHECK_EQ(pps_decoder_type(&d, "old"), PPS_TYPE_DELETED);
    CHECK_EQ(pps_decoder_flags(&d, "cut"), PPS_TRUNCATED);
    CHECK_EQ(pps_decoder_flags(&d, "purged"), PPS_PURGED);
    CHECK_EQ(pps_decoder_flags(&d, "flushed"), 0);
    CHECK_EQ(pps_decoder_type(&d, "flushed"), PPS_TYPE_OBJECT);
    CHECK_EQ(pps_decoder_type(&d, "q"), PPS_TYPE_OBJECT);
    CHECK_EQ(pps_decoder_length(&d), 6);
    CHECK_EQ(pps_decoder_flags(&d, NULL), PPS_CREATED);
    pps_decoder_cleanup(&d);
    T_END();
}

static void dec_010(void)
{
    char in[] = "@o\r\nk::v\r\nn:n:3\r\n\r\n\n";
    pps_decoder_t d;
    const char *s;
    int n;
    T_BEGIN("T-PPS-DEC-010", "CRLF, blank lines and a missing final newline");
    pps_decoder_initialize(&d, in);
    pps_decoder_push(&d, NULL);
    CHECK_EQ(pps_decoder_get_string(&d, "k", &s), PPS_DECODER_OK);
    CHECK_STR(s, "v");
    CHECK_EQ(pps_decoder_get_int(&d, "n", &n), PPS_DECODER_OK);
    char in2[] = "@o\nlast::end";
    CHECK_EQ(pps_decoder_parse_pps_str(&d, in2), PPS_DECODER_OK);
    pps_decoder_push(&d, NULL);
    CHECK_EQ(pps_decoder_get_string(&d, "last", &s), PPS_DECODER_OK);
    CHECK_STR(s, "end");
    char in3[] = "";
    CHECK_EQ(pps_decoder_parse_pps_str(&d, in3), PPS_DECODER_OK);
    CHECK_EQ(pps_decoder_length(&d), 0);
    CHECK_EQ(pps_decoder_type(&d, NULL), PPS_TYPE_NONE);
    pps_decoder_cleanup(&d);
    T_END();
}

static void dec_011(void)
{
    static const char *const bad[] = {
        "@o\nnocolon\n",       "@o\n:n:1\n",           "@o\nx:n\n",
        "@\n",                 "[n@o\n",               "@o\nx:json:{\n",
        "@o\nx:json:[1,]\n",   "@o\nx:json:{\"a\"}\n", "@o\nx:json:1 2\n",
        "@o\nx:json:\"\\ud800\"\n", "@o\nx:json:\"\\u0000\"\n", "@o\n-x:y\n",
        "@o\n+x::1\n",         "@o\nx:json:01\n",      "@o\nx:json:tru\n",
        "@o\nx:json:\"a\nb\"\n",
    };
    T_BEGIN("T-PPS-DEC-011", "malformed PPS text fails with PARSE_ERROR and leaves an empty tree");
    for (size_t i = 0; i < sizeof bad / sizeof *bad; i++) {
        char *in = malloc(strlen(bad[i]) + 1);
        pps_decoder_t d;
        strcpy(in, bad[i]);
        pps_decoder_initialize(&d, NULL);
        CHECK_EQ(pps_decoder_parse_pps_str(&d, in), PPS_DECODER_PARSE_ERROR);
        if (tap_cur_failed)
            T_DIAG("case %zu: %s", i, bad[i]);
        CHECK_EQ(pps_decoder_status(&d, false), PPS_DECODER_PARSE_ERROR);
        CHECK_EQ(pps_decoder_length(&d), 0);
        CHECK_EQ(pps_decoder_type(&d, NULL), PPS_TYPE_NONE);
        pps_decoder_cleanup(&d);
        free(in);
    }
    T_END();
}

static void dec_012(void)
{
    char in[] = "{\"a\":[1,{\"b\":\"x\"}],\"c\":true,\"d\":null,\"e\":-1.5e2,\"f\":\"\\u20ac\\ud83d\\ude00\\n\"}";
    pps_decoder_t d;
    const char *s;
    double dv;
    T_BEGIN("T-PPS-DEC-012", "parse_json_str: the value is the single root element");
    pps_decoder_initialize(&d, NULL);
    CHECK_EQ(pps_decoder_parse_json_str(&d, in), PPS_DECODER_OK);
    CHECK_EQ(pps_decoder_type(&d, NULL), PPS_TYPE_OBJECT);
    CHECK_EQ(pps_decoder_push(&d, NULL), PPS_DECODER_OK);
    CHECK_EQ(pps_decoder_length(&d), 5);
    CHECK_EQ(pps_decoder_get_double(&d, "e", &dv), PPS_DECODER_OK);
    CHECK(dv == -150.0);
    CHECK_EQ(pps_decoder_get_string(&d, "f", &s), PPS_DECODER_OK);
    CHECK_STR(s, "\xe2\x82\xac\xf0\x9f\x98\x80\n");
    CHECK_EQ(pps_decoder_push_array(&d, "a"), PPS_DECODER_OK);
    CHECK_EQ(pps_decoder_goto_index(&d, 1), PPS_DECODER_OK);
    CHECK_EQ(pps_decoder_push(&d, NULL), PPS_DECODER_OK);
    CHECK_EQ(pps_decoder_get_string(&d, "b", &s), PPS_DECODER_OK);
    CHECK_STR(s, "x");
    pps_decoder_cleanup(&d);

    char sc[] = "  \"just a string\" ";
    pps_decoder_initialize(&d, NULL);
    CHECK_EQ(pps_decoder_parse_json_str(&d, sc), PPS_DECODER_OK);
    CHECK_EQ(pps_decoder_get_string(&d, NULL, &s), PPS_DECODER_OK);
    CHECK_STR(s, "just a string");
    char badj[] = "{\"a\":1,}";
    CHECK_EQ(pps_decoder_parse_json_str(&d, badj), PPS_DECODER_PARSE_ERROR);
    char trail[] = "{} x";
    CHECK_EQ(pps_decoder_parse_json_str(&d, trail), PPS_DECODER_PARSE_ERROR);
    char empty[] = "";
    CHECK_EQ(pps_decoder_parse_json_str(&d, empty), PPS_DECODER_PARSE_ERROR);
    pps_decoder_cleanup(&d);
    T_END();
}

static void dec_013(void)
{
    char deep[256];
    char ok[256];
    pps_decoder_t d;
    int i;
    T_BEGIN("T-PPS-DEC-013", "json nesting limit: deep input fails cleanly");
    for (i = 0; i < 20; i++)
        ok[i] = '[';
    for (; i < 40; i++)
        ok[i] = ']';
    ok[40] = '\0';
    for (i = 0; i < 100; i++)
        deep[i] = '[';
    for (; i < 200; i++)
        deep[i] = ']';
    deep[200] = '\0';
    pps_decoder_initialize(&d, NULL);
    CHECK_EQ(pps_decoder_parse_json_str(&d, ok), PPS_DECODER_OK);
    CHECK_EQ(pps_decoder_parse_json_str(&d, deep), PPS_DECODER_PARSE_ERROR);
    pps_decoder_cleanup(&d);
    T_END();
}

static void dec_014(void)
{
    char in[] = "@a\nx::1\n";
    char in2[] = "@b\ny::2\n";
    char bad[] = "@b\n??\n";
    pps_decoder_t d;
    const char *s;
    T_BEGIN("T-PPS-DEC-014", "a decoder is reusable; a failed parse does not keep old data");
    pps_decoder_initialize(&d, in);
    pps_decoder_push(&d, NULL);
    CHECK_EQ(pps_decoder_get_string(&d, "nope", &s), PPS_DECODER_NOT_FOUND);
    CHECK_EQ(pps_decoder_status(&d, false), PPS_DECODER_NOT_FOUND);
    CHECK_EQ(pps_decoder_parse_pps_str(&d, in2), PPS_DECODER_OK);
    CHECK_EQ(pps_decoder_status(&d, false), PPS_DECODER_OK);
    pps_decoder_push(&d, NULL);
    CHECK_EQ(pps_decoder_get_string(&d, "y", &s), PPS_DECODER_OK);
    CHECK_EQ(pps_decoder_get_string(&d, "x", &s), PPS_DECODER_NOT_FOUND);
    CHECK_EQ(pps_decoder_parse_pps_str(&d, bad), PPS_DECODER_PARSE_ERROR);
    CHECK_EQ(pps_decoder_type(&d, "b"), PPS_TYPE_NONE);
    pps_decoder_cleanup(&d);
    pps_decoder_cleanup(&d);
    T_END();
}

static void dec_015(void)
{
    char in[] = "@o\nn:n:1\ns::hi\nl:json:[1,{\"a\":null}]\nz:b:false\n";
    pps_decoder_t d;
    char out[256];
    size_t sz;
    FILE *fp;
    T_BEGIN("T-PPS-DEC-015", "dump_tree prints one line per node");
    pps_decoder_initialize(&d, in);
    /* tmpfile, not open_memstream: the QNX 8.0 headers do not declare the latter. */
    fp = tmpfile();
    CHECK(fp != NULL);
    if (!fp) {
        pps_decoder_cleanup(&d);
        T_END();
        return;
    }
    pps_decoder_dump_tree(&d, fp);
    rewind(fp);
    sz = fread(out, 1, sizeof out - 1, fp);
    out[sz] = '\0';
    fclose(fp);
    CHECK_STR(out, "o (object)\n  n (number) 1\n  s (string) \"hi\"\n  l (array)\n    - (number) 1\n"
                   "    - (object)\n      a (null)\n  z (bool) false\n");
    pps_decoder_cleanup(&d);
    T_END();
}

static void dec_016(void)
{
    pps_decoder_t d;
    char *in;
    const char *s;
    int n = 0;
    T_BEGIN("T-PPS-DEC-016", "many attributes and a long value");
    in = malloc(1 << 20);
    size_t len = (size_t)sprintf(in, "@o\n");
    for (int i = 0; i < 5000; i++)
        len += (size_t)sprintf(in + len, "k%d:n:%d\n", i, i);
    len += (size_t)sprintf(in + len, "long::");
    memset(in + len, 'y', 200000);
    len += 200000;
    in[len] = '\0';
    CHECK_EQ(pps_decoder_initialize(&d, in), PPS_DECODER_OK);
    pps_decoder_push(&d, NULL);
    CHECK_EQ(pps_decoder_length(&d), 5001);
    CHECK_EQ(pps_decoder_get_int(&d, "k4999", &n), PPS_DECODER_OK);
    CHECK_EQ(n, 4999);
    CHECK_EQ(pps_decoder_get_string(&d, "long", &s), PPS_DECODER_OK);
    CHECK_EQ(strlen(s), 200000);
    pps_decoder_cleanup(&d);
    free(in);
    T_END();
}

int main(void)
{
    TAP_START("pps_decoder");
    dec_001();
    dec_002();
    dec_003();
    dec_004();
    dec_005();
    dec_006();
    dec_007();
    dec_008();
    dec_009();
    dec_010();
    dec_011();
    dec_012();
    dec_013();
    dec_014();
    dec_015();
    dec_016();
    return tap_finish();
}
