# PPS compatibility matrix

Status: **Partly implemented; 52 rows have a passing target test.** `steled` exists and runs on QNX 8.0 in QEMU (x86_64, TCG). A row's "Verified" cell says `QNX 8.0 target test passes (2026-12-07)` only when every test ID in that row is in the 84-line run of [evidence/target/conformance-final.tap](evidence/target/conformance-final.tap) (84 lines, 84 pass, 0 fail, 0 skips) or, for the T-LIM IDs, in [evidence/target/lim-final.tap](evidence/target/lim-final.tap) (10 of 10), and passed there. That verifies Stele's behaviour against Stele's own reading of the 7.1 documentation, running on 8.0. It is **not** a comparison with a real 7.1 PPS: Stele has no access to one, so every row stays open to correction by someone with 7.1 experience. Rows C-06 and C-17 were rerun on 2026-12-12 in an 87-line run ([evidence/target/conformance-enc-nb.tap](evidence/target/conformance-enc-nb.tap), 87 pass, 0 fail, 0 skips) that adds T-OBJ-014 and T-RD-006. Rows that stay `no`: C-31 (T-OPT-010 covers only the `ENOTSUP` rejection, not `*@name`), and the persistence rows C-51 to C-56 and C-59, the library row C-60 (partial, see its row) and the access control row C-61, whose tests are host-only, run in other logs or not yet run on the target (the persistence target runs are in [TESTING.md](TESTING.md) §9).

Row C-35 and T-OPT-008 are cited to the 85-line run of [evidence/target/conformance-opens.tap](evidence/target/conformance-opens.tap) (85 pass, 0 fail, 0 skips), made after the Phase I4 alignment.

Stele is not byte-for-byte compatible with the QNX PPS service and does not claim to be. It implements a documented subset of the behaviour described in the public QNX SDP 7.1 PPS Developer's Guide (<https://www.qnx.com/developers/docs/7.1/com.qnx.doc.pps.developer/>). Stele was written from that documentation only. Where the documentation does not pin a behaviour down, Stele makes a choice, and the choice is listed under [Known deviations and open questions](#known-deviations-and-open-questions).

## How to read this matrix

| Stele status | Meaning |
|---|---|
| Supported | Designed to behave as the 7.1 documentation describes |
| Partial | Designed, with a documented difference (see the deviation column) |
| Stretch | Only if the schedule has slack; otherwise Not planned |
| Not planned | Rejected with `ENOTSUP` (options) or simply absent; out of scope for the hackathon |
| Unverified | The 7.1 documentation is unclear; Stele's choice is listed, and the row stays Unverified until someone with 7.1 experience confirms or corrects it |

Test IDs refer to [TESTING.md](TESTING.md). "Public-doc behaviour" paraphrases the 7.1 guide; it is not a quotation of QNX source or binaries.

## 1. Objects, directories and syntax

