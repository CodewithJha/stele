/* SPDX-License-Identifier: Apache-2.0 */
/* T-PPS-QT-001 to T-PPS-QT-007: call sequences copied in shape (not in code)
 * from the Qt 5.6 QNX sources listed in docs/LIBPPS.md, run against libstelepps. */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include <sys/pps.h>

#include "../tap.h"

/* qppsobject.cpp: pps_decoder_initialize(&d, buffer) then flags/type/get with NULL names. */
static void qt_001(void)
{
    char in[] = "@obj\nname::Stele\ncount:n:3\nbig:n:5000000000\nratio:n:0.25\nok:b:true\n"
                "list:json:[\"a\",\"b\"]\nmap:json:{\"x\":1,\"y\":[true]}\n-removed\n";
    pps_decoder_t d;
    int nseen = 0;
    T_BEGIN("T-PPS-QT-001", "generic attribute walk by type, as QPpsObject does");
    CHECK_EQ(pps_decoder_initialize(&d, in), PPS_DECODER_OK);
    CHECK_EQ(pps_decoder_push(&d, NULL), PPS_DECODER_OK);
    CHECK_EQ(pps_decoder_length(&d), 8);
    for (int i = 0; i < 8; i++) {
        pps_node_type_t t;
        CHECK_EQ(pps_decoder_goto_index(&d, i), PPS_DECODER_OK);
        t = pps_decoder_type(&d, NULL);
        nseen++;
        switch (t) {
        case PPS_TYPE_STRING: {
            const char *s;
            CHECK_EQ(pps_decoder_get_string(&d, NULL, &s), PPS_DECODER_OK);
            CHECK_STR(s, "Stele");
            break;
        }
        case PPS_TYPE_NUMBER:
            if (pps_decoder_is_integer(&d, NULL)) {
                int v;
                int64_t ll;
                pps_decoder_error_t e = pps_decoder_get_int(&d, NULL, &v);
                if (e == PPS_DECODER_CONVERSION_FAILED) {
                    CHECK_EQ(pps_decoder_get_int64(&d, NULL, &ll), PPS_DECODER_OK);
                    CHECK(ll == 5000000000LL);
                } else {
                    CHECK_EQ(e, PPS_DECODER_OK);
                    CHECK_EQ(v, 3);
                }
            } else {
                double dv;
                CHECK_EQ(pps_decoder_get_double(&d, NULL, &dv), PPS_DECODER_OK);
                CHECK(dv == 0.25);
            }
            break;
        case PPS_TYPE_BOOL: {
            bool b;
            CHECK_EQ(pps_decoder_get_bool(&d, NULL, &b), PPS_DECODER_OK);
            CHECK(b);
            break;
        }
        case PPS_TYPE_ARRAY:
            CHECK_EQ(pps_decoder_push(&d, NULL), PPS_DECODER_OK);
            CHECK_EQ(pps_decoder_length(&d), 2);
            CHECK_EQ(pps_decoder_pop(&d), PPS_DECODER_OK);
            break;
        case PPS_TYPE_OBJECT:
            CHECK_EQ(pps_decoder_push(&d, NULL), PPS_DECODER_OK);
            CHECK_EQ(pps_decoder_length(&d), 2);
            CHECK_EQ(pps_decoder_pop(&d), PPS_DECODER_OK);
            break;
        case PPS_TYPE_DELETED:
            CHECK_EQ(pps_decoder_flags(&d, NULL), PPS_DELETED);
            break;
        default:
            CHECK(0);
        }
    }
    CHECK_EQ(nseen, 8);
    pps_decoder_cleanup(&d);
    T_END();
}

