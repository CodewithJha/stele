/* SPDX-License-Identifier: Apache-2.0 */
/* Bridge configuration parser, the events spec parser and the path matchers. */
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "config.h"

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size);

static sb_config_t cfg;

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    char err[256];
    sb_events_spec_t ev;
    char *s = malloc(size + 1);

    if (!s)
        return 0;
    memcpy(s, data, size);
    s[size] = '\0';

    sb_cfg_init(&cfg);
    if (sb_cfg_parse(&cfg, s, size, err, sizeof err) == 0) {
        if (sb_cfg_finish(&cfg, 0, err, sizeof err) == 0) {
            (void)sb_inbound_match(&cfg, "/pps/demo/ctl/c1");
            (void)sb_inbound_match(&cfg, cfg.mount);
            for (size_t i = 0; i < cfg.nexports; i++)
                (void)sb_export_covers_dir(&cfg.exports[i], cfg.mount, "/pps/demo/hvac");
        }
    }
    (void)sb_events_parse(s, &ev, err, sizeof err);
    free(s);
    return 0;
}
