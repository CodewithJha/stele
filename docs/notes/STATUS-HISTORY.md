# Project status record (earlier README)

This is the README as it stood before the front-page rewrite, kept for its detailed status paragraphs, feature matrix and QNX-technology table. Some statements are dated (for example "Status (2026-12-07)"); the current summary is in the README and the raw evidence is under docs/evidence/.

**PPS, restored for QNX 8.0.** Stele is a clean-room, open-source resource manager (in development; crash safety is tested on the host, and checked by hand on the QNX guest with an orderly restart and `kill -9`) that brings back the `/pps` file interface that QNX SDP 8.0 discontinued. The design goal is that a 7.1-era cockpit or HMI application that talks to `/pps` through `open()`, `read()` and `write()` can run on QNX 8.0 without source changes. That goal is partly demonstrated: `steled` runs as a non-root resource manager on QNX 8.0 in QEMU and passes Stele's own 40 target tests; no real 7.1 application has been run against it yet. Built-in bridges then let the same data flow to MQTT and to QNX's new open-source POSIX Publish/Subscribe service (QPP), so teams can migrate on their own schedule.

> **Status (2026-12-07): `steled` runs on QNX 8.0 in QEMU (TCG, no KVM on this host).** On the guest, the full conformance runner passed **84 of 84** TAP lines with 0 failures and 0 skips, including T-OPT-001 and T-OPT-002 for `?opens` ([docs/evidence/target/conformance-final.tap](../evidence/target/conformance-final.tap)); after the Phase I4 alignment of `?opens` the runner passed 85 of 85 ([docs/evidence/target/conformance-opens.tap](../evidence/target/conformance-opens.tap)). `?opens`, `_opens` and `%@name.r,w` are implemented from the public documentation, with interpretation where the documentation is silent; they are not verified against a real QNX 7.1 PPS ([docs/evidence/pps-docs/opens-notes.md](../evidence/pps-docs/opens-notes.md)). The limits suite T-LIM passed 10 of 10, the replay tests T-RPL-001 to 005 and T-RPL-007 6 of 6 against a real `/pps`, the bridge tests T-BRG-001 to 008, 033 and 034 10 of 10 against a test broker written for this project and again 10 of 10 against **Mosquitto 2.0.21** on the host (Phase I1, [evidence](../evidence/bridge/brg-mosquitto-target.tap)), and the security tests passed with and without a compiled `secpol` policy (`stele_t`, uid 450; [docs/evidence/secpol/](../evidence/secpol)). An image with `steled` built in is built by `qnx/build-image.sh` and boots with `steled` running ([qnx/README.md](../../qnx/README.md)). Persistence: orderly restart and `kill -9` pass. Raw logs: [docs/evidence/](../evidence/README.md). The SDP check found **no `pps` binary, `libpps` or `pps.h`** in SDP 8.0 ([docs/evidence/day1/sdp-check.log](../evidence/day1/sdp-check.log)). A fresh `make clean && make host test asan` ran 222 tests in each of the two builds (gcc): 220 passed, 0 failed, 2 skipped (T-PER-017 and T-PER-018 are target-only and passed on the guest). T-BRG-032 (19 checks) runs when a `mosquitto` binary is installed (Phase I1; Mosquitto 2.0.21 here) and prints TAP SKIP otherwise. `make CC=clang host test` gives the same 222 / 220 / 0 / 2. See [docs/BUILDING.md](../BUILDING.md) and the clean-clone log [docs/evidence/day3/clean-clone-host.log](../evidence/day3/clean-clone-host.log). The host counts in this paragraph were re-run at the end of Phase H; the logs are in [docs/evidence/phaseh/](../evidence/phaseh) (Day 4: [docs/evidence/day4/](../evidence/day4)).
>
> **Built and run on QNX:** `steled` (`src/qnx/`), the `qcc` cross-build (`make qnx`), `tests/conformance/` (`run.sh`, `persist.sh`, `lim.sh`, `sec.sh`, `rpl.sh`, `brg_target.py`, `ppsprobe.c`), the `qnx/` image and boot-check scripts, `stele-replay` and `stele-bridge` (on the guest, Day 4), and the demo apps in `demo/` (HVAC trio ran in the codelab, [docs/evidence/codelab/step5-hvac.log](../evidence/codelab/step5-hvac.log)). `stele-sim` and `stele-inspect` are host tools; the inspector was fed by the guest over UDP once (D-76).
>
> **Not done or not run:** the full torture counts of TESTING §6.2 (T-PC-010 ran 334 cycles instead of 500, T-PC-020 and T-PC-021 ran 34 and 33 QEMU process kills instead of 200 each, see D-74; no real power cut, no KVM run); the bridge against a real Mosquitto broker; the QPP mirror (stretch, not built); fuzz runs longer than 30 to 60 minutes per target and the areas listed under "NOT fuzzed" in [docs/evidence/fuzz/SUMMARY.md](../evidence/fuzz/SUMMARY.md); the priority demo and soak; a 7.1 application against a real 7.1 PPS. The security policy cannot remove the SDP's default unprivileged abilities (D-78) and the bridge type was not run with a live bridge. Statements about what Stele does on QNX that are not backed by a file in `docs/evidence/` are **Designed** or **Planned**. Choices and gaps are in [docs/DECISIONS.md](../DECISIONS.md).

