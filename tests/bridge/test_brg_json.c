/* SPDX-License-Identifier: Apache-2.0 */
/* Helper tests for the json payload mode (T-BRG-030, an ID added by Stele; T-BRG-020 to T-BRG-024 in TESTING.md are QPP). */
#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <string.h>

#include "../tap.h"
#include "json.h"

static int parse(const char *s, char *v, size_t vcap, size_t *vl, char *enc, size_t ecap, int *he)
{
    return sb_json_parse_set(s, strlen(s), v, vcap, vl, enc, ecap, he);
}

int main(void)
{
    TAP_START("test_brg_json");
    char v[64], enc[8];
    size_t vl = 0;
    int he = 0;

    T_BEGIN("T-BRG-030", "json escape: quotes, backslash, control bytes, invalid UTF-8");
    stele_sbuf_t o;
    stele_sbuf_init(&o);
    sb_json_escape(&o, "a\"b\\c\n\t\x01", 8);
    CHECK_EQ(o.len, 25);
    CHECK(memcmp(o.p, "a\\\"b\\\\c\\u000a\\u0009\\u0001", 25) == 0);
    o.len = 0;
    sb_json_escape(&o, "\xc3\xa9", 2);          /* valid UTF-8 stays */
    CHECK(o.len == 2);
    o.len = 0;
    sb_json_escape(&o, "\xff\xfe", 2);          /* invalid: each byte escaped */
    CHECK(o.len == 12 && memcmp(o.p, "\\u00ff\\u00fe", 12) == 0);
    stele_sbuf_free(&o);
    T_END();

    T_BEGIN("T-BRG-030", "json parse: v and enc, other scalar members, escapes");
    CHECK_EQ(parse("{\"v\":\"21.5\"}", v, sizeof v, &vl, enc, sizeof enc, &he), 0);
    CHECK(vl == 4 && strcmp(v, "21.5") == 0 && !he);
    CHECK_EQ(parse(" { \"x\" : 12 , \"v\" : \"a\\\"b\\u0041\" , \"enc\":\"n\", \"t\":true, \"z\":null } ",
                   v, sizeof v, &vl, enc, sizeof enc, &he), 0);
    CHECK_STR(v, "a\"bA");
    CHECK(he && strcmp(enc, "n") == 0);
    CHECK_EQ(parse("{\"v\":\"a\\u0000b\"}", v, sizeof v, &vl, enc, sizeof enc, &he), 0);
    CHECK_EQ(vl, 3);                           /* a NUL is kept, the bridge refuses it later */
    T_END();

    T_BEGIN("T-BRG-030", "json parse: malformed, nested and oversize input is refused");
    static const char *const bad[] = {"", "{", "{}", "[]", "{\"v\":1}", "{\"v\":\"x\"", "{\"v\":\"x\"} x",
                                      "{\"v\":\"x\",\"o\":{}}", "{\"v\":\"x\",\"o\":[1]}",
                                      "{\"v\":\"\\q\"}", "{\"v\":\"x\",}", "{'v':'x'}",
                                      "{\"v\":\"x\",\"enc\":5}", "{\"v\":\"\\ud800\"}"};
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        int rc = parse(bad[i], v, sizeof v, &vl, enc, sizeof enc, &he);
        if (rc != EINVAL) {
            printf("# accepted: %s (rc %d)\n", bad[i], rc);
            CHECK(0);
        }
    }
    CHECK_EQ(parse("{\"v\":\"0123456789\"}", v, 8, &vl, enc, sizeof enc, &he), EFBIG);
    CHECK_EQ(parse("{\"v\":\"x\",\"enc\":\"0123456789\"}", v, sizeof v, &vl, enc, 4, &he), EFBIG);
    T_END();
    return tap_finish();
}
