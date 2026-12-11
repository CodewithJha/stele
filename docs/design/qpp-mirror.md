# QPP mirror: design

Status: **designed, not built.** No code for this exists in the repository. This document refines [BRIDGES.md](../BRIDGES.md) section 4, which holds the first sketch.

## 1. What QPP is

Sources, in order of weight:

- The public QPP project: <https://github.com/qnx/qnx-posix-publish-subscribe>, and the QNX announcement linked from the README. These are the basis for the description below.
- The QNX 8.0 SDK on this machine (/home/box/qnx800) was searched for the word "QPP". It has no QPP documentation, header or binary. The only matches were unrelated files (a PCI figure and Vulkan headers). So nothing here comes from the SDK.

What is taken from the public project, as already recorded in BRIDGES.md 4.1: QPP is a file-based resource manager (default mount `/dev/qpp`, changeable with `--mount`/`-m`) with typed value files, optional control and metadata files, and runtime creation of directories and topics through POSIX calls.

**Assumed, not verified, and marked as such below:** the exact open-time query syntax for the datatype (`?datatype=double,text`), whether `unlink()` removes a value file, whether a write is visible to subscribers atomically, and any per-file size limit. Nothing was run against a real QPP service for this document.

## 2. Why Stele and QPP can coexist

- They are separate resource managers on separate mount points (`/pps` and `/dev/qpp`). Neither needs the other to run.
- Stele keeps the PPS model (`name:encoding:value` attributes, merge on write). QPP has typed value files. The two data models differ, so the mirror translates and does not share storage.
- The mirror lives in `stele-bridge`, a separate process. `steled` is unchanged and has no dependency on QPP. If QPP is absent, the bridge works as it does today (MQTT only).
- Stele never vendors or copies QPP code or binaries (BRIDGES.md 4.1). It only uses QPP's file interface at run time.

## 3. Design: one-way mirror

Direction: Stele object attribute to QPP value file only. Nothing is read back from QPP. A two-way mirror is out of scope.

```
apps -> /pps (steled) -> stele-bridge (.all?delta) -> QPP value files (/dev/qpp/stele/...)
```

The bridge already reads `.all?delta` on each exported directory for MQTT. The mirror is a second consumer of the same delta stream, so it adds no new read path on `steled`.

### 3.1 Mapping rules

| Stele | QPP |
|---|---|
| exported directory | directory under the mirror root, made with `mkdir` |
| object | directory under it |
| attribute | value file in the object directory |
| attribute change | one `write()` of the new value |
| attribute or object deleted | `unlink()` (assumed to work, to be verified); if not, leave the value and count `stale` |

Datatypes are chosen at first sight of an attribute: `:n:` that parses as a number becomes `double`, `:b:` with `true`/`false` becomes `bool`, everything else becomes `string`. A later value that does not fit the fixed type is skipped and counted as `type_conflicts`. Details: BRIDGES.md 4.3.

Names: Stele names are mapped one to one. A name QPP rejects is skipped, counted as `rejected`, and logged once.

Not mirrored: object-level attributes beyond the value text (encodings are not kept), `?opens`, `.notify` and `.all` files.

### 3.2 Configuration

```
[qpp]
enabled = no
root    = /dev/qpp/stele
```

Both keys exist in BRIDGES.md section 5. Proposed additions, not in the current config: `resync = yes` (write the full current state when QPP appears) and `max_files = 1000` (stop creating new files past this count).

### 3.3 Failure handling

| Failure | Behaviour |
|---|---|
| QPP not running at start | mirror idle, check every 5 s; MQTT unaffected |
| QPP disappears while running | close descriptors, treat as not running, resync on return |
| `steled` restarts | same as the MQTT path: reopen `.all`, then resync |
| write returns an error | drop that value, count it, keep the file descriptor unless it is stale |
| type conflict | skip and count |
| bridge falls behind (OCB purged) | resync the purged object |
| QPP slow | the mirror uses a bounded queue per attribute that keeps only the latest value; it never blocks the MQTT path |

All counters appear in the bridge's `br` event (BRIDGES.md section 8).

## 4. Test plan

None of these exist yet. IDs are placeholders.

| ID | Test | Needs QPP |
|---|---|---|
| QPP-U1 | Mapping: object and attribute paths to QPP paths, including odd names | no |
| QPP-U2 | Type choice and conflict counting for each encoding | no |
| QPP-U3 | Latest-value queue per attribute: bursts keep only the last value | no |
| QPP-U4 | Failure table in 3.3 against a fake QPP (a directory with injected errors) | no |
| QPP-I1 | Write 100 attributes through `/pps`, read the same values from the QPP files | yes |
| QPP-I2 | Stop and start QPP, check resync | yes |
| QPP-I3 | Restart `steled`, check resync | yes |
| QPP-I4 | Delete an attribute and an object; record whether `unlink()` works and fix BRIDGES.md 4.2 | yes |
| QPP-I5 | Confirm the datatype query syntax and any size limits (the assumptions in section 1) | yes |

U1 to U4 can run on the Linux host. I1 to I5 need a built QPP on a QNX 8.0 target or guest, and a real QPP is not available on this machine yet. Evidence goes in docs/evidence/ like the other suites.

## 5. Status

**Designed, not built.** The bridge has no QPP code, `[qpp] enabled` defaults to `no`, and no part of this was run against a QPP service. Open points are the assumptions in section 1.