/* qppsobject.cpp encode(): bool, double, int, int64, string, array, object, null. */
static void qt_002(void)
{
    pps_encoder_t e;
    pps_decoder_t d;
    char *copy;
    int n = 0;
    int64_t ll = 0;
    const char *s;
    bool b;
    T_BEGIN("T-PPS-QT-002", "encode every QVariant-like kind, decode the result");
    pps_encoder_initialize(&e, false);
    CHECK_EQ(pps_encoder_add_bool(&e, "b", true), PPS_ENCODER_OK);
    CHECK_EQ(pps_encoder_add_double(&e, "d", 1.25), PPS_ENCODER_OK);
    CHECK_EQ(pps_encoder_add_int(&e, "i", -9), PPS_ENCODER_OK);
    CHECK_EQ(pps_encoder_add_int64(&e, "l", 1LL << 40), PPS_ENCODER_OK);
    CHECK_EQ(pps_encoder_add_string(&e, "s", "text"), PPS_ENCODER_OK);
    CHECK_EQ(pps_encoder_start_array(&e, "arr"), PPS_ENCODER_OK);
    CHECK_EQ(pps_encoder_add_string(&e, NULL, "e0"), PPS_ENCODER_OK);
    CHECK_EQ(pps_encoder_end_array(&e), PPS_ENCODER_OK);
    CHECK_EQ(pps_encoder_start_object(&e, "obj"), PPS_ENCODER_OK);
    CHECK_EQ(pps_encoder_add_null(&e, "nil"), PPS_ENCODER_OK);
    CHECK_EQ(pps_encoder_end_object(&e), PPS_ENCODER_OK);
    CHECK(pps_encoder_buffer(&e) != NULL);
    copy = malloc((size_t)pps_encoder_length(&e) + 1);
    memcpy(copy, pps_encoder_buffer(&e), (size_t)pps_encoder_length(&e) + 1);
    pps_encoder_cleanup(&e);

    pps_decoder_initialize(&d, NULL);
    CHECK_EQ(pps_decoder_parse_pps_str(&d, copy), PPS_DECODER_OK);
    CHECK_EQ(pps_decoder_length(&d), 7);
    CHECK_EQ(pps_decoder_get_bool(&d, "b", &b), PPS_DECODER_OK);
    CHECK_EQ(pps_decoder_get_int(&d, "i", &n), PPS_DECODER_OK);
    CHECK_EQ(n, -9);
    CHECK_EQ(pps_decoder_get_int64(&d, "l", &ll), PPS_DECODER_OK);
    CHECK(ll == (1LL << 40));
    CHECK_EQ(pps_decoder_get_string(&d, "s", &s), PPS_DECODER_OK);
    CHECK_EQ(pps_decoder_type(&d, "arr"), PPS_TYPE_ARRAY);
    CHECK_EQ(pps_decoder_type(&d, "obj"), PPS_TYPE_OBJECT);
    CHECK_EQ(pps_decoder_push(&d, "obj"), PPS_DECODER_OK);
    CHECK_EQ(pps_decoder_type(&d, "nil"), PPS_TYPE_NULL);
    pps_decoder_cleanup(&d);
    free(copy);
    T_END();
}

/* qqnxwindow.cpp / qqnxvirtualkeyboardpps.cpp: encoder on the heap, reused. */
static void qt_003(void)
{
    pps_encoder_t *e = malloc(sizeof *e);
    T_BEGIN("T-PPS-QT-003", "heap encoder: msg/dat control message, reset and reuse");
    pps_encoder_initialize(e, false);
    pps_encoder_add_string(e, "msg", "info");
    pps_encoder_add_string(e, "id", "1");
    pps_encoder_start_object(e, "dat");
    pps_encoder_add_int(e, "service", 5);
    pps_encoder_add_string(e, "uuid", "0000-1111");
    pps_encoder_end_object(e);
    CHECK_STR(pps_encoder_buffer(e), "msg::info\nid::1\ndat:json:{\"service\":5,\"uuid\":\"0000-1111\"}\n");
    pps_encoder_reset(e);
    pps_encoder_add_string(e, "msg", "again");
    CHECK_STR(pps_encoder_buffer(e), "msg::again\n");
    pps_encoder_cleanup(e);
    free(e);
    T_END();
}

/* ppshelpers.cpp: res/msg/evt strings, then "dat" as string, object or array of pairs. */
static void qt_004(void)
{
    char in[] = "@BT\nres::get_info\nid::7\nerr:n:0\ndat:json:{\"first\":\"abc\",\"second\":2.5,\"third\":\"def\"}\n";
    pps_decoder_t d;
    const char *buf;
    int err = -1;
    int count = 0;
    T_BEGIN("T-PPS-QT-004", "control reply: strings by name, then iterate dat with name()/type()/next()");
    pps_decoder_initialize(&d, NULL);
    CHECK_EQ(pps_decoder_parse_pps_str(&d, in), PPS_DECODER_OK);
    CHECK_EQ(pps_decoder_push(&d, NULL), PPS_DECODER_OK);
    CHECK_EQ(pps_decoder_get_string(&d, "res", &buf), PPS_DECODER_OK);
    CHECK_STR(buf, "get_info");
    CHECK(pps_decoder_get_string(&d, "evt", &buf) != PPS_DECODER_OK);
    CHECK_EQ(pps_decoder_get_int(&d, "err", &err), PPS_DECODER_OK);
    CHECK_EQ(err, 0);
    CHECK_EQ(pps_decoder_type(&d, "dat"), PPS_TYPE_OBJECT);
    CHECK_EQ(pps_decoder_push(&d, "dat"), PPS_DECODER_OK);
    CHECK_EQ(pps_decoder_goto_index(&d, 0), PPS_DECODER_OK);
    for (int len = pps_decoder_length(&d), i = 0; i < len; i++) {
        const char *name = pps_decoder_name(&d);
        CHECK(name != NULL);
        switch (pps_decoder_type(&d, NULL)) {
        case PPS_TYPE_STRING:
            CHECK_EQ(pps_decoder_get_string(&d, NULL, &buf), PPS_DECODER_OK);
            count++;
            break;
        case PPS_TYPE_NUMBER: {
            double dv;
            CHECK_EQ(pps_decoder_get_double(&d, NULL, &dv), PPS_DECODER_OK);
            CHECK(dv == 2.5);
            count++;
            break;
        }
        default:
            CHECK(0);
        }
        if (i + 1 < len)
            CHECK(pps_decoder_type(&d, NULL) != PPS_TYPE_NONE);
    }
    CHECK_EQ(count, 3);
    pps_decoder_cleanup(&d);
    T_END();
}