| ID | Feature | Public-doc behaviour (7.1) | Stele status | Deviation / notes | Test IDs | Verified |
|---|---|---|---|---|---|---|
| C-01 | Objects as files under a mount point | Objects are files in a directory tree, normally under `/pps`; the mount point can be changed | Supported | `-m` sets the mount point | T-OBJ-001 | QNX 8.0 target test passes (2026-12-07) |
| C-02 | Directories | Directories group objects; created and removed with normal file calls | Supported | `rmdir` only on empty directories (`ENOTEMPTY`) | T-OBJ-006, T-OBJ-007, T-OBJ-009 | QNX 8.0 target test passes (2026-12-07) |
| C-03 | Object names | Names exclude `@`, `?`, `/`, newline and NUL | Partial | Stele also rejects names that start with `.` (reserved for `.all`, `.notify`), see D-06 | T-OBJ-004, T-OBJ-012 | QNX 8.0 target test passes (2026-12-07) |
| C-04 | Attribute names | Letters, digits, `_` and `.`; must start with a letter or `_` | Supported | 255-byte limit (D-08) | T-OBJ-004 | QNX 8.0 target test passes (2026-12-07) |
| C-05 | Read format | `@name` line, then `name:encoding:value` lines, each ending in a newline | Supported | | T-OBJ-002 | QNX 8.0 target test passes (2026-12-07) |
| C-06 | Encodings | `::` (string), `:c:`, `:b:`, `:n:`, `:b64:`, `:json:`; values are not interpreted by the service | Partial | passed through unchanged and never validated: invalid JSON, invalid base64, non-numeric `:n:` values and unknown `:b:` values are stored and returned byte for byte, as the public text says PPS does not interpret the encoding or value (D-112, [quotations](evidence/enc-nb/notes.md)); only the first two colons delimit; values cannot contain NUL or a line feed, so `:json:` values must be single-line. Deviation kept: Stele limits the encoding token to 16 lowercase letters or digits (D-07), while the text lets publishers define any encoding | T-OBJ-003, T-OBJ-014, T-UNIT-014 (host) | QNX 8.0 target test passes (2026-12-12, [87-line run](evidence/target/conformance-enc-nb.tap)); T-UNIT-014 host only ([TAP](evidence/enc-nb/host-test_enc.tap)) |
| C-07 | Write merges attributes | Writing attribute lines adds or replaces those attributes; others are kept | Supported | | T-WR-001, T-WR-009 | QNX 8.0 target test passes (2026-12-07) |
| C-08 | Delete an attribute | A line `-name` removes the attribute | Supported | | T-WR-005 | QNX 8.0 target test passes (2026-12-07) |
| C-09 | Truncate | Opening with `O_TRUNC` or calling `ftruncate()` deletes all attributes; subscribers get `#@name` | Supported | shell `>` truncates and then writes, as on 7.1 | T-WR-006, T-WR-007 | QNX 8.0 target test passes (2026-12-07) |
| C-10 | Atomic writes | A single `write()` is applied atomically | Supported | a write with any invalid line is rejected as a whole with `EINVAL` (D-04) | T-WR-002, T-WR-003, T-WR-004 | QNX 8.0 target test passes (2026-12-07) |
| C-11 | Create and delete objects | `open(..., O_CREAT)` creates; `unlink()` deletes; openers get `-@name` | Supported | after `-@name`, reads on the old descriptor return 0 and writes fail with `ENOENT` (Q-09) | T-OBJ-005, T-OBJ-008, T-RD-005 | QNX 8.0 target test passes (2026-12-07) |
| C-12 | Attribute order | Not guaranteed to match write order | Supported | Stele returns insertion order, which is allowed but must not be relied on (D-15) | T-OBJ-011 | QNX 8.0 target test passes (2026-12-07) |
| C-13 | Buffer too small | A read whose buffer is too small fails rather than returning a partial result | Supported | errno is `EMSGSIZE` (D-04, Q-03); the unit stays queued | T-RD-001 | QNX 8.0 target test passes (2026-12-07) |
| C-14 | Atomic reads | Each read is atomic with respect to writers | Supported | reads render under the tree lock | T-RD-003 | QNX 8.0 target test passes (2026-12-07) |
| C-15 | File position | Offsets have no meaning | Supported | `lseek()` is accepted and ignored (D-17) | T-RD-004 | QNX 8.0 target test passes (2026-12-07) |
| C-16 | `stat()` | Not described in detail | Unverified | `st_size` is the current serialised size; times follow the last change (D-16) | T-OBJ-010 | QNX 8.0 target test passes (2026-12-07) |

## 2. Reading, blocking and subscription modes

