/* SPDX-License-Identifier: Apache-2.0 */
/* Whole bridge against a broker that sends arbitrary bytes after a valid
 * CONNACK, with inbound writes enabled. Must neither crash nor leak. */
#define BRG_FIX_NO_TAP
#include "../bridge/brg_fix.h"

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size);

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    static const char *const cfg =
        "[bridge]\nmount=/pps\nlabel=t1\n[export]\npath=/pps/demo/hvac/**\n"
        "[mqtt]\nbroker=h:1\nkeepalive=5\n[inbound]\nallow=/pps/demo/ctl/c1 enc=n\n";
    env_t e;

    env_init(&e, cfg, 0);
    env_obj(&e, "demo/hvac/status");
    env_obj(&e, "demo/ctl/c1");
    env_start(&e, 0, NULL);
    env_run(&e, 200);
    if (size > 0)
        stele_sbuf_append(&e.fb.tx, data, size);
    env_run(&e, 2000);
    sb_bridge_stop(e.br);
    env_free(&e);
    return 0;
}
