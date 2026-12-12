/* SPDX-License-Identifier: Apache-2.0 */
/* T-FZ-021: libstelepps decoder and encoder. The first input byte selects the
 * parser (even: PPS text, odd: JSON); the rest is the text, copied into an
 * exactly sized heap buffer because the parsers modify it in place. A tree
 * that parses is walked with every getter (typed and mistyped), with push,
 * pop, next and goto_index, and is dumped. The top-level attributes are
 * then re-encoded as JSON and as PPS text; each output is decoded again and
 * encoded once more, and the second encoding must equal the first. */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <sys/pps.h>

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size);

#define REQUIRE(c) do { if (!(c)) { fprintf(stderr, "fuzz_pps: %s (line %d)\n", #c, __LINE__); abort(); } } while (0)
#define MAXDEPTH 40
#define MAXNODES 2000

static void touch_getters(pps_decoder_t *d, const char *name)
{
    bool b;
    int i;
    int64_t ll;
    double f;
    const char *s;

    (void)pps_decoder_get_bool(d, name, &b);
    (void)pps_decoder_get_int(d, name, &i);
    (void)pps_decoder_get_int64(d, name, &ll);
    (void)pps_decoder_get_double(d, name, &f);
    (void)pps_decoder_get_string(d, name, &s);
    if (pps_decoder_get_string(d, name, &s) == PPS_DECODER_OK)
        REQUIRE(s != NULL && strlen(s) < (size_t)1 << 30);
    (void)pps_decoder_status(d, true);
}

/* Visit every child of the current container, descending into containers. */
static void walk(pps_decoder_t *d, int depth, int *budget)
{
    int len = pps_decoder_length(d);

    REQUIRE(len >= 0);
    for (int i = 0; i < len && (*budget)-- > 0; i++) {
        pps_node_type_t t;
        const char *nm;

        REQUIRE(pps_decoder_goto_index(d, i) == PPS_DECODER_OK);
        nm = pps_decoder_name(d);
        t = pps_decoder_type(d, NULL);
        (void)pps_decoder_flags(d, NULL);
        (void)pps_decoder_is_integer(d, NULL);
        touch_getters(d, NULL);
        if (nm) {
            (void)pps_decoder_type(d, nm);
            (void)pps_decoder_flags(d, nm);
            (void)pps_decoder_is_integer(d, nm);
            touch_getters(d, nm);
            REQUIRE(pps_decoder_goto_index(d, i) == PPS_DECODER_OK);
        }
        if ((t == PPS_TYPE_OBJECT || t == PPS_TYPE_ARRAY) && depth < MAXDEPTH) {
            if (pps_decoder_push(d, NULL) == PPS_DECODER_OK) {
                walk(d, depth + 1, budget);
                REQUIRE(pps_decoder_pop(d) == PPS_DECODER_OK);
            }
            (void)pps_decoder_status(d, true);
        }
    }
    REQUIRE(pps_decoder_goto_index(d, len) == PPS_DECODER_NOT_FOUND);
    while (pps_decoder_next(d) == PPS_DECODER_OK)
        ;
}

/* Copy every attribute of the current container, in order, into the encoder. */
static void copy_attrs(pps_encoder_t *e, pps_decoder_t *d)
{
    int len = pps_decoder_length(d);

    for (int i = 0; i < len; i++) {
        if (pps_decoder_goto_index(d, i) != PPS_DECODER_OK)
            return;
        (void)pps_encoder_add_from_decoder(e, pps_decoder_name(d), d, NULL);
    }
}

static char *dup_text(const char *s)
{
    size_t n = strlen(s);
    char *c = malloc(n + 1);

    if (c)
        memcpy(c, s, n + 1);
    return c;
}

/* Decode text (PPS or JSON; the root holds the objects either way) and encode
 * the attributes of its first object.
 * Returns a malloc'd string, or NULL when parsing or encoding fails. */
static char *reencode(const char *text, bool in_json, bool out_json, bool *parse_ok)
{
    pps_decoder_t d;
    pps_encoder_t e;
    char *work = dup_text(text);
    char *out = NULL;
    pps_decoder_error_t rc;

    if (!work)
        return NULL;
    pps_decoder_initialize(&d, NULL);
    rc = in_json ? pps_decoder_parse_json_str(&d, work) : pps_decoder_parse_pps_str(&d, work);
    *parse_ok = rc == PPS_DECODER_OK;
    if (rc == PPS_DECODER_OK) {
        pps_encoder_initialize(&e, out_json);
        if (pps_decoder_push(&d, NULL) != PPS_DECODER_OK) {
            pps_encoder_cleanup(&e);
            goto done;
        }
        if (!out_json)
            (void)pps_encoder_start_object(&e, "@fz");
        copy_attrs(&e, &d);
        if (!out_json)
            (void)pps_encoder_end_object(&e);
        if (pps_encoder_buffer(&e))
            out = dup_text(pps_encoder_buffer(&e));
        pps_encoder_cleanup(&e);
    }
done:
    pps_decoder_cleanup(&d);
    free(work);
    return out;
}

static void check_fixpoint(const char *first, bool json)
{
    bool ok;
    char *second = reencode(first, json, json, &ok);

    REQUIRE(ok);
    REQUIRE(second != NULL);
    if (strcmp(first, second) != 0)
        fprintf(stderr, "fuzz_pps: not a fixpoint\n  first  %s\n  second %s\n", first, second);
    REQUIRE(strcmp(first, second) == 0);
    free(second);
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    pps_decoder_t d;
    char *text;
    bool json;
    int budget = MAXNODES;

    if (size < 1)
        return 0;
    json = data[0] & 1;
    data++;
    size--;
    text = malloc(size + 1);
    if (!text)
        return 0;
    memcpy(text, data, size);
    text[size] = '\0';

    pps_decoder_initialize(&d, NULL);
    if ((json ? pps_decoder_parse_json_str(&d, text) : pps_decoder_parse_pps_str(&d, text)) == PPS_DECODER_OK) {
        FILE *null = fopen("/dev/null", "w");
        bool ok;
        char *j, *p;

        walk(&d, 0, &budget);
        while (pps_decoder_pop(&d) == PPS_DECODER_OK)
            ;
        (void)pps_decoder_status(&d, true);
        if (null) {
            pps_decoder_dump_tree(&d, null);
            fclose(null);
        }

        /* re-parse a pristine copy: the parsers modified text in place */
        free(text);
        text = malloc(size + 1);
        if (!text) {
            pps_decoder_cleanup(&d);
            return 0;
        }
        memcpy(text, data, size);
        text[size] = '\0';

        j = reencode(text, json, true, &ok);
        REQUIRE(ok);
        if (j) {
            check_fixpoint(j, true);
            free(j);
        }
        p = reencode(text, json, false, &ok);
        REQUIRE(ok);
        if (p) {
            bool pok;
            char *again = reencode(p, false, false, &pok);

            REQUIRE(pok);
            REQUIRE(again != NULL);
            if (strcmp(p, again) != 0)
                fprintf(stderr, "fuzz_pps: PPS not a fixpoint\n  first  %s\n  second %s\n", p, again);
            REQUIRE(strcmp(p, again) == 0);
            free(again);
            free(p);
        }
    }
    pps_decoder_cleanup(&d);
    free(text);
    return 0;
}