| ID | Feature | Public-doc behaviour (7.1) | Stele status | Deviation / notes | Test IDs | Verified |
|---|---|---|---|---|---|---|
| C-17 | Non-blocking by default | A plain `open()` is non-blocking so tools like `cat` and `tar` do not hang | Partial | a non-blocking read with nothing new returns 0 bytes; the public text says `?wait` clears `O_NONBLOCK`, so a plain open keeps it; that the read returns 0 bytes (not `EAGAIN`) is inferred from the documented `tar` behaviour (D-09, Q-04). A plain read after a change by another descriptor returns the object once, then 0; the probe's 2 s timeout never fires (T-RD-006), and the same script on a `?wait` open blocks (D-112) | T-RD-002, T-RD-006, T-UNIT-015 (host) | QNX 8.0 target test passes (2026-12-12, [87-line run](evidence/target/conformance-enc-nb.tap)); T-UNIT-015 host only ([TAP](evidence/enc-nb/host-test_enc.tap)) |
| C-18 | `?wait` | Clears `O_NONBLOCK`; reads wait until the object changes or a delta appears | Supported | implemented with deferred `MsgReply()` (ARCHITECTURE §6.3) | T-WAIT-001, T-WAIT-004, T-WAIT-005 | QNX 8.0 target test passes (2026-12-07) |
| C-19 | Switch blocking mode later | `fcntl()` clearing `O_NONBLOCK`, or `ioctl(FIONBIO)` | Supported | | T-WAIT-002, T-WAIT-003 | QNX 8.0 target test passes (2026-12-07) |
| C-20 | Interrupted wait | Not described | Unverified | a signal or timeout unblocks with `EINTR` (standard resource-manager behaviour) | T-WAIT-006 | QNX 8.0 target test passes (2026-12-07) |
| C-21 | Full mode | Default; every read returns the whole object | Supported | | T-OBJ-002 | QNX 8.0 target test passes (2026-12-07) |
| C-22 | `?delta` | Reads return only changes; the first read returns all attributes | Supported | one block per write, never coalesced (D-03, Q-02) | T-DELTA-001 to T-DELTA-005 | QNX 8.0 target test passes (2026-12-07) |
| C-23 | Full and delta together | An object can be open in both modes at once | Partial | ordering of blocks and full object in one read is a Stele choice (ARCHITECTURE §6.1) | T-DELTA-008 | QNX 8.0 target test passes (2026-12-07) |
| C-24 | Deleted attributes in delta | Shown as `-name` | Supported | | T-DELTA-003 | QNX 8.0 target test passes (2026-12-07) |
| C-25 | `?reflect` | Changes made on this descriptor are reflected back to it | Supported | without `?reflect`, a descriptor does not receive its own changes (Q-05) | T-DELTA-006, T-OPT-004 | QNX 8.0 target test passes (2026-12-07) |
| C-26 | `?backlog=num_kb` and purge | Delta beyond `num_kb` (default 256 KB) is flushed and `\|@name` is delivered | Partial | after `\|@name`, Stele delivers the full object so the subscriber can resync (D-11); unit is KiB (Q-01) | T-DELTA-007, T-LIM-004, T-OPT-006 | QNX 8.0 target test passes (2026-12-07) |
| C-27 | Change notifications | `+@name` created, `-@name` deleted, `#@name` truncated, to openers of the object and of `.all` | Supported | | T-OBJ-005, T-ALL-003 | QNX 8.0 target test passes (2026-12-07) |
| C-28 | `ionotify()` | `_NOTIFY_COND_INPUT` with pulses, signals or other events; re-arm after each | Supported | readiness is per descriptor | T-ION-001, T-ION-002, T-ION-005 | QNX 8.0 target test passes (2026-12-07) |
| C-29 | `poll()` and `select()` | `POLLIN`/`POLLRDNORM` when data is available | Supported | depends on 8.0's libc mapping to `ionotify()` (to be verified against SDP 8.0) | T-ION-003, T-ION-004 | QNX 8.0 target test passes (2026-12-07) |

## 3. Special objects and options

