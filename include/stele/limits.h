/* SPDX-License-Identifier: Apache-2.0 */
#ifndef STELE_LIMITS_H
#define STELE_LIMITS_H

#include <stdint.h>

/* Hard format constants (ARCHITECTURE section 10, PERSISTENCE section 3). */
#define STELE_NAME_MAX 255
#define STELE_ENC_MAX 16
#define STELE_REC_PAYLOAD_MAX 131040u
#define STELE_NOTIFY_ID_MAX 15

/* Runtime limits, one field per key of ARCHITECTURE section 10. */
typedef struct stele_limits {
    uint32_t objects;
    uint32_t depth;
    uint32_t name;
    uint32_t attrs;
    uint32_t value;
    uint32_t write;
    uint32_t object;
    uint64_t mem;
    uint32_t backlog_kb;      /* default per-OCB backlog */
    uint32_t backlog_max_kb;  /* largest value accepted by ?backlog= */
    uint64_t backlog_total;
    uint32_t opens;
    uint32_t ocbs;
    uint32_t groups;
    uint64_t journal_bytes;
    uint32_t journal_records;
} stele_limits_t;

void stele_limits_default(stele_limits_t *lim);

#endif
