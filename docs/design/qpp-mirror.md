# QPP mirror: design and status

Status: **built and run against a real QPP 1.1.0 on a QNX 8.0 x86_64 guest (QEMU, TCG).** One-way mirror, off by default (`[qpp] enabled = no`). Code: `tools/stele-bridge/qpp.c` (the mirror), `qpp_io.h` and `qpp_posix.c` (the small adapter that does the QPP file calls). This document refines [BRIDGES.md](../BRIDGES.md) section 4.

Limits, stated first: it ran on a QEMU guest without KVM, not on hardware. The QPP signal framework, the `-s` static mode with a VSS catalog, and QPP control files were not used or tested. The mirror only creates dynamic topics. QPP's own limit for string size was not found (see 1.3).

## 1. What QPP is, from its source

QPP source: <https://github.com/qnx/qnx-posix-publish-subscribe>, commit `b5ca892f37464bea4ff88db3fdbbb2cc651da6a8`, version 1.1.0 (`qpp --version` prints `1.1.0`). Licence: Apache-2.0 `LICENSE`, with an "all rights reserved" line in the README header. Stele does not vendor it. It is built separately and used only through its file interface.

The QNX 8.0 SDK on the build machine has no QPP documentation, header or binary. Everything below comes from the QPP source (paths relative to the QPP repository) and was then checked on the guest.

### 1.1 Facts, with where they come from

| Topic | Fact | Source in the QPP repository |
|---|---|---|
| Mount | Default `/dev/qpp`, option `-m/--mount`. QPP refuses to start if the path already exists. `mkdir` of the mount point itself fails with EINVAL, so only levels below it can be made. | `qpp/main.c`, `qpp/iomknod.c` |
| Options | `-l` log level (ERR, WRN, NTC, INF), `-s` static mode (needs a catalog, no dynamic creation), `-c` catalog | `qpp/main.c`, `qpp/README.md` |
| Creating a value | `open("<path>?datatype=<type>,text", O_CREAT\|O_WRONLY)`. Shell: `echo 21.5 > '/dev/qpp/x?datatype=double,text'`. Dynamic creation works unless `-s` is set. | `qpp/ioopen.c`, `qpp/README.md` |
| Datatype names | `boolean` (not `bool`: the README says "bool", but the source accepts only `boolean`, and `?datatype=bool` fails with EINVAL on the guest), `int8` to `int64`, `uint8` to `uint64`, `float`, `double`, `string`, `binary`, and `[]` array forms. No datatype means `binary`. | `qpp/value.c` |
| Datatype is fixed | Opening an existing file with another datatype fails with EINVAL. `O_CREAT\|O_EXCL` on an existing file gives EEXIST. | `qpp/ioopen.c` |
| Names | A path containing `?` or `.` anywhere is invalid (EINVAL). So an attribute or object called `x.y` cannot be mirrored. | `qpp/node.c` (`node_is_valid_path`) |
| Text mode | `?text` on open (read and write). A written text must end in NUL or newline, and be at least 2 bytes for numbers and booleans. Numbers are parsed with strtod or strtoll, booleans accept `true`, `True`, `1`, `false`, `False`, `0`. Bad text fails with EBADMSG. Strings must be NUL-terminated. A double is read back as `%.6f` (`21.5` reads as `21.500000`). | `qpp/iowrite_text.c`, `qpp/iowrite.c` |
| Value semantics | Each file holds only the latest value. A write replaces it. | `qpp/iowrite.c`, `qpp/README.md` |
| Metadata | A hidden read-only `.<name>.metadata` file is made with the value (JSON such as `{"datatype":"double","type":"topic"}`). `?metadata=datatype` gives a quick read. | `qpp/ioopen.c`, `qpp/value.c` |
| Removal | `unlink()` (`rm`) on a value file works and removes its metadata. A directory needs `rmdir`, and it must be empty except for its own metadata (otherwise ENOTEMPTY). `rm` on a directory gives "Operation not permitted". | `qpp/iounlink.c` |
| Message size | resource manager `msg_max_size` is 2048 | `qpp/initialization.c` |

