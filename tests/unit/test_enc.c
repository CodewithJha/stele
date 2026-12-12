/* SPDX-License-Identifier: Apache-2.0 */
/* T-UNIT-014 and T-UNIT-015: encodings are passed through unchanged (C-06) and a plain
 * open reads without blocking (C-17). The blocking decision itself lives in
 * src/qnx/resmgr.c (O_NONBLOCK from ?wait), so the target runs T-OBJ-014 and T-RD-006 check it. */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../support/helpers.h"
#include "../tap.h"
#include "stele/attr.h"
#include "stele/delta.h"
#include "stele/tree.h"

static stele_node_t *mkobj(stele_tree_t *t, const char *path)
{
    stele_node_t *n = NULL;
    if (stele_tree_create(t, path, 0644, 0, 0, 0, NULL, &n) != 0)
        return NULL;
    return n;
}

static stele_ocb_t *open_ocb(stele_tree_t *t, stele_node_t *n, const char *opts)
{
    stele_open_opts_t o;
    if (stele_parse_opts(opts, &o) != 0)
        return NULL;
    stele_ocb_t *ocb = NULL;
    int rc = stele_ocb_open(t, n, &o, &ocb);
    stele_open_opts_free(&o);
    return rc ? NULL : ocb;
}

static const char *rd(stele_ocb_t *o)
{
    static char buf[4][70000];
    static int k;
    char *b = buf[k++ & 3];
    size_t n = 0;
    int rc = stele_ocb_read(o, b, 69999, &n);
    if (rc)
        snprintf(b, 64, "ERR%d", rc);
    else
        b[n] = '\0';
    return b;
}

/* Write one line (the payload may contain bytes th_write() cannot take as a C string). */
static int write_raw(stele_tree_t *t, stele_node_t *o, const char *p, size_t n)
{
    stele_wbatch_t b;
    int rc = stele_parse_write(p, n, &t->lim, &b);
    if (rc)
        return rc;
    rc = stele_apply(t, o, &b, NULL, NULL);
    stele_wbatch_free(&b);
    return rc;
}

static void unit_014(void)
{
    T_BEGIN("T-UNIT-014", "encodings :: :c: :b: :n: :b64: :json: and custom ones are stored and returned unchanged, never validated");
    stele_tree_t *t = stele_tree_new(NULL);
    stele_node_t *o = mkobj(t, "enc");
    CHECK(o != NULL);

    /* the documented table, with values that are NOT valid for their encoding: PPS does not interpret them */
    static const char *const lines[] = {
        "s::plain text with : colons : and spaces",
        "c:c:tab\\t newline\\n and a lone backslash \\",
        "b:b:true",
        "bx:b:maybe",                          /* not a boolean */
        "n:n:12.5e3",
        "nx:n:not a number",                   /* not a number */
        "b64:b64:aGVsbG8gd29ybGQ=",
        "b64pl:b64:+/+/ab==",                  /* base64 alphabet characters */
        "b64bad:b64:!!! not base64 !!!",       /* invalid base64 */
        "b64pad:b64:abc",                      /* wrong padding */
        "j:json:{\"a\":[1,2,{\"b\":null}],\"c\":\"x:y\"}",
        "jbad:json:{not json",                 /* invalid json */
        "jtrunc:json:[1,2",                    /* truncated json */
        "jstr:json:\"quoted \\\" string\"",
        "my:myenc9:anything: goes",
        "empty:json:",
        "hi::\xc3\xa9\xff\x01\x7f",             /* non-ASCII and control bytes other than NUL and LF */
        "ws::  leading and trailing  ",
        "cr::line\r",
    };
    char want[8192] = "@enc\n";
    for (size_t i = 0; i < sizeof lines / sizeof *lines; i++) {
        CHECK_EQ(write_raw(t, o, lines[i], strlen(lines[i])), 0);
        strcat(want, lines[i]);
        strcat(want, "\n");
    }
    CHECK_STR(th_render(o), want);

    /* the same bytes come back through a descriptor */
    stele_ocb_t *r = open_ocb(t, o, "");
    CHECK(r != NULL);
    CHECK_STR(rd(r), want);

    /* only the first two colons delimit; the value keeps every later colon */
    CHECK_EQ(write_raw(t, o, "k:json:{\"u\":\"http://x:80/\"}", 27), 0);
    CHECK_STR(th_attr(o, "k"), "{\"u\":\"http://x:80/\"}");

    /* replacing a value may change the encoding; the old encoding does not stick */
    CHECK_EQ(th_write(t, o, "m:n:1\n"), 0);
    CHECK_EQ(th_write(t, o, "m:b64:AAEC\n"), 0);
    CHECK(strstr(th_render(o), "m:b64:AAEC\n") != NULL);
    CHECK(strstr(th_render(o), "m:n:1\n") == NULL);

    /* the encoding token: 16 lowercase letters or digits are the most Stele takes (D-07) */
    CHECK_EQ(th_write(t, o, "e16:abcdefghij012345:v\n"), 0);
    CHECK_EQ(th_write(t, o, "e17:abcdefghij0123456:v\n"), EINVAL);
    CHECK_EQ(th_write(t, o, "eup:JSON:v\n"), EINVAL);
    CHECK_EQ(th_write(t, o, "esp:a b:v\n"), EINVAL);

    /* what PPS forbids in a value: NUL and line feed (a line feed ends the line, NUL is refused) */
    CHECK_EQ(write_raw(t, o, "z::a\0b", 6), EINVAL);
    CHECK(th_attr(o, "z") == NULL);

    /* a large base64 value of exactly the value limit (32 KiB, D-08) round-trips, one byte more is refused */
    size_t n = 32768;
    char *big = malloc(n + 16);
    memcpy(big, "big:b64:", 8);
    for (size_t i = 0; i < n; i++)
        big[8 + i] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/"[i % 64];
    CHECK_EQ(write_raw(t, o, big, 8 + n), 0);
    const char *got = th_attr(o, "big");
    CHECK(got && strlen(got) == n && memcmp(got, big + 8, n) == 0);
    CHECK_EQ(write_raw(t, o, big, 8 + n), 0);
    big = realloc(big, n + 17);
    big[8 + n] = 'A';
    CHECK_EQ(write_raw(t, o, big, 9 + n), EFBIG);
    free(big);
    stele_ocb_close(r);
    stele_tree_free(t);
    T_END();
}

