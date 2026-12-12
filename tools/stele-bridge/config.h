/* SPDX-License-Identifier: Apache-2.0 */
#ifndef STELE_BRIDGE_CONFIG_H
#define STELE_BRIDGE_CONFIG_H

#include <stddef.h>
#include <stdint.h>

#include "stele/limits.h"

/* Bridge configuration file (BRIDGES section 5). Plain structure with fixed
 * buffers so that the parser never allocates (it is a fuzz target). */

#define SB_CFG_MAX_PATHS 64
#define SB_CFG_PATH_MAX 512
#define SB_CFG_LINE_MAX 1024
#define SB_CFG_FILE_MAX (64 * 1024)
#define SB_CLIENT_ID_MAX 23
#define SB_PATH_DEPTH_MAX 16

typedef struct sb_path_spec {
    char text[SB_CFG_PATH_MAX];     /* as written, with any trailing subtree wildcard */
    char rel[SB_CFG_PATH_MAX];      /* path below the mount point, "" for the mount */
    int subtree;
    int object;                     /* export only: names one object, not a directory (D-92) */
    char enc[STELE_ENC_MAX + 1];    /* inbound only */
    int line;
} sb_path_spec_t;

typedef enum sb_events_kind {
    SB_EVENTS_OFF = 0,
    SB_EVENTS_UDP,
    SB_EVENTS_SERIAL,
    SB_EVENTS_FILE              /* host holds the path, "-" is standard output */
} sb_events_kind_t;

typedef struct sb_events_spec {
    int kind;
    char host[256];                 /* host name, serial device or file path */
    unsigned port;                  /* UDP port or serial baud rate */
    int novalues;
} sb_events_spec_t;

typedef struct sb_config {
    char mount[SB_CFG_PATH_MAX];
    char label[40];             /* at most 32 characters */
    char events_text[300];
    sb_events_spec_t events;

    sb_path_spec_t exports[SB_CFG_MAX_PATHS];
    size_t nexports;
    sb_path_spec_t allow[SB_CFG_MAX_PATHS];
    size_t nallow;

    int mqtt_enabled;
    char broker[300];
    char broker_host[256];
    uint16_t broker_port;
    char client_id[64];
    char prefix[256];
    int qos;
    int retain;
    int json;                       /* payload = json */
    int object_topics;
    unsigned keepalive;
    char username[130];
    char password_file[SB_CFG_PATH_MAX];

    int qpp_enabled;
    char qpp_root[SB_CFG_PATH_MAX];
    char qpp_mount[SB_CFG_PATH_MAX];    /* where QPP is mounted; the mirror never creates it */

    /* which keys were given, for derived defaults and duplicate detection */
    unsigned long seen;
} sb_config_t;

/* Defaults of the table in section 5. The label defaults to the host name. */
void sb_cfg_init(sb_config_t *c);

/* Parse the whole text. Returns 0, or -1 with "line N: message" in err.
 * Cross checks (paths below the mount point, inbound overlapping an export)
 * run at the end and name the offending line. */
int sb_cfg_parse(sb_config_t *c, const char *text, size_t len, char *err, size_t errcap);
int sb_cfg_load(sb_config_t *c, const char *file, char *err, size_t errcap);

/* Fills in client_id and prefix from the label when not given and checks the
 * result. A broker is required unless dry_run or MQTT is disabled. */
int sb_cfg_finish(sb_config_t *c, int dry_run, char *err, size_t errcap);

/* Reads the password file. It must be a regular file of mode 0600 owned by
 * the effective user. The password is never put into err. */
int sb_cfg_read_password(const sb_config_t *c, char *out, size_t cap, size_t *len,
                         char *err, size_t errcap);

/* "udp:host:port[,novalues]" or "serial:device:baud[,novalues]"; "" is off. */
int sb_events_parse(const char *spec, sb_events_spec_t *out, char *err, size_t errcap);

/* Does an export entry cover this directory (absolute path)? */
int sb_export_covers_dir(const sb_path_spec_t *s, const char *mount, const char *dir);
/* Is this object (absolute path) published by an export entry: its directory
 * is covered by a directory entry, or an object entry names it? */
int sb_export_covers_obj(const sb_config_t *c, const char *obj);
/* Index of the inbound entry that allows writes to this object (absolute
 * path), or -1. */
int sb_inbound_match(const sb_config_t *c, const char *obj);

#endif
