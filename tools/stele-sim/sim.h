/* SPDX-License-Identifier: Apache-2.0 */
#ifndef STELE_SIM_H
#define STELE_SIM_H

#include <stdint.h>
#include <stdio.h>

#include "stele/events.h"

/* stele-sim: the Stele host simulator. It drives an in-process Stele tree
 * with scripted scenarios on a virtual clock (real time when --bridge is
 * used, see docs/DECISIONS.md). It is honest about what it is: the banner,
 * the README and the hello event's "mode":"sim" all say so. It is not QNX,
 * there is no real /pps and no real-time scheduling. */

typedef struct sim_opts {
    const char *scenario;    /* "hvac", "media", "flood" */
    uint64_t seed;           /* PRNG seed: same seed, same run */
    double duration_s;       /* virtual seconds per loop */
    unsigned loops;          /* how often the scenario script runs */
    const char *label;       /* event source label ("sim1") */
    double t0;               /* start of the virtual clock (Unix seconds) */
    const char *persist_dir; /* NULL: no persistence */
    int crash;               /* kill-style crash and recovery halfway */
    const char *bridge;      /* "host:port" of a real MQTT broker, NULL: off */
} sim_opts_t;

typedef struct sim_report {
    uint64_t writes;         /* write payloads applied by the scenario */
    uint64_t reads;          /* subscriber reads that returned data */
    uint64_t gauge_updates;  /* flood: kph+seq blocks the subscriber saw */
    uint64_t gauge_gaps;     /* flood: sequence number gaps */
    uint64_t gauge_slow;     /* flood: updates more than 20 ms apart (virtual) */
    int pev_j, pev_cp, pev_rc, pev_err;
    int rc_clean;            /* the last rc said the previous stop was orderly */
    int bridge;              /* a bridge was configured */
    uint64_t bridge_published;
} sim_report_t;

void sim_opts_defaults(sim_opts_t *o);

/* Runs the scenario. When sinks/nsinks are given an event emitter is created
 * (mode "sim", virtual clock) and *ev_out (if not NULL) receives it; the
 * caller frees it with stele_ev_free(). Returns 0 or an errno value. */
int sim_run(const sim_opts_t *o, const stele_ev_sink_t *sinks, size_t nsinks,
            stele_ev_t **ev_out, sim_report_t *rep);

/* A sink that writes every event it gets as a .stelerec file to f: the
 * header (label, t0) on creation, then one line per event. */
int sim_record_sink(FILE *f, const char *label, double t0, stele_ev_sink_t *out);

#endif
