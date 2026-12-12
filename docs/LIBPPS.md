# libstelepps: a clean-room libpps-compatible library

Status: **in progress** (PPS-COMPAT row C-60). Host tests pass and the library cross-builds with `qcc`. The unit tests ran once on a QNX 8.0 x86_64 guest (2026-12-12): 37 of 40 tests pass, and the 3 that fail trace to number parsing on the guest (see Results). It has not been compared with the real 7.1 `libpps`.

## What it is

`libstelepps.a` implements the public `pps_encoder_*` and `pps_decoder_*` C API so source that includes `<sys/pps.h>` can compile and link against Stele. The header is [include/sys/pps.h](../include/sys/pps.h), the code is in [src/libpps/](../src/libpps/). It is source-compatible only: struct layouts, enum numbers and flag bits are Stele's own and no ABI compatibility is claimed.

It was written from the public documentation and from how public Qt code calls the API. No QNX header or library code was read or copied. The `-Iinclude` path makes this header shadow the SDK's `sys/pps.h` for any Stele build that includes it; nothing in Stele includes it outside `src/libpps/` and the tests.

## Sources

QNX 7.0 documentation pages (the 7.1 set is the same for these functions; the 7.1 index was reachable but the per-function pages were read at the 7.0.0 paths, dated 2021-01-14):

- <https://www.qnx.com/developers/docs/7.0.0/com.qnx.doc.pps.developer/topic/pps_api.html> (function index)
- `.../topic/pps_decode.html` and `.../topic/pps_encode.html` (the worked gps example, position rules)
- `.../topic/api/<name>.html` for every function listed below, plus `pps_decoder_t`, `pps_encoder_t`, `pps_decoder_error_t`, `pps_encoder_error_t`, `pps_node_type_t` and `pps_attrib_flags_t`

Qt call sites, from the clones in `/workspace/qnx-hack/scan-targets/` (Qt Base 5.6, Qt Multimedia 5.6, GarageGames Qt `qtconnectivity`): `qtbase-5.6/src/corelib/kernel/qppsobject.cpp`, `src/corelib/tools/qlocale_blackberry.cpp`, `src/plugins/platforms/qnx/qqnxwindow.cpp`, `qqnxvirtualkeyboardpps.cpp`, `qtmultimedia-5.6/src/plugins/qnx/mediaplayer/ppsmediaplayercontrol.cpp`, and `garagegames-qt/qt-5/qtconnectivity/src/bluetooth/qnx/ppshelpers.cpp` plus the `*_qnx.cpp` discovery agents.

## Functions

Implemented (all 38 functions in the documentation index, including 4 that the Qt sources do not call: `parse_json_str`, `push_array`, `status`, `add_from_decoder`):

- Encoder: `initialize`, `cleanup`, `reset`, `start_object`, `end_object`, `start_array`, `end_array`, `add_bool`, `add_int`, `add_int64`, `add_double`, `add_string`, `add_null`, `add_json`, `add_from_decoder`, `buffer`, `length`.
- Decoder: `initialize`, `cleanup`, `parse_pps_str`, `parse_json_str`, `push`, `push_array`, `pop`, `next`, `goto_index`, `get_bool`, `get_int`, `get_int64`, `get_double`, `get_string`, `type`, `is_integer`, `flags`, `length`, `name`, `status`, `dump_tree`.
- Types: `pps_encoder_t`, `pps_decoder_t`, `pps_encoder_error_t`, `pps_decoder_error_t`, `pps_node_type_t`, `pps_attrib_flags_t`.

Used by Qt but not implemented: none. Every `pps_encoder_*`, `pps_decoder_*`, `PPS_TYPE_*`, `PPS_DECODER_*`, `PPS_ENCODER_*` and flag name found in those sources is in the header.

Not implemented: anything outside the documented encoder and decoder pages (the `sys/pps.h` ioctl and `PPS_*` option macros, for example). A C++ compile of the header alone was not run; the Qt compile attempt below stopped earlier, on missing Qt headers.

## Choices where the documentation is silent

These are Stele's readings and are open to correction:

1. The decoder's root is a list. After `parse_pps_str` its children are the `@name` objects, so `push(NULL)` enters the first object, as in the documented example. Header names are stored without the `@`; lookups accept either form.
2. An unnamed `get_*` moves to the next node; a named one does not move.
3. `next` and `goto_index` return `PPS_DECODER_NOT_FOUND` without moving when there is no target. `get_*`, `push` and `pop` failures set the sticky status; `next`, `goto_index` and lookups do not.
4. Malformed PPS text returns `PPS_DECODER_PARSE_ERROR`, the same as malformed JSON. A failed parse leaves an empty tree.
5. Encoder: in PPS mode only a top-level object whose name starts with `@` becomes a header line. Any other object or array becomes a `name:json:...` attribute. Null is `name:json:null`. A string that cannot sit unescaped on one line (control characters) is written as `name:json:"..."`. A name given inside an array is `PPS_ENCODER_INVALID_VALUE`; a missing name inside an object is `PPS_ENCODER_MISSING_ATTRIBUTE_NAME`.
6. In JSON mode everything goes into one implicit outer object.
7. Line prefixes `+`, `-`, `#`, `*` set `PPS_CREATED`, `PPS_DELETED`, `PPS_TRUNCATED`, `PPS_PURGED`. `[...]` qualifiers are skipped, a `|` prefix is accepted with no flag, and `%` lines are ignored. `PPS_INCOMPLETE` and `PPS_OVERFLOWED` are never set.
8. Attribute encodings understood: empty (string), `c`, `b`, `n`, `json`. Others decode as `PPS_TYPE_UNKNOWN` (including `b64`).
9. Limits: JSON nesting 32 on decode, 64 frames on encode.