### 1.2 What was checked on the real service

The script `docs/evidence/qpp/qpp-api-probe.sh` ran these calls against QPP 1.1.0 on the guest. Output: [qpp-api-probe.log](../evidence/qpp/qpp-api-probe.log). Results: `mkdir` of nested levels works; a `double,text` file reads back `21.500000`; `?metadata=datatype` prints `double`; writing `abc` to a double file fails; opening a double file as `string` fails with EINVAL; `boolean` works and `bool` fails; a name with a dot fails with EINVAL (file and directory); `rmdir` of a non-empty directory fails; `rm` of a value file works; `rm` of a directory fails; `rmdir` of the emptied directories works.

### 1.3 Not found

- QPP's own limit for string length. The mirror wrote strings of 500, 1500, 2500 and 4000 bytes and QPP held every one in full. Strings of 8000 bytes and more were refused by PPS itself (`xwrite: Invalid argument`), so they never reached QPP. The QPP limit stays unknown above 4000 bytes.
- Whether a QPP reader can observe a half-written value. Writes are one `write()` call, and the source suggests the update is atomic, but no reader race was tested.

## 2. Why Stele and QPP can coexist

- They are separate resource managers on separate mount points (`/pps` and `/dev/qpp`). Neither needs the other to run.
- Stele keeps the PPS model (`name:encoding:value` attributes, merge on write). QPP has typed value files. The data models differ, so the mirror translates and does not share storage.
- The mirror lives in `stele-bridge`, a separate process. `steled` is unchanged and has no dependency on QPP. If QPP is absent, the bridge keeps working (MQTT only, or idle if MQTT is off too).
- Stele never vendors or copies QPP code or binaries. It only uses QPP's file interface at run time.

## 3. Design: one-way mirror

Direction: Stele object attribute to QPP value file only. Nothing is read back from QPP. A two-way mirror is out of scope.

```
apps -> /pps (steled) -> stele-bridge (.all?delta) -> QPP value files (/dev/qpp/stele/...)
```

The mirror opens its own `.all?delta` handle on each exported directory (separate from the MQTT one), so it adds no new read path on `steled` and neither side can stall the other. All QPP file calls go through the adapter (`qpp_io.h`, `qpp_posix.c`). Host tests use a labelled fake QPP (`tests/support/fakeqpp.c`) behind the same adapter.

### 3.1 Mapping rules

| Stele | QPP |
|---|---|
| exported directory and object | directories below the mirror root, made one level at a time with `mkdir` |
| attribute | value file in the object directory |
| attribute change | one `open(path?datatype=T,text)` and one `write()` of the text and a NUL |
| attribute deleted | `unlink()` of the value file |
| object deleted | `unlink()` of its value files, then `rmdir()` of the object directory |

If an `unlink()` or `rmdir()` fails, the entry is left in place and counted as `stale`.

Datatypes are chosen at first sight of an attribute: `:n:` that parses as a number becomes `double`, `:b:` with `true` or `false` becomes `boolean`, everything else becomes `string`. A later value that does not fit the fixed type is skipped and counted as `type_conflicts`; the old value stays. If a file of the same name from an earlier run has another datatype (EINVAL on open), the mirror removes and recreates it once, because the mirror root belongs to the bridge. Details: BRIDGES.md 4.3.

Names are mapped one to one. A name QPP rejects (a `.` or `?` anywhere below the mount) is skipped, counted as `rejected`, and logged once. Configuration check: `root` must be under `[qpp] mount` and have no `.` or `?`.

Not mirrored: encodings other than the three type choices, `?opens`, `.notify` and `.all` files.

### 3.2 Configuration

```
[qpp]
enabled = no
mount   = /dev/qpp
root    = /dev/qpp/stele
```

