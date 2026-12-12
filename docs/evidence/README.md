# Evidence

This folder holds raw output from real runs of Stele on QNX SDP 8.0 (QEMU x86_64) and on the Linux host. **Existing logs: the SDP check (`day1/sdp-check.log`), QNX guest runs (`day2/`, `target/`), host runs (`day1/host-tests.tap`, `day1/pc-001-truncation.tap`, `day3/clean-clone-host.log`, `codelab/host-steps.log`) and the screenshots in `ui/`. The QNX runs are on QEMU x86_64 with TCG.** Every claim in the README, the Devpost text and the video that says something works must point to a file here.

## Rules

- Files are raw logs, copied from the terminal or written by the test runners, not summaries. Light trimming of very long logs is allowed; trimmed parts are marked `[... N lines trimmed ...]`.
- Each log starts with a header: date and time (IST), host OS, SDP version as printed by the tools, target (QEMU x86_64, KVM or TCG), Stele commit hash, exact command.
- Logs contain only Stele's own results and counts. No benchmark or comparison of QNX-provided software is recorded or published here.
- No SDP files, generated system images or screenshots of QNX documentation are stored here.

## Files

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
| `target/conformance-2026-12-07b.tap` | the full runner: 83 tests, 81 pass, 2 skip (T-OPT-001, T-OPT-002) | Dec 7 (done) |
| `target/killtorture-2026-12-07.log`, `target/killtorture-prefix-2026-12-07.log` | T-PC-010: 238 and 96 `kill -9` cycles, 0 failed verifies (the second run adds the prefix check) | Dec 7 (done) |
| `target/powercut-always-2026-12-07.log`, `target/powercut-group50-2026-12-07.log` (and `-run1`) | T-PC-020 and T-PC-021 by killing the QEMU process: 18 and 17 cycles, plus 16 and 16 in run 1 (ended by the vmdk descriptor problem, D-75) | Dec 7 (done) |
| `target/torture-verifier-negative-2026-12-07.log` | the verifier reporting a fake acknowledged write as lost | Dec 7 (done) |
| `target/udp-events-2026-12-07.sse`, `target/udp-events-restart-2026-12-07.sse` | raw `/api/events` output of the host inspector fed by the guest over UDP | Dec 7 (done) |
| `target/conformance-final.tap` | Phase H: the full runner on the final build, 84 lines, 84 pass, 0 fail, 0 skip (T-OPT-001 and T-OPT-002 now run) | Dec 7 (done) |
| `target/conformance-opens.tap`, `pps-docs/opens-notes.md` | Phase I4: full conformance runner on the guest after the `?opens` alignment (85 of 85, adds T-OPT-008); the notes quote the public 7.1 pages that each `?opens` behaviour rests on and classify every behaviour as explicit or interpretation |
| `target/conformance-enc-nb.tap` | the full conformance runner on the guest after the encoding and non-blocking work (C-06, C-17): 87 lines, 87 pass, 0 fail, 0 skip | Dec 12 (done) |
| `target/lim-final.tap`, `target/rpl-final.tap`, `target/rpl-phaseh.tap` | Phase H: `lim.sh` 10 of 10; `rpl.sh` 6 of 6 (adds T-RPL-007); `rpl-phaseh.tap` is the same suite before `?opens` was added | Dec 7 (done) |
| `bridge/brg-final.tap`, `bridge/brg-final-packets.log` | Phase H: `brg_target.py --long`, 10 of 10 (T-BRG-001 to 008, 034, 033) | Dec 7 (done) |
| `bridge/brg-phaseh.tap`, `bridge/brg-phaseh-packets.log`, `bridge/brg-events-phaseh.tap`, `bridge/brg-events-phaseh-packets.log` | Phase H runs taken when T-BRG-034 and T-BRG-033 were added (the SDP line in the `brg-phaseh.tap` header is wrong, `qcc` was not on the path; `brg-final.tap` has it right) | Dec 7 (done) |
| `target/conformance-day4.tap` | the full runner on the final guest: 84 lines, 82 pass, 0 fail, 2 skip | Dec 7 (done) |
| `target/lim-day4.tap` | `tests/conformance/lim.sh`: T-LIM-001 to 010, 10 of 10 | Dec 7 (done) |
| `target/rpl-day4.tap` | `tests/conformance/rpl.sh`: T-RPL-001 to 005 against a real `/pps` | Dec 7 (done) |
| `bridge/brg-day4.tap`, `bridge/brg-day4-packets.log` | `tests/conformance/brg_target.py --long`: T-BRG-001 to 008 on the guest against `tests/support/minibroker.py` (a test broker, **not Mosquitto**), and the broker's packet log | Dec 7 (done) |
| `secpol/` | `secpolcompile.log` (compile and the negative check), `generated-open.secpol` (rules from `secpolgenerate` in an open image), `secure-image.secpol` (the policy of the secure image), `secpol-dump-secure.log` (`secpol` dumps and `pidin -f an_` on the guest), `sec-nopolicy.tap` and `sec-secure.tap` (T-SEC-003/004/006 to 009) | Dec 7 (done) |
| `image/boot-check-nopolicy.tap`, `image/boot-check-secure.tap` | `qnx/check-image.sh`: steled running from boot, uid 450, abilities, restart after `kill -9`, security type | Dec 7 (done) |
| `codelab/step1-boot.log` to `step8-inbound.log` (+ `target-steps.sh`, `step7-broker-full.log`) | codelab target steps with real output; step 9 (QPP) was not run at that time; see `qpp/` | Dec 7 (done) |
| `qpp/` | QPP mirror against a real QPP 1.1.0 (commit b5ca892) on the QNX 8.0 guest: `qpp-mirror-guest.tap` (QPP-I1 to I7, 8 of 8), `qpp-mirror-demo.out` (`demo/qpp-mirror-demo.sh`), `qpp-api-probe.log` and `.sh` (raw API checks), `qpp-build.log` (head and tail only), `host-make-test.log` (234 run, 231 pass, 3 skip). Header dates are the time the file was assembled | Dec 12 (done) |
| `phaseh/` | Phase H: `make clean && make host test asan`, `make CC=clang host test` (204 run, 201 pass, 0 fail, 3 skip each) and the clean `make qnx` build | Dec 7 (done) |
| `day4/` | final `make host test asan` and `make CC=clang host test` counts and the `make qnx` build | Dec 7 (done) |
| `ui/board-guest.png` | the Board fed by the real guest (live pill, no simulator banner) | Dec 7 (done) |
| `day3/mqtt-roundtrip.log` | `mosquitto_sub` and `mosquitto_pub` session with the bridge | not done: Mosquitto is not installed; see `bridge/` and `codelab/step7-mqtt.log` for the test broker run |
| `day3/replay.log` | record and replay session | see `target/rpl-day4.tap` |
| `fuzz/SUMMARY.md`, `fuzz/*.log` | per target: executions, corpus size, crashes found and fixed; 351,705,058 executions in total | Dec 10 (done) |
| `priority/` | priority demo runs: see `priority/flood1/`, `priority/flood2/` and `priority/icount/` below | Dec 11 to 12 (done) |
| `priority/icount/` | priority demo retry under `-icount shift=auto`: three rounds of prio, control and quiet runs, kernel traces, `README.md` with the results | Dec 12 |
| `soak/` | the earlier three-hour run with the dynamic pool: `SOAK-RESULT.md`, CSVs; memory spread 21.37 % guest and 5.01 % host (D-109); superseded by `soak-3h-v2/` | Dec 11 (done) |
| `soak-1h/` | the earlier one-hour run: `SOAK-RESULT.md`, guest 981,747 acknowledged writes, 0 write errors, 0 events lost, settled spread and drift 0.00 % at 12,580 KiB; plus an ASan and LeakSanitizer run of the core | Dec 11 (done) |
| `soak-3h-v2/` | Three-hour guest and host run with the fixed pool and 128 KiB stacks (D-109): raw CSVs, summaries, exit and anomaly files, process observations, generated result, and old/new memory analyses. Guest: 3,034,492 acknowledged writes, 0 write errors, 0 events lost, 13,668 KiB MAP_PRIVATE at start and end, settled spread and drift 0.00 %. Host: 3,876,400 writes, 0 write errors, 0 events lost, settled spread 0.67 % and drift 0.50 %. Both exit 0 with no anomalies. Three hours under QEMU, not the eight-hour plan or hardware | Dec 12 (done) |
| `priority/flood1/`, `priority/flood2/` | T-PRIO-001 runs on the guest (one and two flood writers, three rounds each): per-run logs, per-update CSVs, `results.csv`, `host.txt`, `run.log`. Pass criteria not met | Dec 11 |
| `scan/` | Static PPS usage reports for three historical pre-8.0 codebases (URLs, commits, dates, licenses, Markdown and JSON), aggregate totals, and one host-core TAP run of a minimally rewritten Qt navigator client pattern; not unchanged-app compatibility evidence | Dec 12 (done) |
| `site-replay/` | Event stream of `steled` on a QNX 8.0 guest (QEMU, TCG): 223 events, a `kill -9` and recovery in the middle, with the guest script and raw capture. The GitHub Pages site replays it in the Inspector ("Try it in your browser") | Dec 12 (done) |
| `trace/` | `tracelogger` capture on the guest of a `?wait` reader REPLY-blocked on steled's deferred reply and released by a write (`MsgReply`): `wait.kev` (1.1 MB), `traceprinter-excerpt.txt`, guest log and a reading guide. Reproduce with `qnx/trace-wait.sh` | Dec 12 (done) |
| `recheck/` | Repository recheck on Dec 12: `host-make-test.log` (291 run, 288 pass, 3 skip), `make-qnx.log` (forced rebuild), `link-check.log` and `site-check-numbers.log`, and `CLAIMS.md` listing every quoted figure with its evidence file | Dec 12 (done) |
| `dry-run.md` | clean-clone dry run notes | not written; the host part of the clean-clone run is `day3/clean-clone-host.log` and `docker-host/make-test-clean-copy.log` |
| `libpps/` | `libstelepps`: host `make test` and `make asan` logs, guest unit tests (37 of 40), fuzz runs (3,581,028 executions) | Dec 12 (done) |
| `enc-nb/` | C-06 and C-17: notes and host test logs | Dec 12 (done) |
| `slog2/` | `slog2info` captures of `steled` on the guest | Dec 12 (done) |
| `dead-clients/` | dead-client cleanup and group-commit checks on the guest | Dec 12 (done) |
| `docker-host/` | the Dockerfile steps run on a clean copy of the tree (no image built) | Dec 12 (done) |
