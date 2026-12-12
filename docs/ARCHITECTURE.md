# Stele architecture

Status: **Designed; implemented and run on QNX 8.0 in QEMU (2026-12-07), with gaps.** The portable core is built and tested on a Linux host. The QNX layer (`src/qnx/`: resource manager, notify, `main`) is built with `qcc` and ran on a QNX 8.0 x86_64 guest: 40 target conformance tests and 9 persistence checks passed (see [evidence/target/](evidence/target/)). `?opens` and `_opens` (PPS-COMPAT C-35) are implemented as described in D-93. Statements about QNX APIs that no log in `docs/evidence/` covers stay marked "to be verified against SDP 8.0".

Related documents: [PRD.md](PRD.md) (requirements), [PPS-COMPAT.md](PPS-COMPAT.md) (behaviour), [PERSISTENCE.md](PERSISTENCE.md) (on-disk formats), [BRIDGES.md](BRIDGES.md), [INSPECTOR-UI.md](INSPECTOR-UI.md), [SECURITY.md](../SECURITY.md).

Contents

1. [Scope](#1-scope)
2. [Components](#2-components)
3. [Layering](#3-layering)
4. [Data model](#4-data-model)
5. [Write path and delta engine](#5-write-path-and-delta-engine)
6. [Read path, blocking and readiness](#6-read-path-blocking-and-readiness)
7. [Threading, locking and priority](#7-threading-locking-and-priority)
8. [Privileges and security policy](#8-privileges-and-security-policy)
9. [Crash safety and restart](#9-crash-safety-and-restart)
10. [Limits](#10-limits)
11. [Event stream](#11-event-stream)
12. [Command line and lifecycle](#12-command-line-and-lifecycle)
13. [Error codes](#13-error-codes)
14. [Open questions](#14-open-questions)

## 1. Scope

This document covers `steled` in depth and the tools (`stele-bridge`, `stele-replay`, `stele-inspect`) at the level needed to see how they connect. The target for the hackathon is QNX SDP 8.0 on QEMU x86_64. An aarch64 build check is optional (see [ROADMAP.md](ROADMAP.md)).

## 2. Components

```mermaid
flowchart LR
  subgraph Clients["Unmodified 7.1-style clients (QNX 8.0)"]
    PUB["Publisher<br/>open + write /pps/demo/hvac/status"]
    SUB["Subscriber<br/>open /pps/demo/hvac/status?wait,delta"]
    SH["Shell<br/>echo and cat"]
  end

  subgraph Steled["steled (one process)"]
    direction TB
    RM["QNX layer<br/>resmgr.c, notify.c, main.c<br/>dispatch + iofunc + thread pool"]
    CORE["Portable core<br/>attr.c, tree.c, delta.c, opts.c"]
    JR["Portable core<br/>journal.c<br/>WAL + snapshot"]
    EV["Event emitter<br/>UDP or serial, best effort"]
  end

  subgraph Tools["Stele tools on the target"]
    BR["stele-bridge"]
    RP["stele-replay"]
  end

  subgraph Host["Developer host"]
    INS["stele-inspect<br/>Python server + browser UI"]
    MQ["MQTT broker<br/>Mosquitto"]
  end

  DISK[("/var/stele<br/>snapshot + journal")]
  QPP["QPP resource manager<br/>/dev/qpp/stele (stretch)"]

  PUB -- "write() as QNX message" --> RM
  SUB -- "read() as QNX message" --> RM
  SH -- "open, read, write" --> RM
  RM --> CORE
  CORE --> JR
  JR --> DISK
  CORE --> EV
  EV -- "UDP 5599" --> INS
  BR -- "open .all?delta" --> RM
  RP -- "record .all?delta, re-inject writes" --> RM
  BR -- "MQTT 3.1.1 over TCP 1883" --> MQ
  BR -- "file writes" --> QPP
  BR -- "br and map events" --> INS
```

| Component | Process | Responsibility |
|---|---|---|
| QNX layer | `steled` | Attach `/pps`, translate resource-manager messages into core calls, hold deferred replies, readiness notification, threads, privileges, signals |
| Portable core | `steled` (library `libstelecore.a`) | Parse and serialise PPS text, object tree, merge, qualifiers, filters, delta queues, journal and snapshot, option parsing. No QNX headers |
| Event emitter | `steled` thread | Serialise events to JSON datagrams and send them without ever blocking a client |
| `stele-bridge` | own process | Subscribe to `.all?delta`, publish to MQTT, accept allowlisted inbound writes, optional QPP mirror |
| `stele-replay` | own process | Record `.all?delta` streams to `.stelerec`; re-inject them as writes |
| `stele-inspect` | host process | Receive events, keep a 50 000-event ring buffer, serve the web UI |

## 3. Layering

Stele has three layers with strict dependency rules.

| Layer | Files (planned) | May include | Must not include | Built for |
|---|---|---|---|---|
| Portable core | `src/attr.c`, `src/tree.c`, `src/delta.c`, `src/journal.c`, `src/opts.c`, `include/stele/*.h` | C11 standard library, POSIX file I/O (`open`, `write`, `fsync`, `rename`) | any QNX header (`sys/iofunc.h`, `sys/dispatch.h`, `sys/neutrino.h`, `sys/procmgr.h`) | Linux host and QNX target |
| QNX layer | `src/resmgr.c`, `src/notify.c`, `src/main.c` | portable core headers and QNX headers | nothing extra | QNX target only |
| Tools | `tools/stele-bridge/`, `tools/stele-replay/`, `tools/stele-inspect/` | the public `/pps` file API; the bridge and replay tool link `libstelecore.a` only for the PPS text parser | private `steled` internals | target (bridge, replay), host (inspect) |

The rule "no QNX headers in the core" is what makes host-side unit tests, fuzzing and the byte-offset truncation test possible on a Linux machine without the SDP. It is checked by a build step that compiles the core with a plain host compiler (`make host`).

### 3.1 Core interface (planned)

The QNX layer calls the core through a small interface. The names are planned and will be kept stable once written.

| Function | Purpose |
|---|---|
| `stele_tree_open(const char *dir, const stele_opts_t *)` | Recover the tree from `dir` (or create an empty one) |
| `stele_parse_write(const char *buf, size_t len, stele_wbatch_t *out)` | Parse a write payload into a batch of operations; no side effects |
| `stele_apply(stele_tree_t *, stele_node_t *obj, const stele_wbatch_t *, stele_ocb_core_t *writer)` | Journal and apply a batch, fan out deltas, return the list of OCBs to wake |
| `stele_render_full(const stele_node_t *obj, char *buf, size_t cap)` | Serialise an object; returns the needed size if `cap` is too small |
| `stele_render_delta(stele_ocb_core_t *, char *buf, size_t cap)` | Serialise as many complete queued delta blocks as fit |
| `stele_parse_opts(const char *suffix, stele_open_opts_t *out)` | Parse `?wait,delta,f=...` |
| `stele_filter_match(const stele_filter_t *, const stele_wbatch_t *)` | Decide whether a change passes an OCB filter |
| `stele_journal_sync(stele_tree_t *)` | Force the journal to stable storage (`fsync()` from a client, `always` mode) |
| `stele_compact(stele_tree_t *)` | Write a new snapshot and switch journals (see [PERSISTENCE.md](PERSISTENCE.md) §6) |

The core never calls `MsgReply()`. It returns "wake these OCBs" lists, and the QNX layer does the replying.

## 4. Data model

### 4.1 Tree

The tree is a set of nodes. Each node is a directory or an object.

| Field | Directory | Object |
|---|---|---|
| `name` | up to 255 bytes | up to 255 bytes; excludes `@`, `?`, `/`, newline, NUL; may not start with `.` |
| `parent` | pointer | pointer |
| `children` | hash table by name | - |
| `attrs` | - | ordered array of attributes (order is insertion order, but clients must not rely on it, as in 7.1) |
| `qual` | - | object qualifiers: `n` (non-persistent) |
| `version` | - | 64-bit counter, incremented on every change |
| `subs` | list of OCBs on this directory's `.all` | list of OCBs open on the object |
| `iattr` | `iofunc_attr_t` extension (mode, uid, gid, times) | same |
| `opens_r`, `opens_w` | - | reader and writer counts for `?opens` |

Each attribute holds `name` (up to 255 bytes), `enc` (up to 16 bytes), `value` (up to 32 KiB, no NUL or newline), `qual` (`n`, `i`) and `last_seq` (the journal sequence number of the last change, used by the inspector and by replay).

Special names: every directory has a virtual `.all`; the mount root also has `.notify`. Neither is stored in the journal.

### 4.2 Extended OCB

Each `open()` creates one open control block. Stele extends the standard `iofunc_ocb_t` by placing it first in its own structure.

| Field | Meaning |
|---|---|
| `hdr` (`iofunc_ocb_t`) | Standard fields: `ioflag` (includes `O_NONBLOCK`), `attr` pointer |
| `node` | Object or directory (for `.all`) this OCB is on |
| `kind` | `OBJ`, `ALL`, `NOTIFY`, `DIR` (readdir) |
| `mode` | `full`, `delta` or both |
| `opts` | parsed options: `wait`, `delta`, `deltadir`, `reflect`, `opens`, `nopersist`, `notify=id:value`, `backlog`, filter |
| `seen_version` | object version last returned to this OCB in full mode |
| `dq` | delta queue: ring of delta blocks with total byte count |
| `backlog` | byte limit for `dq` (default 256 KiB) |
| `state` | `Idle`, `Pending`, `Waiting`, `Purged` (see 5.3) |
| `waiter` | receive ID, requested size and client priority of a held read; `0` if none |
| `notify` | `iofunc_notify_t` array for `ionotify()` arming |
| `group` | `.notify` group this OCB reports to, plus its value string |
| `client` | pid, tid and priority from `_msg_info` at open, for the event stream |

## 5. Write path and delta engine

### 5.1 Steps of a write

1. `stele_io_write()` checks access (`iofunc_write_verify()`), reads the payload with `resmgr_msgget()` (bounded by the `write` limit, 64 KiB), and calls `stele_parse_write()`. A parse error rejects the whole write with `EINVAL` and changes nothing.
2. The tree lock is taken.
3. The batch is checked against limits (attribute count, value size, memory). A limit failure rejects the whole write.
4. If any operation is persistent, one `WRITE` record is built and appended to the journal with `write()`. If that fails, the write is rejected with the error (`ENOSPC`, `EIO`) and the tree is unchanged.
5. The batch is applied to the object, `version` is incremented, and each attribute's `last_seq` is set.
6. For every other OCB on the object, and for every `.all` OCB on its directory, the delta engine runs (5.2). Each OCB that becomes readable is added to the wake list.
7. Wake replies are rendered into per-OCB buffers while the lock is still held, and the waiters are cleared.
8. The tree lock is released.
9. `MsgReply()` is sent to each woken reader, highest client priority first. `iofunc_notify_trigger()` is called for armed `ionotify()` requests.
10. If the sync mode is `always`, the writer's thread waits until the journal is durable up to this record (leader-based group commit, see [PERSISTENCE.md](PERSISTENCE.md) §8).
11. The writer is replied to with the byte count.

```mermaid
sequenceDiagram
  autonumber
  participant P as Publisher (prio 20)
  participant T as steled pool thread
  participant C as Core (tree, delta, journal)
  participant D as /var/stele/journal
  participant S as Subscriber (prio 21, waiting)
  P->>T: write "temp_c:n:22.0" (MsgSend, thread runs at prio 20)
  T->>C: stele_parse_write
  C-->>T: batch with 1 set operation
  T->>C: stele_apply under tree lock
  C->>D: append WRITE record with CRC32
  D-->>C: write returns
  C->>C: merge into object, version plus 1
  C->>C: queue delta block for each other OCB
  C-->>T: wake list contains the subscriber OCB
  T->>S: MsgReply with "@status" and "temp_c:n:22.0"
  T-->>P: MsgReply 14 bytes
  Note over T,D: in always mode the writer reply waits for fsync
```

### 5.2 Delta engine

For each OCB on the changed object (excluding the writing OCB unless it has `?reflect`):

| OCB mode | Filter | Action |
|---|---|---|
| full only | none or matches | mark Pending (the OCB's `seen_version` is now behind) |
| full only | does not match | nothing |
| delta | matches | append a delta block: `@name` line plus the changed lines in this write, deletions as `-attr` |
| delta | does not match | nothing |
| any | - (object deleted) | queue `-@name`, mark Pending |
| any | - (object truncated) | queue `#@name`, mark Pending |

A delta block always corresponds to exactly one `write()`. Stele does not merge consecutive blocks for the same object. Whether 7.1 PPS merges them is not documented, so this is listed as an open question in [PPS-COMPAT.md](PPS-COMPAT.md#known-deviations-and-open-questions).

If appending a block would make the queue exceed the OCB's backlog, the queue is discarded and the OCB enters `Purged`. Its next read returns `|@name` followed by the full object, and the OCB returns to delta operation. A `pg` event and a `lim` event are emitted.

For `.all` OCBs, the block is the same as for an object OCB. In `?deltadir` mode, only creations and deletions are queued, as `+name` and `-name`.

For `.notify` groups, an OCB with `notify=id:value` that becomes readable queues `id:value` on the group OCB (once per readable transition, not once per change, which matches the documented "not every change is guaranteed to be indicated").

### 5.3 OCB state machine

```mermaid
stateDiagram-v2
  [*] --> Idle: open
  Idle --> Pending: change queued or object version moves
  Pending --> Idle: read returns data and nothing remains
  Pending --> Pending: read returns some blocks, more remain
  Idle --> Waiting: blocking read with nothing to return, reply held
  Waiting --> Idle: change arrives, MsgReply sent
  Waiting --> Idle: client unblocked by signal or timeout, error EINTR
  Pending --> Purged: queue exceeds backlog, queue dropped
  Purged --> Idle: read returns purge line and full object
  Purged --> Waiting: blocking read, purge line ready, replied at once
  Idle --> [*]: close
  Pending --> [*]: close
  Waiting --> [*]: client dies, unblock and close
  Purged --> [*]: close
```

The `Purged` to `Waiting` edge is transient: a blocking read on a purged OCB has data available and is replied to immediately. It is drawn because the inspector can observe the read request before the reply.

## 6. Read path, blocking and readiness

### 6.1 What a read returns

| OCB | Has something to return when | Returns |
|---|---|---|
| object, full mode | `seen_version != version`, or first read | `[qualifiers]@name` plus all attributes; sets `seen_version` |
| object, delta mode | queue not empty, or first read | first read: all attributes; later: as many complete queued blocks as fit in the buffer |
| object, full and delta | either | delta blocks first, then the full object if the version moved and no block covered it |
| `.all`, full mode | some object in the directory changed since this OCB last saw it | one changed object per read |
| `.all`, delta mode | queue not empty | queued blocks for any objects in the directory |
| `.notify`, first read | always | the group ID, under 16 characters, followed by a newline |
| `.notify`, later | group queue not empty | `id:value` lines, or `-id:value` for closed members |
| directory | - | `struct dirent` entries (readdir); `.all` and `.notify` are listed |

If the buffer is smaller than the first complete unit (one object or one block), the read fails with `EMSGSIZE` and the unit stays queued. The 7.1 documentation says such a read fails but does not name the error, so the errno is an open question.

### 6.2 Non-blocking reads

PPS opens are non-blocking by default, so that tools like `cat` and `tar` do not hang. Stele implements this by setting `O_NONBLOCK` in `ocb->hdr.ioflag` at open unless `?wait` is given. A non-blocking read with nothing new for that OCB returns 0 bytes. This rule is inferred from the documented behaviour that `tar` can archive the whole tree: `cat` and `tar` stop at a zero-length read, so a second read on the same descriptor must return 0 when nothing changed. The exact 7.1 rule is not documented and is listed as an open question.

`fcntl(fd, F_SETFL, flags & ~O_NONBLOCK)` and `ioctl(fd, FIONBIO, &zero)` switch an OCB to blocking reads. Both arrive as `devctl` messages that the default `iofunc_devctl_default()` handles by updating `ioflag` (to be verified against SDP 8.0).

### 6.3 `?wait`: deferred replies

A blocking read with nothing to return is not answered. `stele_io_read()` stores `ctp->rcvid`, the requested byte count and `ctp->info.priority` in `ocb->waiter`, sets the state to `Waiting`, and returns `_RESMGR_NOREPLY`. The pool thread goes back to `MsgReceive()` at once. The client stays REPLY-blocked in the kernel, which costs no `steled` thread and no polling.

When a change makes the OCB readable, the writer's thread renders the reply and calls `MsgReply()` (step 9 in 5.1). If the rendered unit is larger than the requested size, it calls `MsgError(rcvid, EMSGSIZE)` and keeps the unit queued.

Unblocking: the dispatch channel is created with unblock notification, so if a waiting client is hit by a signal or a timeout, the framework calls the `io_unblock` handler. `stele_io_unblock()` finds the OCB whose `waiter` matches the receive ID, clears it and replies `EINTR`. If the client process dies, the kernel unblocks and then closes the connection, which leads to `io_close_ocb`.

```mermaid
sequenceDiagram
  participant S as Subscriber
  participant K as QNX kernel
  participant T1 as steled thread A
  participant T2 as steled thread B
  participant P as Publisher
  S->>K: read(fd) on ?wait OCB
  K->>T1: _IO_READ message (T1 runs at subscriber priority)
  T1->>T1: nothing queued, store rcvid in ocb.waiter
  T1-->>K: return _RESMGR_NOREPLY, back to MsgReceive
  Note over S,K: subscriber stays REPLY-blocked, no thread is parked in steled
  P->>K: write(fd2, "fan:n:3")
  K->>T2: _IO_WRITE message
  T2->>T2: apply, delta block queued on subscriber OCB
  T2->>K: MsgReply(stored rcvid, "@status fan:n:3")
  K-->>S: read returns the block
  T2-->>P: MsgReply write count
```

Kernel trace: `qnx/trace-wait.sh` captures this sequence on the guest with `tracelogger` and decodes it with `traceprinter`. In the trace, the reader's second `_IO_READ` shows `THREPLY` (REPLY-blocked) for its pid, the `steled` thread goes straight back to `THRECEIVE`, and the reader becomes `THREADY` only at the `MSG_REPLYV` with the same receive ID, after the write. Output and a reading guide: [evidence/trace/README.md](evidence/trace/README.md).

### 6.4 `ionotify()`, `poll()` and `select()`

`poll()` and `select()` are implemented in the QNX C library on top of `ionotify()`, so Stele implements one handler, `stele_io_notify()` in `src/notify.c` (to be verified against SDP 8.0 for 8.0's libc).

- On `_IO_NOTIFY`, the handler computes whether the OCB is readable now (same test as 6.1) and calls `iofunc_notify(ctp, msg, ocb->notify, trig, NULL, NULL)` with `trig` set to `_NOTIFY_COND_INPUT` when readable. Writability is always reported true (`_NOTIFY_COND_OUTPUT`), because writes never wait for buffer space.
- When an OCB becomes readable (5.2), the QNX layer calls `iofunc_notify_trigger(ocb->notify, 1, IOFUNC_NOTIFY_INPUT)` after releasing the tree lock.
- On close, `iofunc_notify_remove()` drops any armed events.
- `_NOTIFY_ACTION_POLLARM` semantics follow the framework: an event fires once and the client re-arms, as the 7.1 documentation describes.

Readiness is per OCB, not per object. Two subscribers on the same object have independent readiness.

## 7. Threading, locking and priority

### 7.1 Threads

| Thread | Count | Priority | Work |
|---|---|---|---|
| Dispatch pool | low water 2, increment 1, high water 4, maximum 16 (`-t`) | inherits the sending client's priority for each message | all resource-manager messages |
| Persist | 1 | fixed, `-P` (default 10) | blocks in `MsgReceivePulse()`; a 10 ms periodic `CLOCK_MONOTONIC` timer (`timer_create()`, `SIGEV_PULSE`) wakes it for the `group` mode fsync (every `group:<ms>`, see §7.4), compaction and the 1 s event tick |
| Event emitter | 1 | fixed, 9 | drain the event ring to UDP or serial |
| Signal | 1 | fixed, 10 | `sigwaitinfo()` for `SIGTERM`, `SIGINT`, `SIGQUIT`, `SIGHUP` |

The pool uses `thread_pool_create()` with `dispatch_block`, `dispatch_handler` and `dispatch_context_alloc` (the standard resource-manager pattern).

### 7.2 Locks

| Lock | Type | Protects | Held during |
|---|---|---|---|
| `tree_lock` | `pthread_mutex_t`, priority inheritance | tree structure, objects, OCB queues and states, notify groups | parse result application, journal `write()`, delta fan-out, reply rendering |
| `journal_lock` | `pthread_mutex_t`, priority inheritance | journal file descriptor, durable sequence number | `fsync()` and journal switch; never taken while waiting for a client |
| `event_ring` | lock-free single-consumer ring | event queue | push is a bounded copy; when full, the event is dropped and a counter increments |

Rules: no lock is held while calling `MsgReply()`, `MsgError()` or `iofunc_notify_trigger()`; no lock is ever held across a wait for a client; the only blocking call under `tree_lock` is the journal `write()` into the filesystem.

One global tree lock is a deliberate simplification. It keeps the journal order equal to the apply order without extra machinery. Its cost is that a large write blocks other writers for the time it takes to parse-check, append and fan out at most 64 KiB, which the limits in §10 bound. Per-directory locking is a post-hackathon option.

QNX mutexes use priority inheritance by default (to be verified against SDP 8.0), and Stele also sets `PTHREAD_PRIO_INHERIT` explicitly so the intent is visible in the code.

### 7.3 How priority moves through Stele

- **Message passing.** A pool thread that receives a message runs at the priority of the client that sent it. A priority-20 publisher's write is processed at priority 20 even if a priority-8 flood publisher is sending at the same time.
- **Mutex inheritance.** If the priority-20 write must wait for `tree_lock` held by the thread serving the priority-8 flood, the holder is raised to 20 until it releases the lock. The wait is bounded by the per-write limits.
- **Wake order.** Waiters are replied to in descending client priority, using the priority recorded when the read arrived.
- **Deferred replies carry no priority.** While a subscriber is REPLY-blocked, no `steled` thread works for it. It is woken by the writer's thread at the writer's priority. A high-priority subscriber therefore gets its update as fast as the publisher that feeds it is scheduled, which is the intended real-time property: data flows at the producer's priority.
- **Pool exhaustion.** If every pool thread is busy, a new message waits in the kernel. How SDP 8.0 boosts a busy server in that case is to be verified against SDP 8.0. The flood demo uses one single-threaded flood process, so it can occupy at most one pool thread at a time.

The priority demo (`demo/flood/`, test `T-PRIO-001`) is described in [TESTING.md](TESTING.md) §7. It reports only Stele's own counters.

### 7.4 Pulse timer and group commit

The persist thread owns a private channel and a periodic timer whose event is a pulse to that channel (`SIGEV_PULSE_INIT` with `SIGEV_PULSE_PRIO_INHERIT`, so the pulse is delivered at the persist thread's priority, `-P`). Every 10 ms it takes `tree_lock` and calls `stele_journal_tick()`. In `-S group:<ms>` mode that call does one `fsync()` of the journal when records were written since the last one and at least *ms* have passed; one fsync covers every record written in the interval, from every client. The interval is therefore *ms* rounded up to the next 10 ms tick. Not grouped: `-S always`, where the writer thread itself fsyncs before the reply (leader-based group commit, [PERSISTENCE.md](PERSISTENCE.md) §8, unchanged and not timer driven), and `-S none`, which has no journal. A `group` write is acknowledged once its record is in the journal file, before the fsync. If the timer cannot be created, `steled` logs it and falls back to a 10 ms `nanosleep()` loop with the same behaviour. Test: T-GRP-001 to T-GRP-003 in `tests/conformance/dead.sh`.

### 7.5 Clients that die

No extra notification mechanism is used (no `procmgr_event_notify()`, no `_NTO_CHF_DISCONNECT` handling). When a client process dies, the kernel unblocks it from a held `?wait` read (`io_unblock`, which clears the OCB's waiter) and the process manager closes its descriptors, which reaches `io_close_ocb` once per descriptor. That handler removes the OCB from the list, drops `ionotify()` arming, closes the core OCB (which frees its delta queue and `?wait` state), leaves its `.notify` group and frees the group of a `.notify` descriptor. Checked on the guest with `kill -9` (T-DEAD-001 to T-DEAD-006, `tests/conformance/dead.sh`): the `sync` event lists every open descriptor with its state and queued bytes, and it lists none after the clients are killed. This was already the behaviour; the commit adds the test, not a code change.

## 8. Privileges and security policy

`steled` needs root-level abilities only to attach a pathname. It uses `procmgr_ability()` to keep exactly what it needs, locks the ability set, and then drops to a non-root user.

| Ability (QNX name) | Why `steled` needs it | Kept after start-up |
|---|---|---|
| `PROCMGR_AID_PATHSPACE` | `resmgr_attach()` of `/pps` | yes, non-root, locked |
| `PROCMGR_AID_PUBLIC_CHANNEL` | creating the dispatch channel if the 8.0 kernel requires it (to be verified against SDP 8.0) | yes, if required |
| `PROCMGR_AID_SETUID`, `PROCMGR_AID_SETGID` | switching to `-U uid:gid` | no, dropped after the switch |
| everything else | not needed | denied and locked |

Start-up order: parse options, open and lock `/var/stele`, recover the tree, create the dispatch channel, attach `/pps`, call `procmgr_ability()` to deny all abilities except those in the table and lock them (`PROCMGR_AOP_DENY`, `PROCMGR_AOP_LOCK`, `PROCMGR_ADN_NONROOT`), then `setgid()` and `setuid()` to the `-U` values (default `450:450`, the planned `stele` user in the image), then start the pool. The exact flag combination is to be verified against SDP 8.0.

With a security policy loaded, `steled` is instead started as the type `stele_t` defined in `qnx/secpol/stele.secpol`, already non-root, with the abilities granted by the policy. The policy file and how it is compiled with `secpolcompile` are described in [SECURITY.md](../SECURITY.md) §4. `stele-bridge` gets its own type `stele_bridge_t`, which has no abilities and may open only `/pps` and outbound TCP sockets.

Access to objects uses ordinary POSIX permissions on the `iofunc_attr_t` of each node, checked by `iofunc_open()` and `iofunc_check_access()`. `/var/stele` is owned by the `stele` user with mode `0700`.

## 9. Crash safety and restart

### 9.1 What survives what

| Event | Persistent state | Non-persistent state | Clients |
|---|---|---|---|
| Orderly stop (`SIGTERM`, `SIGINT`, `SIGQUIT`) | fully kept; a snapshot is written | gone | descriptors become invalid |
| `kill -9 steled` | every acknowledged write kept (the record was written to the journal file before the reply) | gone | descriptors become invalid; waiting readers fail |
| Power cut, `-S always` | every acknowledged write kept | gone | system reboots |
| Power cut, `-S group:50` (default) | a prefix of the acknowledged writes; at most the last 50 ms plus one fsync duration may be lost; never a partial write | gone | system reboots |
| Disk full or I/O error | no new persistent writes accepted; state in memory stays consistent | still works | persistent writes fail with `ENOSPC` or `EIO` |

The guarantees assume the filesystem honours `fsync()` and `rename()` atomicity. Stele's tests check only Stele's own invariants ([PERSISTENCE.md](PERSISTENCE.md) §9).

### 9.2 Recovery sequence

```mermaid
sequenceDiagram
  participant M as main.c
  participant J as journal.c
  participant F as /var/stele
  participant R as resmgr.c
  M->>F: open dir, lock LOCK file
  M->>J: stele_tree_open
  J->>F: read snapshot, check header CRC and body CRC
  alt snapshot valid
    J->>J: load objects and directories, generation G
  else snapshot missing
    J->>J: start empty, generation 0
  else snapshot corrupt
    J-->>M: error, refuse to start unless -R
  end
  J->>F: read journal header
  alt journal generation equals G
    J->>J: replay records in order until first bad record
    J->>F: copy bad tail to quarantine, truncate journal, fsync
  else journal generation older than G
    J->>J: ignore it, its records are in the snapshot
  end
  J->>F: replay journal.tmp if it continues the sequence
  J-->>M: tree ready, emit rc event
  M->>R: resmgr_attach /pps
  Note over M,R: clients can only see /pps after recovery finished
```

The details, including every crash point during compaction, are in [PERSISTENCE.md](PERSISTENCE.md) §5 to §7.

### 9.3 Restart and clients

The start-up script `qnx/stele-start.sh` runs `steled` in a loop: if it exits for any reason other than an orderly stop, the script logs the exit status and starts it again after 200 ms. Using the QNX `slm` launcher instead is an option to be verified against SDP 8.0.

When `steled` dies, every client descriptor on `/pps` refers to a server connection that no longer exists. Further calls fail (the exact errno is to be verified against SDP 8.0), and a client that was waiting in `read()` is unblocked with an error. Unmodified 7.1 clients that do not handle this will need restarting, exactly as with any resource manager. The Stele demo apps reopen their objects in a loop, and the codelab shows the pattern. This limitation is stated in [PPS-COMPAT.md](PPS-COMPAT.md) as deviation D-10.

## 10. Limits

All limits are set with `-L key=value[,key=value...]`. Hitting a limit returns an error to the caller and emits a `lim` event that names the key.

| Key | Default | Error when exceeded | Justification |
|---|---|---|---|
| `objects` | 4096 | `ENOSPC` on create | keeps the snapshot and start-up recovery bounded; far above the object counts of typical HMI trees |
| `depth` | 16 | `ENAMETOOLONG` on create | bounds path handling; PPS trees are shallow |
| `name` | 255 bytes | `ENAMETOOLONG` | common filesystem component limit |
| `attrs` | 256 per object | `ENOSPC` on write | bounds the size of a full read and of filter evaluation |
| `value` | 32 KiB | `EFBIG` on write | keeps a single attribute well inside one write and one read buffer |
| `write` | 64 KiB per `write()` | `EFBIG` | bounds the time a write holds `tree_lock` and the size of one journal record |
| `object` | 64 KiB serialised | `EFBIG` on write | guarantees that a full read of any object fits a 64 KiB buffer |
| `mem` | 64 MiB of object data | `ENOSPC` on write or create | bounds total memory and snapshot size; start-up work is bounded by it |
| `backlog` | 256 KiB per OCB (open option `?backlog=` up to 4096 KiB) | purge (`\|@name`), not an error | the 7.1 default for `backlog`; protects `steled` from a subscriber that never reads |
| `backlog_total` | 64 MiB across all OCBs | the largest queue is purged | stops many slow subscribers from exhausting memory together |
| `opens` | 200 per object | `ENFILE` on open | the documented 7.1 limit of 200 open descriptors per object |
| `ocbs` | 2048 in total | `ENFILE` on open | bounds OCB memory |
| `groups` | 256 `.notify` groups | `ENOSPC` on `.notify` open | bounds group tables |
| `journal` | 4 MiB or 65 536 records | compaction, not an error | bounds recovery time and disk use |

Record size follows from the limits: one journal record carries at most one 64 KiB write plus its path and headers, so the record limit is 128 KiB. Recovery rejects any length field above that as corruption.

## 11. Event stream

`steled -e udp:<host>:<port>` (or `-e serial:<device>:<baud>`) turns on a best-effort stream of JSON events: writes, creations, deletions, truncations, opens, closes, wake-ups, purges, limit hits, journal flushes, compactions, recovery results and periodic resync sweeps. The stream is off by default, because it reveals attribute values. Adding `,novalues` (for example `-e udp:10.0.2.2:5599,novalues`) replaces values with their lengths.

Events are produced under `tree_lock` into a fixed ring of 8192 entries. The emitter thread sends them. A full ring drops events and the sequence numbers show the gap, so the inspector can display "N events lost". The emitter never blocks a client.

The wire format is owned by [INSPECTOR-UI.md](INSPECTOR-UI.md) §3.

## 12. Command line and lifecycle

All options are planned.

| Option | Default | Meaning |
|---|---|---|
| `-m <path>` | `/pps` | mount point |
| `-p <dir>` | `/var/stele` | persistence directory |
| `-S <mode>` | `group:50` | `always`, `group:<ms>` (10 to 1000) or `none` (no persistence, no journal) |
| `-U <uid>:<gid>` | `450:450` | user to switch to after attaching |
| `-L <key>=<value>,...` | see §10 | limits |
| `-t <n>` | 16 | pool threads (2 to 64). The pool is fixed at this size (D-109) |
| `-d` | off | dynamic pool: start with 2 waiting threads, keep 2 to 4 waiting, grow up to `-t` (the behaviour before D-109) |
| `-k <KiB>` | 128 | stack of each pool thread, 64 to 1024, or 0 for the system default (D-109) |
| `-P <prio>` | 10 | persist thread priority |
| `-e <spec>` | off | event stream: `udp:<host>:<port>` or `serial:<device>:<baud>`, optional `,novalues` |
| `-n <label>` | host name | source label in events and the default MQTT prefix |
| `-R` | off | rescue: move unreadable persistence files to `quarantine/` and start empty instead of refusing to start |
| `-D` | off | stay in the foreground (otherwise `procmgr_daemon()`) |
| `-v` | 0 | verbosity, repeatable; messages go to `slog2` and, with `-D`, to stderr |

Typical start-up line in the QEMU image (planned):

```sh
steled -m /pps -p /var/stele -S group:50 -U 450:450 -n qemu1 -e udp:10.0.2.2:5599
```

`10.0.2.2` is the host address under QEMU user-mode networking. If the image uses a bridged network instead, the host's address on that bridge is used (to be verified against the `mkqnximage` QEMU defaults).

Lifecycle:

| Phase | Actions |
|---|---|
| Start | parse options, lock `/var/stele/LOCK` (a second `steled` on the same directory exits with an error), recover, attach, drop privileges, start threads, emit `hello` and `rc` events |
| Run | serve messages; persist thread flushes; compaction when the journal limit is reached |
| `SIGHUP` | reopen the event stream target (for example after the host address changes) |
| `SIGTERM`, `SIGINT`, `SIGQUIT` | detach `/pps` so no new opens arrive, reply `EINTR` to held reads, flush and compact, remove `LOCK`, exit 0 |
| `SIGKILL` or crash | nothing runs; recovery happens at the next start |

## 13. Error codes

| Situation | errno | Source of the choice |
|---|---|---|
| Malformed write line (bad name, missing colon, NUL in value) | `EINVAL` | Stele choice; 7.1 behaviour not documented |
| Unknown open option | `EINVAL` | Stele choice |
| Documented option that Stele does not implement (`crypt`, `server`, `flow`, `cred`, `hiwater`, `critical`) | `ENOTSUP` | Stele choice, so callers can tell "unsupported" from "wrong" |
| Read buffer smaller than the next complete unit | `EMSGSIZE` | 7.1 says the read fails; errno is a Stele choice |
| Open of a missing object without `O_CREAT` | `ENOENT` | POSIX |
| `O_CREAT \| O_EXCL` on an existing object | `EEXIST` | POSIX |
| `rmdir` of a non-empty directory | `ENOTEMPTY` | POSIX |
| Permission denied by mode bits | `EACCES` | POSIX |
| Name too long or path too deep | `ENAMETOOLONG` | POSIX |
| Value, write or object larger than its limit | `EFBIG` | Stele choice |
| Object, attribute, memory or group limit | `ENOSPC` | Stele choice |
| More than 200 opens on one object, or global OCB limit | `ENFILE` | Stele choice; 7.1 documents the limit but not the error |
| Journal cannot be written | `EIO` or the underlying errno (`ENOSPC`) | Stele choice |
| Held read interrupted | `EINTR` | POSIX |
| `rename()` and `link()` | `ENOSYS` | not planned |

## 14. Open questions

| ID | Question | Plan |
|---|---|---|
| A-1 | Does SDP 8.0 ship any `pps` binary or `libpps`? | **Answered 2026-12-07: no.** The search found no `pps` binary, no `libpps` and no `pps.h` ([evidence/day1/sdp-check.log](evidence/day1/sdp-check.log)). Only the SDP files that were installed were searched. |
| A-2 | Which abilities does SDP 8.0 require for `resmgr_attach()` and channel creation as non-root? | **Answered 2026-12-07:** `PROCMGR_AID_PATHSPACE` (attach a path name) and `PROCMGR_AID_PUBLIC_CHANNEL` (clients connect to the channel). `steled` allows these two for non-root, denies and locks the rest, then calls `setgid` and `setuid` to 450. Everything the conformance and persistence runs do works with only those two ([evidence/day2/pidin-nonroot.log](evidence/day2/pidin-nonroot.log)). Delivering a notification pulse needed no extra ability. |
| A-3 | Does 8.0's libc implement `poll()` through `ionotify()` for resource managers, as in 7.1? | **Answered 2026-12-07: yes.** `poll()` and `select()` reach the resource manager as `_IO_NOTIFY` messages and `iofunc_notify()` serves them (T-ION-003, T-ION-004 pass). A client that calls `ionotify()` itself with a pulse must call `MsgRegisterEvent(&event, fd)` first; without it `MsgDeliverEvent()` in the server fails with `EPERM` and no pulse arrives (D-61). |
| A-4 | What errno does a client see on a stale descriptor after the server dies? | **Observed 2026-12-07 with `sh`:** after `kill -9` of `steled`, `read` and `write` on an open descriptor failed with "bad file descriptor" (`EBADF`); a new `open()` of the old path failed with `ENOENT`. Observed once through the shell's error text, not with a probe that prints `errno`. |
| A-5 | How does the kernel boost a server whose pool threads are all busy? | Read the 8.0 documentation; describe only what is documented |
| A-6 | Does the `mkqnximage` QEMU image use user-mode or bridged networking? | **Answered 2026-12-07:** `mkqnximage --run` sets up a bridge and needs `brctl` and root, which this host does not have. The image itself uses a DHCP client on its virtio network card, so plain QEMU user-mode networking works: `qnx/run-qemu.sh` forwards host port 2222 to the guest's SSH port, and the guest reaches the host at 10.0.2.2 (D-60). |