| ID | Feature | Public-doc behaviour (7.1) | Stele status | Deviation / notes | Test IDs | Verified |
|---|---|---|---|---|---|---|
| C-30 | `.all` in full mode | One object per read | Supported | changed objects are returned in change order (D-14) | T-ALL-001 | QNX 8.0 target test passes (2026-12-07) |
| C-31 | `critical` and `*@name` | When a critical publisher closes, non-persistent attributes are deleted and `*@name` is sent | Stretch | rejected with `ENOTSUP` unless the stretch lands | T-OPT-010 | no |
| C-32 | `.all` in delta mode | A queue of every change in the directory; one read may cover several objects | Supported | only direct children of the directory | T-ALL-002, T-ALL-005 | QNX 8.0 target test passes (2026-12-07) |
| C-33 | `?deltadir` on `.all` | Object names with `+` (created) or `-` (deleted) prefixes | Supported | | T-ALL-004 | QNX 8.0 target test passes (2026-12-07) |
| C-34 | `.notify` and `?notify=id:value` | First read of `.notify` returns a group ID (under 16 characters, newline-terminated); reads then return `id:value` when a member has data; `-id:value` when a member closes; not every change is guaranteed to be indicated | Supported | one indication per readable transition | T-NTF-001 to T-NTF-005 | QNX 8.0 target test passes (2026-12-07) |
| C-35 | `?opens` | Maintains `_opens::readers,writers`; sends `%@name.r,w` on changes | Supported | EXPLICIT in the 7.1 text ([opens-notes.md](evidence/pps-docs/opens-notes.md) Q1): the attribute `_opens::rd,wr`; the line `%@objname.read_count,write_count`; counts rise on `open()` and fall on `close()`; `O_RDONLY` a reader, `O_WRONLY` a writer, `O_RDWR` both; a descriptor counts itself and a descriptor without `?opens` counts; the `?opens` opener gets `%@name.1,1` on its first read; a single `-@name` on delete. INTERPRETATION where the text is silent (D-99 items 10 to 27): only `?opens` descriptors get the lines; the opener's line is its own read result before the object; `_opens` is shown to every descriptor, last, read-only (`EPERM`, D-19), never persisted; counts do not change the version, `.all` and `.notify` ignore them; no line after the object is deleted. Implemented from the public documentation; not verified against a real QNX 7.1 PPS | T-OPT-001, T-OPT-002, T-OPT-008, T-OPT-009 (host only) | T-OPT-001, 002, 008: QNX 8.0 target test passes (2026-12-08, [conformance-opens.tap](evidence/target/conformance-opens.tap)); T-OPT-009 host only |
| C-36 | `?f=` filters | `f=attrspec{+attrspec}`; `-attr` for deletions; `<`, `<=`, `>`, `>=`, `=`, `==`, `!=` on integers, `=`, `==`, `!=` on strings; `\+` escapes a plus; full mode returns the whole object, delta mode only the listed attributes | Supported | a value that does not parse as `long long` never matches an integer comparison | T-FLT-001 to T-FLT-008 | QNX 8.0 target test passes (2026-12-07) |
| C-37 | `?nopersist` | Makes the object non-persistent; it does not exist after restart | Supported | | T-OPT-005, T-QUAL-002 | QNX 8.0 target test passes (2026-12-07) |
| C-38 | `?verbose[=level]` | Sets the service's verbosity for the object | Partial | accepted and recorded in the `open` event; has no other effect (D-12) | T-OPT-007 | QNX 8.0 target test passes (2026-12-07) |
| C-39 | Multiple options | Comma-separated, `getsubopt()` style | Supported | | T-OPT-003 | QNX 8.0 target test passes (2026-12-07) |
| C-40 | Unknown options | Not described | Unverified | rejected with `EINVAL` (D-05) | T-OPT-010 | QNX 8.0 target test passes (2026-12-07) |
| C-41 | `?server` objects (`@name.id`, `+@`/`-@` connects) | Point-to-point server objects | Not planned | `ENOTSUP` | T-OPT-010 | QNX 8.0 target test passes (2026-12-07) |
| C-42 | `?flow[=num_kb]` and `^@name` overflow | Flow-controlled server objects | Not planned | `ENOTSUP` | T-OPT-010 | QNX 8.0 target test passes (2026-12-07) |
| C-43 | `?hiwater=percent` | High-water mark for flow objects | Not planned | `ENOTSUP` | T-OPT-010 | QNX 8.0 target test passes (2026-12-07) |
| C-44 | `?cred` | Client credentials in connect notifications | Not planned | `ENOTSUP` | T-OPT-010 | QNX 8.0 target test passes (2026-12-07) |
| C-45 | `?crypt=domain` | Encryption domains for persistent storage on Power-Safe filesystems | Not planned | `ENOTSUP` | T-OPT-010 | QNX 8.0 target test passes (2026-12-07) |