`mount` is the QPP mount point (QPP's `-m`), which the mirror never creates. `root` must be below it. Not built: `resync` and `max_files` keys that an earlier draft proposed. A full resync happens whenever QPP or `steled` comes back, and there is no file-count limit.

### 3.3 Failure handling

| Failure | Behaviour | Test |
|---|---|---|
| QPP not running at start | mirror idle in state `waiting`, looks again every 5 s; MQTT unaffected | U4a |
| QPP disappears while running (mount gone) | drop handles, state `waiting`, full resync when the mount returns | U4b, I2 |
| QPP stopped and started again between two 2 s looks (mount present, but empty) | once the mirror root exists, the 2 s look checks the root, so an empty QPP is noticed and refilled | U4f, demo |
| `steled` restarts | reopen `.all`, then full resync | U4c, I3 |
| write returns an error | drop that value, count it (`last_error` holds the text); ENOENT recreates the directory and retries once | U4d |
| type conflict | skip and count | U2, U4d, I5 |
| QPP refuses the name | skip and count `rejected` | U1, I6 |
| unlink or rmdir fails | leave it, count `stale` | U4e |
| bridge falls behind (OCB purged) | resync the purged object | covered by the PPS-handle resync path, no separate test |
| QPP slow | latest value per attribute only, at most 64 writes per step; never blocks the MQTT path | U3 |

All counters appear in the bridge's `br` event with `link:"qpp"` (BRIDGES.md section 8): `written`, `rejected`, `type_conflicts`, `stale`, `resyncs`, `last_error`.

## 4. Tests

IDs QPP-U1 to U4 are host unit tests in `tests/bridge/test_brg_qpp.c` (9 TAP tests, they run in `make test`). IDs QPP-I1 to I7 are guest tests in `tests/conformance/qpp.sh` against a real QPP.

| ID | Test | Real QPP |
|---|---|---|
| QPP-U1 | Mapping: object and attribute paths to QPP paths, odd names | no (fake) |
| QPP-U2 | Type choice and conflict counting | no (fake) |
| QPP-U3 | Latest-value queue: a burst becomes one write | no (fake) |
| QPP-U4 | Failure table in 3.3 (U4a to U4f: absent at start, disappears, empty restart, steled restart, write errors and retype, deletion and stale) | no (fake) |
| QPP-I1 | 100 attributes written through `/pps`, read back from the QPP files with their datatypes; later changes arrive | yes |
| QPP-I2 | Stop and start QPP, check resync | yes |
| QPP-I3 | Restart `steled`, check resync | yes |
| QPP-I4 | Delete an attribute and an object: unlink and rmdir work, `stale` stays 0 | yes |
| QPP-I5 | A later value that does not fit the datatype is skipped and counted, the old value stays | yes |
| QPP-I6 | Names QPP refuses are counted as `rejected`, other values continue | yes |
| QPP-I7 | Mirror still works after a string size probe (500 to 4000 bytes held in full) | yes |

Results (at the time of this change; the whole suite now has 291 run, 288 passed, 0 failed, 3 skipped): host `make test` total 234 run, 231 passed, 0 failed, 3 skipped (2 persistence tests and the Mosquitto test, which need a real broker or special files); guest QPP-I1 to I7 are 8 TAP tests, 8 passed, 0 failed ([qpp-mirror-guest.tap](../evidence/qpp/qpp-mirror-guest.tap)). The demo `demo/qpp-mirror-demo.sh` and its recorded output: [qpp-mirror-demo.out](../evidence/qpp/qpp-mirror-demo.out). Two failures in earlier guest runs (a directory removed under a live mirror, and a restarted `steled` that was not noticed because QNX reports poll events 0x1000 on a dead descriptor) were fixed in the bridge before this run; the demo then found the fast QPP restart gap, fixed with the root check in 3.3.

## 5. Status

Built, host tested with a fake QPP, and run against a real QPP 1.1.0 on a QNX 8.0 guest. Not done: hardware run, QPP static/catalog mode, QPP control files, a two-way mirror, a reader-side atomicity test, QPP's string size limit.
