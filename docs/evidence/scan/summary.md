# Public PPS usage scans

Date: 2026-12-12 (rerun after C-60 became Partial, see D-111). Scanner: `tools/stele-scan/stele-scan.py`, using the statuses
and row IDs in `docs/PPS-COMPAT.md` at scan time.

These are static inventories of public source, not application compatibility
tests. They do not show that any target builds or runs unchanged on Stele.
Heuristic matches need manual review. Each target remains outside this
repository under `/workspace/qnx-hack/scan-targets/`; reports contain only
paths, line numbers, matched tokens, provenance and license notes.

## Targets and totals

Every selected commit predates QNX 8.0. Dates below are committer dates read
with `git show -s --format=%cI` at the pinned commit. The two 5.6.3 tags and
the historical fork represent the Qt 5 / BlackBerry 10 era, not QNX 8.0
development branches.

Status columns count detected scanner features, not unique matrix rows or
occurrences. Decoder APIs, encoder APIs and the library dependency are three
scanner features mapped to the same C-60 row.

| Target and scope | Repository | Commit | Last commit date | Features | Occurrences (heuristic) | Supported | Partial | Not supported | Unknown | Report |
|---|---|---|---|---:|---:|---:|---:|---:|---:|---|
| Qt Base 5.6.3, whole source tree | <https://github.com/qt/qtbase> | `e6f8b072d2bf15f8b82bede48ff29ce8ac8dbd9a` | 2017-09-06 | 9 | 211 (35) | 4 | 5 | 0 | 0 | [Markdown](qtbase.md), [JSON](qtbase.json) |
| Qt Multimedia 5.6.3, whole source tree | <https://github.com/qt/qtmultimedia> | `4dd780a81e886a8a5eb86d1a045716ac4194eba1` | 2017-09-06 | 3 | 13 (0) | 1 | 2 | 0 | 0 | [Markdown](qtmultimedia.md), [JSON](qtmultimedia.json) |
| GarageGames Qt fork, qt-5/qtconnectivity QNX backend | <https://github.com/GarageGames/Qt> | `b19c6600decc808aaf0760d53c936aadebc2f64f` | 2016-02-12 | 5 | 118 (0) | 2 | 3 | 0 | 0 | [Markdown](garagegames-qtconnectivity.md), [JSON](garagegames-qtconnectivity.json) |
| **Sum of target rows** | | | | **17** | **342 (35)** | **7** | **10** | **0** | **0** | |

Across all 3 targets there are **9 distinct scanner features**: 4 supported,
5 partial and 0 not supported. The union count adds a feature only once when
it appears in more than one target. These totals were computed
from the generated JSON reports, not copied from the Markdown tables.

Licenses:
- Qt Base 5.6.3, whole source tree: Qt Commercial OR LGPL-2.1 OR LGPL-3; LICENSE.LGPLv21, LICENSE.LGPLv3.
- Qt Multimedia 5.6.3, whole source tree: Qt Commercial OR LGPL-2.1 OR LGPL-3; LICENSE.LGPLv21, LICENSE.LGPLv3.
- GarageGames Qt fork, qt-5/qtconnectivity QNX backend: Qt Commercial OR LGPL-2.1 OR LGPL-3; LICENSE.LGPLv21, LICENSE.LGPLv3.
No third-party source is vendored here.

## Unsupported and partial features found

No scanner feature is now classed as not supported. The three C-60 features,
**decoder-api**, **encoder-api** and **libpps**, were Not planned in the first
run and are Partial since `libstelepps` ([LIBPPS.md](../../LIBPPS.md)). The
scanner read this from the C-60 row of `docs/PPS-COMPAT.md` without a code
change. Partial here means source-compatible `<sys/pps.h>` only, no ABI
compatibility, not compared with the real library, and 37 of 40 library tests
passing on the QNX 8.0 guest. The PPS file paths map to supported C-01.

- Qt Base 5.6.3, whole source tree: `decoder-api`, `encoder-api`, `libpps` (C-60), plus `encoding` (C-06) and `nonblocking` (C-17).
- Qt Multimedia 5.6.3, whole source tree: `decoder-api`, `libpps` (C-60).
- GarageGames Qt fork, qt-5/qtconnectivity QNX backend: `decoder-api`, `encoder-api`, `libpps` (C-60).

The union has 5 partial features: C-60 (three scanner features), C-06 and C-17.
Read the occurrence lists and heuristic labels in each report before drawing
an application-level conclusion.

