/* SPDX-License-Identifier: Apache-2.0 */
#define _POSIX_C_SOURCE 200809L
/* stele-replay: record, replay and journal conversion for .stelerec files
 * (docs/INSPECTOR-UI.md section 7.2). Host build; on the target the record
 * and replay modes talk to a mounted /pps through plain POSIX calls. */

#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "pps_io.h"
#include "rec.h"
#include "record.h"
#include "replay.h"

static void usage(FILE *out)
{
    fprintf(out,
        "usage:\n"
        "  stele-replay [-s speed] [-m mount] [--remap from=to] [-l loops] [-n] file.stelerec\n"
        "  stele-replay -r dir [-r dir ...] -o file.stelerec [-d seconds] [-m mount]\n"
        "  stele-replay -j journal -o file.stelerec [-m mount]\n"
        "\n"
        "  -s speed    replay speed: 1 is real time, 4 four times faster, 0 as fast as\n"
        "              possible (default 1)\n"
        "  -m mount    mount point of the paths in the recording (default /pps)\n"
        "  --remap f=t rewrite paths that start with f to start with t\n"
        "  -l loops    replay the file this many times (default 1, 0 forever)\n"
        "  -n          dry run: print the writes instead of performing them\n"
        "  -r dir      record mode: subscribe to dir/.all?delta (repeat for several)\n"
        "  -d seconds  stop recording after this long (default 10)\n"
        "  -o file     output file for record and journal conversion\n"
        "  -j journal  convert a Stele journal file into a recording\n"
        "\n"
        "exit status: 0 success, 1 usage or file error (with the line number),\n"
        "2 a write failed (with the errno and line number)\n"
        );
}

static int parse_double(const char *s, double *out)
{
    char *end;
    double v = strtod(s, &end);

    if (end == s || *end)
        return -1;
    *out = v;
    return 0;
}

