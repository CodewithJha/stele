/* SPDX-License-Identifier: Apache-2.0 */
/* T-UNIT-001 to T-UNIT-003: attr.c */
#include <errno.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>

#include "../tap.h"
#include "stele/attr.h"

static int parse(const char *s, stele_line_t *l)
{
    return stele_line_parse(s, strlen(s), NULL, l);
}

static int roundtrip(const char *line)
{
    stele_line_t l;
    char buf[64 * 1024];
    if (parse(line, &l) != 0)
        return 0;
    size_t n = stele_line_render(&l, buf, sizeof buf);
    return n == strlen(line) + 1 && memcmp(buf, line, n - 1) == 0 && buf[n - 1] == '\n';
}

static void unit_001(void)
{
    T_BEGIN("T-UNIT-001", "attr: valid lines for every encoding round-trip");
    static const char *const lines[] = {
        "name::hello world",       /* string */
        "ch:c:x",                  /* char */
        "bool:b:true",             /* boolean */
        "temp_c:n:22.0",           /* number */
        "blob:b64:aGVsbG8=",       /* base64 */
        "doc:json:{\"a\":[1,2]}",    /* json */
        "custom:foo9:anything",    /* custom encoding token */
        "empty::",                 /* empty value */
        "colons::a:b:c:",          /* colons inside the value */
        "_u.x1:n:-5",              /* name charset */
        "[n]t:n:1",                /* qualifier on read format */
        "-gone",                   /* deletion */
        "@status",                 /* object header */
        "[n]@status",
    };
    for (size_t i = 0; i < sizeof lines / sizeof *lines; i++) {
        if (!roundtrip(lines[i]))
            T_DIAG("round trip failed: %s", lines[i]);
        CHECK(roundtrip(lines[i]));
    }

    stele_line_t l;
    CHECK_EQ(parse("temp_c:n:22.0", &l), 0);
    CHECK_EQ(l.kind, STELE_LINE_ATTR);
    CHECK_EQ(l.name_len, 6);
    CHECK_EQ(l.enc_len, 1);
    CHECK_EQ(l.val_len, 4);
    CHECK(memcmp(l.val, "22.0", 4) == 0);

    /* Whole-payload parse: several lines, last without a newline. */
    stele_wbatch_t b;
    const char *w = "a:n:1\nb::two\n-c\n[n]d:n:4";
    CHECK_EQ(stele_parse_write(w, strlen(w), NULL, &b), 0);
    CHECK_EQ(b.n, 4);
    CHECK_EQ(b.ops[0].kind, STELE_OP_SET);
    CHECK_STR(b.ops[0].name, "a");
    CHECK_STR(b.ops[0].enc, "n");
    CHECK_EQ(b.ops[2].kind, STELE_OP_DEL);
    CHECK_EQ(b.ops[3].qset, STELE_Q_N);
    CHECK_EQ(b.bytes, strlen(w));
    stele_wbatch_free(&b);

    /* An empty payload is a valid, empty batch. */
    CHECK_EQ(stele_parse_write("", 0, NULL, &b), 0);
    CHECK_EQ(b.n, 0);
    stele_wbatch_free(&b);

    /* Stored attribute rendering shows [n] only when set. */
    stele_attr_t a;
    memset(&a, 0, sizeof a);
    a.name = "x";
    strcpy(a.enc, "n");
    a.value = "1";
    a.vlen = 1;
    char buf[32];
    size_t n = stele_attr_render(&a, buf, sizeof buf);
    CHECK_EQ(n, 6);
    CHECK(memcmp(buf, "x:n:1\n", 6) == 0);
    a.qual = STELE_Q_N;
    n = stele_attr_render(&a, buf, sizeof buf);
    CHECK_EQ(n, 9);
    CHECK(memcmp(buf, "[n]x:n:1\n", 9) == 0);
    /* Too small: needed size is returned. */
    CHECK_EQ(stele_attr_render(&a, buf, 3), 9);
    T_END();
}

