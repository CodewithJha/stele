# Evidence

This folder will hold raw output from real runs of Stele on QNX SDP 8.0 (QEMU x86_64) and on the Linux host. **Existing logs: the SDP check (`day1/sdp-check.log`), QNX guest runs (`day2/`, `target/`), host runs (`day1/host-tests.tap`, `day1/pc-001-truncation.tap`, `day3/clean-clone-host.log`, `codelab/host-steps.log`) and the screenshots in `ui/`. The QNX runs are on QEMU x86_64 with TCG.** Every claim in the README, the Devpost text and the video that says something works must point to a file here.

## Rules

- Files are raw logs, copied from the terminal or written by the test runners, not summaries. Light trimming of very long logs is allowed; trimmed parts are marked `[... N lines trimmed ...]`.
- Each log starts with a header: date and time (IST), host OS, SDP version as printed by the tools, target (QEMU x86_64, KVM or TCG), Stele commit hash, exact command.
- Logs contain only Stele's own results and counts. No benchmark or comparison of QNX-provided software is recorded or published here.
- No SDP files, generated system images or screenshots of QNX documentation are stored here.

## Planned files

| Path | Content | Produced on |
|---|---|---|
| `day1/sdp-check.log` (+ `sdp-check.sh`) | `qcc -V`, search for any `pps` binary or `pps.h` in the SDP ([BUILDING.md](../BUILDING.md) §10), `qcc` hello world | Dec 7 (done) |
| `day1/host-tests.tap` | `make test` and `make asan` output | Dec 7 |
| `day1/pc-001-truncation.tap` | T-PC-001 result | Dec 7 |
| `day2/boot.log` | QEMU serial console of the guest boot (first 60 lines) | Dec 7 (done) |
| `day2/first-run.log` (+ `first-run.sh`) | `ls /pps`, `echo`, `cat`, `?wait,delta` session | Dec 7 (done) |
| `day2/pidin-nonroot.log` | `pidin` output showing `steled` with uid 450 and locked abilities | Dec 7 (done) |
| `day2/demo-run.log` (+ `demo-run.sh`) | HVAC trio, media player, flood and gauge on the guest | Dec 7 (done) |
| `target/conformance-2026-12-07.tap` | `tests/conformance/run.sh`: 40 tests (T-OBJ, T-WR, T-RD, T-WAIT, T-ION, T-PER-017, T-PER-018) | Dec 7 (done) |
| `target/persist-2026-12-07.tap` | `tests/conformance/persist.sh`: orderly restart and `kill -9`, 9 checks | Dec 7 (done) |
| `target/conformance-<date>.tap` (later runs) | the rest of the conformance suite (T-DELTA, T-ALL, T-NTF, T-OPT, T-FLT, T-QUAL) | planned |
| `day3/mqtt-roundtrip.log` | `mosquitto_sub` and `mosquitto_pub` session with the bridge | Dec 9 |
| `day3/replay.log` | record and replay session | Dec 9 |
| `torture/pc-010-kill.log` | `kill -9` loop counts | Dec 10 |
| `torture/pc-020-always.log`, `torture/pc-021-group.log` | QEMU power-cut counts | Dec 10 |
| `fuzz/summary.txt` | per target: hours, executions, corpus size, crashes found and fixed | Dec 10 |
| `prio/prio-001.log` | priority demo counts with run conditions | Dec 10 |
| `soak/soak-001.log` | soak observations | Dec 11 |
| `codelab/` | outputs of every codelab checkpoint | Dec 10 |
| `dry-run.md` | clean-clone dry run notes | Dec 13 |
