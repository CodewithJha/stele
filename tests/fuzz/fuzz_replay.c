/* SPDX-License-Identifier: Apache-2.0 */
/* stele-replay input readers: the .stelerec file loader, header and event
 * line parsers, the JSON reader under them, the event-stream to recording
 * converter, the delta-stream converter and the journal-to-recording reader.
 * A file that loads is also replayed (dry and into an in-process tree).
 *
 * The first byte selects the reader (byte % 6); the rest is its input. */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

#include "jsonv.h"
#include "rec.h"
#include "replay.h"

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size);

#define REQUIRE(c) do { if (!(c)) { fprintf(stderr, "fuzz_replay: %s (line %d)\n", #c, __LINE__); abort(); } } while (0)

static FILE *devnull;

static void emit(void *ctx, const char *line, size_t len)
{
    size_t *n = ctx;
    REQUIRE(len > 0 && line[len - 1] == '\n');
    (*n)++;
}

static void replay_file(const srec_file_t *f)
{
    stele_tree_t *t = stele_tree_new(NULL);
    srec_target_t tgt;
    srec_replay_opts_t o;
    srec_replay_stats_t st;
    srec_remap_t rm = {"/pps/a", "/pps/b"};

    if (!t)
        return;
    memset(&o, 0, sizeof o);
    o.speed = 0;
    o.loops = 1;
    o.out = devnull;
    o.remaps = &rm;
    o.nremaps = 1;
    o.dry = 1;
    memset(&st, 0, sizeof st);
    memset(&tgt, 0, sizeof tgt);
    (void)srec_replay(f, &tgt, &o, &st);
    o.dry = 0;
    if (srec_target_tree(t, "/pps", &tgt) == 0) {
        (void)srec_replay(f, &tgt, &o, &st);
        stele_free(tgt.ctx);
    }
    stele_tree_free(t);
}

static void each_line(const char *s, size_t n, void (*fn)(const char *, size_t, void *), void *ctx)
{
    size_t start = 0;
    for (size_t i = 0; i <= n; i++) {
        if (i == n || s[i] == '\n') {
            fn(s + start, i - start, ctx);
            start = i + 1;
        }
    }
}

static void one_line(const char *l, size_t n, void *ctx)
{
    srec_line_t sl;
    char err[128];
    stele_sbuf_t sb;
    jv_t *v;

    (void)ctx;
    memset(&sl, 0, sizeof sl);
    if (srec_parse_line(l, n, &sl, err, sizeof err) == 0)
        srec_line_free(&sl);
    stele_sbuf_init(&sb);
    if (srec_event_to_line(l, n, 1796810400.0, &sb) == 0) {
        /* what the converter writes is a line the loader accepts */
        memset(&sl, 0, sizeof sl);
        REQUIRE(srec_parse_line(sb.p, sb.len ? sb.len - 1 : 0, &sl, err, sizeof err) == 0);
        srec_line_free(&sl);
    }
    stele_sbuf_free(&sb);
    v = jv_parse(l, n, err, sizeof err);
    if (v)
        jv_free(v);
}

static void delta_chunks(const uint8_t *d, size_t n)
{
    size_t lines = 0, pos = 0;
    srec_delta_t *dl = srec_delta_new("/pps/demo/hvac", emit, &lines);

    if (!dl)
        return;
    while (pos <= n) {
        const uint8_t *e = memchr(d + pos, 0, n - pos);
        size_t len = e ? (size_t)(e - (d + pos)) : n - pos;
        (void)srec_delta_feed(dl, (const char *)d + pos, len, (double)pos / 100.0);
        pos += len + 1;
    }
    srec_delta_free(dl);
}

static void journal_bytes(const uint8_t *d, size_t n)
{
    srec_jstats_t st;
    int fd = memfd_create("fz", 0);
    char path[64];

    if (fd < 0)
        return;
    if (n && write(fd, d, n) != (ssize_t)n) {
        close(fd);
        return;
    }
    snprintf(path, sizeof path, "/proc/self/fd/%d", fd);
    memset(&st, 0, sizeof st);
    (void)srec_from_journal(path, "/pps", devnull, &st);
    close(fd);
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    const char *s = (const char *)data + 1;
    size_t n = size ? size - 1 : 0;
    char err[128];

    if (size == 0)
        return 0;
    if (!devnull)
        devnull = fopen("/dev/null", "w");
    switch (data[0] % 6) {
    case 0: {
        srec_file_t f;
        size_t eline = 0;

        memset(&f, 0, sizeof f);
        if (srec_load_buf(s, n, &f, &eline, err, sizeof err) == 0) {
            replay_file(&f);
            srec_file_free(&f);
        }
        break;
    }
    case 1:
        each_line(s, n, one_line, NULL);
        break;
    case 2: {
        srec_header_t h;
        (void)srec_parse_header(s, n, &h, err, sizeof err);
        break;
    }
    case 3:
        delta_chunks((const uint8_t *)s, n);
        break;
    case 4:
        journal_bytes((const uint8_t *)s, n);
        break;
    default: {
        jv_t *v = jv_parse(s, n, err, sizeof err);
        if (v)
            jv_free(v);
        break;
    }
    }
    return 0;
}