/* qbluetoothservicediscoveryagent_qnx.cpp: push a named array of strings, loop
 * get_string(NULL) until it fails, pop, then push another named array. */
static void qt_005(void)
{
    char in[] = "@dev\nname::phone\nrssi:n:-60\npaired:b:true\n"
                "available_services:json:[\"s1\",\"s2\",\"s3\"]\ngatt_available_services:json:[\"g1\"]\n";
    pps_decoder_t d;
    const char *next;
    int n = 0, g = 0, rssi = 0;
    bool paired = false;
    T_BEGIN("T-PPS-QT-005", "loop get_string(NULL) over named arrays with pop between");
    pps_decoder_initialize(&d, NULL);
    CHECK_EQ(pps_decoder_parse_pps_str(&d, in), PPS_DECODER_OK);
    pps_decoder_push(&d, NULL);
    CHECK_EQ(pps_decoder_get_bool(&d, "paired", &paired), PPS_DECODER_OK);
    CHECK_EQ(pps_decoder_get_int(&d, "rssi", &rssi), PPS_DECODER_OK);
    CHECK_EQ(rssi, -60);
    CHECK_EQ(pps_decoder_push(&d, "available_services"), PPS_DECODER_OK);
    while (pps_decoder_get_string(&d, NULL, &next) == PPS_DECODER_OK)
        n++;
    CHECK_EQ(n, 3);
    CHECK_EQ(pps_decoder_pop(&d), PPS_DECODER_OK);
    CHECK_EQ(pps_decoder_push(&d, "gatt_available_services"), PPS_DECODER_OK);
    while (pps_decoder_get_string(&d, NULL, &next) == PPS_DECODER_OK)
        g++;
    CHECK_EQ(g, 1);
    pps_decoder_cleanup(&d);
    T_END();
}

/* ppshelpers.cpp: pps_encoder_add_json(encoder, "dat", jsonText). */
static void qt_006(void)
{
    pps_encoder_t e;
    T_BEGIN("T-PPS-QT-006", "control message with a json dat attribute and an array url list");
    pps_encoder_initialize(&e, false);
    pps_encoder_add_string(&e, "msg", "start");
    CHECK_EQ(pps_encoder_add_json(&e, "dat", "{\"a\":1}"), PPS_ENCODER_OK);
    pps_encoder_start_object(&e, "dat2");
    pps_encoder_add_string(&e, "address", "00:11");
    pps_encoder_start_array(&e, "urls");
    pps_encoder_add_string(&e, NULL, "u://x");
    pps_encoder_end_array(&e);
    pps_encoder_end_object(&e);
    CHECK_STR(pps_encoder_buffer(&e),
              "msg::start\ndat:json:{\"a\":1}\ndat2:json:{\"address\":\"00:11\",\"urls\":[\"u://x\"]}\n");
    pps_encoder_cleanup(&e);
    T_END();
}

/* qlocale_blackberry.cpp: read buffer, parse, push, get string then int by name. */
static void qt_007(void)
{
    char in[] = "@locales\nlanguage::en_US\nregion::US\nversion:n:2\n";
    pps_decoder_t d;
    const char *lang = NULL;
    int v = 0;
    T_BEGIN("T-PPS-QT-007", "locale read: initialize(NULL), parse, push(0), get_string, get_int");
    pps_decoder_initialize(&d, 0);
    if (pps_decoder_parse_pps_str(&d, in) == PPS_DECODER_OK) {
        pps_decoder_push(&d, 0);
        CHECK_EQ(pps_decoder_get_string(&d, "language", &lang), PPS_DECODER_OK);
        CHECK_STR(lang, "en_US");
        CHECK_EQ(pps_decoder_get_int(&d, "version", &v), PPS_DECODER_OK);
        CHECK_EQ(v, 2);
    } else {
        CHECK(0);
    }
    pps_decoder_cleanup(&d);
    T_END();
}

int main(void)
{
    TAP_START("pps_qt_patterns");
    qt_001();
    qt_002();
    qt_003();
    qt_004();
    qt_005();
    qt_006();
    qt_007();
    return tap_finish();
}