## 4. Qualifiers

| ID | Feature | Public-doc behaviour (7.1) | Stele status | Deviation / notes | Test IDs | Verified |
|---|---|---|---|---|---|---|
| C-46 | `[n]` on an attribute | The attribute is non-persistent if its object is persistent; otherwise ignored | Supported | | T-QUAL-001 | QNX 8.0 target test passes (2026-12-07) |
| C-47 | `[n]` on an object | The object becomes non-persistent | Supported | | T-QUAL-002 | QNX 8.0 target test passes (2026-12-07) |
| C-48 | `[-n]` | Clears the qualifier; no prefix leaves it unchanged | Supported | clearing on an object writes its full current state to the journal | T-QUAL-003 | QNX 8.0 target test passes (2026-12-07) |
| C-49 | Qualifiers on read | A qualifier list is shown only for qualifiers that are set, before the special character and the name | Supported | | T-QUAL-004 | QNX 8.0 target test passes (2026-12-07) |
| C-50 | `[i]` item sets | `[i]name::item,` adds an item to a set, `[-i]name::item,` removes it; duplicates ignored; one item per write | Partial | the separator is the last character of the written value (Q-08); null items allowed | T-QUAL-005 to T-QUAL-008 | QNX 8.0 target test passes (2026-12-07) |

## 5. Persistence

| ID | Feature | Public-doc behaviour (7.1) | Stele status | Deviation / notes | Test IDs | Verified |
|---|---|---|---|---|---|---|
| C-51 | Persistent by default | Objects and attributes persist across restarts unless marked non-persistent | Supported | | T-PER-001 | no |
| C-52 | When state is saved | On orderly shutdown (`SIGTERM`, `SIGINT`, `SIGQUIT`), on `fsync()`, or periodically with `-t`; not on `SIGKILL` or crashes | Partial | Stele journals every persistent write before replying, so state also survives `kill -9` and power loss within the fsync policy (D-02) | T-PER-002 to T-PER-005, T-PC-010 | no |
| C-53 | `fsync()` on a descriptor | Triggers a save | Supported | forces the journal to stable storage before `fsync()` returns | T-PER-005 | no |
| C-54 | Storage layout | `/var/pps` by default, mirroring the tree with one file per object | Not planned | Stele uses `/var/stele` with a journal and snapshot (D-01); 7.1 directories cannot be imported | T-PER-001 | no |
| C-55 | Loading at start-up | `-l` selects deferred (default) or immediate loading | Partial | Stele always loads everything before attaching `/pps` (D-02) | T-PER-016 | no |
| C-56 | Reliable filesystem required | The guide asks for a reliable filesystem for persistence | Supported | Stele relies on `fsync()` and `rename()`; tests check only Stele's own invariants | T-PC-020, T-PC-021 | no |

## 6. Limits, service options and APIs

