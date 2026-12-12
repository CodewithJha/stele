/* SPDX-License-Identifier: Apache-2.0 */
/* T-UNIT-010 and T-UNIT-011: opts.c */
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <string.h>

#include "../tap.h"
#include "stele/opts.h"

static int po(const char *s, stele_open_opts_t *o)
{
    return stele_parse_opts(s, o);
}

static void unit_010(void)
{
    T_BEGIN("T-UNIT-010", "opts: every option, combinations, unknown and unsupported options");
    stele_open_opts_t o;

    CHECK_EQ(po("", &o), 0);
    CHECK(!o.wait && !o.delta && !o.deltadir && !o.reflect && !o.opens && !o.nopersist);
    CHECK(!o.has_verbose && o.backlog_kb == 0 && !o.has_notify && !o.filter);
    CHECK_EQ(po(NULL, &o), 0);

    CHECK_EQ(po("wait", &o), 0);      CHECK(o.wait && !o.delta);
    CHECK_EQ(po("delta", &o), 0);     CHECK(o.delta && !o.wait);
    CHECK_EQ(po("deltadir", &o), 0);  CHECK(o.deltadir && !o.delta);
    CHECK_EQ(po("reflect", &o), 0);   CHECK(o.reflect);
    CHECK_EQ(po("opens", &o), 0);     CHECK(o.opens);
    CHECK_EQ(po("nopersist", &o), 0); CHECK(o.nopersist);
    CHECK_EQ(po("verbose", &o), 0);   CHECK(o.has_verbose && o.verbose == 1);
    CHECK_EQ(po("verbose=3", &o), 0); CHECK(o.has_verbose && o.verbose == 3);
    CHECK_EQ(po("verbose=0", &o), 0); CHECK(o.has_verbose && o.verbose == 0);
    CHECK_EQ(po("backlog=1", &o), 0); CHECK_EQ(o.backlog_kb, 1);
    CHECK_EQ(po("backlog=4096", &o), 0); CHECK_EQ(o.backlog_kb, 4096);
    CHECK_EQ(po("notify=5:hvac", &o), 0);
    CHECK(o.has_notify);
    CHECK_STR(o.notify_id, "5");
    CHECK_STR(o.notify_value, "hvac");
    CHECK_EQ(po("notify=123456789012345:a:b", &o), 0);   /* 15-digit id, ':' inside the value */
    CHECK_STR(o.notify_value, "a:b");
    CHECK_EQ(po("f=temp_c", &o), 0);
    CHECK(o.filter && o.filter->n == 1);
    stele_open_opts_free(&o);

    /* combinations */
    CHECK_EQ(po("wait,delta,reflect", &o), 0);
    CHECK(o.wait && o.delta && o.reflect);
    CHECK_EQ(po("wait,delta,f=temp_c<20+-fan,backlog=8,verbose=2,opens,nopersist,notify=1:a,reflect", &o), 0);
    CHECK(o.wait && o.delta && o.reflect && o.opens && o.nopersist);
    CHECK_EQ(o.backlog_kb, 8);
    CHECK_EQ(o.verbose, 2);
    CHECK(o.has_notify && o.filter && o.filter->n == 2);
    stele_open_opts_free(&o);
    CHECK(o.filter == NULL);
    CHECK_EQ(po("f=a=5,wait", &o), 0);   /* filter ends at the next comma */
    CHECK(o.wait && o.filter && o.filter->n == 1);
    stele_open_opts_free(&o);
    CHECK_EQ(po("deltadir,wait", &o), 0);
    CHECK(o.deltadir && o.wait);

    /* malformed: EINVAL, and the output is cleaned */
    static const char *const bad[] = {
        "wiat", "WAIT", "?wait", "wait=1", "delta=", "wait,wait", "delta,deltadir",
        "deltadir,delta", ",wait", "wait,", "wait,,delta", ",", "=", "=x", "reflect=yes",
        "backlog", "backlog=", "backlog=0", "backlog=4097", "backlog=-1", "backlog=+5",
        "backlog=abc", "backlog=1,backlog=2", "backlog=99999999999999999999",
        "verbose=10", "verbose=-1", "verbose=x", "verbose=1,verbose=2",
        "notify", "notify=", "notify=5", "notify=5:", "notify=:x", "notify=a:b",
        "notify=1234567890123456:x", "notify=1:a,notify=2:b",
        "f", "f=", "f=1a", "f=a<", "f=a++b", "wait,f=a<x",
        "opens=1", "nopersist=0", "reflect,reflect", "Wait", "wait ", " wait",
    };
    for (size_t i = 0; i < sizeof bad / sizeof *bad; i++) {
        int rc = po(bad[i], &o);
        if (rc != EINVAL)
            T_DIAG("expected EINVAL for '%s', got %d", bad[i], rc);
        CHECK_EQ(rc, EINVAL);
        CHECK(o.filter == NULL && !o.wait && !o.has_notify);
    }

    /* documented but unsupported: ENOTSUP */
    static const char *const unsup[] = {
        "crypt", "crypt=domain", "server", "flow", "flow=5", "cred", "hiwater=50",
        "hiwater", "critical", "wait,critical", "delta,server,reflect",
    };
    for (size_t i = 0; i < sizeof unsup / sizeof *unsup; i++) {
        int rc = po(unsup[i], &o);
        if (rc != ENOTSUP)
            T_DIAG("expected ENOTSUP for '%s', got %d", unsup[i], rc);
        CHECK_EQ(rc, ENOTSUP);
    }
    /* the first problem from the left decides */
    CHECK_EQ(po("bogus,crypt", &o), EINVAL);
    CHECK_EQ(po("crypt,bogus", &o), ENOTSUP);

    /* splitting an open path */
    size_t n;
    const char *s = stele_split_open_path("demo/hvac/status?wait,delta", &n);
    CHECK_EQ(n, 16);
    CHECK_STR(s, "wait,delta");
    s = stele_split_open_path("status", &n);
    CHECK(s == NULL);
    CHECK_EQ(n, 6);
    s = stele_split_open_path("status?", &n);
    CHECK(s && *s == 0 && n == 6);
    T_END();
}

