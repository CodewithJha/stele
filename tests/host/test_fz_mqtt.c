/* SPDX-License-Identifier: Apache-2.0 */
/* T-FZ-016: the seeds and regression inputs of fuzz_mqtt, run under the
 * test build (and under ASan and UBSan in make asan). */
#define LLVMFuzzerTestOneInput fz_entry
#include "../fuzz/fuzz_mqtt.c"

#include "../tap.h"
#include "../fuzz/fz_inputs.h"

int main(void)
{
    TAP_START("test_fz_mqtt");
    fz_check_target("T-FZ-016", "mqtt", fz_entry);
    return tap_finish();
}
