/* SPDX-License-Identifier: Apache-2.0 */
#define _POSIX_C_SOURCE 200809L
/* stele-sim: the Stele host simulator (tools/stele-sim/sim.h). Portable C11,
 * no QNX code. It says what it is on every run. */

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sim.h"
#include "stele/events.h"

static void usage(FILE *out)
{
    fprintf(out,
        "usage: stele-sim [scenario] [options]\n"
        "\n"
        "  scenario        one of: hvac (default), media, flood\n"
        "  --seed N        PRNG seed (default 1): same seed, same run\n"
        "  --duration S    virtual seconds per loop (default 20)\n"
        "  --loop N        run the scenario script N times (default 1)\n"
        "  --events SPEC   event sink: udp:host:port, file:path or - for stdout;\n"
        "                  add ,novalues to redact values (repeatable)\n"
        "  --record FILE   also write the events as a .stelerec file\n"
        "  --persist DIR   use a real Stele journal in DIR (sync group 50 ms,\n"
        "                  compaction near the end, j/cp/rc events)\n"
        "  --crash         with --persist: kill-style crash and recovery halfway\n"
        "  --bridge H:P    also run the phase A MQTT bridge against the real\n"
        "                  broker at host:port (default off; runs in real time)\n"
        "  --label NAME    event source label (default sim1)\n"
        "  --help          this text\n");
}

static void banner(void)
{
    fprintf(stderr,
            "stele-sim: Stele host simulator (mode sim): in-process tree, virtual clock.\n"
            "stele-sim: this is not QNX, there is no real /pps and no real-time scheduling.\n");
}

static int parse_u64(const char *s, uint64_t *out)
{
    char *end;
    unsigned long long v = strtoull(s, &end, 10);

    if (end == s || *end)
        return -1;
    *out = v;
    return 0;
}

int main(int argc, char **argv)
{
    sim_opts_t o;
    sim_report_t rep;
    stele_ev_sink_t sinks[STELE_EV_MAX_SINKS];
    size_t nsinks = 0;
    FILE *rec_file = NULL;
    stele_ev_t *ev = NULL;
    int rc;

    sim_opts_defaults(&o);
    banner();
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];

        if (strcmp(a, "--help") == 0) {
            usage(stdout);
            return 0;
        } else if (strcmp(a, "--seed") == 0 && i + 1 < argc) {
            if (parse_u64(argv[++i], &o.seed)) {
                fprintf(stderr, "stele-sim: --seed needs a number\n");
                return 1;
            }
        } else if (strcmp(a, "--duration") == 0 && i + 1 < argc) {
            char *end;
            double v = strtod(argv[++i], &end);

            if (end == argv[i] || *end || v <= 0 || v > 86400) {
                fprintf(stderr, "stele-sim: --duration needs seconds (0 < s <= 86400)\n");
                return 1;
            }
            o.duration_s = v;
        } else if (strcmp(a, "--loop") == 0 && i + 1 < argc) {
            uint64_t v;

            if (parse_u64(argv[++i], &v) || v < 1 || v > 100000) {
                fprintf(stderr, "stele-sim: --loop needs a count from 1 to 100000\n");
                return 1;
            }
            o.loops = (unsigned)v;
        } else if (strcmp(a, "--label") == 0 && i + 1 < argc) {
            o.label = argv[++i];
        } else if (strcmp(a, "--persist") == 0 && i + 1 < argc) {
            o.persist_dir = argv[++i];
        } else if (strcmp(a, "--crash") == 0) {
            o.crash = 1;
        } else if (strcmp(a, "--bridge") == 0 && i + 1 < argc) {
            o.bridge = argv[++i];
        } else if (strcmp(a, "--events") == 0 && i + 1 < argc) {
            stele_ev_spec_t spec;
            char err[128];

            if (nsinks == STELE_EV_MAX_SINKS) {
                fprintf(stderr, "stele-sim: at most %d --events sinks\n", STELE_EV_MAX_SINKS);
                return 1;
            }
            if (stele_ev_spec_parse(argv[++i], &spec, err, sizeof err) != 0) {
                fprintf(stderr, "stele-sim: --events: %s\n", err);
                return 1;
            }
            rc = stele_ev_spec_open(&spec, &sinks[nsinks]);
            if (rc) {
                fprintf(stderr, "stele-sim: --events: %s\n", strerror(rc));
                return 1;
            }
            nsinks++;
        } else if (strcmp(a, "--record") == 0 && i + 1 < argc) {
            if (rec_file) {
                fprintf(stderr, "stele-sim: only one --record file\n");
                return 1;
            }
            rec_file = fopen(argv[++i], "w");
            if (!rec_file) {
                fprintf(stderr, "stele-sim: %s: %s\n", argv[i], strerror(errno));
                return 1;
            }
        } else if (a[0] == '-' && a[1]) {
            fprintf(stderr, "stele-sim: unknown option %s\n", a);
            usage(stderr);
            return 1;
        } else {
            if (strcmp(a, "hvac") && strcmp(a, "media") && strcmp(a, "flood")) {
                fprintf(stderr, "stele-sim: unknown scenario %s (valid scenarios: hvac, "
                                "media, flood)\n", a);
                return 1;
            }
            o.scenario = a;
        }
    }
    if (o.crash && !o.persist_dir) {
        fprintf(stderr, "stele-sim: --crash needs --persist\n");
        return 1;
    }
    if (rec_file) {
        if (nsinks == STELE_EV_MAX_SINKS) {
            fprintf(stderr, "stele-sim: at most %d --events sinks\n", STELE_EV_MAX_SINKS);
            return 1;
        }
        rc = sim_record_sink(rec_file, o.label, o.t0, &sinks[nsinks]);
        if (rc) {
            fprintf(stderr, "stele-sim: --record: %s\n", strerror(rc));
            return 1;
        }
        nsinks++;
    }
    if (!nsinks && !o.persist_dir && !o.bridge) {
        fprintf(stderr, "stele-sim: nothing to do: give --events, --record, --persist "
                        "or --bridge\n");
        return 1;
    }
    rc = sim_run(&o, sinks, nsinks, &ev, &rep);
    if (rc) {
        fprintf(stderr, "stele-sim: run failed: %s\n", strerror(rc));
        return 1;
    }
    printf("stele-sim: scenario=%s seed=%llu loops=%u duration=%.1fs writes=%llu "
           "reads=%llu\n",
           o.scenario, (unsigned long long)o.seed, o.loops, o.duration_s,
           (unsigned long long)rep.writes, (unsigned long long)rep.reads);
    if (o.persist_dir)
        printf("stele-sim: persistence: %d j, %d cp, %d rc (clean=%d), %d errors\n",
               rep.pev_j, rep.pev_cp, rep.pev_rc, rep.rc_clean, rep.pev_err);
    if (rep.bridge)
        printf("stele-sim: bridge published %llu messages\n",
               (unsigned long long)rep.bridge_published);
    if (ev) {
        stele_ev_stats_t st;

        stele_ev_stats(ev, &st);
        printf("stele-sim: events: %llu sent, %llu split, %llu cut, %llu too big, "
               "%llu send errors\n",
               (unsigned long long)st.sent, (unsigned long long)st.split,
               (unsigned long long)st.cut, (unsigned long long)st.too_big,
               (unsigned long long)st.send_errors);
        stele_ev_free(ev);
    }
    if (rec_file && fclose(rec_file) != 0) {
        fprintf(stderr, "stele-sim: --record: %s\n", strerror(errno));
        return 1;
    }
    return 0;
}
