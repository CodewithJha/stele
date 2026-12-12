/* SPDX-License-Identifier: Apache-2.0 */
#ifndef STELE_SYS_PPS_H
#define STELE_SYS_PPS_H

/* libstelepps: a clean-room encoder and decoder for PPS text, written from the
 * public QNX 7.1 libpps documentation (docs/PPS-COMPAT.md C-60, sources in
 * docs/LIBPPS.md). Function names and signatures follow that documentation.
 * Struct layouts and enum numbers are Stele's own: there is no ABI
 * compatibility with the QNX library, only source compatibility.
 *
 * Encoder: build objects, arrays and attributes, then read the text with
 * pps_encoder_buffer(). Errors are sticky until pps_encoder_reset().
 * Decoder: parse text in place (the buffer is modified and must outlive the
 * decoder's results), then navigate with push, pop, get_* and type.
 */

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum pps_encoder_error {
    PPS_ENCODER_OK = 0,
    PPS_ENCODER_NO_MEM,
    PPS_ENCODER_BAD_NESTING,
    PPS_ENCODER_INVALID_VALUE,
    PPS_ENCODER_MISSING_ATTRIBUTE_NAME,
    PPS_ENCODER_NOT_FOUND
} pps_encoder_error_t;

typedef enum pps_decoder_error {
    PPS_DECODER_OK = 0,
    PPS_DECODER_NO_MEM,
    PPS_DECODER_BAD_TYPE,
    PPS_DECODER_NOT_FOUND,
    PPS_DECODER_PARSE_ERROR,
    PPS_DECODER_DELETED,
    PPS_DECODER_CONVERSION_FAILED,
    PPS_DECODER_POP_AT_ROOT
} pps_decoder_error_t;

typedef enum pps_node_type {
    PPS_TYPE_NULL = 0,
    PPS_TYPE_BOOL,
    PPS_TYPE_NUMBER,
    PPS_TYPE_STRING,
    PPS_TYPE_ARRAY,
    PPS_TYPE_OBJECT,
    PPS_TYPE_NONE,
    PPS_TYPE_UNKNOWN,
    PPS_TYPE_DELETED
} pps_node_type_t;

/* Bit values are Stele's own. */
typedef enum pps_attrib_flags {
    PPS_INCOMPLETE = 0x01,
    PPS_DELETED = 0x02,
    PPS_CREATED = 0x04,
    PPS_TRUNCATED = 0x08,
    PPS_PURGED = 0x10,
    PPS_OVERFLOWED = 0x20
} pps_attrib_flags_t;

#define PPS_ENCODER_MAX_DEPTH 64

typedef struct pps_encoder {
    pps_encoder_error_t status;
    char *buf;
    size_t len;
    size_t cap;
    bool json;
    bool root_open;   /* JSON mode: the implicit outer '{' was written */
    bool closed;      /* JSON mode: the closing '}' is in the buffer */
    int top;          /* index of the innermost open frame; 0 is the root */
    struct {
        unsigned char kind;
        unsigned count;
    } frame[PPS_ENCODER_MAX_DEPTH];
} pps_encoder_t;

struct pps_node;

typedef struct pps_decoder {
    pps_decoder_error_t status;
    struct pps_node *nodes;
    int count;
    int cap;
    int container;    /* node whose children are being walked */
    int cur;          /* current child, -1 when positioned past the end */
} pps_decoder_t;

/* Encoder. The name is NULL inside arrays and required inside objects. */
void pps_encoder_initialize(pps_encoder_t *encoder, bool encodeJSON);
void pps_encoder_cleanup(pps_encoder_t *encoder);
void pps_encoder_reset(pps_encoder_t *encoder);
pps_encoder_error_t pps_encoder_start_object(pps_encoder_t *encoder, const char *name);
pps_encoder_error_t pps_encoder_end_object(pps_encoder_t *encoder);
pps_encoder_error_t pps_encoder_start_array(pps_encoder_t *encoder, const char *name);
pps_encoder_error_t pps_encoder_end_array(pps_encoder_t *encoder);
pps_encoder_error_t pps_encoder_add_bool(pps_encoder_t *encoder, const char *name, bool value);
pps_encoder_error_t pps_encoder_add_int(pps_encoder_t *encoder, const char *name, int value);
pps_encoder_error_t pps_encoder_add_int64(pps_encoder_t *encoder, const char *name, int64_t value);
pps_encoder_error_t pps_encoder_add_double(pps_encoder_t *encoder, const char *name, double value);
pps_encoder_error_t pps_encoder_add_string(pps_encoder_t *encoder, const char *name, const char *value);
pps_encoder_error_t pps_encoder_add_null(pps_encoder_t *encoder, const char *name);
pps_encoder_error_t pps_encoder_add_json(pps_encoder_t *encoder, const char *name, const char *value);
pps_encoder_error_t pps_encoder_add_from_decoder(pps_encoder_t *encoder, const char *name,
                                                 pps_decoder_t *decoder, const char *propName);
const char *pps_encoder_buffer(pps_encoder_t *encoder);
int pps_encoder_length(pps_encoder_t *encoder);

/* Decoder. The text passed to initialize and parse is modified in place. */
pps_decoder_error_t pps_decoder_initialize(pps_decoder_t *decoder, char *str);
void pps_decoder_cleanup(pps_decoder_t *decoder);
pps_decoder_error_t pps_decoder_parse_pps_str(pps_decoder_t *decoder, char *str);
pps_decoder_error_t pps_decoder_parse_json_str(pps_decoder_t *decoder, char *str);
pps_decoder_error_t pps_decoder_push(pps_decoder_t *decoder, const char *name);
pps_decoder_error_t pps_decoder_push_array(pps_decoder_t *decoder, const char *name);
pps_decoder_error_t pps_decoder_pop(pps_decoder_t *decoder);
pps_decoder_error_t pps_decoder_next(pps_decoder_t *decoder);
pps_decoder_error_t pps_decoder_goto_index(pps_decoder_t *decoder, int index);
pps_decoder_error_t pps_decoder_get_bool(pps_decoder_t *decoder, const char *name, bool *value);
pps_decoder_error_t pps_decoder_get_int(pps_decoder_t *decoder, const char *name, int *value);
pps_decoder_error_t pps_decoder_get_int64(pps_decoder_t *decoder, const char *name, int64_t *value);
pps_decoder_error_t pps_decoder_get_double(pps_decoder_t *decoder, const char *name, double *value);
pps_decoder_error_t pps_decoder_get_string(pps_decoder_t *decoder, const char *name, const char **value);
pps_node_type_t pps_decoder_type(pps_decoder_t *decoder, const char *name);
bool pps_decoder_is_integer(pps_decoder_t *decoder, const char *name);
int pps_decoder_flags(pps_decoder_t *decoder, const char *name);
int pps_decoder_length(pps_decoder_t *decoder);
const char *pps_decoder_name(pps_decoder_t *decoder);
pps_decoder_error_t pps_decoder_status(pps_decoder_t *decoder, bool clear);
void pps_decoder_dump_tree(pps_decoder_t *decoder, FILE *fp);

#ifdef __cplusplus
}
#endif

#endif
