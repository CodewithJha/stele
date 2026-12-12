/* SPDX-License-Identifier: Apache-2.0 */
#ifndef STELE_BRIDGE_JSON_H
#define STELE_BRIDGE_JSON_H

#include <stddef.h>

#include "stele/util.h"

/* The little JSON the bridge needs: escaping a string for the `json` payload
 * mode, and reading {"v":"...","enc":"..."} from an inbound payload. */

/* Appends s as JSON string content (no quotes). Bytes below 0x20, '"' and
 * '\\' are escaped. If s is not well-formed UTF-8, every byte of 0x80 or more
 * is written as \u00XX so that the output is always valid JSON. */
int sb_json_escape(stele_sbuf_t *out, const char *s, size_t n);

/* Parses one JSON object whose "v" member is a string (required) and whose
 * "enc" member, if present, is a string. Other members may be strings,
 * numbers, true, false or null; nested values are refused. The decoded value
 * goes to v (NUL terminated, vcap includes the NUL) and may contain NUL
 * bytes (vlen tells). Returns 0, EINVAL (syntax or shape) or EFBIG (v or enc
 * does not fit). *has_enc tells whether "enc" was given. */
int sb_json_parse_set(const char *s, size_t n, char *v, size_t vcap, size_t *vlen,
                      char *enc, size_t enccap, int *has_enc);

#endif
