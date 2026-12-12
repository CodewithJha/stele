# Changelog

## 0.9.0 - 2026-12-12

First tagged release. Stele is a clean-room PPS-style resource manager (`steled`) for QNX 8.0 with a host-testable core. Evidence for each item is under `docs/evidence/`.

### Core and persistence
- PPS attribute parser and renderer, object tree with merge and limits, open options and filters, delta queues and backlog purge.
- Journal with CRC32, recovery, compaction and quarantine, with host persistence and power-cut tests (T-PER, T-PC).
- `?opens`, the `_opens` object and `%@name.r,w` notifications, documented as documentation-based (D-93, D-98 to D-100).
- C-06 encodings and C-17 non-blocking reads tested (87/87 on the guest) (D-112).

### QNX 8.0 target
- `steled` resource manager, QEMU boot and image scripts, target conformance runner, torture runs (kill -9 and power cut) and demo apps (HVAC, media, flood, gauge).
- Fixed-size resource manager pool with 128 KiB stacks (D-109). The first 3 h soak showed a 21.37 % memory spread that followed the pool thread count.
- 3 h soak rerun with the fixed pool: guest memory flat at 13,668 KiB, 0.00 % settled spread and drift, 0 write errors, 0 events lost. Host run settled spread 0.67 %, drift 0.50 %. Limits: 3 h rather than 8 h, QEMU rather than hardware.
- Pulse-timer group commit and dead-client cleanup, with a guest test.
- slog2 logging.
- Priority retry under QEMU `-icount`, with a trace. The earlier priority demo did not meet its pass criteria; the record keeps that result.
- Tracelogger capture of a `?wait` reader released by a deferred `MsgReply`.

### Bridges, tools and libraries
- MQTT 3.1.1 bridge (`stele-bridge`), verified against a stdlib test broker and Mosquitto 2.0.21.
- One-way PPS to QPP mirror, tested against QPP 1.1.0 built from source on a QNX 8.0 guest (D-110).
- `stele-scan`, a PPS usage scanner, run on Qt 5.6 era QNX code (D-111). All 34 `pps_*` functions the Qt targets call exist in libstelepps.
- `libstelepps`, a clean-room `pps_encoder` / `pps_decoder` library with host tests, a fuzz target (3.58M execs) and a QNX 8.0 guest run. C-60 is partial.
- Event stream, `.stelerec` recordings, `stele-replay`, and the `stele-sim` host simulator (it now lists valid scenarios).
- Web Inspector with Board, Stream, Subscribers, Persistence, Bridges, Replay and Settings screens.
- Soak workload driver, sampler and result generator; 1 h and 3 h runs; ASan and LeakSanitizer run of the core.
- libFuzzer harnesses with seed corpora, run as host tests, and a `fuzz-check` target.

### Build, CI and docs
- CI: gcc/clang matrix, ASan and UBSan job, CodeQL, live badges.
- Dockerfile for host builds, run as a non-root user, and a one-command demo script.
- `make help`. SPDX license headers on source files.
- GitHub Pages site with an in-browser Inspector replay of a QNX guest session.
- Codelab converted to the QNX claat format, with a build script, a CI export check, a QPP step and re-run guest steps.
- README rewrite, QNX technologies table with code and evidence links, decision log D-01 to D-114.

### Known limits
- Soak runs are 3 h on QEMU, not the planned 8 h on hardware.
- Release binaries are x86_64 Linux host tools only. QNX target binaries are not distributed.