static stele_attrchg_t chg(const char *name, const char *val, int deleted)
{
    stele_attrchg_t c;
    memset(&c, 0, sizeof c);
    c.name = name;
    c.enc = "";
    c.value = val;
    c.vlen = strlen(val);
    c.deleted = deleted;
    return c;
}

static int fm(const char *expr, const char *name, const char *val, int deleted)
{
    stele_filter_t *f;
    int rc = stele_filter_parse(expr, strlen(expr), &f);
    if (rc) {
        T_DIAG("filter '%s' failed to parse: %d", expr, rc);
        return -1;
    }
    stele_attrchg_t c = chg(name, val, deleted);
    int m = stele_filter_match(f, &c, 1);
    stele_filter_free(f);
    return m;
}

static int fparse(const char *expr)
{
    stele_filter_t *f = NULL;
    int rc = stele_filter_parse(expr, strlen(expr), &f);
    CHECK((rc == 0) == (f != NULL));
    stele_filter_free(f);
    return rc;
}

static void unit_011(void)
{
    T_BEGIN("T-UNIT-011", "opts: filter expressions, operators, escapes, integer edge cases");
    long long v;

    /* strict integer parser */
    CHECK_EQ(stele_parse_int("0", 1, &v), 0);   CHECK(v == 0);
    CHECK_EQ(stele_parse_int("+5", 2, &v), 0);  CHECK(v == 5);          /* leading plus */
    CHECK_EQ(stele_parse_int("-5", 2, &v), 0);  CHECK(v == -5);
    CHECK_EQ(stele_parse_int("-0", 2, &v), 0);  CHECK(v == 0);
    CHECK_EQ(stele_parse_int("+0", 2, &v), 0);  CHECK(v == 0);
    CHECK_EQ(stele_parse_int("007", 3, &v), 0); CHECK(v == 7);
    CHECK_EQ(stele_parse_int("9223372036854775807", 19, &v), 0);
    CHECK(v == LLONG_MAX);
    CHECK_EQ(stele_parse_int("+9223372036854775807", 20, &v), 0);
    CHECK(v == LLONG_MAX);
    CHECK_EQ(stele_parse_int("-9223372036854775808", 20, &v), 0);        /* LLONG_MIN */
    CHECK(v == LLONG_MIN);
    CHECK_EQ(stele_parse_int("9223372036854775808", 19, &v), ERANGE);    /* LLONG_MAX + 1 */
    CHECK_EQ(stele_parse_int("-9223372036854775809", 20, &v), ERANGE);   /* LLONG_MIN - 1 */
    CHECK_EQ(stele_parse_int("+9223372036854775808", 20, &v), ERANGE);
    CHECK_EQ(stele_parse_int("99999999999999999999999999", 26, &v), ERANGE);
    CHECK_EQ(stele_parse_int("00000000000000000000000000000000005", 35, &v), 0);   /* long but fits */
    CHECK(v == 5);
    static const char *const nonint[] = {"", "+", "-", "5 ", " 5", "0x10", "1e3", "+-5",
                                         "--5", "5.0", "1_000", "a", "\xd9\xa5"};
    for (size_t i = 0; i < sizeof nonint / sizeof *nonint; i++)
        CHECK_EQ(stele_parse_int(nonint[i], strlen(nonint[i]), &v), EINVAL);

    /* operators on integers */
    CHECK_EQ(fm("temp_c", "temp_c", "7", 0), 1);
    CHECK_EQ(fm("temp_c", "other", "7", 0), 0);
    CHECK_EQ(fm("temp_c", "temp_c", "7", 1), 0);          /* deletion needs -attr (Q-07) */
    CHECK_EQ(fm("-temp_c", "temp_c", "", 1), 1);
    CHECK_EQ(fm("-temp_c", "temp_c", "7", 0), 0);
    CHECK_EQ(fm("-temp_c", "other", "", 1), 0);
    CHECK_EQ(fm("temp_c<20", "temp_c", "19", 0), 1);
    CHECK_EQ(fm("temp_c<20", "temp_c", "20", 0), 0);
    CHECK_EQ(fm("temp_c<=20", "temp_c", "20", 0), 1);
    CHECK_EQ(fm("temp_c<=20", "temp_c", "21", 0), 0);
    CHECK_EQ(fm("temp_c>20", "temp_c", "21", 0), 1);
    CHECK_EQ(fm("temp_c>20", "temp_c", "20", 0), 0);
    CHECK_EQ(fm("temp_c>=20", "temp_c", "20", 0), 1);
    CHECK_EQ(fm("temp_c>=20", "temp_c", "19", 0), 0);
    CHECK_EQ(fm("t=20", "t", "20", 0), 1);
    CHECK_EQ(fm("t==20", "t", "20", 0), 1);
    CHECK_EQ(fm("t=20", "t", "21", 0), 0);
    CHECK_EQ(fm("t!=20", "t", "21", 0), 1);
    CHECK_EQ(fm("t!=20", "t", "20", 0), 0);
    CHECK_EQ(fm("t<0", "t", "-1", 0), 1);
    /* '+' separates attrspecs, so a literal leading plus is written "\+" */
    CHECK_EQ(fm("t=\\+5", "t", "5", 0), 1);
    CHECK_EQ(fm("t=\\+5", "t", "+5", 0), 1);
    CHECK_EQ(fparse("t=+5"), EINVAL);                       /* "5" would be an attrspec */
    CHECK_EQ(fm("t=5", "t", "+5", 0), 1);
    CHECK_EQ(fm("t=05", "t", "5", 0), 1);                  /* compared as integers */

    /* a value that is not an integer never matches an integer comparison */
    CHECK_EQ(fm("t<20", "t", "abc", 0), 0);
    CHECK_EQ(fm("t<20", "t", "", 0), 0);
    CHECK_EQ(fm("t>=0", "t", "1.5", 0), 0);
    CHECK_EQ(fm("t!=20", "t", "abc", 0), 0);
    CHECK_EQ(fm("t=20", "t", "20 ", 0), 0);
    CHECK_EQ(fm("t<20", "t", "99999999999999999999", 0), 0);   /* attribute overflows */

    /* long long extremes */
    CHECK_EQ(fm("t>=-9223372036854775808", "t", "-9223372036854775808", 0), 1);
    CHECK_EQ(fm("t>=-9223372036854775808", "t", "0", 0), 1);
    CHECK_EQ(fm("t<-9223372036854775808", "t", "-9223372036854775808", 0), 0);
    CHECK_EQ(fm("t=9223372036854775807", "t", "9223372036854775807", 0), 1);
    CHECK_EQ(fm("t>9223372036854775807", "t", "9223372036854775807", 0), 0);
    CHECK_EQ(fm("t<=\\+9223372036854775807", "t", "9223372036854775807", 0), 1);

    /* an out-of-range right side: ordering is an error, equality is text */
    CHECK_EQ(fparse("t<99999999999999999999"), EINVAL);
    CHECK_EQ(fparse("t>=-9223372036854775809"), EINVAL);
    CHECK_EQ(fparse("t=99999999999999999999"), 0);
    CHECK_EQ(fm("t=99999999999999999999", "t", "99999999999999999999", 0), 1);
    CHECK_EQ(fm("t=99999999999999999999", "t", "5", 0), 0);
    CHECK_EQ(fm("t!=99999999999999999999", "t", "5", 0), 1);

    /* strings */
    CHECK_EQ(fm("name=bob", "name", "bob", 0), 1);
    CHECK_EQ(fm("name=bob", "name", "Bob", 0), 0);
    CHECK_EQ(fm("name==bob", "name", "bob", 0), 1);
    CHECK_EQ(fm("name!=bob", "name", "alice", 0), 1);
    CHECK_EQ(fm("name!=bob", "name", "bob", 0), 0);
    CHECK_EQ(fm("name=", "name", "", 0), 1);               /* empty string */
    CHECK_EQ(fm("name=", "name", "x", 0), 0);
    CHECK_EQ(fm("name=bob", "name", "bobby", 0), 0);

    /* escapes */
    CHECK_EQ(fm("s=a\\+b", "s", "a+b", 0), 1);
    CHECK_EQ(fm("s=a\\+b", "s", "a", 0), 0);
    CHECK_EQ(fm("s=a\\\\b", "s", "a\\b", 0), 1);
    CHECK_EQ(fm("s=\\+", "s", "+", 0), 1);
    CHECK_EQ(fparse("s=\\x"), EINVAL);
    CHECK_EQ(fparse("s=abc\\"), EINVAL);
    {
        stele_filter_t *f;
        const char *e1 = "s=a\\+b+c<5";
        CHECK_EQ(stele_filter_parse(e1, strlen(e1), &f), 0);
        if (!f)
            return;
        CHECK_EQ(f->n, 2);
        CHECK_STR(f->spec[0].sval, "a+b");
        CHECK_STR(f->spec[1].name, "c");
        stele_filter_free(f);
    }

    /* several attrspecs */
    {
        stele_filter_t *f;
        const char *e = "temp_c<20+-fan+mode=auto";
        CHECK_EQ(stele_filter_parse(e, strlen(e), &f), 0);
        CHECK_EQ(f->n, 3);
        stele_attrchg_t a = chg("temp_c", "10", 0), b = chg("temp_c", "30", 0);
        stele_attrchg_t c = chg("fan", "", 1), d = chg("mode", "auto", 0);
        stele_attrchg_t e2 = chg("mode", "manual", 0), g = chg("fan", "1", 0);
        CHECK(stele_filter_match_chg(f, &a));
        CHECK(!stele_filter_match_chg(f, &b));
        CHECK(stele_filter_match_chg(f, &c));
        CHECK(stele_filter_match_chg(f, &d));
        CHECK(!stele_filter_match_chg(f, &e2));
        CHECK(!stele_filter_match_chg(f, &g));
        stele_attrchg_t all[] = {b, e2, c};
        CHECK(stele_filter_match(f, all, 3));
        CHECK(!stele_filter_match(f, all, 2));
        stele_filter_free(f);
    }

    /* malformed expressions */
    static const char *const bad[] = {
        "", "+a", "a+", "a++b", "1a", "a b", "a<", "a<x", "a<=", "a>1.5", "a!5", "a!",
        "-a=5", "-a<5", "-", "a=1+", "=5", "<5", "a\x01x", "a,b", "a:b", "a<5x",
    };
    for (size_t i = 0; i < sizeof bad / sizeof *bad; i++) {
        int rc = fparse(bad[i]);
        if (rc != EINVAL)
            T_DIAG("expected EINVAL for '%s', got %d", bad[i], rc);
        CHECK_EQ(rc, EINVAL);
    }
    CHECK_EQ(stele_filter_parse("a\0b", 3, &(stele_filter_t *){NULL}), EINVAL);   /* NUL */
    T_END();
}

int main(void)
{
    TAP_START("opts");
    unit_010();
    unit_011();
    return tap_finish();
}