| ID | Feature | Public-doc behaviour (7.1) | Stele status | Deviation / notes | Test IDs | Verified |
|---|---|---|---|---|---|---|
| C-57 | Open limit | 200 open descriptors per object | Supported | the 201st open fails with `ENFILE` (D-04) | T-LIM-009 | QNX 8.0 target test passes (2026-12-07) |
| C-58 | Other size limits | Not described | Partial | Stele adds limits on values, objects, writes, depth and memory (D-08, ARCHITECTURE §10) | T-LIM-001 to T-LIM-010 | QNX 8.0 target test passes (2026-12-07) |
| C-59 | `pps` command-line options | `-A`, `-a`, `-b`, `-C`, `-D`, `-d`, `-g`, `-l`, `-m`, `-P`, `-p`, `-T`, `-t`, `-U`, `-v` | Partial | `steled` keeps `-m`, `-p`, `-P`, `-U` and `-v` with similar meanings; other behaviours have different options or are not provided (D-13) | - | no |
| C-60 | Encoding and decoding API (`pps_encoder_*`, `pps_decoder_*`) | C library for building and parsing PPS text | Partial | `libstelepps` is implemented, clean-room ([LIBPPS.md](LIBPPS.md)): all 38 functions of the documented index, source-compatible `<sys/pps.h>` only, **no ABI compatibility**, not compared with the real library. `:b64:` attributes decode as `PPS_TYPE_UNKNOWN` (LIBPPS choice 8). The guest unit run passes 37 of 40, the 3 failures trace to the guest's `strtod` | T-PPS-ENC, T-PPS-DEC, T-PPS-QT, T-PPS-RT, T-FZ-021 (host); guest run of the same tests | no: host tests pass ([host log](evidence/libpps/host-make-test.log), [asan](evidence/libpps/host-make-asan.log)); guest 37 of 40 ([log](evidence/libpps/guest-tests.log)); not in the conformance TAP |
| C-61 | Access control list configuration (`pps -A`) | An access control list file given at start-up | Not planned | Stele uses POSIX mode bits and a security policy ([SECURITY.md](../SECURITY.md)) | T-SEC-004 | no |
| C-62 | Writes to `.all` and `@` lines in writes | Not described | Unverified | writes to `.all` and `.notify` are rejected with `EINVAL`; an `@name` line in an object write is ignored if it names that object, otherwise the write fails with `EINVAL` (Q-10) | T-WR-010 | QNX 8.0 target test passes (2026-12-07) |

## Public source usage scan

A standard-library static scanner, [`stele-scan`](../tools/stele-scan/), inventories PPS paths, options, protocol syntax and library APIs in C/C++/Qt/shell source and maps each finding to a row above. It was run on three pre-8.0 public codebases at recorded commits: Qt Base 5.6.3, Qt Multimedia 5.6.3 and the QNX Bluetooth backend in a historical Qt fork. The reports contain 342 occurrences; across the targets there are 9 distinct detected scanner features (4 supported, 5 partial and 0 not supported, after C-60 became Partial). All three codebases use the C-60 `libpps` API; `libstelepps` implements every `pps_encoder_*` and `pps_decoder_*` function they call (source-compatible only, no ABI compatibility). See [the scan summary, target reports, URLs, commits, dates and licenses](evidence/scan/summary.md).

This is a static usage inventory, **not a real 7.1 comparison or proof that an application runs unchanged**. Heuristic matches require review. A minimal rewrite of the Qt Base 5.6.3 navigator control object's read/write and response-parsing pattern passed against the host core; the unchanged Qt component was not run. No matrix status is changed by these scans.

## Known deviations and open questions

### Deviations (deliberate Stele choices)

