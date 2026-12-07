# Stele

**PPS, restored for QNX 8.0.** Stele is a clean-room, open-source resource manager (in development; crash safety is designed and tested on the host only) that brings back the `/pps` file interface that QNX SDP 8.0 discontinued. The design goal is that a 7.1-era cockpit or HMI application that talks to `/pps` through `open()`, `read()` and `write()` can run on QNX 8.0 without source changes. That goal is not demonstrated yet: `steled` is not written and nothing has run on QNX. Built-in bridges then let the same data flow to MQTT and to QNX's new open-source POSIX Publish/Subscribe service (QPP), so teams can migrate on their own schedule.

> **Status (2026-12-07): host parts built and tested, nothing run on QNX.** A fresh `make host test asan` ran 182 tests in each of the two builds (gcc): 179 passed, 0 failed, 3 skipped (T-PER-017 and T-PER-018 need the QNX target; T-BRG-032 needs a real Mosquitto broker, which is not installed). `make CC=clang host test` is also green. These are Stele's own tests on a Linux host; see [docs/BUILDING.md](docs/BUILDING.md) §4 and the clean-clone log [docs/evidence/day3/clean-clone-host.log](docs/evidence/day3/clean-clone-host.log).
>
> **Built on the host:** the portable core (`attr`, `tree`, `delta`, `opts`, `journal`, event serialiser), the MQTT bridge `stele-bridge` (tested against an in-process fake broker only), `stele-replay`, the `stele-sim` simulator, and the `stele-inspect` web inspector (browser tests exist in `make ui-test` but need Playwright, so they were skipped in this run). A codelab draft with its host steps run is in [codelab/](codelab/README.md).
>
> **Pending the QNX SDP (not started or not run):** `steled` and every QNX layer (`resmgr`, `notify`, `main`), the SDP checks (including whether 8.0 ships a `pps` binary), the `qcc` build, the QEMU boot, the demo apps, the security policy, the conformance and power-cut runs on QEMU, the bridge against a real broker, and the QPP mirror (stretch). Statements about what Stele does on QNX describe the design and are **Designed** or **Planned**. Commands marked *(planned)* have not been run. Statements about QNX that I have not checked on SDP 8.0 are marked "to be verified against SDP 8.0". Choices and gaps are in [docs/DECISIONS.md](docs/DECISIONS.md).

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

