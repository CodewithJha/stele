/* SPDX-License-Identifier: Apache-2.0 */
/* Inbound json payload parser and outbound escaping. */
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "json.h"

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size);

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    char v[256], enc[17];
    size_t vl = 0;
    int he = 0;
    stele_sbuf_t o;

    if (sb_json_parse_set((const char *)data, size, v, sizeof v, &vl, enc, sizeof enc, &he) == 0) {
        if (vl >= sizeof v || v[vl] != '\0')
            abort();
    }
    stele_sbuf_init(&o);
    sb_json_escape(&o, (const char *)data, size);
    for (size_t i = 0; i < o.len; i++)
        if ((unsigned char)o.p[i] < 0x20)
            abort();
    stele_sbuf_free(&o);
    return 0;
}