| ID | Deviation | Why | Rows |
|---|---|---|---|
| D-01 | Persistence is a journal plus snapshot in `/var/stele`, not per-object files in `/var/pps`; 7.1 persistence directories cannot be read | Crash safety needs a write-ahead log with checksums; see [PERSISTENCE.md](PERSISTENCE.md) | C-54 |
| D-02 | Every persistent write is journaled before the reply; there is no periodic save (`-t`) and no deferred load (`-l`); recovery always completes before `/pps` appears | Stronger durability; clients never see a half-loaded tree | C-52, C-55 |
| D-03 | Delta blocks are never merged: each `write()` produces one block | Simplest correct rule; the 7.1 rule is not documented | C-22 |
| D-04 | Error numbers: `EINVAL` (malformed write, unknown option), `ENOTSUP` (documented but unsupported option), `EMSGSIZE` (buffer too small), `ENFILE` (open limit), `EFBIG` and `ENOSPC` (size limits) | The 7.1 guide documents failures but not errno values | C-10, C-13, C-57 |
| D-05 | Unknown open options fail with `EINVAL` | Catches typos such as `?wiat` instead of silently blocking or not | C-40 |
| D-06 | Object and directory names may not start with `.` | Avoids collisions with `.all` and `.notify` | C-03 |
| D-07 | Encoding tokens are limited to 16 lowercase letters or digits | Keeps the parser strict and fuzzable; all documented encodings fit | C-06 |
| D-08 | Size limits: names 255 bytes, values 32 KiB, objects 64 KiB serialised, writes 64 KiB, 256 attributes per object, 4096 objects, 64 MiB data | Bounded memory, bounded lock hold times, bounded recovery | C-58 |
| D-09 | A non-blocking read with nothing new for that descriptor returns 0 | Inferred from the documented `cat` and `tar` behaviour | C-17 |
| D-10 | If `steled` restarts, existing descriptors are invalid and clients must reopen | True of any resource manager restart; state is kept, connections are not | ARCHITECTURE §9.3 |
| D-11 | After a purge notification `\|@name`, the full object follows | Lets a delta subscriber resynchronise without a second open | C-26 |
| D-12 | `?verbose` has no effect apart from appearing in the event stream | Stele's logging is global (`-v`) | C-38 |
| D-13 | `steled` options differ from `pps` options except `-m`, `-p`, `-P`, `-U`, `-v` | Different persistence model and limits | C-59 |
| D-14 | `.all` in full mode returns changed objects in change order | Deterministic and testable | C-30 |
| D-15 | Attributes are returned in insertion order | Allowed by the documentation, which guarantees no order | C-12 |
| D-16 | `stat()` reports the serialised size and last change time | Useful for `ls -l`; not documented for 7.1 | C-16 |
| D-17 | `lseek()` is accepted and ignored | Offsets have no meaning in PPS | C-15 |
| D-18 | `critical` and `*@name` are not supported unless the stretch lands | Scope | C-31 |
| D-19 | `_opens` is non-persistent and read-only (interpretation; the 7.1 text is silent, D-99 items 18 and 19) | It describes live descriptors, which do not survive a restart | C-35 |

### Open questions (behaviour the public documentation does not settle)

Anyone with QNX 7.1 PPS experience is welcome to answer these in an issue. Answers will be turned into tests.

| ID | Question | Stele's current choice |
|---|---|---|
| Q-01 | The 7.1 guide gives the `backlog` default as 256 KB in the open-options page, while the `pps` utility's `-d` description reads as 256 bytes. Which is right? | 256 KiB |
| Q-02 | Does PPS merge several queued changes to the same object into one delta block? | No merging |
| Q-03 | Which errno does a too-small read return? | `EMSGSIZE` |
| Q-04 | What does a second non-blocking read return when nothing changed: 0, `EAGAIN`, or the object again? | 0 |
| Q-05 | Without `?reflect`, does a descriptor that opened in full mode see its own changes as "changed" on the next read? | No: its `seen_version` is advanced by its own writes |
| Q-06 | Are `.notify` group IDs always decimal numbers? | Decimal, starting at 1 |
| Q-07 | When a filtered delta subscriber's attribute is deleted and the filter lists that attribute without `-`, is the deletion delivered? | Only with `-attr` in the filter |
| Q-08 | Which separators are valid for `[i]` items? | The last character of the written value |
| Q-09 | What do reads and writes on a descriptor return after its object is deleted? | Reads return 0 after `-@name`; writes fail with `ENOENT` |
| Q-10 | May a write contain an `@name` line, and what does it do? | Ignored if it names the object, otherwise `EINVAL` |
| Q-11 | Does `.all` in full mode include objects in subdirectories? | No, direct children only |
| Q-12 | Are filters allowed on `.all` and on `.notify` members? | Allowed on `.all`; members use their own filters |