The notice gives no reason in that line. My reading is that QNX is steering new designs towards standard, network-capable middleware, and has published its own successor for file-based pub/sub, QPP (<https://github.com/qnx/qnx-posix-publish-subscribe>). I have not yet confirmed that SDP 8.0 ships no `pps` binary at all; that check (`find $QNX_TARGET -name 'pps*'`) is the first task on Day 1 and its output will go into [docs/evidence/](docs/evidence/README.md). Until then, "8.0 has no `pps` service" is to be verified against SDP 8.0.

### The gap

Moving from PPS to MQTT, DDS or QPP means rewriting every publisher and subscriber, because none of them offers the `/pps` file API. QPP is also file-based, but its model (COVESA VSS signal catalogues, separate value, control and metadata files, typed signals) is different from PPS. Stele fills the gap in two steps:

1. **Run unchanged.** `steled` provides a documented subset of the 7.1 PPS behaviour at `/pps` on QNX 8.0.
2. **Migrate gradually.** `stele-bridge` mirrors the same objects to MQTT topics (and, as a stretch goal, to QPP), so new code can consume the data the new way while old code keeps working.

## What Stele is

| Component | What it does | Runs on | Language | Status |
|---|---|---|---|---|
| `steled` | (Designed, not written.) The resource manager mounted at `/pps`. Object tree, attribute merge, `?wait`, `?delta`, `.all`, `.notify`, filters, persistence through a checksummed write-ahead journal and snapshot | QNX 8.0 target (QEMU x86_64 first) | C11 | Designed |
| portable core (`src/attr.c`, `tree.c`, `delta.c`, `journal.c`, `opts.c`, `events.c`) | Everything that does not need QNX headers: parsing, object model, delta queues, journal, option parsing, the INSPECTOR-UI event serialiser. Unit-tested on a Linux host; `attr`, `journal` and `opts` also have fuzz targets | host and target | C11 | Implemented on the host; the QNX layer is not started |
| `stele-bridge` | Mirrors PPS objects to MQTT 3.1.1 through its own small client, and optionally to QPP | QNX 8.0 target | C11 | MQTT: implemented on the host, fake-broker tested, not run on QNX or against a real broker. QPP: Stretch, not implemented |
| `stele-replay` | Records a delta stream from `.all` into a `.stelerec` file and re-injects it into `/pps` with the original timing, for HMI testing | QNX 8.0 target | C11 | Host build implemented: record, replay, journal conversion tested against the in-process core; not run on QNX /pps |
| `stele-sim` | Host simulator: scripted HVAC trio, media player and flood/gauge scenarios on an in-process Stele tree with a virtual clock; emits the INSPECTOR-UI event stream and `.stelerec` recordings, exercises the real journal, optional bridge to a real broker | Linux host | C11 | Implemented on the host (T-SIM-001 to 005) |
| `stele-inspect` | Live web inspector on the host: board of objects, event stream, subscribers, journal health, bridges, replay | Linux host (Python 3 standard library + plain HTML/JS) | Python, JS | Implemented on the host |
| `demo/` apps | 7.1-style HVAC, media and flood/gauge sample programs that only use `open`/`read`/`write` on `/pps` | QNX 8.0 target | C11 | Planned |

## Features and status

Status words: **Designed** means a written design exists in `docs/` and nothing is built. **Planned** means it is scheduled in the [roadmap](docs/ROADMAP.md) but the design is short. **Stretch** means it is only attempted if the schedule has slack. **Not planned** means it is out of scope for the hackathon.

| Feature | Status | Where it is specified |
|---|---|---|
| Objects as files and directories under `/pps`, `@name` header, `attr:encoding:value` lines, encodings passed through uninterpreted | Designed | [PPS-COMPAT](docs/PPS-COMPAT.md) C-01 to C-06 |
| Write merges attributes, `-attr` deletes, `O_TRUNC`/`ftruncate` clears, a single `write()` is atomic | Designed | PPS-COMPAT C-07 to C-10 |
| `read()` fails instead of returning a partial object when the buffer is too small | Designed | PPS-COMPAT C-13 |
| Non-blocking reads by default, `?wait` blocking reads through deferred `MsgReply` | Designed | [ARCHITECTURE](docs/ARCHITECTURE.md) §6, PPS-COMPAT C-17 to C-20 |
| `?delta` per-subscriber change queues, backlog limit and purge notification | Designed | ARCHITECTURE §5, PPS-COMPAT C-22 to C-26 |
| `ionotify()`, `poll()` and `select()` readiness | Designed | ARCHITECTURE §6.4 |
| `.all`, `?deltadir`, `.notify` groups, `?opens`, `?reflect`, `?f=` filters, `[n]` and `[i]` qualifiers | Designed | PPS-COMPAT |
| Persistence by default: write-ahead journal with CRC32 per record, snapshot with atomic replace, torn-write recovery, compaction | Designed | [PERSISTENCE](docs/PERSISTENCE.md) |
| Least privilege: starts with only the abilities it needs, runs as a non-root user, ships a `secpol` policy | Designed | [SECURITY](SECURITY.md), ARCHITECTURE §8 |
| Resource limits so one noisy publisher cannot starve others | Designed | ARCHITECTURE §10 |
| Boot image and start-up script for the QEMU target, restart on death | Planned | [BUILDING](docs/BUILDING.md) |
| MQTT 3.1.1 bridge (own minimal client, QoS 0 and 1, retained state, reconnect with backoff) | Implemented on the host (T-BRG-001 to 011 pass against a fake broker); not run on QNX or against a real broker | [BRIDGES](docs/BRIDGES.md) |
| QPP mirror | Stretch, not implemented | BRIDGES §4 |
| Event stream (INSPECTOR-UI §3): serialiser, UDP/file/stdout sinks, `,novalues`, 1 200-byte limit with splitting | Implemented on the host (T-INS-001, T-INS-002, T-INS-020 to 023); the hook-up in steled is not started | [INSPECTOR-UI](docs/INSPECTOR-UI.md) §3 |
| `stele-replay` record and re-inject | Host build implemented (T-RPL-001 to 005 host variants, T-RPL-006, T-RPL-020, T-INS-010); target run pending | [INSPECTOR-UI](docs/INSPECTOR-UI.md) §7 |
| `stele-sim` host simulator with a committed sample recording | Implemented on the host (T-SIM-001 to 005, T-DAT-001) | [DECISIONS](docs/DECISIONS.md) D-40, D-41 |
| `stele-inspect` host inspector | Implemented on the host (T-INS-003 to 009; browser tests via `make ui-test`); serial input and the rendering budget are not done | [INSPECTOR-UI](docs/INSPECTOR-UI.md), [DESIGN](docs/DESIGN.md) |
| Conformance suite, parser fuzzing campaign, power-cut and `kill -9` torture | Designed. Host-side pieces exist: journal truncation and power-cut model tests (T-PC-001 to 007), libFuzzer targets that build; no fuzz campaign or QEMU run has been done | [TESTING](docs/TESTING.md) |
| Migration codelab | Draft written; host steps run, target steps pending ([codelab/](codelab/README.md)) | [CODELAB-OUTLINE](docs/CODELAB-OUTLINE.md) |
| `critical` publishers | Stretch | PPS-COMPAT C-31 |
| `?crypt=` encryption domains, `?server` and `?flow` objects, `?cred`, `?hiwater`, binary compatibility with the QNX `libpps` encoder/decoder library | Not planned | PPS-COMPAT |

Stele does **not** claim byte-for-byte compatibility with the QNX PPS service. It implements a documented subset, and every place where Stele's behaviour differs from, or is not pinned down by, the public 7.1 documentation is listed in [docs/PPS-COMPAT.md](docs/PPS-COMPAT.md#known-deviations-and-open-questions).

## How it works in one paragraph

`steled` attaches a pathname with `resmgr_attach()` and serves POSIX file calls as QNX messages through the `dispatch`/`iofunc` framework. Each `open()` gets an extended open control block (OCB) that holds the subscriber's mode, filter and delta queue. A `write()` is parsed, appended to the journal, merged into the object, and copied into the delta queue of every other OCB on that object. A `?wait` reader with nothing to read is simply not replied to: `steled` keeps the receive ID and calls `MsgReply()` when a change arrives, so no thread is parked per subscriber. Because QNX message passing carries the client's priority to the server thread, a high-priority subscriber or publisher is served at its own priority. Full details are in [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md).

## Quickstart

Only step 1 below (and the host tools in step 5) has been run. Steps 2 to 4 are *(planned)* and need `steled`, which is not written. The full guide, including how to obtain the QNX SDP, is in [docs/BUILDING.md](docs/BUILDING.md).

**Prerequisites:** an x86-64 Linux host (Ubuntu 22.04 or 24.04 are the officially supported SDP 8.0 Linux hosts), QNX SDP 8.0 installed through QNX Software Center with a free QNX Everywhere non-commercial licence, QEMU, GNU make, a C compiler, Python 3.10 or newer, and optionally Mosquitto. This repository does not contain or redistribute any part of the QNX SDP.

```sh
# 1. Host-only build and tests (no QNX needed)                       (run)
git clone https://github.com/CodewithJha/stele.git
cd stele
make host sim test

# 2. Cross-compile for QNX 8.0 x86_64                                 (planned)
source ~/qnx800/qnxsdp-env.sh
make qnx ARCH=x86_64

# 3. Build and boot a QEMU image that starts steled at boot           (planned)
make image            # wraps mkqnximage --type=qemu with qnx/ snippets
make run-qemu

# 4. In the QEMU guest                                                (planned)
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
| `qnx/` | `image.build` snippets, start-up script, `secpol/stele.secpol`, `mkqnximage` notes | planned |
| `tools/stele-bridge/` | MQTT bridge (host build and tests done); QPP mirror not implemented | partly |
| `tools/stele-replay/` | Record, replay and journal conversion (host build and tests done; target run pending) | partly |
| `tools/stele-sim/` | Host simulator (build and tests done) | partly |
| `tools/stele-inspect/` | Host inspector server, static web UI, `feed.py` | implemented on the host |
| `demo/hvac/`, `demo/media/`, `demo/flood/` | 7.1-style sample applications and the priority demo | planned |
| `tests/` | Host test suites: `unit/`, `host/` (persistence and power-cut model), `bridge/`, `events/`, `replay/`, `sim/`, `py/`, `ui/`, `fuzz/` (libFuzzer targets, built by `make fuzz`, no campaign run yet) | yes |
| `tests/conformance/`, `tests/powercut/` (QEMU) | Target test suites | planned |
| `codelab/` | Codelab draft; host steps run, target steps pending | partly |
| `docs/` | Design documents (listed below) | yes |
| `docs/evidence/` | Raw logs: host test runs (`day1/`, `day3/`), codelab host capture (`codelab/`), inspector screenshots (`ui/`). No log from QNX exists yet | host only |

## Evidence

### What exists today (Linux host only, no QNX)

| Claim | Evidence |
|---|---|
| Core unit, persistence and power-cut model tests pass | [day1/host-tests.tap](docs/evidence/day1/host-tests.tap), [day1/pc-001-truncation.tap](docs/evidence/day1/pc-001-truncation.tap) (Day 1 runs), and the fresh run in [day3/clean-clone-host.log](docs/evidence/day3/clean-clone-host.log) |
| A fresh clone builds and passes `make host sim test` following BUILDING §4 | [day3/clean-clone-host.log](docs/evidence/day3/clean-clone-host.log) |
| Simulator, replay, bridge dry run, inspector feed and simulated crash recovery behave as the codelab shows | [codelab/host-steps.log](docs/evidence/codelab/host-steps.log) |
| Inspector screens render | screenshots in [ui/](docs/evidence/ui/README.md), checked by eye; `make ui-test` was not run in the last session (Playwright missing) |

### Evidence of QNX use (planned)

The hackathon rules ask entrants to point reviewers at the files, functions and output that prove the QNX connection. This table will be filled with real line references and log files as the code lands. Today it lists where each piece is planned to live.

| QNX technology | Planned location | Planned evidence |
|---|---|---|
| Resource manager framework (`resmgr_attach`, `iofunc_*`, `dispatch`) | `src/resmgr.c`, `src/main.c` | `docs/evidence/` boot log showing `/pps` attached |
| Native message passing and deferred replies (`MsgReply` for `?wait`) | `src/resmgr.c` (`stele_io_read`, `stele_wake_waiters`) | conformance log for tests `T-WAIT-*` |
| `ionotify()` / `poll()` support | `src/notify.c` | conformance log for tests `T-ION-*` |
| Priority inheritance through message passing and mutexes | `demo/flood/` | priority demo log with Stele's own update counters |
| Security policy and abilities | `qnx/secpol/stele.secpol`, `src/main.c` (`stele_drop_privileges`) | `pidin` output showing a non-root `steled` |
| Boot and start-up customisation | `qnx/image.build`, `qnx/stele-start.sh` | QEMU boot log |
| Microkernel fault isolation | `tests/powercut/` | `kill -9` and power-cut cycle counts |

## Hackathon entry

Stele is being built for the QNX Global Hackathon (submission deadline Dec 16, 2026, 12:30 AM IST; my internal target is the evening of Dec 14 IST).

- **Primary category:** Low-level Software. Stele is a resource manager built on the QNX resource-manager framework without a DDK library, which QNX staff confirmed fits this category. The argument that a pathname-space service is "low-level software" has to be made explicitly in the submission text.
- **Alternative category:** Automotive & Mobility, because the cockpit and HMI story fits naturally. The final choice is made on Dec 10.
- **Bonus prizes targeted:** Best use of QNX-specific Technologies (resource managers, message passing, priority inheritance, security policies, boot customisation) and Best Codelab/Tutorial (a migration codelab, see [docs/CODELAB-OUTLINE.md](docs/CODELAB-OUTLINE.md)).

## Documentation

| Document | What it covers |
|---|---|
| [docs/PRD.md](docs/PRD.md) | Problem, personas, goals, requirements, success metrics, risks |
| [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) | Components, layering, data flow, threading, resource-manager integration, crash safety, limits |
| [docs/PPS-COMPAT.md](docs/PPS-COMPAT.md) | Feature-by-feature compatibility matrix, deviations and open questions |
| [docs/PERSISTENCE.md](docs/PERSISTENCE.md) | Journal and snapshot formats, recovery, compaction, fsync policy |
| [docs/BRIDGES.md](docs/BRIDGES.md) | MQTT bridge and QPP mirror |
| [docs/INSPECTOR-UI.md](docs/INSPECTOR-UI.md) | Inspector transport, data model, screens, replay |
| [docs/DESIGN.md](docs/DESIGN.md) | Inspector visual design system and tokens |
| [docs/CODELAB-OUTLINE.md](docs/CODELAB-OUTLINE.md) | Outline of the migration codelab |
| [docs/BUILDING.md](docs/BUILDING.md) | Obtaining the SDP, host build, cross-build, QEMU image, troubleshooting |
| [docs/TESTING.md](docs/TESTING.md) | Unit, conformance, fuzz, power-cut, priority and soak tests |
| [docs/ROADMAP.md](docs/ROADMAP.md) | Day-by-day plan, submission checklist, descope order |
| [CONTRIBUTING.md](CONTRIBUTING.md) | Development rules |
| [SECURITY.md](SECURITY.md) | Threat model and vulnerability reporting |

## Licence

Stele is licensed under the Apache License 2.0. See [LICENSE](LICENSE) and [NOTICE](NOTICE).

The QNX SDP is not part of this repository and is never redistributed here. To build Stele for QNX you need your own copy of the SDP. The free QNX Everywhere programme provides SDP 8.0 for non-commercial use through a myQNX account and QNX Software Center; see [docs/BUILDING.md](docs/BUILDING.md).

## Legal notices

- Stele is an independent project. It is not affiliated with, sponsored by or endorsed by BlackBerry Limited or QNX Software Systems.
- "QNX" is a trademark of BlackBerry Limited. "QNX" and "PPS" are used only to describe what Stele runs on and what interface it is compatible with. Stele is described as "PPS-compatible", never as PPS.
- Stele is a clean-room implementation. It is written only from public QNX documentation. No QNX source code, binaries, headers or libraries were used to write it, and none are included in this repository.
- Results published by this project are counts from Stele's own test suite (for example, power-cut cycles survived and objects verified). The project does not publish performance evaluations or comparisons of QNX-provided software.
