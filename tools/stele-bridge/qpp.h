/* SPDX-License-Identifier: Apache-2.0 */
#ifndef STELE_BRIDGE_QPP_H
#define STELE_BRIDGE_QPP_H

#include "bridge.h"
#include "qpp_io.h"

/* One-way mirror of exported PPS attributes into QPP value files
 * (docs/design/qpp-mirror.md). It is a second consumer of the .all?delta
 * streams: it opens its own handles, keeps the latest value of every attribute
 * and never waits for QPP inside the MQTT path. */

typedef enum sb_qpp_type {
    SB_QT_NONE = 0,
    SB_QT_DOUBLE,
    SB_QT_BOOL,
    SB_QT_STRING
} sb_qpp_type_t;

typedef struct sb_qpp sb_qpp_t;

/* cfg must outlive the mirror. */
sb_qpp_t *sb_qpp_new(const sb_config_t *cfg, sb_pps_t pps, sb_qpp_io_t io,
                     sb_event_fn on_event, void *event_user, sb_log_fn log, void *log_user);
void sb_qpp_free(sb_qpp_t *q);

/* Does what can be done now. Returns 1 if something happened (call again). */
int sb_qpp_step(sb_qpp_t *q, uint64_t now_ms);
/* Milliseconds until the next timer, at most 1000. */
int sb_qpp_wait_ms(const sb_qpp_t *q, uint64_t now_ms);
size_t sb_qpp_pps_fds(const sb_qpp_t *q, int *fds, size_t cap);
void sb_qpp_stats(const sb_qpp_t *q, sb_qpp_stats_t *s);

/* Exposed for tests. */
sb_qpp_type_t sb_qpp_pick_type(const char *enc, const char *val, size_t n);
int sb_qpp_fits(sb_qpp_type_t t, const char *val, size_t n);
const char *sb_qpp_type_name(sb_qpp_type_t t);
/* QPP path of an attribute: objpath is absolute below the PPS mount. 0, or EINVAL when
 * QPP does not accept a name (it refuses '.' and '?', and the mirror also '/'). */
int sb_qpp_map_path(const sb_config_t *cfg, const char *objpath, const char *attr,
                    char *out, size_t cap);

#endif
