# Stele inspector and replay

Status: **Built on the host** (server, all screens, Replay screen, light theme); the serial transport is not implemented, the rendering budget of section 8 is not measured, and the guest feeds the inspector over UDP (D-76); `stele-bridge -e` sends its `br` and `map` events too (D-91, T-BRG-033 on the guest). This document specifies what `stele-inspect` and `stele-replay` do: the event stream from the target, the host server, the browser data model, the behaviour of each screen, and the recording format. How the inspector looks (tokens, components, layouts, motion, accessibility) is specified in [DESIGN.md](DESIGN.md), which is the source of truth for every visual decision. This document does not repeat those values.

Related: [ARCHITECTURE.md](ARCHITECTURE.md) §11, [PERSISTENCE.md](PERSISTENCE.md) §13, [BRIDGES.md](BRIDGES.md) §8.

Contents

1. [Purpose](#1-purpose)
2. [Architecture](#2-architecture)
3. [Event stream](#3-event-stream)
4. [Host server](#4-host-server)
5. [Data model](#5-data-model)
6. [Screens and behaviours](#6-screens-and-behaviours)
7. [Recording and replay](#7-recording-and-replay)
8. [Cross-cutting behaviours](#8-cross-cutting-behaviours)
9. [Scope per day](#9-scope-per-day)
10. [Tests](#10-tests)
11. [Open questions](#11-open-questions)

## 1. Purpose

PPS state is invisible: it lives in a resource manager on the target. The inspector makes it visible on a host browser while the system runs, without touching the target. It answers questions a test engineer or HMI developer asks during a session: what is in `/pps/demo/hvac/status` right now, who is subscribed and waiting, how fast is the flood publisher writing, did the journal flush, did the bridge reconnect, and what happened in the last 30 seconds.

Design principles:

- **Read-only.** The inspector never writes to the target. Re-injection goes through `stele-replay` on the target, started by the user.
- **Best effort, honest about loss.** Events travel over UDP or serial and can be lost. Every lost event is counted and shown.
- **Nothing to install** beyond Python 3 on the host. No package manager, no build step, works offline.
- **Only Stele's own numbers.** Every number on screen comes from a Stele event. No screen compares Stele with any other system.

## 2. Architecture

```mermaid
flowchart LR
  subgraph Target["QNX 8.0 target"]
    S["steled -e udp:10.0.2.2:5599"]
    B["stele-bridge (events = udp:10.0.2.2:5599)"]
    R["stele-replay"]
  end
  subgraph Host["Developer host"]
    U["UDP listener<br/>0.0.0.0:5599"]
    RB["Ring buffer<br/>50 000 events"]
    H["HTTP server<br/>127.0.0.1:8088"]
    BR["Browser UI<br/>vanilla JS"]
  end
  S -- "JSON datagrams" --> U
  B -- "JSON datagrams" --> U
  U --> RB
  RB -- "Server-Sent Events" --> H
  H --> BR
  BR -- "export .stelerec" --> F[("recording file")]
  F -- "copy to target" --> R
  R -- "writes" --> S
```

## 3. Event stream

### 3.1 Transport

| Transport | How to enable | Framing | Notes |
|---|---|---|---|
| UDP | `steled -e udp:<host>:<port>` (and `events =` in the bridge config) | one JSON object per datagram, at most 1 200 bytes | 1 200 bytes stays under a 1 500-byte Ethernet MTU with IP and UDP headers, so datagrams are never fragmented |
| Serial | `steled -e serial:<device>:<baud>` | one JSON object per line, terminated by `\n` | for targets without networking; at 115 200 baud only about 11 KiB/s fit, so expect drops under load and prefer `,novalues` |

The stream is **off by default**. Adding `,novalues` to the spec replaces each attribute value with its length (`"vl": 4`), for sessions where values are sensitive.

### 3.2 Envelope

Every event has these fields:

| Field | Type | Meaning |
|---|---|---|
| `v` | int | stream format version, 1 |
| `src` | string | source label: `qemu1` for `steled`, `qemu1/bridge` for the bridge |
| `seq` | int | per-source event sequence number, starting at 1 at process start; gaps mean lost events |
| `t` | float | target `CLOCK_REALTIME` in seconds, millisecond precision |
| `k` | string | event kind (3.3) |

Values longer than 256 bytes are cut to 256 bytes and carry `"vt": <full length>`. A `w` event whose attributes do not fit in 1 200 bytes is split into several events with the same `cseq` and `part`/`parts` fields.

### 3.3 Kinds

Emitted by `steled`:

| `k` | When | Fields (besides the envelope) |
|---|---|---|
| `hello` | process start and on `SIGHUP` | `ver`, `pid`, `mount`, `sync` (for example `group:50`), `dir`, `boot`, `limits` (object of the §10 limits in ARCHITECTURE) |
| `obj` | resync sweep: once for every object after `hello`, then every 60 s, at most 200 per second | `p`, `ver` (object version), `a` (attributes, see `w`), `q` (object qualifiers), `np` (non-persistent) |
| `w` | a write changed an object | `p`, `cseq` (change sequence number, equal to the journal `seq` for persistent writes), `a` list of `[name, enc, value, qual]`, `d` list of deleted names, `ocb`, `pid`, `prio`, `np`, optional `part`, `parts` |
| `cr` | object or directory created | `p`, `type` (`obj` or `dir`), `ocb`, `pid` |
| `rm` | object or directory deleted | `p`, `type`, `ocb`, `pid` |
| `tr` | object truncated | `p`, `ocb`, `pid` |
| `open` | an OCB was created | `ocb`, `pid`, `tid`, `prio`, `p`, `kind` (`obj`, `all`, `notify`, `dir`), `mode` (`full`, `delta`, `full+delta`), `opts` (list, for example `["wait","delta"]`), `f` (filter text or null), `bl` (backlog limit in bytes), `grp` (notify group or null) |
| `close` | an OCB was closed | `ocb` |
| `wt` | a blocking read was held (the OCB entered Waiting) | `ocb`, `prio` |
| `wk` | waiters were woken by a change | `p`, `ocbs` (list of OCB IDs), `n` |
| `sync` | every second | `ocbs`: list of `[ocb, state, bl]` where `state` is `idle`, `pending`, `waiting` or `purged` and `bl` is the current backlog in bytes; split across datagrams if needed |
| `pg` | an OCB's delta queue was purged | `ocb`, `p`, `dropped` (bytes) |
| `lim` | a limit was hit | `key`, `p`, `ocb`, `pid`, `err` |
| `j`, `cp`, `rc`, `journal_error` | persistence | see [PERSISTENCE.md](PERSISTENCE.md) §13 |

Emitted by `stele-bridge -e` (or `events =`): `br` and `map`, see [BRIDGES.md](BRIDGES.md) §8. The bridge sends no `hello`, so the inspector sees a bridge source through its `br` events only.

The inspector names `wk` "wake" in the UI. `wt` and `wk` together drive the subscriber wake pulse in [DESIGN.md](DESIGN.md) §4.7.

### 3.4 Examples

```json
{"v":1,"src":"qemu1","seq":10441,"t":1796630400.123,"k":"w","p":"/pps/demo/hvac/status","cseq":1204,"a":[["temp_c","n","22.0",""]],"d":[],"ocb":7,"pid":4100,"prio":10,"np":false}
{"v":1,"src":"qemu1","seq":10442,"t":1796630400.123,"k":"wk","p":"/pps/demo/hvac/status","ocbs":[9],"n":1}
{"v":1,"src":"qemu1","seq":10443,"t":1796630400.141,"k":"j","rec":3,"bytes":12288,"size":1929379,"records":4412,"gen":7,"dseq":1204}
{"v":1,"src":"qemu1/bridge","seq":88,"t":1796630400.150,"k":"br","link":"mqtt","state":"connected","broker":"10.0.2.2:1883","client_id":"stele-qemu1","published":18220,"acked":18219,"inflight":1,"inbound":12,"rejected":0,"reconnects":2,"last_error":null,"backoff_s":0}
```

### 3.5 Cost on the target

Events are copied into an 8 192-entry ring inside `steled` while the tree lock is held, and a separate priority-9 thread sends them. If the ring is full, the event is dropped and `seq` still increments, so the gap is visible. A client is never delayed by the event stream beyond the bounded copy. With the stream off, no event is built at all.

## 4. Host server

### 4.1 Command line (planned)

```sh
python3 tools/stele-inspect/server.py \
  --udp 0.0.0.0:5599 \
  --http 127.0.0.1:8088 \
  --buffer 50000 \
  --label qemu-x86_64
```

| Option | Default | Meaning |
|---|---|---|
| `--udp <addr:port>` | `0.0.0.0:5599` | UDP listen address |
| `--serial <device>` and `--baud <n>` | off, 115 200 | read the stream from a serial device instead (configured with the standard `termios` module) |
| `--allow <ip>[,<ip>...]` | any | accept datagrams only from these source addresses |
| `--http <addr:port>` | `127.0.0.1:8088` | web UI address; any non-loopback address prints a warning |
| `--buffer <n>` | 50 000 | ring buffer size in events |
| `--label <text>` | `target` | label shown in the connection pill |
| `--record <file>` | off | also append every event to a `.stelerec` file |

Requirements: Python 3.10 or newer, standard library only (`socket`, `selectors`, `http.server`, `json`, `termios`). The static UI is served from `tools/stele-inspect/static/`.

### 4.2 HTTP interface

| Method and path | Purpose |
|---|---|
| `GET /` | `index.html`, with a per-process random token embedded |
| `GET /static/...` | CSS, JS, fonts |
| `GET /api/events?since=<n>` | Server-Sent Events: every buffered event with server index above `n`, then live events; a comment line every 15 s keeps the connection open |
| `GET /api/status` | listener address, receiving or not, age of the last event, lost-event count per source, buffer fill |
| `POST /api/settings` | change listen address, serial device, label or buffer size; requires the `X-Stele-Token` header from `index.html` and a same-origin `Origin` header, so a web page on another site cannot reconfigure the server |
| `GET /api/export?from=<n>&to=<n>` | download the selected range as a `.stelerec` file |

The server adds `ri` (server index) and `rt` (host receive time) to each event before buffering it. It detects sequence gaps per `src` and inserts a synthetic `gap` record (`{"k":"gap","src":"qemu1","from":10442,"to":10753}`) into the buffer, which the Stream screen shows as "312 events lost (seq 10442-10753)".

Recordings loaded on the Replay screen are read by the browser with the File API and are never uploaded to the server.

## 5. Data model

The browser rebuilds the following model from the event stream. The server keeps only the raw ring buffer.

### 5.1 Entities

| Entity | Key | Fields | Built from |
|---|---|---|---|
| Source | `src` | label, pid, mount, sync mode, dir, boot, limits, last `seq`, lost count, clock skew | `hello`, envelope, `gap` |
| Object | path | attributes (`name`, `enc`, `value`, `qual`, `last_change`, `history` of the last 60 values), object qualifiers, non-persistent flag, `last_change`, `deleted_at`, writes-per-second (10 s sliding window), version | `obj`, `w`, `cr`, `rm`, `tr` |
| Directory | path | child count | `cr`, `rm`, paths of objects |
| OCB | `src` + `ocb` | pid, tid, priority, path, kind, mode, options, filter, backlog limit, backlog bytes, state, group, wake times (last 60 s), `last_seen` | `open`, `close`, `wt`, `wk`, `sync`, `pg` |
| Journal | `src` | sync mode, size, records, generation, durable seq, last fsync time, compactions, snapshot size and generation, recovery history, error | `j`, `cp`, `rc`, `journal_error`, `hello` |
| Bridge link | `src` + `link` | state, counters, last error, backoff | `br` |
| Topic map entry | path + attr + link | topic, retain, QoS, QPP type | `map` |
| Limit hits | `key` | count, last path, last pid | `lim` |

### 5.2 Rules

- **Unknown objects.** Objects that existed before the inspector started appear when their `obj` resync event arrives (within 60 s, sooner after `hello`). Until then, an object that only appears through `w` events shows only the attributes seen so far, marked "partial" in the drawer.
- **Deleted objects.** An object with `rm` stays on the Board for 2 s with a "Deleted" state and is then removed; an open drawer freezes at the last state (DESIGN §5.2).
- **Stale objects.** Objects with no change for longer than "Stale after" (Settings, default 10 min) are shown as stale.
- **OCB states.** `wt` sets Waiting; `wk` listing the OCB sets Idle; `pg` sets Purged; `sync` overwrites the state and backlog every second. An OCB that is missing from three consecutive `sync` events without a `close` is marked "unknown (no close seen)".
- **Counts on tiles.** "subs" is the number of OCBs on the object plus `.all` OCBs on its directory; "waiting" is how many of those are Waiting; "w/s" is writes in the last 10 s divided by 10.
- **Clock.** Times shown are target times (`t`). The Settings screen shows the skew between `t` and the host receive time `rt`, so a wrong target clock is obvious.
- **Restart of `steled`.** A new `hello` with a different pid closes all OCBs of that source (they cannot survive a restart) and marks every object "awaiting resync" until its `obj` event arrives.

### 5.3 Search syntax

Free text matches path, attribute name and value (case-insensitive substring). Prefixes narrow the match and can be combined with spaces (logical AND):

| Prefix | Meaning | Example |
|---|---|---|
| `path:` | path contains | `path:hvac` |
| `attr:` | has an attribute with this name | `attr:temp_c` |
| `enc:` | has an attribute with this encoding | `enc:json` |
| `changed:<Ns` | changed within N seconds | `changed:<10s` |

The visual treatment of the search field is in [DESIGN.md](DESIGN.md) §4.2.

## 6. Screens and behaviours

Layouts, states and visuals for each screen are defined in [DESIGN.md](DESIGN.md) §5. This table states what each screen does and which events feed it.

| Screen | Route | Fed by | Key behaviours |
|---|---|---|---|
| Board | `#/board` | objects, OCB counts | masonry of object tiles; pin; filter chips by directory, recency and non-persistent; pause buffers events and applies them on resume without flashes |
| Object detail | `#/board/obj/<url-encoded path>` | one object, its OCBs, its events | PPS text exactly as `cat` would print it (using the model, in insertion order); copy as PPS text; attribute history; open descriptors; per-object event log; deep link survives reload |
| Stream | `#/stream` | ring buffer | newest first; kind chips (writes, deletes, create/delete, truncate, wait/wake, journal, bridge, limits); follow-live turns off when the user scrolls; gap rows; time-window brushing on the timeline |
| Subscribers | `#/subscribers` | OCBs | sortable table; state pills Idle, Pending, Waiting, Purged; wake sparkline per row; wake histogram for the last 60 s |
| Persistence | `#/persistence` | journal | sync mode and directory; journal size, records, generation, last fsync age, compactions, torn bytes at last start; snapshot card; recovery history; `journal_error` banner |
| Bridges | `#/bridges` | bridge links, topic map | MQTT and QPP cards with state and counters; topic map; QPP card shows "stretch · off" when the mirror is disabled |
| Replay | `#/replay` | a loaded `.stelerec` or a frozen copy of the live buffer | reconstructs the Board at the playhead; play, pause, step, speed 0.25x to 16x; export selection; shows the `stele-replay` command to re-inject on the target |
| Settings | `#/settings` | server status, local preferences | listen address, serial device, label, lost-datagram count, clock skew; theme, reduced motion, stale-after, value redaction, buffer size; preferences in `localStorage` |

"Deletes" in the Stream chips means `w` events with a non-empty `d` list.

## 7. Recording and replay

### 7.1 `.stelerec` format

A recording is a UTF-8 text file with one JSON object per line (newline-delimited JSON). The first line is a header:

```json
{"stelerec":1,"label":"qemu1","created":"2026-12-09T10:00:00Z","source":"stele-replay","t0":1796810400.000}
```

Each following line is an event with `dt` (seconds since `t0`) instead of `t`, and the fields of the matching event kind in §3.3:

```json
{"dt":0.000,"k":"cr","p":"/pps/demo/hvac/status","type":"obj"}
{"dt":0.012,"k":"w","p":"/pps/demo/hvac/status","a":[["temp_c","n","21.5",""],["mode","","auto",""]],"d":[]}
{"dt":1.250,"k":"w","p":"/pps/demo/hvac/status","a":[["temp_c","n","22.0",""]],"d":[]}
{"dt":2.004,"k":"tr","p":"/pps/demo/hvac/status"}
```

The format is plain text so recordings can be diffed, searched with `grep`, trimmed with a text editor and attached to bug reports. Recordings exported from the inspector may contain every event kind; `stele-replay` uses only `cr`, `rm`, `tr` and `w` and ignores the rest. Values cut by the event stream (`vt`) or redacted (`vl`) cannot be replayed; `stele-replay` skips those writes and reports how many it skipped. Recordings made by `stele-replay -r` on the target never have cut values.

### 7.2 `stele-replay` command line (planned)

`stele-replay` is a small C11 program that runs on the target.

| Mode | Command | What it does |
|---|---|---|
| Record | `stele-replay -r /pps/demo/.all -o hvac-demo.stelerec [-d <seconds>]` | opens `/pps/demo/.all?delta,wait` (repeat `-r` for several directories), writes every delta block as a `w`, `cr`, `rm` or `tr` line with its `dt`; stops after `-d` seconds or on `SIGINT` |
| Replay | `stele-replay [-s <speed>] [-m <mount>] [--remap <from>=<to>] [-l <loops>] [-n] hvac-demo.stelerec` | re-applies the recording: each `w` line becomes one `write()` of its attributes and `-name` deletions to the object; `cr` creates (`O_CREAT`, and any missing parent directories like `mkdir -p`, except the mount point), `rm` unlinks, `tr` truncates. `-s 1` is real time, `-s 4` is four times faster, `-s 0` is as fast as possible. `--remap /pps/demo=/pps/test` rewrites paths. `-n` prints the writes instead of performing them |
| Convert journal | `stele-replay -j /var/stele/journal -o post-mortem.stelerec` | turns the persistent changes in a journal into a recording, using each record's `time_ns`, for post-mortem analysis |

Timing: replay sleeps with `clock_nanosleep()` on `CLOCK_MONOTONIC` until `start + dt / speed` for each line, so timing errors do not accumulate. If the target cannot keep up (for example at `-s 16`), replay reports how many lines were late by more than 10 ms; these are Stele's own counters.

Exit status: 0 on success, 1 on a usage or file error (with the line number), 2 if any write failed (with the errno and line number).

### 7.3 Replay on the host

The Replay screen plays a recording only inside the browser model. It never sends anything to the target. It shows the command to run on the target, for example `stele-replay -s 1 hvac-demo.stelerec`, with a copy button.

## 8. Cross-cutting behaviours

| Behaviour | Specification |
|---|---|
| Pause | Live updates stop on screen; events keep arriving into the model's pending queue (bounded by the buffer size); resume applies them in one frame without flash animations |
| Lost events | Per-source counter in Settings; gap rows in Stream; the model is repaired by the next `obj` and `sync` events |
| Server down | The SSE connection closes; the UI shows the banner from DESIGN §4.10 and retries every 4 s with `since=<last index>`, so no buffered event is missed |
| Target restart | Handled by the `hello` rule in 5.2 |
| Redaction | "Redact values" in Settings hides values in the UI and in exports; with `,novalues` on the target, values never leave it |
| Rendering budget | The UI coalesces DOM updates to one per animation frame and keeps per-frame work under 8 ms at 2 000 events per second, measured in the browser with its own `performance.now()` counters (Stele's own software) |
| Accessibility | Keyboard map, focus and reduced-motion rules in DESIGN §7 |

## 9. Scope per day

The inspector is built on Day 3 (Dec 9), hours 6 to 12 (see [ROADMAP.md](ROADMAP.md)). If time runs short, the order of work and of cuts is:

| Order | Item | Hours | Cut if late? |
|---|---|---|---|
| 1 | Event emitter in `steled` (`hello`, `obj`, `w`, `cr`, `rm`, `tr`, `open`, `close`, `wt`, `wk`, `sync`, `j`) | Day 2 hour 8 to 10 (with `main.c`) | no |
| 2 | Server: UDP listener, ring buffer, SSE, static files | Day 3 hour 6 to 7 | no |
| 3 | Board and object drawer | Day 3 hour 7 to 8.5 | no |
| 4 | Stream with gap rows | Day 3 hour 8.5 to 9 | no |
| 5 | Persistence screen | Day 3 hour 9 to 9.5 | no (it carries the crash-safety story in the video) |
| 6 | Subscribers screen | Day 3 hour 9.5 to 10 | the histogram first, then the screen (Board counts remain) |
| 7 | `stele-replay` record and replay | Day 3 hour 10 to 11.5 | no (the tool matters more than the screen) |
| 8 | Bridges screen | Day 3 hour 11.5 to 12 | yes: bridge events still show in Stream |
| 9 | Replay screen | Day 4 if slack | yes: the CLI tool still works |
| 10 | Light theme, export, serial transport | Day 4 if slack | yes |

## 10. Tests

| ID | What | How |
|---|---|---|
| T-INS-001 | Every event kind matches its schema; no datagram exceeds 1 200 bytes | host unit test of the emitter's serialiser with generated events, plus a JSON schema check in Python |
| T-INS-002 | `,novalues` removes every value | same, with redaction on |
| T-INS-003 | Ring buffer keeps the newest 50 000 events and indices stay monotonic | Python unit test |
| T-INS-004 | SSE reconnect with `since` misses nothing | Python test that drops the connection mid-stream |
| T-INS-005 | Gap detection inserts correct `gap` records | Python test with missing sequence numbers |
| T-INS-006 | The Board reflects a scripted session exactly | a recorded `.stelerec` fed through the server; DOM checked in a headless browser |
| T-INS-007 | Stream chips and search filter correctly | same harness |
| T-INS-008 | Subscriber states follow `wt`, `wk`, `pg`, `sync` | same harness |
| T-INS-009 | Persistence screen shows the values of the last `j`, `cp`, `rc` events | same harness |
| T-INS-010 | Export produces a `.stelerec` that `stele-replay -n` accepts | round trip on the host build of the parser |
| T-RPL-001 | Recorded lines match the delta blocks read from `.all` | QEMU conformance run |
| T-RPL-002 | Replay at `-s 1` applies lines in order with late count reported | QEMU |
| T-RPL-003 | Speed factors and `-s 0` | QEMU |
| T-RPL-004 | `--remap` | QEMU |
| T-RPL-005 | `-n` dry run performs no writes | QEMU |
| T-RPL-007 | (Stele) the replay creates missing target directories, `-n` creates nothing (D-90) | host and QEMU |
| T-RPL-006 | Invalid files fail with the line number | host |

## 11. Open questions

| ID | Question | Plan |
|---|---|---|
| I-1 | Can the browser keep 50 000 events plus the model within a comfortable memory budget on a lab laptop? | Measure in the browser on Day 3; lower the default if needed |
| I-2 | Is UDP from the QEMU guest to the host reachable with the `mkqnximage` network defaults? | Day 2 check (ARCHITECTURE A-6) |
| I-3 | Should the server also accept the stream over TCP for lossless capture? | Post-hackathon |
