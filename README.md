<div align="center">

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/assets/logo-wordmark-dark.svg">
  <source media="(prefers-color-scheme: light)" srcset="docs/assets/logo-wordmark-light.svg">
  <img alt="Stele" src="docs/assets/logo-wordmark-light.svg" width="360">
</picture>

**A persistent publish/subscribe service for QNX 8.0 that speaks the `/pps` file interface, so PPS-style applications that use only `open`, `read` and `write` on `/pps` can be tried against it. So far only our own demo apps have been run.**

<!-- VIDEO_URL -->[![Watch the video](docs/assets/devpost/01-thumbnail.png)](https://youtu.be/QfmCoS4Ltx4)

<!-- VIDEO_URL -->[Watch the video](https://youtu.be/QfmCoS4Ltx4) | [Try it in your browser](https://codewithjha.github.io/stele/try/) | [Codelab](codelab/stele-pps-on-qnx8/stele-pps-on-qnx8.md)

[![CI](https://github.com/CodewithJha/stele/actions/workflows/ci.yml/badge.svg)](https://github.com/CodewithJha/stele/actions/workflows/ci.yml)
[![CodeQL](https://github.com/CodewithJha/stele/actions/workflows/codeql.yml/badge.svg)](https://github.com/CodewithJha/stele/actions/workflows/codeql.yml)
[![Pages](https://github.com/CodewithJha/stele/actions/workflows/pages.yml/badge.svg)](https://codewithjha.github.io/stele/)
[![Release](https://img.shields.io/github/v/release/CodewithJha/stele?style=flat-square&labelColor=1d2125&color=c9b38a)](https://github.com/CodewithJha/stele/releases/latest)
[![License](https://img.shields.io/badge/license-Apache--2.0-c9b38a?style=flat-square&labelColor=1d2125)](LICENSE)
[![QNX](https://img.shields.io/badge/QNX-8.0%20(QEMU%20x86__64)-c9b38a?style=flat-square&labelColor=1d2125)](docs/BUILDING.md)
[![Language](https://img.shields.io/badge/core-C11-c9b38a?style=flat-square&labelColor=1d2125)](src/)

</div>

## For judges: all links

| What | Link |
|---|---|
| Demo video | <!-- VIDEO_URL -->[https://youtu.be/QfmCoS4Ltx4](https://youtu.be/QfmCoS4Ltx4) |
| Site, in-browser demo, codelab | [Pages site](https://codewithjha.github.io/stele/) / [Try it](https://codewithjha.github.io/stele/try/) / [Codelab](https://codewithjha.github.io/stele/codelab/) |
| Codelab pull request | [qnx/codelabs#129](https://github.com/qnx/codelabs/pull/129) |
| Release | [v0.9.0](https://github.com/CodewithJha/stele/releases/tag/v0.9.0) |
| Devpost | [stele-4h0m5t](https://devpost.com/software/stele-4h0m5t) |
| Evidence | [Evidence index](docs/evidence/README.md) / [Claims recheck](docs/evidence/recheck/CLAIMS.md) |
| Conformance, 87 of 87 on QNX 8.0 | [conformance-enc-nb.tap](docs/evidence/target/conformance-enc-nb.tap) |
| 3 hour soak | [SOAK-RESULT.md](docs/evidence/soak-3h-v2/SOAK-RESULT.md) |
| Fuzzing | [fuzz/SUMMARY.md](docs/evidence/fuzz/SUMMARY.md) |
| QPP mirror | [docs/evidence/qpp/](docs/evidence/qpp/) |
| libstelepps | [docs/LIBPPS.md](docs/LIBPPS.md) / [docs/evidence/libpps/](docs/evidence/libpps/) |
| Trace | [docs/evidence/trace/](docs/evidence/trace/) |
| CI runs | [CI](https://github.com/CodewithJha/stele/actions/workflows/ci.yml) / [CodeQL](https://github.com/CodewithJha/stele/actions/workflows/codeql.yml) |
| One-command demo | [Docker and native, section "Try it in 5 minutes"](#try-it-in-5-minutes) / [demo/run-demo.sh](demo/run-demo.sh) |
| Project | [CONTRIBUTING.md](CONTRIBUTING.md) / [LICENSE](LICENSE) |

| Track | Built with | Headline result |
|---|---|---|
| Automotive & Mobility (secondary: low-level systems) | C11, QNX 8.0 resource manager framework, `secpol`, `slog2`, `mkqnximage`, QEMU | 87 of 87 conformance tests pass on a QNX 8.0 guest; state survives `kill -9`; 3 hour soak with 0.00 % guest memory spread and drift |

<p align="center">
  <img src="docs/assets/hero.svg" alt="A publisher writes /pps/hvac/zone1; steled appends the write to the journal and sends the changed attribute to waiting subscribers" width="860">
</p>

Stele is a from-scratch, open-source Persistent Publish/Subscribe service. It runs as a resource manager called `steled`, mounted at `/pps`, so applications that use the QNX 7.x PPS file interface through `open()`, `read()` and `write()` can be tried against it on QNX 8.0. So far only our own demo apps have been run. Around that core it adds a journal with crash recovery, a web inspector for developers, an MQTT bridge and a record/replay tool.

> [!NOTE]
> Stele is an independent project. It is not affiliated with BlackBerry Limited or QNX Software Systems. It was written from the public QNX 7.1 PPS documentation only. [Honest limits](#honest-limits) says what has and has not been verified.

## Results

Every figure is read from a file in the repository. All QNX runs are under QEMU software emulation: they show correctness, not timing.

| Result | Number | Evidence |
|---|---|---|
| Conformance on a QNX 8.0 guest | **87 of 87** tests pass | [conformance-enc-nb.tap](docs/evidence/target/conformance-enc-nb.tap) |
| Fuzzing, 9 libFuzzer targets, ASan and UBSan | **351,705,058** executions, 0 findings in the timed runs | [fuzz/SUMMARY.md](docs/evidence/fuzz/SUMMARY.md) |
| 3 hour soak, QNX guest | 3,034,492 acknowledged writes, 0 write errors, 0 events lost, settled memory spread **0.00 %** and drift **0.00 %** | [soak-3h-v2/SOAK-RESULT.md](docs/evidence/soak-3h-v2/SOAK-RESULT.md) |
| Mirror into a real QPP 1.1.0 (built from source on the guest) | **8 of 8** guest tests | [qpp-mirror-guest.tap](docs/evidence/qpp/qpp-mirror-guest.tap) |
| `libstelepps`, host tests | **40** library tests pass (decoder 16, encoder 15, Qt call shapes 7, round trip 2) | [host-make-test.log](docs/evidence/libpps/host-make-test.log) |
| `libstelepps`, QNX guest tests | **37 of 40** pass; the 3 failures trace to number parsing on the guest (see [Honest limits](#honest-limits)) | [guest-tests.log](docs/evidence/libpps/guest-tests.log) |
| `libstelepps`, fuzzing | **3,581,028** executions, 0 crashes | [fuzz-pps-summary.txt](docs/evidence/libpps/fuzz-pps-summary.txt) |
| `stele-scan` on three pre-8.0 PPS codebases | **34 of 34** distinct `pps_*` functions called are implemented (defined and tested on the host; not compared with the real `libpps`) | [scan/summary.md](docs/evidence/scan/summary.md) |

The full suite table, the soak write-up and the priority demo are under [Evidence and testing](#evidence-and-testing).

## Try it in your browser

- **Site:** <https://codewithjha.github.io/stele/>
- **Interactive try page:** <https://codewithjha.github.io/stele/try/> (runs in the browser, no QNX or install needed)

## Try it in 5 minutes

Host only, no QNX needed.

```sh
# Docker: builds the tools and runs the test suite
docker build -t stele-host . && docker run --rm stele-host

# Or natively: builds, runs the simulator, replay and bridge dry runs, serves the Inspector
git clone https://github.com/CodewithJha/stele.git && cd stele
demo/run-demo.sh        # open http://127.0.0.1:8088 when it says so
```

For the QNX 8.0 build and the QEMU image see [Quick start](#quick-start). To move a 7.1-style HVAC app onto QNX 8.0, kill the server and watch the state survive, follow the [codelab](codelab/stele-pps-on-qnx8/stele-pps-on-qnx8.md) (the [plain-Markdown version](codelab/stele-codelab.md) is kept).

## Contents

- [Results](#results)
- [Try it in your browser](#try-it-in-your-browser)
- [Try it in 5 minutes](#try-it-in-5-minutes)
- [QNX technologies](#why-qnx-the-qnx-technologies-stele-uses)
- [The problem](#the-problem)
- [Why not QPP?](#why-not-qpp)
- [What Stele is](#what-stele-is)
- [A minute at the shell](#a-minute-at-the-shell)
- [Architecture](#architecture)
- [Evidence and testing](#evidence-and-testing)
- [Quick start](#quick-start)
- [Codelab](#codelab-move-a-71-pps-app-to-qnx-80)
- [The Inspector](#the-inspector)
- [MQTT bridge](#mqtt-bridge)
- [Record and replay](#record-and-replay)
- [Compatibility with PPS 7.x](#compatibility-with-pps-7x)
- [Honest limits](#honest-limits)
- [Roadmap](#roadmap)
- [Contributing](#contributing)
- [License and notices](#license-and-notices)

Category: Automotive & Mobility. PPS is where infotainment, HMI, car apps and cluster settings kept their shared state on 7.x, and that is the kind of code Stele is meant for. The name: a stele is a carved stone slab that publicly records an inscription meant to last. Stele keeps published state the same way, so it is still there after a crash.

## Why QNX: the QNX technologies Stele uses

Stele is built on QNX features, not just compiled for it. What it uses, and where:

| QNX technology | What Stele does with it | File and function | Evidence |
|---|---|---|---|
| Resource manager framework (`resmgr_attach`, `iofunc_*`, `dispatch`) | `steled` attaches `/pps` and serves `open`, `read`, `write`, `close`, `stat`, `fsync` through `iofunc_*` handlers | [src/qnx/resmgr.c](src/qnx/resmgr.c), [src/qnx/main.c](src/qnx/main.c) (`main`) | [conformance-opens.tap](docs/evidence/target/conformance-opens.tap), [first-run.log](docs/evidence/day2/first-run.log) |
| Deferred reply (`_RESMGR_NOREPLY` and `MsgReply`) | A `?wait` read returns `_RESMGR_NOREPLY` and keeps the receive ID; a later write calls `MsgReply()` (or `MsgError()`). A signalled client gets `EINTR` through the unblock pulse | [src/qnx/resmgr.c](src/qnx/resmgr.c): `sr_read`, `sr_serve_waiter`, `sr_batch_flush`, `sr_unblock` | [kernel trace of a released reader](docs/evidence/trace/README.md), T-WAIT in [conformance-opens.tap](docs/evidence/target/conformance-opens.tap) |
| `ionotify()`, `poll()`, `select()` | Waiting readers can be watched with the standard notification calls | [src/qnx/notify.c](src/qnx/notify.c): `sr_io_notify`, `sr_notify_trigger` | T-ION in [conformance-opens.tap](docs/evidence/target/conformance-opens.tap) |
| Thread pool, fixed size (`thread_pool_create`) | A pool of 16 threads with equal low and high water marks and 128 KiB stacks, so memory does not move with load (`-d` selects a dynamic pool) | [src/qnx/main.c](src/qnx/main.c): `main` (`thread_pool_create`, `tpa.lo_water`, `tpa.hi_water`) | [3 hour soak](docs/evidence/soak-3h-v2/SOAK-RESULT.md) |
| Client priority and priority inheritance | The reader's priority is read from the message (`ctp->info.priority`). Worker threads use `SCHED_RR`; the tree lock is a `PTHREAD_PRIO_INHERIT` mutex. The priority demo gave a mixed result under QEMU emulation (see [Priority demo](#priority-demo-t-prio-001-mixed-result)) | [src/qnx/main.c](src/qnx/main.c) | [docs/evidence/priority/](docs/evidence/priority/) |
| Abilities (`procmgr_ability`) and non-root operation | `steled` starts as root, keeps only `PATHSPACE` and `PUBLIC_CHANNEL`, locks the set, then switches to uid 450 | [src/qnx/main.c](src/qnx/main.c): `drop_privileges` | [pidin-nonroot.log](docs/evidence/day2/pidin-nonroot.log), [step 4 of the codelab](docs/evidence/codelab/step4-steled.log) |
| Security policy (`secpol`) | A compiled policy defines `stele_t`, allows it to attach only `/pps` and its subtree, and gives `stele_bridge_t` the right to connect to it | [qnx/secpol/stele.secpol](qnx/secpol/stele.secpol) | [sec-secure.tap](docs/evidence/secpol/sec-secure.tap) (7 of 7) |
| Pulses and timers (`timer_create`, `SIGEV_PULSE`, `MsgReceivePulse`) | The persist thread receives a pulse every tick from a `CLOCK_MONOTONIC` timer that inherits its priority, and commits the group's journal records with one `fsync` | [src/qnx/main.c](src/qnx/main.c): `persist_timer_setup`, `persist_thread` | [dead-guest.tap](docs/evidence/dead-clients/dead-guest.tap) (T-GRP-001 to T-GRP-003) |
| System logging (`slog2_register`, `slog2f`) | `steled` registers a buffer set named `steled`. Messages map to error, info, debug1 and debug2 severities; `-v` and `-vv` raise the verbosity, and `-D` also copies each message to stderr | [src/qnx/main.c](src/qnx/main.c): `slog_open`, `sr_log`, `sev_for`; `-lslog2` in the [Makefile](Makefile) | [slog2info output from the guest](docs/evidence/slog2/slog2info-steled.txt) |
| `tracelogger` and `traceprinter` | A kernel trace shows a `?wait` client REPLY-blocked, then READY after the `MsgReply` | [qnx/trace-wait.sh](qnx/trace-wait.sh), [qnx/trace-wait-excerpt.py](qnx/trace-wait-excerpt.py) | [docs/evidence/trace/](docs/evidence/trace/README.md) |
| QPP (QNX Platform Publishing) | `stele-bridge` can mirror objects one way into QPP value files | [tools/stele-bridge/qpp.c](tools/stele-bridge/qpp.c): `sb_qpp_map_path`, `sb_qpp_pick_type` | [qpp-mirror-guest.tap](docs/evidence/qpp/qpp-mirror-guest.tap) (8 of 8, QPP 1.1.0) |
| `mkqnximage`, QEMU and boot customisation | Snippets put `steled` into the image and start it at boot as type `stele_t`, uid 450. A restart script brings it back after `kill -9`. Guests run under plain QEMU | [qnx/build-image.sh](qnx/build-image.sh), [qnx/stele-start.sh](qnx/stele-start.sh), [qnx/run-qemu.sh](qnx/run-qemu.sh) | [boot-check-secure.tap](docs/evidence/image/boot-check-secure.tap), [persist-2026-12-07.tap](docs/evidence/target/persist-2026-12-07.tap) |

Why this suits QNX: a blocked reader costs a stored receive ID, not a thread, and clients reach the server through the same kernel message channel as any other file, with the server holding only the abilities it needs. The limits: all runs are under QEMU software emulation, so none of this says anything about timing, and the priority demo ([T-PRIO-001](https://github.com/CodewithJha/stele/issues?q=is%3Aissue+Priority+demo+T-PRIO-001)) did not pass its criteria on emulation; it needs a run with KVM or on hardware.

## The problem

QNX 7.x shipped PPS, mounted at `/pps`. Car software uses it to share state: an HVAC controller, a media player, an instrument cluster and a telematics app all read and write small text objects in one place, and the service remembers them across restarts. Code written for it needs only the POSIX file calls.

The QNX SDP 8.0 discontinuation notice lists PPS as discontinued, with MQTT, RabbitMQ and FastDDS as the suggested alternatives.[^notice] A search of the SDP 8.0 install used for this project found no `pps` binary, no `libpps` and no `pps.h` ([log](docs/evidence/day1/sdp-check.log)). That covers one install only.

So an application that moves from 7.x to 8.0 loses its state bus. The three alternatives in the notice are network middleware with their own APIs, so every publisher and subscriber has to be rewritten. QNX has since open-sourced QPP, which is file-based, but it has a different data model (see [Why not QPP?](#why-not-qpp)), so a PPS code base still has to be reworked to use it. Stele covers the gap in two steps: point PPS-style applications at `steled` (so far only our own demo apps have been run this way), then migrate piece by piece, with the bridge mirroring the same objects to MQTT.

### Who needs this

A team that ships a product on QNX 7.x and builds on PPS: an infotainment head unit, an HMI or cluster process that stores its settings, a car app that reads vehicle state from a neighbour. Its code calls `open()` and `read()` on `/pps` in many places, and some of it may belong to suppliers who will not touch it. When that team moves the product to 8.0, the first question is whether it must first rewrite or re-platform the programs that used PPS. With Stele it can bring the product up on 8.0 first, keep the existing programs, and replace them with MQTT or QPP clients one at a time, while the bridge keeps old and new programs looking at the same state. The saved work is the rewrite that would otherwise come before the first boot on 8.0. This repository gives no market-size or cost figures, because none were measured.

## Why not QPP?

QNX open-sourced its [POSIX Publish Subscribe project (QPP)](https://github.com/qnx/qnx-posix-publish-subscribe) in June 2026 ([announcement](https://qnx.software/en/blog/2026/qnx-open-sources-the-posix-publish-subscribe-project)). QPP is also a file-based resource manager, but it solves a different problem.

- **QPP is QNX's direction for new signal work.** It serves typed value, control and metadata files, can generate them from a COVESA VSS signal catalog, and comes with a signal framework (connectors for CAN or SOME/IP, adaptors for IVI or the cluster) and playback tooling. A team starting a new design should look at it first.
- **Stele is for PPS-style code.** It keeps the PPS model: objects with `name:encoding:value` attributes, merge on write, `?wait` and `?delta` reads, `.all` and `.notify`, and a persistent store that survives `kill -9`. A program that only calls `open`, `read` and `write` on `/pps` needs no code change. Our own 7.1-style demo apps in [demo/hvac](demo/hvac) run without source changes on 8.0; no real 7.1 application has been tried (see [Honest limits](#honest-limits)). Moving that program to QPP means changing its data model, not just its paths.
- **They can run side by side.** Stele and QPP are separate mount points. A one-way mirror from `/pps` into QPP value files is built in `stele-bridge` (off by default, `[qpp] enabled = yes`) and ran against a real QPP 1.1.0 built from source on the QNX 8.0 guest ([docs/design/qpp-mirror.md](docs/design/qpp-mirror.md), [docs/BRIDGES.md](docs/BRIDGES.md) section 4, [evidence](docs/evidence/qpp/)). It was run under QEMU only, not on hardware.

The QNX 8.0 discontinuation notice (below) is why the gap exists. Nothing here says one project is better than the other.

## What Stele is

An object is a file under `/pps`. Reading it returns an `@name` header and one `name:encoding:value` line per attribute. Writing merges attributes into the object. Opening with `?wait` makes `read()` block until something changes, and `?delta` returns only what changed. `steled` serves that model on QNX 8.0 through the resource-manager framework. Every persistent change goes into a checksummed write-ahead journal before the writer gets its reply, and the journal is folded into a snapshot from time to time.

| Component | What it does | Where it lives |
|---|---|---|
| `steled` | The resource manager at `/pps`: objects, merge, `?wait`, `?delta`, `.all`, `.notify`, filters, `?opens`, persistence, limits, non-root operation | [src/qnx/](src/qnx/), core in [src/](src/) |
| Journal and snapshot | CRC32 per record, atomic snapshot replace, torn-write recovery, compaction | [src/journal.c](src/journal.c), [docs/PERSISTENCE.md](docs/PERSISTENCE.md) |
| Stele Inspector | Web dashboard for developers and reviewers (not for drivers): objects, event stream, subscribers, journal health, bridges, replay | [tools/stele-inspect/](tools/stele-inspect/) |
| `stele-bridge` | Mirrors objects to MQTT 3.1.1 with its own small client, and optionally one way into QPP value files | [tools/stele-bridge/](tools/stele-bridge/), [docs/BRIDGES.md](docs/BRIDGES.md) |
| `stele-replay` | Records a delta stream and plays it back into `/pps` with the original timing | [tools/stele-replay/](tools/stele-replay/) |
| `stele-sim` | Host simulator that drives the real core and journal with scripted HVAC, media and flood scenarios | [tools/stele-sim/](tools/stele-sim/) |
| Demo apps | 7.1-style HVAC, media and flood/gauge programs that only use `open`, `read` and `write` | [demo/](demo/) |

## A minute at the shell

Output recorded on a QNX 8.0 guest (QEMU, software emulation) from [step 6 of the codelab run](docs/evidence/codelab/step6-crash.log). The image was built by `qnx/build-image.sh`; `steled` starts at boot.

```sh
# write an attribute, then read the whole object back
echo 'setpoint_c:n:21.0' >> /pps/demo/hvac/control
cat /pps/demo/hvac/control
@control
setpoint_c:n:21.0
fan:n:1
mode::auto

# kill the server, let the start-up script restart it, read again
slay -s KILL steled; sleep 4
cat /pps/demo/hvac/control
@control
setpoint_c:n:21.0
fan:n:1
mode::auto
```

A subscriber is one more `open()`. The HVAC panel demo opens its object with `?wait,delta` and prints each change as it arrives ([step 5](docs/evidence/codelab/step5-hvac.log)):

```text
--- status change
@status
temp_c:n:23.0
setpoint_c:n:18.0
fan:n:2
mode::cool
ac:b:true
```

Attribute lines are `name:encoding:value`: `n` is a number, `b` a boolean, and an empty encoding is a string. Stele passes encodings through without interpreting them.
## Architecture

```mermaid
%%{init: {'theme':'base','themeVariables':{'primaryColor':'#262c32','primaryTextColor':'#ece7dc','primaryBorderColor':'#c9b38a','lineColor':'#c9b38a','secondaryColor':'#1d2125','tertiaryColor':'#1d2125','clusterBkg':'#1d2125','clusterBorder':'#6b5d43','edgeLabelBackground':'#1d2125','fontFamily':'monospace'}}}%%
flowchart LR
  subgraph apps["Applications (open / read / write)"]
    HVAC["HVAC controller"]
    MEDIA["media player"]
    CLUSTER["cluster app"]
  end
  subgraph steled["steled on QNX 8.0"]
    RM["resource manager<br/>/pps"]
    CORE["portable core<br/>tree, delta queues"]
    JRN[("journal")]
    SNAP[("snapshot")]
  end
  BR["stele-bridge"]
  BRK["MQTT broker"]
  INS["Stele Inspector<br/>(host, web)"]
  REC["stele-replay<br/>.stelerec files"]
  HVAC --> RM
  MEDIA --> RM
  RM --> CLUSTER
  RM --> CORE
  CORE -->|"append before reply"| JRN
  JRN -->|"compaction"| SNAP
  RM -->|".all?delta"| BR
  BR <-->|"MQTT 3.1.1"| BRK
  RM -.->|"UDP event stream"| INS
  RM -->|"record"| REC
  REC -->|"replay writes"| RM
```

Full description: [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md). The core in `src/` has no QNX dependency, which is why most of it is tested and fuzzed on a Linux host.

### Publish and subscribe with `?wait,delta`

A waiting reader is not a parked thread. `steled` keeps the receive ID of the blocked `read()` and replies when a change arrives.

```mermaid
%%{init: {'theme':'base','themeVariables':{'primaryColor':'#262c32','primaryTextColor':'#ece7dc','primaryBorderColor':'#c9b38a','lineColor':'#c9b38a','actorBkg':'#262c32','actorBorder':'#c9b38a','actorTextColor':'#ece7dc','signalColor':'#c9b38a','signalTextColor':'#ece7dc','noteBkgColor':'#3a3326','noteTextColor':'#ece7dc','noteBorderColor':'#f2a93b','activationBkgColor':'#262c32','sequenceNumberColor':'#1d2125','fontFamily':'monospace'}}}%%
sequenceDiagram
  autonumber
  participant S as Subscriber
  participant D as steled
  participant J as journal
  participant P as Publisher
  S->>D: open("/pps/hvac/zone1?wait,delta")
  S->>D: read()
  Note over S,D: nothing new, no reply yet
  P->>D: write("temp_c:n:22.0")
  D->>J: append record with CRC32
  D->>D: merge into object, queue delta
  D-->>S: reply to the waiting read: @zone1, temp_c:n:22.0
  D-->>P: reply with byte count
  S->>D: read() again, waits for the next change
```

### Crash recovery

```mermaid
%%{init: {'theme':'base','themeVariables':{'primaryColor':'#262c32','primaryTextColor':'#ece7dc','primaryBorderColor':'#c9b38a','lineColor':'#c9b38a','secondaryColor':'#1d2125','tertiaryColor':'#1d2125','fontFamily':'monospace'}}}%%
stateDiagram-v2
  direction LR
  [*] --> Running
  Running --> Dead: kill -9 or power loss
  Dead --> Starting: stele-start.sh restarts steled
  Starting --> LoadSnapshot: lock persistence dir
  LoadSnapshot --> ReplayJournal: snapshot CRC valid or absent
  LoadSnapshot --> Refuse: snapshot corrupt, unless -R
  ReplayJournal --> TrimTail: first bad record found
  ReplayJournal --> Attach: journal clean
  TrimTail --> Attach: tail copied to quarantine, journal truncated
  Attach --> Running: /pps visible only after recovery
```

The recovered state is always a prefix of the acknowledged changes: a `write()` comes back whole or not at all. The exact guarantees, and which sync mode they need, are in [docs/PERSISTENCE.md](docs/PERSISTENCE.md#1-goals-and-guarantees).

## Evidence and testing

Every result below is read from a file in the repository. Nothing here compares Stele with QNX's own software.

| Suite | Where it runs | Result | Evidence |
|---|---|---|---|
| Host unit, persistence, power-cut model, bridge, replay, simulator, inspector and scanner tests (`make test`) | Linux | 291 run, 288 pass, 0 fail, 3 skipped (2 need a QNX target, 1 needs Mosquitto) | [host-make-test.log](docs/evidence/recheck/host-make-test.log); earlier counts in [docs/evidence/phaseh/](docs/evidence/phaseh/) |
| Conformance runner (`tests/conformance/run.sh`) | QNX 8.0 guest, QEMU | 87 of 87 TAP lines pass, 0 skipped | [conformance-enc-nb.tap](docs/evidence/target/conformance-enc-nb.tap) |
| Limits (T-LIM) | guest | 10 of 10 | [lim-final.tap](docs/evidence/target/lim-final.tap) |
| Replay against a real `/pps` (T-RPL) | guest | 6 of 6 | [rpl-final.tap](docs/evidence/target/rpl-final.tap) |
| MQTT bridge, test broker written for this project | guest | 10 of 10 | [brg-final.tap](docs/evidence/bridge/brg-final.tap) |
| MQTT bridge against Mosquitto 2.0.21 | guest / host | 10 of 10 / 19 of 19 | [target](docs/evidence/bridge/brg-mosquitto-target.tap), [host](docs/evidence/bridge/brg-mosquitto-host.tap) |
| QPP mirror against a real QPP 1.1.0 (QPP-I1 to I7) | guest | 8 of 8 | [qpp-mirror-guest.tap](docs/evidence/qpp/qpp-mirror-guest.tap) |
| Image boot check, open and secure policy | guest | 6 of 6 / 7 of 7 | [nopolicy](docs/evidence/image/boot-check-nopolicy.tap), [secure](docs/evidence/image/boot-check-secure.tap) |
| Security tests with a compiled `secpol` policy | guest | 7 of 7 | [sec-secure.tap](docs/evidence/secpol/sec-secure.tap) |
| Orderly restart and `kill -9` | guest | 9 of 9 | [persist-2026-12-07.tap](docs/evidence/target/persist-2026-12-07.tap) |
| Fuzzing, 9 libFuzzer targets, ASan and UBSan | Linux | 351,705,058 executions, 1 finding in a smoke run (fixed), 0 in the timed runs | [fuzz/SUMMARY.md](docs/evidence/fuzz/SUMMARY.md) |
| 3 hour soak, fixed pool and 128 KiB stacks, guest and host | guest, Linux | guest: 3,034,492 acknowledged writes, 0 write errors, 0 events lost, settled memory spread and drift 0.00 %; host: 3,876,400 writes, 0 write errors, 0 events lost, settled spread 0.67 % and drift 0.50 % | [soak-3h-v2/SOAK-RESULT.md](docs/evidence/soak-3h-v2/SOAK-RESULT.md) |
| Earlier 3 hour soak, dynamic pool | guest, Linux | 0 write errors, 0 events lost; memory spread 21.37 % guest and 5.01 % host, explained by thread-count movement (D-109) | [soak/SOAK-RESULT.md](docs/evidence/soak/SOAK-RESULT.md) |
| Earlier 1 hour soak, guest and host (settled memory rule) | guest, Linux | guest: 981,747 acknowledged writes, 0 write errors, 0 events lost, settled memory spread 0.00 % and drift 0.00 %, live check PASS | [soak-1h/SOAK-RESULT.md](docs/evidence/soak-1h/SOAK-RESULT.md) |

The kill-and-restart torture runs on the guest are in [docs/evidence/target/](docs/evidence/target/); their counts, and how they fall short of the plan, are in [docs/STATUS-HISTORY.md](docs/notes/STATUS-HISTORY.md) and [docs/DECISIONS.md](docs/DECISIONS.md) (D-74).

### The 3 hour soak

**Latest run, with the D-109 fixed pool and 128 KiB stacks.** A driver wrote to, read from and churned objects for 10,800 s against `steled` on the QNX guest (QEMU software emulation, 2 CPUs) and, separately, against the core in-process on Linux. Totals from [SOAK-RESULT.md](docs/evidence/soak-3h-v2/SOAK-RESULT.md): the guest acknowledged 3,034,492 writes and the host 3,876,400. Both had 0 write errors, 0 read and subscriber errors and 0 events lost, recorded no anomalies and exited 0. Both passed live verification (54 objects, 299 attributes); the host also passed verification after an orderly stop and recovery. The guest `steled` kept the same process ID for the whole run.

The guest stayed at 19 threads and 13,668 KiB MAP_PRIVATE memory from start to end. All 242 settled samples were at 19 threads; their spread and first-to-last-quarter drift were both 0.00 %, and the residual slope was 0.00 KiB per hour. The second compaction was recorded at 3,360 s, with memory at 13,668 KiB before and after it: the old 64 KiB step at 7 threads did not reappear. The host's resident memory start / end / maximum was 2,136 / 2,344 / 2,404 KiB. Its settled spread was 0.67 % and drift 0.50 %; the thread-corrected residual drift was +20 KiB (0.86 %) and slope +9.73 KiB per hour. See [analysis-new-run.txt](docs/evidence/soak-3h-v2/analysis-new-run.txt).

**Earlier runs.** The first 3 hour run, with the dynamic pool, had 1,442,943 guest writes and 2,000,968 host writes, with 0 write errors and 0 events lost. Its memory check was not a pass: spread after the first hour was 21.37 % on the guest and 5.01 % on the host. The [old-run analysis](docs/evidence/soak-3h-v2/analysis-old-runs.txt) found that guest MAP_PRIVATE memory primarily followed the resource-manager thread count (266.91 KiB per thread, R^2 0.9783), with residual drift +58.5 KiB (0.55 %). The fixed-pool run above removes that thread-count movement; these three-hour results show no guest memory drift, but do not establish longer-term behaviour. The old data and charts are retained in [docs/evidence/soak/](docs/evidence/soak/SOAK-RESULT.md).

An earlier, shorter [1 hour run](docs/evidence/soak-1h/SOAK-RESULT.md) had 981,747 guest writes, 0 write errors, 0 read errors and 0 events lost. Under its settled rule, spread and drift were both 0.00 % at 12,580 KiB; its peak was 13,348 KiB at 9 threads. That shorter run cannot evaluate the three-hour run's after-the-first-hour check.

**Limits:** the latest run is 3 hours, not the full 8 hour plan, and omits the bridge and demo apps. It ran under QEMU, not on hardware. Guest memory is the process manager's MAP_PRIVATE count, not `pidin` RSS.

<p align="center"><img src="docs/assets/charts/soak1h-memory-threads-guest.svg" alt="Guest memory and thread count over 1 hour" width="860"></p>

<p align="center"><img src="docs/assets/charts/soak-acked-writes.svg" alt="Cumulative acknowledged writes over 3 hours, guest and host" width="860"></p>
<p align="center"><img src="docs/assets/charts/soak-memory-guest.svg" alt="Guest memory over 3 hours, with the spread after the first hour" width="860"></p>

<details>
<summary>More soak charts (journal size and compactions, host memory, errors)</summary>

<p align="center"><img src="docs/assets/charts/soak-memory-host.svg" alt="Host memory over 3 hours" width="860"></p>
<p align="center"><img src="docs/assets/charts/soak-journal-guest.svg" alt="Guest journal size with compactions" width="860"></p>
<p align="center"><img src="docs/assets/charts/soak-journal-host.svg" alt="Host journal size with compactions" width="860"></p>
<p align="center"><img src="docs/assets/charts/soak-clean.svg" alt="Events lost and errors, zero in both runs" width="860"></p>

The flat stretches in the write curves are in the recorded data; they have not been analysed. Regenerate every chart with `python3 tools/readme-charts.py` (standard library only).

</details>

### Priority demo (T-PRIO-001): mixed result

A priority-21 subscriber and a priority-20 publisher exchange 100 gauge updates per second for 60 s while one or two priority-8 `flood` programs write 4 096-byte values to `/pps` as fast as they can. The control run puts all programs at priority 8. A third run has no flood at all. Each was run three times, interleaved, on the QNX 8.0 guest under QEMU software emulation (TCG, no KVM, 2 guest CPUs, 8 host CPUs). The counts below are Stele's own programs only; they say nothing about other software. This first set of runs used plain TCG; a retry under `-icount` follows the table.

| Flood writers | Run | Updates sent | Received | Missed | Later than 20 ms | Longest gap (ms) |
|---|---|---|---|---|---|---|
| 1 | priorities 8 / 20 / 21 | 18 000 | 17 998 | 2 | 17 | 52.8 |
| 1 | all at 8 | 18 000 | 17 998 | 2 | 13 | 32.1 |
| 1 | no flood | 18 000 | 17 998 | 2 | 27 | 58.9 |
| 2 | priorities 8 / 20 / 21 | 18 000 | 17 949 | 51 | 87 | 68.6 |
| 2 | all at 8 | 18 000 | 17 974 | 26 | 47 | 80.0 |
| 2 | no flood | 18 000 | 17 995 | 5 | 39 | 105.7 |

Totals over three runs of 6 000 updates; "longest gap" is the largest of the three runs. The plan's pass mark (0 missed, 0 late) was **not met**, and the priorities did not make a visible difference. The run without a flood is about as irregular as the others, so most of the lateness comes from the emulated guest, not from the flood. With two flood writers the high-priority run had more missed updates than the control (51 against 26); with three runs each, that is noise until shown otherwise. The plain-TCG runs therefore do not show priority inheritance helping. The next suspect is the host scheduler under TCG; the next step is a run with KVM or on hardware. A "missed" update here is a gap in `seq`: a `?wait,delta` read that returns only the newest value after several writes counts as missed too, and the publisher's own count (all 6 000 written, 0 failed, final `seq` 6 000 in the object after every run) is the second count. Raw logs, per-update CSVs and `results.csv` are in [docs/evidence/priority/](docs/evidence/priority/); rerun with `tests/conformance/run-prio.sh`.

**Retry under `-icount` ([D-114](docs/DECISIONS.md), [evidence](docs/evidence/priority/icount/README.md)).** QEMU `-icount shift=auto` makes the guest clock follow executed instructions (virtual time). Three rounds of 2 000 updates each, a fresh guest per round, 20 s of traffic. The result is mixed. The priority run met the pass mark (0 missed, 0 late) in 2 of 3 rounds; in round 3 it had 1 missed and 1 late. The control run (all at priority 8) was worse than the priority run in all 3 rounds (3 to 5 missed). The run without a flood was the worst in every round (about 200 missed), which is unexplained and was not tested further, so it is not a clean reference. Three rounds are too few to give a rate. The numbers are in virtual time, not a real-time deadline; KVM and hardware were not run, and priority inheritance in `steled` was not isolated.

<p align="center"><img src="docs/assets/charts/priority-max-gap-flood1.svg" alt="Longest gap between gauge updates, one flood writer" width="860"></p>
<p align="center"><img src="docs/assets/charts/priority-max-gap-flood2.svg" alt="Longest gap between gauge updates, two flood writers" width="860"></p>

## Quick start

**Host (no QNX needed).** Needs a C compiler, GNU make and Python 3.10 or newer.

```sh
git clone https://github.com/CodewithJha/stele.git
cd stele
make host sim test        # builds the core and tools, runs the host test suites
```

**One-command demo.** `demo/run-demo.sh` builds the host tools, runs the simulator, a replay dry run and the bridge dry run, then serves the Inspector. Open <http://127.0.0.1:8088> when it says so.

```sh
demo/run-demo.sh
```

**Container.** A host-only `Dockerfile` builds the tools and runs `make test` ([docs/BUILDING.md](docs/BUILDING.md) section 4a).

```sh
docker build -t stele-host . && docker run --rm stele-host
```

**QNX 8.0 build.** This repository does not contain or redistribute any part of the QNX SDP. You need your own copy; QNX offers SDP 8.0 for non-commercial use through QNX Software Center ([docs/BUILDING.md](docs/BUILDING.md)).

```sh
source ~/qnx800/qnxsdp-env.sh
make qnx                  # cross-builds steled, ppsprobe and the demo apps with qcc
```

**QEMU image with `steled` built in.** The scripts are in [qnx/](qnx/README.md); the image is never committed.

```sh
qnx/build-image.sh -d build/image                         # runs make qnx, then mkqnximage
qnx/check-image.sh build/image 2222 ~/.ssh/stele_vm_key   # boots, checks steled, prints TAP
qnx/run-qemu.sh build/image 2222 &                        # keep the guest running, ssh on port 2222
```

`steled` takes the mount point and persistence directory as options. The runs in the evidence use `steled -m /pps -p /var/stele -S group:50 -U 450:450`: mount at `/pps`, journal in `/var/stele`, group-commit fsync every 50 ms, run as uid 450 after start-up. [qnx/stele-start.sh](qnx/stele-start.sh) is the start-up loop used by the image.

## Codelab: move a 7.1 PPS app to QNX 8.0

[codelab/stele-pps-on-qnx8/stele-pps-on-qnx8.md](codelab/stele-pps-on-qnx8/stele-pps-on-qnx8.md) (QNX claat format, built with `sh codelab/build.sh`; the older [stele-codelab.md](codelab/stele-codelab.md) is kept) walks through the migration step by step:

1. On a stock QNX 8.0 image, the 7.1-style HVAC apps fail at `open("/pps/...")`.
2. Build Stele and run the host tests (no QNX needed for the host steps).
3. Start `steled` as a non-root user and run the same demo apps without changing their source.
4. Kill the server with `SIGKILL`, let the start-up script restart it, and read the saved value.
5. Mirror the state to MQTT, then move one consumer off PPS with an inbound MQTT write.
6. Check your own code's `/pps` paths and options against the compatibility matrix.

The host steps were re-run on 2026-12-12 (test count in [host-make-test.log](docs/evidence/recheck/host-make-test.log)). The QNX guest steps, including the QPP step, were re-run together on fresh QNX 8.0 guests on 2026-12-12 ([logs](docs/evidence/codelab/)). The MQTT steps use a small test broker; the bridge has separately passed its tests against Mosquitto 2.0.21.

## The Inspector

The Stele Inspector is a local web page for developers and reviewers. It is not an in-car interface. `steled` can send an event stream over UDP (`-e udp:<host>:<port>`); the Inspector shows objects, the event stream with gaps counted when datagrams are lost, subscribers, journal health, bridges and replay.

```sh
python3 tools/stele-inspect/server.py --label sim1      # UDP 5599, HTTP 8088 by default
build/host/bin/stele-sim hvac --seed 7 --duration 20 --persist /tmp/sj --crash --events udp:127.0.0.1:5599
# open http://127.0.0.1:8088
```

<p align="center"><img src="docs/evidence/ui/board-guest.png" alt="Inspector board fed by a QNX 8.0 guest" width="860"></p>

The picture above was fed by a real QNX 8.0 guest over UDP. The other screenshots in [docs/evidence/ui/](docs/evidence/ui/README.md) come from the host simulator and say so in the page. A UI browser test target (`make ui-test`) exists and needs Playwright, which was not installed for this README; the screenshots were taken with headless Chrome and checked by eye. Not built: the serial transport and the rendering budget measurement ([docs/INSPECTOR-UI.md](docs/INSPECTOR-UI.md)).

<details>
<summary>More Inspector screens (simulator data)</summary>

<p align="center"><img src="docs/evidence/ui/board-drawer.png" alt="Object drawer showing PPS text and attributes" width="420"> <img src="docs/evidence/ui/persistence.png" alt="Persistence screen" width="420"></p>
<p align="center"><img src="docs/evidence/ui/stream-gap.png" alt="Event stream with a gap row" width="420"> <img src="docs/evidence/ui/replay.png" alt="Replay screen" width="420"></p>

</details>

## MQTT bridge

`stele-bridge` opens `.all?delta` on the exported directories and publishes one MQTT message per changed attribute, retained, at QoS 0 or 1. Messages written to `<prefix>/set/#` on an allowlist come back as writes into `/pps`. It uses its own MQTT 3.1.1 client (about the packets listed in [docs/BRIDGES.md](docs/BRIDGES.md)). A configuration file selects what is exported:

```ini
[bridge]
mount = /pps
label = qemu1

[export]
path = /pps/demo/hvac/**

[mqtt]
broker = 10.0.2.2:1883
qos = 1
```

Recorded output, with topics such as `stele/qemu1/state/demo/hvac/status/temp_c` and payload `21.5`: [step 7](docs/evidence/codelab/step7-mqtt.log). Not supported: TLS, MQTT 5 and QoS 2. The client can send a user name and password, but that was not tested against a broker. The QPP mirror is a second, optional output of the same bridge: set `[qpp] enabled = yes`, `mount = /dev/qpp` and `root = /dev/qpp/stele`; it runs with MQTT off too. Recorded demo: [qpp-mirror-demo.out](docs/evidence/qpp/qpp-mirror-demo.out) (`demo/qpp-mirror-demo.sh`).

## Record and replay

`stele-replay` subscribes to `.all?delta` on one or more directories, writes a `.stelerec` file, and plays it back with the original timing, optionally faster, looped, remapped to another path, or as a dry run.

```sh
stele-replay -r /pps/demo -d 30 -o drive.stelerec     # record 30 seconds of deltas
stele-replay -s 4 -l 2 drive.stelerec                  # replay at 4x, twice
stele-replay -n --remap /pps/demo=/pps/test drive.stelerec   # dry run with a path remap
stele-replay -j /var/stele/journal -o from-journal.stelerec  # convert a journal
```

On the QNX guest the replay tests T-RPL-001 to 005 and 007 pass against a real `/pps` ([rpl-final.tap](docs/evidence/target/rpl-final.tap)). The Inspector can load a recording and scrub through it.

## Compatibility with PPS 7.x

Stele implements a documented subset of the 7.1 behaviour and does not claim byte-for-byte compatibility. The feature-by-feature matrix, with a test ID per row, is [docs/PPS-COMPAT.md](docs/PPS-COMPAT.md); its [known deviations and open questions](docs/PPS-COMPAT.md#known-deviations-and-open-questions) section lists every place where Stele chose a behaviour the public documentation does not fix. Two examples: `steled` journals every persistent write before replying, so state also survives `kill -9`, which 7.1 PPS does not promise; and it stores state in `/var/stele`, so 7.1 persistence directories cannot be imported.

Not planned: `?crypt=` encryption domains, `?server` and `?flow` objects, `?cred`, `?hiwater`, and binary compatibility with the QNX `libpps` encoder/decoder library.

A [static usage scan of three historical pre-8.0 PPS codebases](docs/evidence/scan/summary.md) found the `libpps` dependency in all three Qt targets; with `libstelepps` (C-60 Partial, source-compatible only) the union is 4 supported and 5 partial features, none unsupported, and every `pps_*` function they call is implemented in `src/libpps`; the scan identifies migration work but does not show that any third-party application runs unchanged.

## Honest limits

> [!IMPORTANT]
> This is a hackathon-stage project. It runs on QNX 8.0 under QEMU. It has not run on real hardware.

All the limits in one place.

**Where it ran**

- **QEMU, not hardware.** Every QNX result is from a QEMU x86_64 guest with software emulation (TCG, no KVM). The runs show correctness, not performance. Stele publishes counts and a few timings of its own test programs (for example the millisecond gaps in the priority tables); these are counts and virtual or emulated time from Stele's own runs, and Stele makes no comparison with QNX software.
- **No real power cut.** Power-loss behaviour is checked with a host model and by killing the QEMU process on the guest. The counts were lower than planned (D-74).
- **Soak is partial.** The latest run is 3 hours, not the planned 8, without the bridge and demo apps. With the fixed pool, guest settled memory spread and drift were both 0.00 %; host spread was 0.67 % and drift 0.50 % (see [above](#the-3-hour-soak)). Guest memory is the MAP_PRIVATE count, not `pidin` RSS.
- **Fuzzing:** 30 to 60 minutes per target; the areas not fuzzed are listed in [fuzz/SUMMARY.md](docs/evidence/fuzz/SUMMARY.md).

**Compatibility**

- **Clean-room subset.** Stele implements a documented subset of 7.1 PPS, written from public documentation only. Not planned: `?crypt=` encryption domains, `?server` and `?flow` objects, `?cred`, `?hiwater`. State lives in `/var/stele`, so 7.1 persistence directories cannot be imported. See [docs/PPS-COMPAT.md](docs/PPS-COMPAT.md).
- **No ABI compatibility with `libpps`.** `libstelepps` is source-compatible only (C-60 Partial). Binaries linked against the QNX `libpps` do not run against it.
- **No comparison with a real 7.1 PPS.** `?opens`, `_opens` and `%@name.r,w` follow the public documentation, with interpretation where it is silent ([opens-notes.md](docs/evidence/pps-docs/opens-notes.md)). No real 7.1 application has been run against Stele. The scan of three historical codebases identifies migration work; it does not show that any application runs unchanged.
- **Guest `strtod` failures.** On the QNX 8.0 guest, 37 of 40 `libstelepps` tests pass. The 3 failures trace to number parsing on the guest: some 17-digit inputs come back one digit off in the last place, and `1.7976931348623157e308` (DBL_MAX) parses to infinity. We do not know whether the QNX C library or the QEMU emulation causes it ([LIBPPS.md](docs/LIBPPS.md), [guest-tests.log](docs/evidence/libpps/guest-tests.log)).
- **Not run on QNX:** `critical` publishers (C-31, a stretch feature, rejected with `ENOTSUP`); some rows of the compatibility matrix have no passing target test, and the matrix marks which.

**Features and results that fell short**

- **Priority demo (T-PRIO-001) is a mixed result.** Under plain TCG the run did not meet its pass criteria and showed no benefit from priorities. Under `-icount` the priority run met the mark in 2 of 3 rounds, the control run was worse in all 3, and the run without a flood was worst and is unexplained. It neither shows nor rules out priority inheritance; it needs KVM or hardware ([details](#priority-demo-t-prio-001-mixed-result)).
- **QPP mirror:** built and run on the QEMU guest against a real QPP 1.1.0 (8 of 8 guest tests, 9 host tests with a fake QPP). Not done: a hardware run, QPP static (catalog) mode, QPP control files, a two-way mirror, QPP's own string size limit (4000 bytes were held; larger values never reached QPP).
- **Bridge:** no TLS, no MQTT 5, no QoS 2. A user name and password can be sent but were not tested against a broker.
- **Inspector:** the serial transport is not built, and the rendering budget was not measured. The browser test target (`make ui-test`) needs Playwright, which was not installed; screenshots were taken with headless Chrome and checked by eye.
- **Security:** the `secpol` policy cannot remove the SDP's default unprivileged abilities (D-78).

Decisions and known gaps: [docs/DECISIONS.md](docs/DECISIONS.md). The earlier detailed status text is kept in [docs/STATUS-HISTORY.md](docs/notes/STATUS-HISTORY.md).

## Roadmap

Open work, in the order it would be tackled: the full 8 hour soak with the bridge and demos; a run on real hardware with a real power cut; the priority demo on KVM or hardware; comparison of `?opens` and other gaps against a real 7.1 PPS where one is available; the QPP mirror on hardware and with a QPP catalog. The dated plan is in [docs/ROADMAP.md](docs/ROADMAP.md).

## Contributing

Bug reports, conformance gaps and patches are welcome, and most of the open work needs no QNX: start with the [good first issues](https://github.com/CodewithJha/stele/labels/good%20first%20issue) or the pinned roadmap issue. [CONTRIBUTING.md](CONTRIBUTING.md) covers the build, the tests, commit style and how to add a conformance test. Please read the clean-room rule there first: no QNX source, headers or binaries go into the repository. Security reports go through [SECURITY.md](SECURITY.md). This project follows the [Code of Conduct](CODE_OF_CONDUCT.md).

Further reading: [ARCHITECTURE](docs/ARCHITECTURE.md), [PERSISTENCE](docs/PERSISTENCE.md), [BRIDGES](docs/BRIDGES.md), [INSPECTOR-UI](docs/INSPECTOR-UI.md), [TESTING](docs/TESTING.md), [BUILDING](docs/BUILDING.md), [PRD](docs/PRD.md), [codelab](codelab/README.md).

## License and notices

Stele is licensed under the Apache License 2.0 ([LICENSE](LICENSE), [NOTICE](NOTICE)). Maintainer: Priyanshu Jha.

- QNX is a trademark of BlackBerry Limited. Stele is not affiliated with, sponsored by or endorsed by BlackBerry Limited or QNX Software Systems. "QNX" and "PPS" appear only to say what Stele runs on and which interface it follows.
- Stele is a clean-room implementation, written from public documentation. No QNX source code, binaries, headers or libraries are in this repository.
- The results published here are counts from Stele's own tests. The project does not publish performance evaluations or comparisons of QNX-provided software.

[^notice]: [QNX SDP 8.0 discontinuation notice](https://qnx.com/developers/docs/relnotes8.0/com.qnx.doc.discontinuation_notice/topic/general.html): "PPS and PiPS: Discontinued, alternative: MQTT, RabbitMQ and FastDDS". The PPS model is described in the [QNX SDP 7.1 PPS Developer's Guide](https://www.qnx.com/developers/docs/7.1/com.qnx.doc.pps.developer/).
