/* SPDX-License-Identifier: Apache-2.0 */
/* T-FZ-002 and T-FZ-004: open options, ?f= filters and control-object
 * paths. The input is split at NUL bytes: part 0 is the text after the '?'
 * of an open path (also fed to the filter parser and, behind "f=", to the
 * option parser); every later part is an attribute line that becomes one
 * change in the batch the filter is evaluated against. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "stele/opts.h"

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size);

#define REQUIRE(c) do { if (!(c)) { fprintf(stderr, "fuzz_opts: %s (line %d)\n", #c, __LINE__); abort(); } } while (0)
#define MAXCHG 8

static void parse_opts_text(const char *s)
{
    stele_open_opts_t o;
    int rc;

    memset(&o, 0xA5, sizeof o);
    rc = stele_parse_opts(s, &o);
    if (rc == 0) {
        REQUIRE(o.verbose >= 0 && o.verbose <= 9);
        stele_open_opts_free(&o);
    } else {
        REQUIRE(o.filter == NULL && o.wait == 0 && o.delta == 0);
    }
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    char *s = malloc(size + 4);
    stele_attrchg_t chg[MAXCHG];
    size_t nchg = 0, p0;
    stele_filter_t *f = NULL;
    long long iv;

    if (!s)
        return 0;
    memcpy(s, data, size);
    s[size] = '\0';
    p0 = strlen(s);

    parse_opts_text(s);
    {
        char *pre = malloc(p0 + 4);
        if (pre) {
            memcpy(pre, "f=", 2);
            memcpy(pre + 2, s, p0 + 1);
            parse_opts_text(pre);
            free(pre);
        }
    }
    {
        size_t plen = 0;
        char *path = malloc(p0 + 8);
        if (path) {
            snprintf(path, p0 + 8, "o?%s", s);
            (void)stele_split_open_path(path, &plen);
            REQUIRE(plen <= strlen(path));
            free(path);
        }
    }
    {
        size_t plen = 0;
        (void)stele_split_open_path(s, &plen);
    }
    (void)stele_parse_int(s, p0, &iv);

    for (size_t pos = p0 + 1; pos <= size && nchg < MAXCHG; ) {
        const char *part = s + pos;
        size_t plen = strlen(part);
        stele_line_t l;

        if (pos > size)
            break;
        if (stele_line_parse(part, plen, NULL, &l) == 0 && l.kind != STELE_LINE_OBJ) {
            static char strs[MAXCHG][3][96];
            size_t k = nchg;
            size_t nl = l.name_len < 95 ? l.name_len : 95, el = l.enc_len < 95 ? l.enc_len : 95;
            size_t vl = l.val_len < 95 ? l.val_len : 95;

            if (nl)
                memcpy(strs[k][0], l.name, nl);
            strs[k][0][nl] = 0;
            if (el)
                memcpy(strs[k][1], l.enc, el);
            strs[k][1][el] = 0;
            if (vl)
                memcpy(strs[k][2], l.val, vl);
            strs[k][2][vl] = 0;
            chg[k].name = strs[k][0];
            chg[k].enc = strs[k][1];
            chg[k].value = strs[k][2];
            chg[k].vlen = vl;
            chg[k].deleted = l.kind == STELE_LINE_DEL;
            chg[k].qual = l.qset;
            nchg++;
        }
        pos += plen + 1;
    }

    if (stele_filter_parse(s, p0, &f) == 0) {
        REQUIRE(f != NULL);
        (void)stele_filter_match(f, chg, nchg);
        for (size_t i = 0; i < nchg; i++)
            (void)stele_filter_match_chg(f, &chg[i]);
        stele_filter_free(f);
    } else {
        REQUIRE(f == NULL);
    }
    free(s);
    return 0;
}
