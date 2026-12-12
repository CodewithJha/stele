# stele-scan

`stele-scan.py` is a Python 3 static scanner for QNX PPS usage in C, C++, Qt,
QML, JavaScript, shell and build files. It uses only the Python standard
library. It reads `docs/PPS-COMPAT.md` on every run and takes each finding's
Stele status and row citation from that matrix.

A scan is a migration inventory, not a compatibility test. It does not compile
or execute the target application, resolve every constructed path, or prove
that an application runs unchanged on Stele.

## Usage

```sh
python3 tools/stele-scan/stele-scan.py /path/to/source --format markdown -o report.md
python3 tools/stele-scan/stele-scan.py /path/to/source --format json -o report.json
```

Run the command from the Stele repository, or pass `--compat
/path/to/docs/PPS-COMPAT.md`. Output goes to standard output when `-o` is
omitted. Source provenance can be included in either format:

```sh
python3 tools/stele-scan/stele-scan.py /path/to/source \
  --name example --repo-url https://example.invalid/example.git \
  --commit FULL_COMMIT_HASH --license 'License name; LICENSE path' \
  --matrix-link ../../PPS-COMPAT.md --format markdown -o report.md
```

The Markdown report has totals, one feature table, and every occurrence as
`file:line` plus the matched token. JSON has the same information in a
`features` array and a `summary` object. Only detected features are emitted.
`matrix_status` preserves the matrix wording; `status` is one of `supported`,
`partial`, `not supported`, or `unknown`. `Not planned` and `Stretch` map to
`not supported`; `Unverified` maps to `unknown`.

## What it detects

- `/pps` paths, object and directory creation/deletion, truncation,
  non-blocking calls, `fcntl`, `ionotify`, `poll`, and `select` in PPS-related
  files.
- Open options: `wait`, `delta`, `deltadir`, `nopersist`, `notify`, `opens`,
  `f=`, `verbose`, `reflect`, `backlog`, `server`, `flow`, `hiwater`, `cred`,
  `crypt`, and `critical`. Unknown suffixes, including `flags`, are reported
  against C-40. Comma-separated option sets are reported against C-39.
- `.all`, `.notify`, `.server`, server client IDs, `+@`, `-@`, `#@`, `%@`,
  `*@`, `^@`, purge markers, and `@object` lines.
- Attribute deletion, `[n]`, `[-n]`, `[i]`, `[-i]`, and the `::`, `:c:`,
  `:b:`, `:n:`, `:b64:`, and `:json:` encodings.
- `pps_decoder_*`, `pps_encoder_*`, `pps.h`, `libpps`, `-lpps`, `PPS_CMD*`,
  and simple `pps` command invocations. The service-command findings use C-60
  because that row records the absence of the vendor library and ABI; the
  matrix does not have a separate ioctl row.

Every scanner feature has a fixed matrix row in `FEATURES` near the top of the
script. Start-up fails if one of those rows is absent or has an unknown status.

## False-positive controls

C/C++ and shell comments are ignored. Direct `/pps` paths, explicit API names,
and options attached to a path are non-heuristic. Bare encodings, qualifiers,
protocol markers, and general calls such as `poll()` are examined only in a
file with a `/pps` path, a PPS API, or a QPPS-style filename. Those matches are
marked `heuristic: true` in JSON and `heuristic` in Markdown. A stand-alone
option string in a PPS-related file is also heuristic.

This is deliberately a lexical scanner, not a C++ parser. Constructed paths,
macros, raw strings, generated sources, and indirect file descriptors can
require manual review. Unsupported or heuristic findings are leads for that
review, not proof that migration fails.

## Tests and evidence

Synthetic fixtures and TAP tests live in `tests/scan/`. They run through
`tests/run-tests.sh`, so `make test` includes them. Public-source scan reports,
repository URLs, commit hashes and dates, license notes, and totals live in
`docs/evidence/scan/`. No third-party source is copied into the reports.