static void unit_002(void)
{
    T_BEGIN("T-UNIT-002", "attr: reject invalid names, missing colons, NUL, over-long tokens");
    static const char *const bad[] = {
        "",              /* empty line */
        "1a::x",         /* name starts with a digit */
        ".a::x",
        "a b::x",
        "a-b::x",
        "a/b::x",
        "a@b::x",
        ":n:x",          /* empty name */
        "abc",           /* no colon */
        "abc:n",         /* one colon only */
        "abc:",
        "a:N:x",         /* uppercase encoding */
        "a:b-c:x",       /* encoding charset */
        "a:12345678901234567:x", /* encoding of 17 bytes */
        "-",
        "-1x",
        "-a:b",
        "@",
        "@.hidden",
        "@a/b",
        "@a?b",
        "+@x",           /* notifications are output only */
        "|@x",
        "#@x",
        "[x]a::b",       /* unknown qualifier */
        "[n]-a",         /* qualifier on a deletion */
        "[i]@x",         /* item qualifier on an object line */
    };
    stele_line_t l;
    for (size_t i = 0; i < sizeof bad / sizeof *bad; i++) {
        int rc = parse(bad[i], &l);
        if (rc != EINVAL)
            T_DIAG("expected EINVAL for '%s', got %d", bad[i], rc);
        CHECK_EQ(rc, EINVAL);
    }

    /* NUL and newline inside a line. */
    CHECK_EQ(stele_line_parse("a::x\0y", 6, NULL, &l), EINVAL);
    CHECK_EQ(stele_line_parse("a::x\ny", 6, NULL, &l), EINVAL);
    CHECK_EQ(stele_line_parse("\0", 1, NULL, &l), EINVAL);

    /* Over-long tokens. */
    char *big = malloc(40000);
    memset(big, 'a', 300);
    memcpy(big + 300, "::x", 3);
    CHECK_EQ(stele_line_parse(big, 303, NULL, &l), ENAMETOOLONG);
    memcpy(big, "a::", 3);
    memset(big + 3, 'v', 32769);
    CHECK_EQ(stele_line_parse(big, 3 + 32768, NULL, &l), 0);   /* exactly the limit */
    CHECK_EQ(stele_line_parse(big, 3 + 32769, NULL, &l), EFBIG);
    memset(big, 'a', 255);
    memcpy(big + 255, "::x", 3);
    CHECK_EQ(stele_line_parse(big, 258, NULL, &l), 0);          /* 255-byte name */
    memset(big, 'a', 256);
    memcpy(big + 256, ":-x", 3);
    CHECK_EQ(stele_line_parse(big, 259, NULL, &l), ENAMETOOLONG);
    char del[300];
    del[0] = '-';
    memset(del + 1, 'a', 256);
    CHECK_EQ(stele_line_parse(del, 257, NULL, &l), ENAMETOOLONG);
    free(big);

    /* Whole-write rejection is all-or-nothing. */
    stele_wbatch_t b;
    CHECK_EQ(stele_parse_write("a::1\nb c::2\n", 13, NULL, &b), EINVAL);
    CHECK_EQ(b.n, 0);
    CHECK_EQ(stele_parse_write("a::1\n\nb::2\n", 12, NULL, &b), EINVAL);   /* empty line */
    CHECK_EQ(stele_parse_write("a::1\n\n", 7, NULL, &b), EINVAL);
    CHECK_EQ(stele_parse_write("a::1\0\nb::2", 11, NULL, &b), EINVAL);     /* NUL in payload */
    CHECK_EQ(stele_parse_write("@a\n@a\n", 6, NULL, &b), EINVAL);          /* two object lines */
    CHECK_EQ(stele_parse_write("[i]a::\n", 7, NULL, &b), EINVAL);           /* item without separator */
    stele_limits_t lim;
    stele_limits_default(&lim);
    lim.write = 8;
    CHECK_EQ(stele_parse_write("a::1\nb::2\n", 11, &lim, &b), EFBIG);
    lim.write = 65536;
    lim.value = 4;
    CHECK_EQ(stele_parse_write("a::12345\n", 9, &lim, &b), EFBIG);
    CHECK_EQ(stele_parse_write("a::1234\n", 8, &lim, &b), 0);
    stele_wbatch_free(&b);

    /* Name predicates directly. */
    CHECK(stele_name_valid_attr("a", 1));
    CHECK(!stele_name_valid_attr("", 0));
    CHECK(stele_name_valid_obj("status", 6));
    CHECK(!stele_name_valid_obj(".all", 4));
    CHECK(!stele_name_valid_obj(".notify", 7));
    CHECK(!stele_name_valid_obj("a\nb", 3));
    CHECK(!stele_name_valid_obj("a\0b", 3));
    CHECK(stele_name_valid_obj("a b:c", 5));
    T_END();
}

static int q(const char *s, unsigned *set, unsigned *clr, size_t *used)
{
    return stele_qual_parse(s, strlen(s), used, set, clr);
}

