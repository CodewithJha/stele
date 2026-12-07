#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "stele/opts.h"

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size);

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    char *s = malloc(size + 1);
    stele_open_opts_t o;

    if (!s)
        return 0;
    memcpy(s, data, size);
    s[size] = 0;
    memset(&o, 0, sizeof o);
    if (stele_parse_opts(s, &o) == 0)
        stele_open_opts_free(&o);
    free(s);
    return 0;
}