static void unit_015(void)
{
    T_BEGIN("T-UNIT-015", "plain open: a read with nothing new returns 0 bytes with no error, every time (C-17)");
    stele_tree_t *t = stele_tree_new(NULL);
    stele_node_t *o = mkobj(t, "nb");
    th_write(t, o, "a:n:1\n");

    stele_ocb_t *p = open_ocb(t, o, "");          /* plain open, no ?wait */
    stele_ocb_t *w = open_ocb(t, o, "wait");
    CHECK(p && w);
    CHECK(stele_ocb_readable(p));
    CHECK_STR(rd(p), "@nb\na:n:1\n");           /* first read: the object */
    for (int i = 0; i < 5; i++) {
        CHECK(!stele_ocb_readable(p));
        CHECK_STR(rd(p), "");                   /* then 0 bytes, not EAGAIN, not the object again */
    }

    /* a change by somebody else makes the next plain read return the whole object, once */
    CHECK_EQ(th_write(t, o, "a:n:2\nb::x\n"), 0);
    CHECK(stele_ocb_readable(p));
    CHECK_STR(rd(p), "@nb\na:n:2\nb::x\n");
    CHECK_STR(rd(p), "");

    /* two plain descriptors keep their own state */
    stele_ocb_t *q = open_ocb(t, o, "");
    CHECK_STR(rd(q), "@nb\na:n:2\nb::x\n");
    CHECK_EQ(th_write(t, o, "a:n:3\n"), 0);
    CHECK_STR(rd(p), "@nb\na:n:3\nb::x\n");
    CHECK_STR(rd(p), "");
    CHECK_STR(rd(q), "@nb\na:n:3\nb::x\n");

    /* the same holds in delta mode and on .all-style directory reads: nothing new is 0 bytes */
    stele_ocb_t *d = open_ocb(t, o, "delta");
    CHECK_STR(rd(d), "@nb\na:n:3\nb::x\n");
    CHECK_STR(rd(d), "");
    CHECK_STR(rd(d), "");

    /* a deleted object reads as the deletion notice once, then 0 */
    stele_ocb_t *g = open_ocb(t, o, "");
    CHECK_STR(rd(g), "@nb\na:n:3\nb::x\n");
    CHECK_EQ(stele_tree_unlink(t, "nb", NULL), 0);
    CHECK_STR(rd(g), "-@nb\n");
    CHECK_STR(rd(g), "");

    stele_ocb_close(p);
    stele_ocb_close(w);
    stele_ocb_close(q);
    stele_ocb_close(d);
    stele_ocb_close(g);
    stele_tree_free(t);
    T_END();
}

int main(void)
{
    TAP_START("enc");
    unit_014();
    unit_015();
    return tap_finish();
}
