#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>

#include "stele/attr.h"

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size);

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    stele_limits_t lim;
    stele_wbatch_t b;
    stele_line_t l;
    char out[2048];

    stele_limits_default(&lim);
    stele_wbatch_init(&b);
    (void)stele_parse_write((const char *)data, size, &lim, &b);
    stele_wbatch_free(&b);
    if (stele_line_parse((const char *)data, size, &lim, &l) == 0)
        (void)stele_line_render(&l, out, sizeof out);
    return 0;
}
