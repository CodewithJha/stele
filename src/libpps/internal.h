/* SPDX-License-Identifier: Apache-2.0 */
#ifndef STELE_LIBPPS_INTERNAL_H
#define STELE_LIBPPS_INTERNAL_H

#include <sys/pps.h>

/* Record a sticky encoder error and return the status now in effect. */
pps_encoder_error_t pps_encoder_fail(pps_encoder_t *encoder, pps_encoder_error_t err);

/* Like start_object/start_array, but at the top level of PPS text the value
 * becomes a "name:json:" attribute instead of an "@name" object header. */
pps_encoder_error_t pps_encoder_start_value(pps_encoder_t *encoder, const char *name, bool object);

#endif