## pps_* functions called and their implementation

Names were taken from a grep of each target tree (`pps_[a-z0-9_]+` in C, C++,
header and project files), cross-checked against the scanner tokens, and
looked up in `src/libpps/decoder.c` and `src/libpps/encoder.c` (definitions)
and `include/sys/pps.h` (declarations). Type names (`pps_decoder_t`,
`pps_encoder_t`, `pps_decoder_error_t`, `pps_encoder_error_t`) are excluded.
`pps_node_type` (Qt Base) and `pps_decoder` (Qt Multimedia) appear only
inside warning strings, so they are not calls.

| Target | Distinct functions called | Implemented in src/libpps |
|---|---:|---:|
| Qt Base 5.6.3 | 32 | 32 |
| Qt Multimedia 5.6.3 | 4 | 4 |
| GarageGames qtconnectivity | 25 | 25 |
| Union | 34 | 34 |

Qt Base: `pps_decoder_{cleanup,dump_tree,flags,get_bool,get_double,get_int,get_int64,get_string,goto_index,initialize,is_integer,length,name,parse_pps_str,pop,push,type}`
and `pps_encoder_{add_bool,add_double,add_int,add_int64,add_null,add_string,buffer,cleanup,end_array,end_object,initialize,length,reset,start_array,start_object}`.
Qt Multimedia: `pps_decoder_{cleanup,get_string,initialize,push}`.
GarageGames: `pps_decoder_{cleanup,get_bool,get_double,get_int,get_string,goto_index,initialize,length,name,next,parse_pps_str,pop,push,type}`
and `pps_encoder_{add_int,add_json,add_string,buffer,cleanup,end_array,end_object,initialize,length,start_array,start_object}`.

Implemented means a definition exists and the tests pass on the host. It does
not mean the call behaves as the real library does, and no target was built
against it (the Qt trees lack generated headers, see LIBPPS.md).

## Host run of a public client pattern

A minimal C rewrite of Qt Base 5.6.3
`src/plugins/platforms/qnx/qqnxnavigatorpps.cpp:63-174` was run against
Stele's host core. It preserves the read/write open of
`/pps/services/navigator/control`, the `msg::invoke` and `dat::...` request,
reading the `@control` response, and two-colon response-field parsing. POSIX
and Qt calls are replaced with the public in-process Stele API. The original
Qt application and its QNX platform dependencies were not run.

- Test: `tests/scan/test_public_pattern.c` (`T-SCAN-HOST-001`).
- Source: <https://github.com/qt/qtbase>, commit `e6f8b072d2bf15f8b82bede48ff29ce8ac8dbd9a`,
  last commit date 2017-09-06, tag v5.6.3.
- Command: `PATH="$HOME/qnx800/host/linux/x86_64/usr/bin:$PATH" make
  build/host/bin/scan/test_public_pattern &&
  build/host/bin/scan/test_public_pattern`.
- Result: **1 TAP test passed**. The host core accepted the navigator request
  and returned a response whose `res` was `invoke` and whose `id` was `42`.
- Raw output: [host-public-pattern.tap](host-public-pattern.tap).

No separate QNX guest was started for this task. This host result exercises a
small extracted pattern, not the unchanged public application, its build
system, or its `libpps` dependencies.

## Reproduce

Run the scanner with each local path and the metadata in its JSON report. For
example:

```sh
python3 tools/stele-scan/stele-scan.py /workspace/qnx-hack/scan-targets/qtbase-5.6 \
  --name qtbase --repo-url https://github.com/qt/qtbase \
  --commit e6f8b072d2bf15f8b82bede48ff29ce8ac8dbd9a \
  --license 'Qt Commercial OR LGPL-2.1 OR LGPL-3; LICENSE.LGPLv21, LICENSE.LGPLv3' --matrix-link ../../PPS-COMPAT.md \
  --format markdown -o docs/evidence/scan/qtbase.md
```

Use `--format json` for the matching JSON report. Scanner tests and synthetic
fixtures are under `tests/scan/` and run as part of `make test`.

The final full host run of the original scan was **247 tests, 244 passed, 0 failed,
3 skipped** ([log](host-make-test.log)). After the rerun, `make test` gave
**290 tests, 287 passed, 0 failed, 3 skipped**, including 12 scanner tests and
1 public-pattern test; the log was not saved.