## Tests

Host tests are in `tests/libpps/` and run in `make test` and `make asan`:

| File | Tests |
|---|---|
| `test_pps_encoder.c` | T-PPS-ENC-001 to 015 |
| `test_pps_decoder.c` | T-PPS-DEC-001 to 016 |
| `test_pps_qt.c` | T-PPS-QT-001 to 007, call shapes taken from the Qt sources above |
| `test_pps_roundtrip.c` | T-PPS-RT-001 to 002, seeded random trees |

`make qnx` builds `build/qnx-<arch>/libstelepps.a`.

`test_pps_encoder.c` also has T-PPS-ENC-015 (negative zero). `tests/host/test_fz_pps.c` (T-FZ-021) replays the seeds and regression inputs of the fuzz target under `make test` and `make asan`.

## Results

All raw logs are in [evidence/libpps/](evidence/libpps/). Dates are 2026-12-12.

### Fuzzing (host)

Target `tests/fuzz/fuzz_pps.c` (`make fuzz-run T=pps`). The first input byte picks the PPS or JSON parser. A tree that parses is walked with every getter, push, pop, next and goto_index, and dumped. Its top-level attributes are re-encoded as JSON and as PPS text, each result is decoded and encoded again, and the second text must equal the first. Built with clang 19.1.7, libFuzzer, ASan and UBSan.

- Timed run, 300 s: **3,581,028 executions, 0 crashes, 0 timeouts, 0 sanitizer reports** ([fuzz-pps-5min.log](evidence/libpps/fuzz-pps-5min.log), [summary](evidence/libpps/fuzz-pps-summary.txt)).
- One finding in a 30 s smoke run ([log](evidence/libpps/fuzz-pps-finding1-smoke.log)): a double `-0.0` was written as `-0`, which decodes as the integer 0, so the sign was lost. The encoder now writes `-0.0`. Regression input `tests/fuzz/regress/pps/negative-zero-not-fixpoint`, test T-PPS-ENC-015. After the fix the 30 s rerun had 858,347 executions and no crash, then the 300 s run above.
- One harness mistake during bring-up was mine (reading the JSON root without `push`); it was not a library fault.
- `make fuzz-check` replays all seeds and regression inputs: every target ok, pps with 7 inputs ([log](evidence/libpps/fuzz-check.log)).

### QNX 8.0 x86_64 guest

The four unit test programs were cross-built with `qcc` 12.2.0 against `build/qnx-x86_64/libstelepps.a`, copied to a guest made with `mkqnximage` outside the repository (QEMU TCG, no KVM), and run ([guest-tests.log](evidence/libpps/guest-tests.log)). QEMU was shut down afterwards.

| Program | Result on the guest |
|---|---|
| `test_pps_decoder` | 16 of 16 pass |
| `test_pps_qt` | 7 of 7 pass |
| `test_pps_encoder` | 14 of 15 pass; T-PPS-ENC-007 fails |
| `test_pps_roundtrip` | 0 of 2 pass (42 of 300 and 39 of 300 seeds differ) |

The same programs pass on the host. The failures come from the guest's `strtod`, not from library logic: a probe ([strtod-probe.c](evidence/libpps/strtod-probe.c), [log](evidence/libpps/strtod-probe.log)) shows it returning a value one unit in the last place off for some 17-digit inputs (for example `-463746.44009272818` and `-1e-300`) and `inf` for `1.7976931348623157e308` (DBL_MAX). Consequences: a decoded double can differ from the encoded one in the last bit, and DBL_MAX text is refused by the decoder (it rejects non-finite results). I did not test on KVM, so I cannot say whether the QNX libc or the emulation causes it. The library has not been changed for this.

One portability change came from the guest build: T-PPS-DEC-015 used `open_memstream`, which no QNX 8.0 SDP header declares. It now uses `tmpfile`.

### Qt 5.6 compile attempt

`qcc -Vgcc_ntox86_64 -x c++ -fsyntax-only -Iinclude` on `qtbase-5.6/src/plugins/platforms/qnx/qqnxnavigatorpps.cpp` **failed** at the first include (`QObject: No such file or directory`). The Qt tree in `scan-targets` has no generated forwarding headers or `qconfig.h`. `qppsobject.cpp` failed the same way (`QList`). No code reached the point of reading `sys/pps.h`. Also, the navigator client does not call any `pps_*` function: it reads and writes the control file with plain file descriptors, so it would not exercise this library even with a Qt build tree. Log: [qt56-compile.log](evidence/libpps/qt56-compile.log). The result is "not compiled", not "compiles".

### Host suite

When the library was added, `make test` ran 288 tests, 285 passed, 0 failed, 3 skipped, and `make asan` (ASan and UBSan) gave the same 288 / 285 / 0 / 3. The whole suite now has 291 run, 288 passed, 0 failed, 3 skipped ([recheck log](evidence/recheck/host-make-test.log)). Logs of the library runs: [host-make-test.log](evidence/libpps/host-make-test.log), [host-make-asan.log](evidence/libpps/host-make-asan.log).