int main(int argc, char **argv)
{
    const char *rec_file = NULL, *journal = NULL, *out_path = NULL;
    const char *dirs[16];
    size_t ndirs = 0;
    srec_remap_t remaps[8];
    size_t nremaps = 0;
    const char *mount = "/pps";
    double speed = 1, duration = 10;
    unsigned loops = 1;
    int dry = 0;
    int i;

    for (i = 1; i < argc; i++) {
        const char *a = argv[i];
        if ((strcmp(a, "-s") == 0 || strcmp(a, "-m") == 0 || strcmp(a, "-l") == 0 ||
                 strcmp(a, "-d") == 0 || strcmp(a, "-r") == 0 || strcmp(a, "-o") == 0 ||
            strcmp(a, "-j") == 0) && i + 1 >= argc) {
                fprintf(stderr, "stele-replay: %s needs a value\n", a);
            return 1;
        }
        if (strcmp(a, "-n") == 0) {
            dry = 1;
        } else if (strcmp(a, "-s") == 0 && i + 1 < argc) {
            if (parse_double(argv[++i], &speed) || speed < 0) {
                fprintf(stderr, "stele-replay: -s needs a non-negative number\n");
                return 1;
            }
        } else if (strcmp(a, "-m") == 0 && i + 1 < argc) {
            mount = argv[++i];
        } else if (strcmp(a, "-l") == 0 && i + 1 < argc) {
            char *end;
            const char *num = argv[++i];
            unsigned long v;
            
            if (!isdigit((unsigned char)num[0])) {
                fprintf(stderr, "stele-replay: -l needs a number of 0 or more\n");
                return 1;
            }
            errno = 0;
            v = strtoul(num, &end, 10);
            if (end == num || *end || errno == ERANGE || v > (unsigned long)UINT_MAX) {
                fprintf(stderr, "stele-replay: -l needs a number of 0 or more\n");
                return 1;
            }
            loops = (unsigned)v;
        } else if (strcmp(a, "-d") == 0 && i + 1 < argc) {
            if (parse_double(argv[++i], &duration) || duration <= 0) {
                fprintf(stderr, "stele-replay: -d needs a positive number\n");
                return 1;
            }
        } else if (strcmp(a, "-r") == 0 && i + 1 < argc) {
            if (ndirs == 16) {
                fprintf(stderr, "stele-replay: at most 16 -r options\n");
                return 1;
            }
            dirs[ndirs++] = argv[++i];
        } else if (strcmp(a, "-o") == 0 && i + 1 < argc) {
            out_path = argv[++i];
        } else if (strcmp(a, "-j") == 0 && i + 1 < argc) {
            journal = argv[++i];
        } else if (strncmp(a, "--remap", 7) == 0) {
            const char *spec = a[7] == '=' ? a + 8 : (i + 1 < argc ? argv[++i] : NULL);
            const char *eq = spec ? strchr(spec, '=') : NULL;

            if (!eq || eq == spec || !eq[1] || nremaps == 8) {
                fprintf(stderr, "stele-replay: --remap needs from=to (at most 8)\n");
                return 1;
            }
            if ((size_t)(eq - spec) >= sizeof remaps[0].from ||
                strlen(eq + 1) >= sizeof remaps[0].to) {
                fprintf(stderr, "stele-replay: --remap paths are too long\n");
                return 1;
            }
            snprintf(remaps[nremaps].from, sizeof remaps[0].from, "%.*s", (int)(eq - spec),
                     spec);
            snprintf(remaps[nremaps].to, sizeof remaps[0].to, "%s", eq + 1);
            nremaps++;
        } else if (a[0] == '-' && a[1]) {
            fprintf(stderr, "stele-replay: unknown option %s\n", a);
            usage(stderr);
            return 1;
        } else if (!rec_file) {
            rec_file = a;
        } else {
            fprintf(stderr, "stele-replay: only one recording file\n");
            usage(stderr);
            return 1;
        }
    }

    if (journal) {
        FILE *out;
        srec_jstats_t st;
        int rc;

        if (!out_path || rec_file || ndirs) {
            usage(stderr);
            return 1;
        }
        out = fopen(out_path, "w");
        if (!out) {
            fprintf(stderr, "stele-replay: %s: %s\n", out_path, strerror(errno));
            return 1;
        }
        rc = srec_from_journal(journal, mount, out, &st);
        fclose(out);
        if (rc) {
            fprintf(stderr, "stele-replay: %s: %s\n", journal,
                    rc == EBADMSG ? "not a Stele journal" : strerror(rc));
            return 1;
        }
        printf("stele-replay: %zu records, %zu lines, %zu ignored, %llu torn bytes\n",
               st.records, st.lines, st.ignored, st.torn);
        return 0;
    }

    if (ndirs) {
        FILE *out;
        srec_record_opts_t ro;
        srec_record_stats_t st;
        int rc;

        if (!out_path || rec_file) {
            usage(stderr);
            return 1;
        }
        out = fopen(out_path, "w");
        if (!out) {
            fprintf(stderr, "stele-replay: %s: %s\n", out_path, strerror(errno));
            return 1;
        }
        memset(&ro, 0, sizeof ro);
        ro.pps = sb_pps_posix();
        ro.dirs = dirs;
        ro.ndirs = ndirs;
        ro.duration_s = duration;
        rc = srec_record(&ro, out, &st);
        fclose(out);
        if (rc) {
            fprintf(stderr, "stele-replay: record failed: %s\n", strerror(rc));
            return 1;
        }
        printf("stele-replay: recorded %zu lines (%zu purges, %zu bad delta lines)\n",
               st.lines, st.purges, st.bad);
        return 0;
    }

    if (!rec_file) {
        usage(stderr);
        return 1;
    }
    {
        srec_file_t f;
        srec_target_t target;
        srec_replay_opts_t o;
        srec_replay_stats_t st;
        size_t errline;
        char err[256];
        int rc;

        if (srec_load(rec_file, &f, &errline, err, sizeof err)) {
            fprintf(stderr, "stele-replay: %s:%zu: %s\n", rec_file, errline, err);
            return 1;
        }
        srec_target_posix(NULL, &target);
        memset(&o, 0, sizeof o);
        o.speed = speed;
        o.loops = loops;
        o.dry = dry;
        o.remaps = remaps;
        o.nremaps = nremaps;
        rc = srec_replay(&f, &target, &o, &st);
        if (rc == 2)
            fprintf(stderr, "stele-replay: %s:%zu: write failed: %s\n", rec_file,
                    st.err_line, strerror(st.err));
        printf("stele-replay: applied %zu, ignored %zu, skipped %zu (cut or redacted), "
               "late %zu (>10 ms)\n",
               st.applied, st.ignored, st.skipped, st.late);
        srec_file_free(&f);
        return rc;
    }
}