static void unit_003(void)
{
    T_BEGIN("T-UNIT-003", "attr: qualifier parsing [n] [-n] [i] [-i], combinations, unknown letters");
    unsigned set, clr;
    size_t used;
    CHECK_EQ(q("[n]", &set, &clr, &used), 0);
    CHECK(set == STELE_Q_N && clr == 0 && used == 3);
    CHECK_EQ(q("[-n]", &set, &clr, &used), 0);
    CHECK(set == 0 && clr == STELE_Q_N && used == 4);
    CHECK_EQ(q("[i]", &set, &clr, &used), 0);
    CHECK(set == STELE_Q_I && clr == 0);
    CHECK_EQ(q("[-i]", &set, &clr, &used), 0);
    CHECK(set == 0 && clr == STELE_Q_I);
    CHECK_EQ(q("[n,i]", &set, &clr, &used), 0);
    CHECK(set == (STELE_Q_N | STELE_Q_I) && clr == 0 && used == 5);
    CHECK_EQ(q("[n,-i]", &set, &clr, &used), 0);
    CHECK(set == STELE_Q_N && clr == STELE_Q_I);
    CHECK_EQ(q("[-n,i]", &set, &clr, &used), 0);
    CHECK(set == STELE_Q_I && clr == STELE_Q_N);
    CHECK_EQ(q("[-n,-i]", &set, &clr, &used), 0);
    CHECK(set == 0 && clr == (STELE_Q_N | STELE_Q_I));
    CHECK_EQ(q("[i,n]rest", &set, &clr, &used), 0);   /* order does not matter, stops at ] */
    CHECK_EQ(used, 5);

    static const char *const bad[] = {
        "[]", "[x]", "[N]", "[n", "[", "n]", "[n,]", "[,n]", "[nn]", "[n,n]",
        "[n,-n]", "[-n,n]", "[i,i]", "[-]", "[--n]", "[n i]", "[ n]", "[n ]",
        "[n;i]", "[z,n]", "[n,z]", "[-z]",
    };
    for (size_t i = 0; i < sizeof bad / sizeof *bad; i++) {
        int rc = q(bad[i], &set, &clr, &used);
        if (rc != EINVAL)
            T_DIAG("expected EINVAL for %s, got %d", bad[i], rc);
        CHECK_EQ(rc, EINVAL);
    }

    /* Through the line parser and the batch. */
    stele_line_t l;
    CHECK_EQ(parse("[-n]a:n:1", &l), 0);
    CHECK(l.qclr == STELE_Q_N && l.qset == 0);
    CHECK_EQ(parse("[i]tools::hammer,", &l), 0);
    CHECK(l.qset == STELE_Q_I);
    CHECK_EQ(parse("[x]a::1", &l), EINVAL);
    CHECK_EQ(parse("[n]@obj", &l), 0);
    CHECK_EQ(l.kind, STELE_LINE_OBJ);

    stele_wbatch_t b;
    const char *w = "[n]@obj\n[i]tools::hammer,\n[-i]tools::saw,\n[n,i]x::y;\n[-n]p:n:1\n";
    CHECK_EQ(stele_parse_write(w, strlen(w), NULL, &b), 0);
    CHECK_EQ(b.has_obj, 1);
    CHECK_STR(b.obj_name, "obj");
    CHECK_EQ(b.oqset, STELE_Q_N);
    CHECK_EQ(b.n, 4);
    CHECK_EQ(b.ops[0].kind, STELE_OP_ITEM_ADD);
    CHECK_EQ(b.ops[1].kind, STELE_OP_ITEM_DEL);
    CHECK_EQ(b.ops[2].kind, STELE_OP_ITEM_ADD);
    CHECK_EQ(b.ops[2].qset, STELE_Q_N);
    CHECK_EQ(b.ops[3].kind, STELE_OP_SET);
    CHECK_EQ(b.ops[3].qclr, STELE_Q_N);
    stele_wbatch_free(&b);

    /* Rendering of a parsed qualifier list. */
    char buf[64];
    CHECK_EQ(parse("[n,-i]a::1", &l), 0);
    size_t n = stele_line_render(&l, buf, sizeof buf);
    CHECK(n == 11 && memcmp(buf, "[n,-i]a::1\n", 11) == 0);
    T_END();
}

int main(void)
{
    TAP_START("attr");
    unit_001();
    unit_002();
    unit_003();
    return tap_finish();
}
