/* SPDX-License-Identifier: Apache-2.0 */
#ifndef STELE_REPLAY_REC_H
#define STELE_REPLAY_REC_H

#include <stddef.h>
#include <stdio.h>

#include "stele/attr.h"
#include "stele/util.h"

/* .stelerec files (docs/INSPECTOR-UI.md section 7.1): reading, validation
 * and writing. Pure host code, no I/O other than the files named. */

typedef struct srec_header {
    char label[64];
    char created[32];
    char source[64];
    double t0;              /* Unix time of dt = 0, seconds */
} srec_header_t;

enum {
    SREC_CR = 1,
    SREC_RM,
    SREC_TR,
    SREC_W,
    SREC_OTHER              /* a valid event of a kind that replay ignores */
};

typedef struct srec_attr {
    char *name;
    char enc[STELE_ENC_MAX + 1];
    char *val;
    size_t vlen;
    char qual[8];           /* "", "n", "i", "-i", "n,i", "n,-i" */
} srec_attr_t;

typedef struct srec_line {
    size_t lineno;          /* 1-based line in the file */
    double dt;
    int kind;
    char *path;             /* cr, rm, tr, w */
    int is_dir;             /* cr, rm: type is "dir" */
    srec_attr_t *a;
    size_t na;
    char **d;               /* deleted attribute names */
    size_t nd;
    int unreplayable;       /* w carries vt or vl: values were cut or redacted */
} srec_line_t;

typedef struct srec_file {
    srec_header_t h;
    srec_line_t *lines;
    size_t n;
} srec_file_t;

/* Parse and check the header line. Returns 0 or -1 with a message in err. */
int srec_parse_header(const char *s, size_t n, srec_header_t *h, char *err, size_t errcap);
/* Parse and check one event line. dt must be a non-negative number, k a
 * kind of INSPECTOR-UI section 3.3. For cr, rm, tr and w every field that
 * replay uses is checked; for other kinds only dt and k. */
int srec_parse_line(const char *s, size_t n, srec_line_t *out, char *err, size_t errcap);
void srec_line_free(srec_line_t *l);

/* Loads and checks a whole file. On failure returns -1, *errline is the
 * 1-based line number (0 when the file cannot be read) and err the reason.
 * Lines must be in order of dt. */
int srec_load_buf(const char *buf, size_t len, srec_file_t *f, size_t *errline,
                  char *err, size_t errcap);
int srec_load(const char *path, srec_file_t *f, size_t *errline, char *err, size_t errcap);
void srec_file_free(srec_file_t *f);

/* ---- writing ----------------------------------------------------------- */

/* "2026-12-09T10:00:00Z" */
void srec_iso8601(double t, char out[32]);
/* Appends the header line with its newline. */
void srec_put_header(stele_sbuf_t *sb, const srec_header_t *h);
/* Appends a JSON string literal for the bytes (invalid UTF-8 as \u00XX). */
void srec_put_jstr(stele_sbuf_t *sb, const char *s, size_t n);
/* Turns one event of the stream (section 3) into a recording line with its
 * newline: v, src, seq and t are dropped and dt = t - t0 is added. Returns
 * 0, or EINVAL when the text is not an event of the stream. */
int srec_event_to_line(const char *ev, size_t n, double t0, stele_sbuf_t *out);

/* Delta stream of a directory's ".all?delta" to recording lines (T-RPL-001).
 * Blocks: "@name" plus attribute lines (a w), "+@name" (cr), "-@name" (rm),
 * "#@name" (tr), "|@name" and "|@.all" (a purge: counted, not recorded).
 * An object seen first in a full block gets a cr line before its w. */
typedef void (*srec_emit_fn)(void *ctx, const char *line, size_t len);
typedef struct srec_delta srec_delta_t;
/* dir is the absolute path of the directory ("/pps/demo/hvac"). */
srec_delta_t *srec_delta_new(const char *dir, srec_emit_fn emit, void *ctx);
void srec_delta_free(srec_delta_t *d);
/* text is what one read() returned. Returns 0 or EINVAL (a malformed line;
 * it is skipped and counted). */
int srec_delta_feed(srec_delta_t *d, const char *text, size_t len, double dt);
size_t srec_delta_lines(const srec_delta_t *d);
size_t srec_delta_purges(const srec_delta_t *d);
size_t srec_delta_bad(const srec_delta_t *d);

/* A journal file to a recording (T-RPL: -j). mount is put before the paths,
 * which the journal stores without it. Returns 0 or an errno value (EBADMSG
 * for a file that is not a Stele journal); *torn is the number of bytes at
 * the end that could not be decoded. */
typedef struct srec_jstats {
    size_t records, lines, ignored;
    unsigned long long torn;
} srec_jstats_t;
int srec_from_journal(const char *path, const char *mount, FILE *out, srec_jstats_t *st);

#endif
