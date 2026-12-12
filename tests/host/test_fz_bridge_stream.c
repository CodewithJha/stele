/* SPDX-License-Identifier: Apache-2.0 */
/* T-FZ-019: the seeds and regression inputs of fuzz_bridge_stream, run under the
 * test build (and under ASan and UBSan in make asan). */
#define LLVMFuzzerTestOneInput fz_entry
#include "../fuzz/fuzz_bridge_stream.c"

#include "../tap.h"
#include "../fuzz/fz_inputs.h"

int main(void)
{
    TAP_START("test_fz_bridge_stream");
    fz_check_target("T-FZ-019", "bridge_stream", fz_entry);
    return tap_finish();
}