Maintainer: Priyanshu Jha (<https://github.com/CodewithJha>)

## Contents

- [Why Stele exists](#why-stele-exists)
- [What Stele is](#what-stele-is)
- [Features and status](#features-and-status)
- [How it works in one paragraph](#how-it-works-in-one-paragraph)
- [Quickstart](#quickstart)
- [Repository map](#repository-map)
- [Evidence](#evidence)
- [Hackathon entry](#hackathon-entry)
- [Documentation](#documentation)
- [Licence](#licence)
- [Legal notices](#legal-notices)

## Why Stele exists

### What PPS was

PPS (Persistent Publish/Subscribe) was the QNX service that held system state as small text objects in a filesystem, normally mounted at `/pps`. It was the state backbone of many QNX 7.x digital cockpits and HMIs. The model is simple enough to use from a shell:

```sh
# Publish: append attributes to an object (creates it if needed)
echo "temp_c:n:21.5" >> /pps/demo/hvac/status

# Read the whole object
cat /pps/demo/hvac/status
@status
temp_c:n:21.5

# Subscribe: block until something changes, print only what changed
cat "/pps/demo/hvac/status?wait,delta"
```

An object is a file. Reading it returns a header line `@name` followed by one `name:encoding:value` line per attribute. Writing merges attributes into the object. Opening with `?wait` makes `read()` block until the object changes, and `?delta` returns only the changes since the last read. Objects persist across reboots. Special files such as `.all` (every object in a directory) and `.notify` (notification groups) let one subscriber watch many objects. These behaviours are documented publicly in the QNX SDP 7.1 PPS Developer's Guide: <https://www.qnx.com/developers/docs/7.1/com.qnx.doc.pps.developer/>.

### Why QNX 8.0 removed it

The QNX SDP 8.0 discontinuation notice lists:

> PPS and PiPS: Discontinued, alternative: MQTT, RabbitMQ and FastDDS

Source: <https://qnx.com/developers/docs/relnotes8.0/com.qnx.doc.discontinuation_notice/topic/general.html>

The notice gives no reason in that line. My reading is that QNX is steering new designs towards standard, network-capable middleware, and has published its own successor for file-based pub/sub, QPP (<https://github.com/qnx/qnx-posix-publish-subscribe>). On 2026-12-07 I searched the SDP 8.0 install I have: it contains no `pps` binary, no `libpps` and no `pps.h` ([log](../evidence/day1/sdp-check.log)). That covers this install only.

### The gap

Moving from PPS to MQTT, DDS or QPP means rewriting every publisher and subscriber, because none of them offers the `/pps` file API. QPP is also file-based, but its model (COVESA VSS signal catalogues, separate value, control and metadata files, typed signals) is different from PPS. Stele fills the gap in two steps:

1. **Run unchanged.** `steled` provides a documented subset of the 7.1 PPS behaviour at `/pps` on QNX 8.0.
2. **Migrate gradually.** `stele-bridge` mirrors the same objects to MQTT topics (and, as a stretch goal, to QPP), so new code can consume the data the new way while old code keeps working.

## What Stele is

| Component | What it does | Runs on | Language | Status |
|---|---|---|---|---|
| `steled` | The resource manager mounted at `/pps`. Object tree, attribute merge, `?wait`, `?delta`, `.all`, `.notify`, filters, persistence through a checksummed write-ahead journal and snapshot | QNX 8.0 target (QEMU x86_64 first) | C11 | Implemented and run on QNX 8.0 in QEMU: 40 conformance tests pass; `?opens`, `_opens` and the target tests for delta, `.all`, `.notify`, filters and qualifiers are not done |
| portable core (`src/attr.c`, `tree.c`, `delta.c`, `journal.c`, `opts.c`, `events.c`) | Everything that does not need QNX headers: parsing, object model, delta queues, journal, option parsing, the INSPECTOR-UI event serialiser. Unit-tested on a Linux host; `attr`, `journal` and `opts` also have fuzz targets | host and target | C11 | Implemented on the host; linked into `steled`, which runs on QNX |
| `stele-bridge` | Mirrors PPS objects to MQTT 3.1.1 through its own small client, and optionally to QPP | QNX 8.0 target | C11 | MQTT: implemented on the host, fake-broker tested, not run on QNX or against a real broker. QPP: Stretch, not implemented |
| `stele-replay` | Records a delta stream from `.all` into a `.stelerec` file and re-injects it into `/pps` with the original timing, for HMI testing | QNX 8.0 target | C11 | Host build implemented: record, replay, journal conversion tested against the in-process core; not run on QNX /pps |
| `stele-sim` | Host simulator: scripted HVAC trio, media player and flood/gauge scenarios on an in-process Stele tree with a virtual clock; emits the INSPECTOR-UI event stream and `.stelerec` recordings, exercises the real journal, optional bridge to a real broker | Linux host | C11 | Implemented on the host (T-SIM-001 to 005) |
| `stele-inspect` | Live web inspector on the host: board of objects, event stream, subscribers, journal health, bridges, replay | Linux host (Python 3 standard library + plain HTML/JS) | Python, JS | Implemented on the host |
| `demo/` apps | 7.1-style HVAC, media and flood/gauge sample programs that only use `open`/`read`/`write` on `/pps` | QNX 8.0 target | C11 | Built with `qcc` and run once on the guest (HVAC trio, media, flood and gauge) |

## Features and status

Status words: **Designed** means a written design exists in `docs/` and nothing is built. **Planned** means it is scheduled in the [roadmap](../ROADMAP.md) but the design is short. **Stretch** means it is only attempted if the schedule has slack. **Not planned** means it is out of scope for the hackathon.

| Feature | Status | Where it is specified |
|---|---|---|
| Objects as files and directories under `/pps`, `@name` header, `attr:encoding:value` lines, encodings passed through uninterpreted | Designed | [PPS-COMPAT](../PPS-COMPAT.md) C-01 to C-06 |
| Write merges attributes, `-attr` deletes, `O_TRUNC`/`ftruncate` clears, a single `write()` is atomic | Designed | PPS-COMPAT C-07 to C-10 |
| `read()` fails instead of returning a partial object when the buffer is too small | Designed | PPS-COMPAT C-13 |
| Non-blocking reads by default, `?wait` blocking reads through deferred `MsgReply` | Designed | [ARCHITECTURE](../ARCHITECTURE.md) §6, PPS-COMPAT C-17 to C-20 |
| `?delta` per-subscriber change queues, backlog limit and purge notification | Designed | ARCHITECTURE §5, PPS-COMPAT C-22 to C-26 |
| `ionotify()`, `poll()` and `select()` readiness | Designed | ARCHITECTURE §6.4 |
| `.all`, `?deltadir`, `.notify` groups, `?opens`, `?reflect`, `?f=` filters, `[n]` and `[i]` qualifiers | Implemented; target tests T-ALL, T-NTF, T-OPT and T-FLT pass (`?opens`: D-93, D-98 to D-100: implemented from the public documentation, interpretation where it is silent, not verified against a real QNX 7.1 PPS); `[i]` item sets are not part of the target run | PPS-COMPAT |
| Persistence by default: write-ahead journal with CRC32 per record, snapshot with atomic replace, torn-write recovery, compaction | Designed | [PERSISTENCE](../PERSISTENCE.md) |
| Least privilege: starts with only the abilities it needs, runs as a non-root user, ships a `secpol` policy | Implemented and tested on the guest (policy loaded in a rebuilt image; default abilities remain, D-78) | [SECURITY](../../SECURITY.md), ARCHITECTURE §8 |
| Resource limits so one noisy publisher cannot starve others | Implemented; T-LIM-001 to 010 pass on the guest | ARCHITECTURE §10 |
| Boot image and start-up script for the QEMU target, restart on death | Implemented and run on the guest (`qnx/build-image.sh`, boot check passes, `kill -9` restart) | [BUILDING](../BUILDING.md) §6.3, [qnx/README.md](../../qnx/README.md) |
| MQTT 3.1.1 bridge (own minimal client, QoS 0 and 1, retained state, reconnect with backoff) | Host: T-BRG-001 to 011 pass against a fake broker. Guest: T-BRG-001 to 008 pass (8 of 8) against `tests/support/minibroker.py`, a test broker written for this project, and again against Mosquitto 2.0.21 on the host (10 of 10, [brg-mosquitto-target.tap](../evidence/bridge/brg-mosquitto-target.tap)); host T-BRG-032 19 of 19 with the real binary. Not verified: other brokers, TLS, MQTT 5, user name and password | [BRIDGES](../BRIDGES.md) |
| QPP mirror | Stretch, not implemented | BRIDGES §4 |
| Event stream (INSPECTOR-UI §3): serialiser, UDP/file/stdout sinks, `,novalues`, 1 200-byte limit with splitting | Implemented on the host (T-INS-001, T-INS-002, T-INS-020 to 023); `steled -e udp:` ran on the QNX guest and the host inspector received and parsed `hello`, `obj`, `w`, `j` and others ([target/udp-events-2026-12-07.sse](../evidence/target/udp-events-2026-12-07.sse), [ui/board-guest.png](../evidence/ui/board-guest.png), D-76) | [INSPECTOR-UI](../INSPECTOR-UI.md) §3 |
| `stele-replay` record and re-inject | Host build implemented (T-RPL-001 to 005 host variants, T-RPL-006, T-RPL-020, T-INS-010); on the guest T-RPL-001 to 005 and T-RPL-007 pass against a real `/pps` ([evidence](../evidence/target/rpl-final.tap)); the replay creates missing target directories (D-90) | [INSPECTOR-UI](../INSPECTOR-UI.md) §7 |
| `stele-sim` host simulator with a committed sample recording | Implemented on the host (T-SIM-001 to 005, T-DAT-001) | [DECISIONS](../DECISIONS.md) D-40, D-41 |
| `stele-inspect` host inspector | Implemented on the host (T-INS-003 to 009; browser tests via `make ui-test`); serial input and the rendering budget are not done | [INSPECTOR-UI](../INSPECTOR-UI.md), [DESIGN](../DESIGN.md) |
| Conformance suite, parser fuzzing campaign, power-cut and `kill -9` torture | Target conformance: 84 of 84 pass, 0 fail, 0 skipped (Phase H, [evidence](../evidence/target/conformance-final.tap)); limits T-LIM 10 of 10 ([evidence](../evidence/target/lim-final.tap)). Torture on QNX 8.0 in QEMU (TCG), counts from the test logs: T-PC-010 `kill -9` 334 cycles, 0 corrupt, 0 lost acknowledged writes; T-PC-020 (`-S always`) 34 QEMU process kills, 2 112 object checks, 0 corrupt or lost; T-PC-021 (`-S group:50`) 33 kills, 2 048 object checks, 0 corrupt or backwards (D-74, [logs](../evidence/target)). Fewer cycles than planned, process kill instead of a real power cut. Host: journal truncation and power-cut model tests (T-PC-001 to 007). Fuzzing (Phase I2, host, ASan and UBSan): 9 libFuzzer targets, one run each of 30 to 60 minutes, 352 million executions in 6.0 hours of target time (8 processes in parallel), 1 finding in a smoke run (an empty-payload record read into a NULL buffer, fixed, D-101), 0 findings in the timed runs; what was not fuzzed is listed in the summary ([evidence](../evidence/fuzz/SUMMARY.md)) | [TESTING](../TESTING.md) |
| Migration codelab | Draft written; host and target steps run with real output, QPP step not implemented ([codelab/](../../codelab/README.md)) | [CODELAB-OUTLINE](CODELAB-OUTLINE.md) |
| `critical` publishers | Stretch | PPS-COMPAT C-31 |
| `?crypt=` encryption domains, `?server` and `?flow` objects, `?cred`, `?hiwater`, binary compatibility with the QNX `libpps` encoder/decoder library | Not planned | PPS-COMPAT |

Stele does **not** claim byte-for-byte compatibility with the QNX PPS service. It implements a documented subset, and every place where Stele's behaviour differs from, or is not pinned down by, the public 7.1 documentation is listed in [docs/PPS-COMPAT.md](../PPS-COMPAT.md#known-deviations-and-open-questions).

## How it works in one paragraph

`steled` attaches a pathname with `resmgr_attach()` and serves POSIX file calls as QNX messages through the `dispatch`/`iofunc` framework. Each `open()` gets an extended open control block (OCB) that holds the subscriber's mode, filter and delta queue. A `write()` is parsed, appended to the journal, merged into the object, and copied into the delta queue of every other OCB on that object. A `?wait` reader with nothing to read is simply not replied to: `steled` keeps the receive ID and calls `MsgReply()` when a change arrives, so no thread is parked per subscriber. Because QNX message passing carries the client's priority to the server thread, a high-priority subscriber or publisher is served at its own priority. Full details are in [docs/ARCHITECTURE.md](../ARCHITECTURE.md).

## Quickstart

Steps 1, 2 and 4 below have been run (step 4 as the scripts in `docs/evidence/day2/`). Step 3 is run with `qnx/run-qemu.sh` instead of `make image`, which does not exist yet. The full guide, including how to obtain the QNX SDP, is in [docs/BUILDING.md](../BUILDING.md).

**Prerequisites:** an x86-64 Linux host (Ubuntu 22.04 or 24.04 are the officially supported SDP 8.0 Linux hosts), QNX SDP 8.0 installed through QNX Software Center with a free QNX Everywhere non-commercial licence, QEMU, GNU make, a C compiler, Python 3.10 or newer, and optionally Mosquitto. This repository does not contain or redistribute any part of the QNX SDP.

```sh
# 1. Host-only build and tests (no QNX needed)                       (run)
git clone https://github.com/CodewithJha/stele.git
cd stele
make host sim test

# 2. Cross-compile for QNX 8.0 x86_64                                 (run)
source ~/qnx800/qnxsdp-env.sh
make qnx                          # build/qnx-x86_64/bin/steled, ppsprobe, demo-*

# 3. Build and boot a stock QEMU image, copy Stele in (Path A)        (run)
mkqnximage --type=qemu --arch=x86_64 --noprompt --users=root:qnxuser --ssh-ident=$HOME/.ssh/id_ed25519.pub --build
qnx/run-qemu.sh <image dir> 2222   # plain QEMU, user-mode networking; see BUILDING section 6

# 4. In the QEMU guest (steled started with: steled -m /pps -p /var/stele)  (run)
echo "temp_c:n:21.5" >> /pps/demo/hvac/status
cat "/pps/demo/hvac/status?wait,delta" &
echo "temp_c:n:22.0" >> /pps/demo/hvac/status

# 5. On the host: watch events live (run with a recording, see codelab/)
python3 tools/stele-inspect/server.py --udp 0.0.0.0:5599 --http 127.0.0.1:8088
# then open http://127.0.0.1:8088
```

## Repository map

The tree below is the planned layout. The **Exists** column shows what is in the repository today.

| Path | Contents | Exists |
|---|---|---|
| `LICENSE` | Apache License 2.0 | yes |
| `NOTICE` | Copyright, non-affiliation and clean-room statements | yes |
| `README.md` | This file | yes |
| `CONTRIBUTING.md` | How to contribute, clean-room rule, commit style | yes |
| `SECURITY.md` | Threat model and how to report a vulnerability | yes |
| `src/` | Portable core: `attr.c`, `tree.c`, `delta.c`, `journal.c`, `opts.c`, `events.c`, `events_sink.c`. QNX layer: `resmgr.c`, `notify.c`, `main.c` | partly |
| `include/stele/` | Public headers of the portable core | yes |
| `qnx/` | image builder (`build-image.sh`), boot check, start-up script, `secpol/stele.secpol`, README | exists |
| `tools/stele-bridge/` | MQTT bridge (host build and tests done); QPP mirror not implemented | partly |
| `tools/stele-replay/` | Record, replay and journal conversion (host build and tests done; target run pending) | partly |
| `tools/stele-sim/` | Host simulator (build and tests done) | partly |
| `tools/stele-inspect/` | Host inspector server, static web UI, `feed.py` | implemented on the host |
| `demo/hvac/`, `demo/media/`, `demo/flood/` | 7.1-style sample applications and the priority demo | exists (priority demo not run) |
| `tests/` | Host test suites: `unit/`, `host/` (persistence and power-cut model), `bridge/`, `events/`, `replay/`, `sim/`, `py/`, `ui/`, `fuzz/` (nine libFuzzer targets, seeds, dictionaries and regression inputs; `make fuzz`, `make fuzz-run T=journal SECONDS=600`, `make fuzz-check`) | yes |
| `tests/conformance/` | Target suites: `run.sh` (TAP conformance runner), `persist.sh` (orderly restart and `kill -9`), `ppsprobe.c` (C helper) | yes |
| `tests/powercut/` (QEMU) | `qemu_torture.py`: T-PC-020 and T-PC-021 on the QNX guest (needs QEMU and the guest image, not part of `make test`) | yes |
| `src/qnx/`, `qnx/`, `demo/` | `steled` resource manager; `run-qemu.sh`, `stele-start.sh`; demo apps | yes |
| `codelab/` | Codelab draft; host steps run, target steps pending | partly |
| `docs/` | Design documents (listed below) | yes |
| `docs/evidence/` | Raw logs: SDP check (`day1/`), QNX guest runs (`day2/`, `target/`), host test runs (`day1/`, `day3/`), codelab host capture (`codelab/`), inspector screenshots (`ui/`) | yes |

## Evidence

### What exists today (Linux host only, no QNX)

| Claim | Evidence |
|---|---|
| Core unit, persistence and power-cut model tests pass | [day1/host-tests.tap](../evidence/day1/host-tests.tap), [day1/pc-001-truncation.tap](../evidence/day1/pc-001-truncation.tap) (Day 1 runs), and the fresh run in [day3/clean-clone-host.log](../evidence/day3/clean-clone-host.log) |
| A fresh clone builds and passes `make host sim test` following BUILDING §4 | [day3/clean-clone-host.log](../evidence/day3/clean-clone-host.log) |
| Simulator, replay, bridge dry run, inspector feed and simulated crash recovery behave as the codelab shows | [codelab/host-steps.log](../evidence/codelab/host-steps.log) |
| Inspector screens render | screenshots in [ui/](../evidence/ui/README.md), checked by eye; `make ui-test` was not run in the last session (Playwright missing) |

### What exists on QNX 8.0 (QEMU x86_64, TCG)

| Claim | Evidence |
|---|---|
| SDP 8.0 has no `pps` binary, `libpps` or `pps.h`; `qcc` builds a hello world | [day1/sdp-check.log](../evidence/day1/sdp-check.log) |
| The stock `mkqnximage` image boots in QEMU | [day2/boot.log](../evidence/day2/boot.log) |
| `steled` attaches `/pps`, serves `mkdir`, `echo`, `cat`, `ls`, `rm` and a live `?wait,delta` read | [day2/first-run.log](../evidence/day2/first-run.log) |
| `steled` runs as uid 450, gid 450, with all abilities locked and only `pathspace` and `public_channel` kept for non-root | [day2/pidin-nonroot.log](../evidence/day2/pidin-nonroot.log) |
| 40 of 40 target conformance tests pass (T-OBJ, T-WR, T-RD, T-WAIT, T-ION, T-PER-017, T-PER-018) | [target/conformance-2026-12-07.tap](../evidence/target/conformance-2026-12-07.tap) |
| Objects survive an orderly restart and `kill -9` with a restart by `stele-start.sh` (9 of 9 checks) | [target/persist-2026-12-07.tap](../evidence/target/persist-2026-12-07.tap) |
| The demo apps run unchanged against `steled` | [day2/demo-run.log](../evidence/day2/demo-run.log) |

The runs are on QEMU with TCG (this host has no KVM access), so they say nothing about speed. Stele publishes counts, not timings or comparisons.

### Where the QNX technologies are used

The hackathon rules ask entrants to point reviewers at the files, functions and output that prove the QNX connection. The table lists the file for each technology and the evidence that exists. Rows marked planned have no code or log yet.

| QNX technology | Location | Evidence |
|---|---|---|
| Resource manager framework (`resmgr_attach`, `iofunc_*`, `dispatch`, thread pool) | `src/qnx/resmgr.c`, `src/qnx/main.c` | [day2/first-run.log](../evidence/day2/first-run.log), [target/conformance-2026-12-07.tap](../evidence/target/conformance-2026-12-07.tap) |
| Native message passing and deferred replies (`MsgReply` for `?wait`) | `src/qnx/resmgr.c` (`sr_read`, `sr_serve_waiter`, `sr_after_change`, `sr_unblock`) | tests `T-WAIT-001` to `T-WAIT-007` in the conformance log |
| `ionotify()` / `poll()` / `select()` support | `src/qnx/notify.c` (`sr_io_notify`, `sr_notify_trigger`) | tests `T-ION-001` to `T-ION-005` |
| Priority-ordered wake-up of waiting readers | `src/qnx/resmgr.c` (`sr_read` stores the client priority from `ctp->info.priority`; the core's wake list is ordered by it) | `T-WAIT-007` (21, 15, 10) |
| Priority inheritance through message passing and mutexes | `src/qnx/main.c` (`tree_lock` is a `PTHREAD_PRIO_INHERIT` mutex), `demo/flood/` | `demo/flood/` ran once with counts only ([day2/demo-run.log](../evidence/day2/demo-run.log)); the priority demo T-PRIO is not run |
| Abilities and non-root operation | `src/qnx/main.c` (`drop_privileges`: `procmgr_ability()` with `PROCMGR_AID_PATHSPACE` and `PROCMGR_AID_PUBLIC_CHANNEL`, then `setuid`) | [day2/pidin-nonroot.log](../evidence/day2/pidin-nonroot.log). |
| Pulses and timers (`timer_create` with `SIGEV_PULSE`, `MsgReceivePulse`) | `src/qnx/main.c` (`persist_timer_setup`, `persist_thread`) | [dead-clients/dead-guest.tap](../evidence/dead-clients/dead-guest.tap) |
| System logging (`slog2_register`, `slog2f`) | `src/qnx/main.c` (`slog_open`, `sr_log`, `sev_for`) | [slog2/slog2info-steled.txt](../evidence/slog2/slog2info-steled.txt) |
| `tracelogger` / `traceprinter` | `qnx/trace-wait.sh` | [trace/README.md](../evidence/trace/README.md) |
| QPP mirror | `tools/stele-bridge/qpp.c` (`sb_qpp_map_path`) | [qpp/qpp-mirror-guest.tap](../evidence/qpp/qpp-mirror-guest.tap) |
| Security policy (`secpol`) | `qnx/secpol/stele.secpol` | [secpol/sec-secure.tap](../evidence/secpol/sec-secure.tap) |
| Boot and start-up customisation | `qnx/stele-start.sh`, `qnx/run-qemu.sh`, `qnx/build-image.sh` (image with `steled` built in, Day 4) | [target/persist-2026-12-07.tap](../evidence/target/persist-2026-12-07.tap) (restart after `kill -9`) |
| Microkernel fault isolation | `tests/conformance/persist.sh` | 9 of 9 manual checks; the 500-cycle `tests/powercut/` runs are planned |

## Hackathon entry

Stele is being built for the QNX Global Hackathon (submission deadline Dec 16, 2026, 12:30 AM IST; my internal target is the evening of Dec 14 IST).

- **Primary category:** Low-level Software. Stele is a resource manager built on the QNX resource-manager framework without a DDK library, which QNX staff confirmed fits this category. The argument that a pathname-space service is "low-level software" has to be made explicitly in the submission text.
- **Alternative category:** Automotive & Mobility, because the cockpit and HMI story fits naturally. The final choice is made on Dec 10.
- **Bonus prizes targeted:** Best use of QNX-specific Technologies (resource managers, message passing, priority inheritance, security policies, boot customisation) and Best Codelab/Tutorial (a migration codelab, see [docs/CODELAB-OUTLINE.md](CODELAB-OUTLINE.md)).

## Documentation

| Document | What it covers |
|---|---|
| [docs/PRD.md](../PRD.md) | Problem, personas, goals, requirements, success metrics, risks |
| [docs/ARCHITECTURE.md](../ARCHITECTURE.md) | Components, layering, data flow, threading, resource-manager integration, crash safety, limits |
| [docs/PPS-COMPAT.md](../PPS-COMPAT.md) | Feature-by-feature compatibility matrix, deviations and open questions |
| [docs/PERSISTENCE.md](../PERSISTENCE.md) | Journal and snapshot formats, recovery, compaction, fsync policy |
| [docs/BRIDGES.md](../BRIDGES.md) | MQTT bridge and QPP mirror |
| [docs/INSPECTOR-UI.md](../INSPECTOR-UI.md) | Inspector transport, data model, screens, replay |
| [docs/DESIGN.md](../DESIGN.md) | Inspector visual design system and tokens |
| [docs/CODELAB-OUTLINE.md](CODELAB-OUTLINE.md) | Outline of the migration codelab |
| [docs/BUILDING.md](../BUILDING.md) | Obtaining the SDP, host build, cross-build, QEMU image, troubleshooting |
| [docs/TESTING.md](../TESTING.md) | Unit, conformance, fuzz, power-cut, priority and soak tests |
| [docs/ROADMAP.md](../ROADMAP.md) | Day-by-day plan, submission checklist, descope order |
| [CONTRIBUTING.md](../../CONTRIBUTING.md) | Development rules |
| [SECURITY.md](../../SECURITY.md) | Threat model and vulnerability reporting |

## Licence

Stele is licensed under the Apache License 2.0. See [LICENSE](../../LICENSE) and [NOTICE](../../NOTICE).

The QNX SDP is not part of this repository and is never redistributed here. To build Stele for QNX you need your own copy of the SDP. The free QNX Everywhere programme provides SDP 8.0 for non-commercial use through a myQNX account and QNX Software Center; see [docs/BUILDING.md](../BUILDING.md).

## Legal notices

- Stele is an independent project. It is not affiliated with, sponsored by or endorsed by BlackBerry Limited or QNX Software Systems.
- "QNX" is a trademark of BlackBerry Limited. "QNX" and "PPS" are used only to describe what Stele runs on and what interface it is compatible with. Stele is described as "PPS-compatible", never as PPS.
- Stele is a clean-room implementation. It is written only from public QNX documentation. No QNX source code, binaries, headers or libraries were used to write it, and none are included in this repository.
- Results published by this project are counts from Stele's own test suite (for example, power-cut cycles survived and objects verified). The project does not publish performance evaluations or comparisons of QNX-provided software.
