# Stele persistence

Status: **Designed; the journal and recovery are implemented and tested on a Linux host, and ran on a QNX 8.0 guest under QEMU (2026-12-07).** On the guest, an orderly stop and a `kill -9` of `steled` both left the objects intact (9 of 9 checks in `docs/evidence/target/persist-2026-12-07.tap`). No power cut was run on QNX; durability of directory entries across a power cut is untested (D-58). `fsync()` on a directory needs a plain `O_RDONLY` descriptor on qnx6.

Related: [ARCHITECTURE.md](ARCHITECTURE.md) §5 (write path) and §9 (crash safety), [PPS-COMPAT.md](PPS-COMPAT.md) C-51 to C-56.

Contents

1. [Goals and guarantees](#1-goals-and-guarantees)
2. [Files](#2-files)
3. [Journal format](#3-journal-format)
4. [Snapshot format](#4-snapshot-format)
5. [Recovery](#5-recovery)
6. [Compaction](#6-compaction)
7. [Atomic replace](#7-atomic-replace)
8. [Fsync policy](#8-fsync-policy)
9. [Invariants](#9-invariants)
10. [Crash scenarios](#10-crash-scenarios)
11. [Non-persistent data](#11-non-persistent-data)
12. [Errors](#12-errors)
13. [Events](#13-events)
14. [Open questions](#14-open-questions)

## 1. Goals and guarantees

The 7.1 PPS service keeps objects in memory and saves them on orderly shutdown, on `fsync()` or periodically. A `kill -9` or a power cut between saves loses changes. Stele instead appends every persistent change to a write-ahead journal before it replies to the writer, and periodically folds the journal into a snapshot.

| Guarantee | Condition |
|---|---|
| **G-A. Atomicity.** A `write()` is recovered completely or not at all. | always |
| **G-B. No corruption.** Every recovered object parses, fits the limits and is a state the object actually had. | always |
| **G-C. Prefix.** The recovered state equals the state after applying the first *k* acknowledged persistent changes, for some *k*. Changes are never recovered out of order or with gaps. | always |
| **G-D. Kill safety.** After `kill -9` of `steled`, *k* covers every acknowledged persistent change. | any sync mode except `none` |
| **G-E. Power safety.** After a power cut, *k* covers every acknowledged change. | `-S always` |
| **G-F. Bounded loss.** After a power cut, at most the changes acknowledged in the last group interval (default 50 ms) plus the duration of one `fsync()` are missing. | `-S group:<ms>` |

These guarantees rely on the filesystem doing what POSIX promises for `write()`, `fsync()` and `rename()`. Stele's tests check Stele's own invariants under those assumptions and make no claim about any filesystem.

## 2. Files

All files live in the persistence directory (`-p`, default `/var/stele`), owned by the `steled` user with mode `0700`.

| File | Purpose | Written by |
|---|---|---|
| `snapshot` | The complete persistent state at the end of a generation | compaction, through `snapshot.tmp` and `rename()` |
| `journal` | Records after the snapshot, same generation | appends from writers |
| `journal.tmp` | Records of the next generation while a compaction is in progress | appends from writers during compaction |
| `snapshot.tmp` | Snapshot being written | compaction |
| `meta` | Text file: `boot=<n>` and `clean=<0\|1>`, replaced atomically at start and at orderly stop | start-up and shutdown |
| `LOCK` | `fcntl()` lock held for the life of the process; contains the pid | start-up |
| `quarantine/` | Copies of journal tails or files that failed validation, named `<file>.<generation>.<offset>.<boot>` | recovery |

## 3. Journal format

All integers are little-endian. Offsets are in bytes.

### 3.1 Journal header (40 bytes, at offset 0)

| Offset | Size | Field | Value |
|---|---|---|---|
| 0 | 8 | `magic` | ASCII `STELEJNL` |
| 8 | 2 | `version` | 1 |
| 10 | 2 | `reserved` | 0 |
| 12 | 4 | `flags` | 0 (reserved) |
| 16 | 8 | `generation` | generation of this journal; equals the generation of the snapshot it extends |
| 24 | 8 | `base_seq` | sequence number of the last change contained in that snapshot; the first record here has `base_seq + 1` |
| 32 | 4 | `reserved2` | 0 |
| 36 | 4 | `header_crc` | CRC32 of bytes 0 to 35 |

### 3.2 Record layout (32 bytes plus payload)

| Offset | Size | Field | Notes |
|---|---|---|---|
| 0 | 4 | `magic` | ASCII `SREC` |
| 4 | 1 | `version` | 1 |
| 5 | 1 | `type` | see 3.3 |
| 6 | 2 | `flags` | 0 (reserved; must be 0 in version 1) |
| 8 | 4 | `payload_len` | 0 to 131 040 (so that a record is at most 128 KiB) |
| 12 | 8 | `seq` | global change sequence number, previous record plus 1 |
| 20 | 8 | `time_ns` | `CLOCK_REALTIME` in nanoseconds when the change was applied |
| 28 | `payload_len` | `payload` | type-specific, see 3.4 |
| 28 + `payload_len` | 4 | `crc` | CRC32 of bytes 0 to 27 + `payload_len` (header and payload) |

There is no padding between records. A record that ends exactly at end of file is complete.

### 3.3 Record types

| Type | Name | Meaning |
|---|---|---|
| 1 | `OBJ_CREATE` | persistent object created |
| 2 | `OBJ_DELETE` | object deleted |
| 3 | `DIR_CREATE` | directory created |
| 4 | `DIR_DELETE` | directory deleted |
| 5 | `WRITE` | one `write()`: a batch of attribute operations, applied atomically |
| 6 | `TRUNCATE` | all attributes removed (`O_TRUNC`, `ftruncate()`) |
| 7 | `OBJ_NOPERSIST` | object became non-persistent (`[n]` or `?nopersist`); it is removed from the persistent state |
| 8 | `OBJ_IMAGE` | complete persistent state of one object; used in snapshots and when `[-n]` makes an object persistent again |

The journal records the **persistent projection** of the tree: what should exist after a restart. Non-persistent attributes and objects never appear in it (§11).

### 3.4 Payloads

Common element: `path` is a `u16` length followed by that many bytes, relative to the mount point and without a leading slash (`demo/hvac/status`).

| Type | Payload |
|---|---|
| `OBJ_CREATE`, `DIR_CREATE` | `path`, `u32 mode`, `u32 uid`, `u32 gid` |
| `OBJ_DELETE`, `DIR_DELETE`, `TRUNCATE`, `OBJ_NOPERSIST` | `path` |
| `WRITE` | `path`, `u16 op_count`, then `op_count` operations |
| `OBJ_IMAGE` | `path`, `u32 mode`, `u32 uid`, `u32 gid`, `u16 attr_count`, then `attr_count` attributes |

Operation (in `WRITE`) and attribute (in `OBJ_IMAGE`):

| Field | Size | Notes |
|---|---|---|
| `op` | 1 | `WRITE` only: 1 set, 2 delete, 3 item add (`[i]`), 4 item remove (`[-i]`) |
| `name_len`, `name` | 2 + n | attribute name |
| `enc_len`, `enc` | 1 + n | encoding token, 0 to 16 bytes; 0 for delete |
| `val_len`, `val` | 4 + n | value bytes; 0 for delete |

Setting `[n]` on an existing persistent attribute is journaled as a delete operation, because the attribute will not exist after a restart. Clearing it with `[-n]` is journaled as a set.

### 3.5 CRC32

Stele uses the IEEE 802.3 CRC-32 (reflected polynomial `0xEDB88320`, initial value `0xFFFFFFFF`, final XOR `0xFFFFFFFF`), the same function as zlib's `crc32()`. Its check value for the ASCII string `123456789` is `0xCBF43926`. The portable core carries its own table-driven implementation, so it needs no library.

CRC-32 detects torn writes and accidental corruption. It is not a cryptographic integrity check, and it does not protect against someone who can write to `/var/stele` (see [SECURITY.md](../SECURITY.md)).

### 3.6 Worked example

A `write()` of `temp_c:n:22.0` to `/pps/demo/hvac/status`, change number 1204, applied at 2026-12-07 08:00:00.123456789 UTC, produces this 71-byte record (39-byte payload). The CRC was computed with zlib's `crc32()` over the first 67 bytes.

```text
00000000  53 52 45 43 01 05 00 00 27 00 00 00 b4 04 00 00  SREC....'.......
00000010  00 00 00 00 15 cd 06 78 d4 e9 ee 18 10 00 64 65  .......x......de
00000020  6d 6f 2f 68 76 61 63 2f 73 74 61 74 75 73 01 00  mo/hvac/status..
00000030  01 06 00 74 65 6d 70 5f 63 01 6e 04 00 00 00 32  ...temp_c.n....2
00000040  32 2e 30 ed 70 85 f2                             2.0.p..
```

| Bytes | Meaning |
|---|---|
| `53 52 45 43` | `SREC` |
| `01` `05` `00 00` | version 1, type 5 (`WRITE`), flags 0 |
| `27 00 00 00` | payload length 39 |
| `b4 04 00 00 00 00 00 00` | seq 1204 |
| `15 cd 06 78 d4 e9 ee 18` | time 1 796 630 400 123 456 789 ns |
| `10 00` + 16 bytes | path `demo/hvac/status` |
| `01 00` | one operation |
| `01` | set |
| `06 00` `temp_c` | name |
| `01` `n` | encoding `n` |
| `04 00 00 00` `22.0` | value |
| `ed 70 85 f2` | CRC32 `0xF28570ED` |

This example is a fixed test vector for the unit tests (`T-PER-002`).

## 4. Snapshot format

### 4.1 Header (48 bytes)

| Offset | Size | Field | Value |
|---|---|---|---|
| 0 | 8 | `magic` | ASCII `STELESNP` |
| 8 | 2 | `version` | 1 |
| 10 | 2 | `reserved` | 0 |
| 12 | 4 | `flags` | 0 |
| 16 | 8 | `generation` | generation number, at least 1 |
| 24 | 8 | `last_seq` | sequence number of the last change included |
| 32 | 4 | `object_count` | number of `OBJ_IMAGE` records |
| 36 | 4 | `dir_count` | number of `DIR_CREATE` records |
| 40 | 4 | `reserved2` | 0 |
| 44 | 4 | `header_crc` | CRC32 of bytes 0 to 43 |

### 4.2 Body

A sequence of records in the journal record layout (§3.2): first every directory as `DIR_CREATE`, parents before children, then every persistent object as `OBJ_IMAGE`. In a snapshot the `seq` field of each record is set to `last_seq` and `time_ns` is the time of that object's last change.

### 4.3 Trailer (24 bytes, at end of file)

| Offset from trailer start | Size | Field | Value |
|---|---|---|---|
| 0 | 8 | `magic` | ASCII `STELEEND` |
| 8 | 8 | `record_count` | `object_count + dir_count` |
| 16 | 4 | `body_crc` | CRC32 of all body bytes (from offset 48 to the trailer) |
| 20 | 4 | `trailer_crc` | CRC32 of trailer bytes 0 to 19 |

A snapshot is valid only if the header CRC, every record CRC, the body CRC, the trailer CRC and the counts all match. Because snapshots are only ever installed with an atomic rename (§7), an invalid `snapshot` means media corruption or outside interference, not a crash.

## 5. Recovery

Recovery runs in `stele_tree_open()` before `/pps` is attached, so no client can observe a partly recovered tree.

### 5.1 Steps

1. Take the `LOCK` file lock. If another process holds it, exit with an error.
2. Read `meta`; increment `boot`; note whether the last stop was clean.
3. Delete `snapshot.tmp` if present (an interrupted compaction never installed it).
4. Load `snapshot` if present. If it is invalid, stop with an error unless `-R` was given, in which case move it to `quarantine/` and start from an empty tree. Let *G* be its generation (0 if there is no snapshot) and *S* its `last_seq` (0 if none).
5. Open `journal`. If its header is invalid, treat it as an empty journal of generation *G* and quarantine the file. If its generation is lower than *G*, ignore it (its records are in the snapshot). If its generation equals *G* and its `base_seq` equals *S*, replay it (5.2). Any other combination is an inconsistency: stop unless `-R`.
6. If `journal.tmp` exists with a valid header, generation *G* + 1 and `base_seq` equal to the last applied sequence number, replay it too. Otherwise quarantine it.
7. If step 5 or 6 truncated a tail, used `journal.tmp`, or the last stop was not clean, run a compaction immediately (§6), so the next start begins from a clean snapshot and an empty journal.
8. Write `meta` with `clean=0`. Emit an `rc` event. Attach `/pps`.

### 5.2 Replaying a journal

Records are read sequentially from offset 40. For each record:

| Check | Failure means |
|---|---|
| at least 32 bytes remain | torn tail |
| `magic` is `SREC` and `version` is 1 | corrupt |
| `payload_len` is at most 131 040 | corrupt (a wild length must never cause a large allocation) |
| the full record is present | torn tail |
| `crc` matches | torn (if this is the last record in the file) or corrupt |
| `seq` is the previous `seq` + 1 | corrupt |
| the payload decodes and applies within the limits (for example, a `WRITE` names an existing object) | corrupt |

At the first failure at offset *X*, replay stops. Bytes from *X* to the end of the file are copied to `quarantine/journal.<G>.<X>.<boot>`, the journal is truncated to *X* with `ftruncate()`, and the journal and directory are fsynced. The `rc` event reports the number of records replayed, the number of torn or corrupt bytes, and the result: `ok`, `truncated` or `rescued`.

Stele does not scan past a bad record looking for later valid ones. In an append-only journal, a bad record followed by good ones indicates damage that recovery cannot interpret safely. Keeping the tail in quarantine means no data is destroyed silently.

```mermaid
flowchart TD
  A["Start: lock /var/stele, read meta"] --> B{"snapshot present?"}
  B -- "no" --> C["empty tree, G = 0, S = 0"]
  B -- "yes" --> D{"snapshot valid?"}
  D -- "yes" --> E["load snapshot, G and S from header"]
  D -- "no" --> F{"-R given?"}
  F -- "no" --> X["refuse to start, exit with error"]
  F -- "yes" --> F2["quarantine snapshot, empty tree"]
  C --> J{"journal generation?"}
  E --> J
  F2 --> J
  J -- "lower than G" --> K["ignore journal"]
  J -- "equals G and base equals S" --> L["replay records until first bad record"]
  J -- "other" --> F
  L --> M{"bad record found?"}
  M -- "yes" --> N["copy tail to quarantine, truncate, fsync"]
  M -- "no" --> O["journal fully applied"]
  N --> P{"journal.tmp continues the sequence?"}
  O --> P
  K --> P
  P -- "yes" --> Q["replay journal.tmp"]
  P -- "no or absent" --> R["quarantine journal.tmp if present"]
  Q --> S1{"tail truncated, journal.tmp used or unclean stop?"}
  R --> S1
  S1 -- "yes" --> T["compact now"]
  S1 -- "no" --> U["emit rc event, attach /pps"]
  T --> U
```

## 6. Compaction

Compaction turns snapshot *G* plus journal *G* into snapshot *G* + 1 plus an empty journal *G* + 1. It runs on the persist thread when the journal exceeds 4 MiB or 65 536 records, at start-up after an unclean stop (§5.1 step 7), and on orderly shutdown.

### 6.1 Protocol

1. **Freeze point.** Under `tree_lock`: serialise the persistent projection of the whole tree into a memory buffer (at most the `mem` limit, 64 MiB by default); let *L* be the last sequence number; create `journal.tmp` with a header for generation *G* + 1 and `base_seq` *L*, fsync it, and direct all later appends to it. Before switching, fsync the old journal so that every record up to *L* is durable. Release the lock. Writers continue immediately.
2. **Write.** Write the buffer to `snapshot.tmp` with a header for generation *G* + 1, `last_seq` *L*, and the trailer. `fsync(snapshot.tmp)`.
3. **Install snapshot.** `rename("snapshot.tmp", "snapshot")`, then fsync the directory.
4. **Install journal.** `rename("journal.tmp", "journal")`, then fsync the directory. The old journal is replaced by the rename.
5. **Report.** Emit a `cp` event and reset the journal counters.

Step 1 holds the tree lock only for an in-memory copy. The file writes in steps 2 to 4 happen outside the lock.

```mermaid
sequenceDiagram
  participant W as Writers
  participant PT as Persist thread
  participant FS as /var/stele
  PT->>PT: take tree_lock
  PT->>PT: serialise tree to buffer, last seq L
  PT->>FS: fsync journal (gen G)
  PT->>FS: create journal.tmp (gen G+1, base L), fsync
  PT->>PT: switch appends to journal.tmp, release tree_lock
  W->>FS: new records go to journal.tmp
  PT->>FS: write snapshot.tmp (gen G+1, last L), fsync
  PT->>FS: rename snapshot.tmp to snapshot, fsync dir
  PT->>FS: rename journal.tmp to journal, fsync dir
  PT->>PT: emit cp event
```

### 6.2 Crash points

| Crash during or after | Files on disk | Recovery result |
|---|---|---|
| step 1, before `journal.tmp` is durable | snapshot *G*, journal *G*, maybe a partial `journal.tmp` | snapshot *G* + journal *G*; partial `journal.tmp` has an invalid header and is quarantined. No acknowledged change is lost, because nothing was appended to `journal.tmp` before its header was durable |
| step 2 | snapshot *G*, journal *G* (ends at *L*), `journal.tmp` *G* + 1, partial `snapshot.tmp` | `snapshot.tmp` deleted; snapshot *G* + journal *G* + `journal.tmp` |
| between steps 3 and 4 | snapshot *G* + 1, journal *G*, `journal.tmp` *G* + 1 | journal *G* ignored (older generation); snapshot *G* + 1 + `journal.tmp` |
| after step 4 | snapshot *G* + 1, journal *G* + 1 | normal |

Every row recovers to the same logical state. This table is checked by the compaction crash-injection test `T-PC-003`, which stops the protocol after each system call on the host.

### 6.3 Compaction failure

If step 2, 3 or 4 fails (for example `ENOSPC`), `snapshot.tmp` is removed and appends continue to `journal.tmp`, which is a recoverable layout (second row of the table). Compaction is retried every 30 s. No second switch happens until a compaction has succeeded, so there is never more than one `journal.tmp`.

## 7. Atomic replace

Both `snapshot` and `meta` are only ever replaced through the same sequence: write the new content to `<name>.tmp`, `fsync()` the file, `rename()` it over `<name>`, then `fsync()` the directory so that the rename itself is durable. Whether `fsync()` on a directory descriptor is supported and sufficient on the QNX 8.0 filesystem used in the QEMU image is to be verified against SDP 8.0. If it is not supported, Stele falls back to `sync()` after the rename and documents the change.

## 8. Fsync policy

| Mode (`-S`) | When a writer is replied to | Who calls `fsync()` | Loss on power cut |
|---|---|---|---|
| `always` | after its record is durable | the first waiting writer becomes the leader and syncs for everyone queued behind it (group commit) | none |
| `group:<ms>` (default `group:50`) | after its record is written to the journal file (not yet durable) | the persist thread, woken by a 10 ms pulse timer, once at least *ms* milliseconds have passed since the last fsync and anything was written (so *ms* is rounded up to a 10 ms tick); one fsync covers all records of all clients since the previous one | at most the last interval plus one tick plus one fsync |
| `none` | after the in-memory change | nobody; there is no journal and no snapshot | everything at restart |

**Why the leader syncs in `always` mode.** A writer's pool thread runs at the client's priority. If writers waited for the persist thread (priority 10 by default), a priority-20 writer could wait behind a priority-10 thread that is preempted by unrelated priority-15 work. With leader-based group commit, the first writer to need durability calls `fsync()` itself, at its own priority, for every record written so far. Writers that arrive during that `fsync()` wait for it and then either find their record covered or lead the next round. A higher-priority writer can still wait for at most one `fsync()` already started by a lower-priority leader; this bounded wait is documented rather than hidden.

**`fsync()` from a client.** The resource-manager `_IO_SYNC` handler (`stele_io_sync()`) makes the record of the latest change durable before replying, in any mode except `none`. This keeps the 7.1 meaning of `fsync()` as "save now".

**Choosing a mode.** `group:50` is the default because it keeps writes cheap while bounding loss. Use `always` for objects that must never lose an acknowledged change, accepting that every write then waits for storage. A future per-object mode is listed in §14.

## 9. Invariants

These are the properties the tests check after every crash, truncation or injected fault.

| ID | Invariant | Checked by |
|---|---|---|
| I-1 | Every record in the journal after recovery has a valid CRC, and sequence numbers increase by exactly 1 from `base_seq + 1` | T-PER-006, T-PER-009, T-PC-001 |
| I-2 | The recovered tree equals a model tree built by applying the first *k* records of the reference write log, for some *k* | T-PC-001, T-PC-010, T-PC-020, T-PC-021 |
| I-3 | *k* is at least the number of acknowledged persistent writes (kill, `always` power cut) or at least the number durable at the last completed group fsync (`group` power cut) | T-PC-010, T-PC-020, T-PC-021 |
| I-4 | Each torture object carries `seq` and `sum` attributes written in the same `write()`; after recovery, `sum` matches `seq` for every object (atomicity) | T-PC-010, T-PC-020 |
| I-5 | No non-persistent attribute or object exists after a restart | T-QUAL-001, T-QUAL-002 |
| I-6 | Every recovered object serialises within the `object` limit and parses back to itself | T-PC-001, T-FZ-003 |
| I-7 | Generations increase by exactly 1 per compaction; there is at most one `journal.tmp` | T-PER-012, T-PC-003 |
| I-8 | Recovery never allocates more than the record limit (128 KiB) for a single record, whatever the length fields say | T-PER-010, T-FZ-003 |

## 10. Crash scenarios

| Scenario | What is on disk | What recovery does | Guarantee |
|---|---|---|---|
| `kill -9` between two writes | complete records only | replays all | G-D |
| `kill -9` inside a `write()` before the journal append | nothing for that write | that write never happened; the client got no reply (it sees a broken connection) | G-A |
| `kill -9` after the journal append, before the reply | the complete record | the write is recovered even though the client saw an error; documented as "may be applied" | G-A, G-C |
| Power cut during a journal append | a partial last record | tail truncated and quarantined | G-A, G-C |
| Power cut in `group` mode with records written but not yet fsynced | some, all or none of those records, possibly with a torn last one | prefix recovered | G-C, G-F |
| Power cut in `always` mode | every acknowledged record | all acknowledged recovered | G-E |
| Power cut during compaction | see §6.2 | same logical state | G-C |
| Disk full during append | journal truncated back to the last good end | write fails with `ENOSPC`; no partial record left | G-A |
| A random byte flipped inside the journal | a record with a bad CRC | replay stops there; tail quarantined; `rc` result `truncated` | G-B, G-C (prefix up to the damage) |
| `snapshot` damaged | snapshot fails validation | refuse to start; with `-R`, quarantine and start empty | G-B |
| Two `steled` instances on one directory | `LOCK` held | the second exits | G-B |

A client whose write was in flight at the moment of a crash cannot know whether it was applied. This is the same as for any write to a server that dies. The inspector and the test suite treat such writes as "may be applied".

## 11. Non-persistent data

| Source | Effect on the journal |
|---|---|
| `[n]name:enc:value` on a persistent object | the attribute is not journaled; if it existed persistently, a delete operation is journaled |
| `[-n]name:enc:value` | journaled as a set |
| `[n]` on the object line, or `?nopersist` at open | `OBJ_NOPERSIST` record; later writes to the object are not journaled |
| `[-n]` on the object line | `OBJ_IMAGE` record with the current persistent attributes |
| `_opens` attribute (`?opens`) | never journaled |
| `-S none` | no journal, no snapshot, no `/var/stele` writes at all |

Non-persistent writes skip the journal entirely, so they continue to work when the journal has failed (§12). That is useful for high-rate values such as `/pps/demo/flood/bulk`, which the demo writes with `[n]`.

## 12. Errors

| Error | Behaviour |
|---|---|
| Journal `write()` fails or is short | `ftruncate()` the journal back to the last good end; reply to the writer with the errno (`ENOSPC`, `EIO`); the tree is unchanged; emit `journal_error`; the next persistent write tries again |
| `ftruncate()` after a failed append also fails | enter **journal failed** state: every persistent write fails with `EIO` until restart; non-persistent writes still work; `journal_error` with `op: "truncate"`; the inspector shows a critical banner ("writes are being rejected") |
| `fsync()` fails | treated as journal failed (the durability of earlier records is unknown) |
| Compaction fails | see §6.3 |
| `quarantine/` cannot be written | recovery refuses to truncate without a copy and stops, unless `-R` |

## 13. Events

Persistence emits these events on the event stream (format in [INSPECTOR-UI.md](INSPECTOR-UI.md) §3). They feed the Persistence screen described in [DESIGN.md](DESIGN.md) §5.5.

| Kind | When | Fields |
|---|---|---|
| `j` | after each fsync (group or leader) | `rec` records made durable, `bytes`, `size` journal size, `records` journal record count, `gen`, `dseq` durable sequence number |
| `cp` | after a compaction | `gen` new generation, `snap` snapshot bytes, `objects`, `dirs`, `ms` time taken by Stele's compaction |
| `rc` | once at start-up | `boot`, `gen`, `replayed`, `torn` bytes, `result` (`ok`, `truncated`, `rescued`), `quarantine` file name or null, `clean` previous stop |
| `journal_error` | on any journal or fsync error | `errno`, `op` (`append`, `truncate`, `fsync`, `compact`), `text` |

`hello` carries the sync mode and directory, so the screen can show "sync: group (50 ms) · dir /var/stele".

## 14. Open questions

| ID | Question | Plan |
|---|---|---|
| P-1 | Does `fsync()` on a directory work on the QNX 8.0 filesystem in the QEMU image? | Day 2 test; fallback in §7 |
| P-2 | Which filesystem does the `mkqnximage` QEMU image use for writable storage, and is `/var` on it? | Day 2 check; documented in [BUILDING.md](BUILDING.md) |
| P-3 | Should the sync mode be selectable per object (for example `?sync=always`)? | Post-hackathon |
| P-4 | Should Stele offer a one-way importer from a 7.1 `/var/pps` directory? | Post-hackathon; needs a clean-room description of that format from public docs |
