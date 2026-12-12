# Contributing to Stele

Thank you for your interest. Stele is a working hackathon-stage project: `steled` runs on QNX 8.0 under QEMU, and the host tools and tests are in the repository. The README's [Honest limits](README.md#honest-limits) lists what is not done. The most useful contributions are: answers to the open questions in [docs/PPS-COMPAT.md](docs/PPS-COMPAT.md#known-deviations-and-open-questions) from people who have used QNX 7.1 PPS, conformance gaps (a behaviour of 7.1 PPS that Stele gets wrong), tests, and corrections to the docs.

Maintainer: Priyanshu Jha (<https://github.com/CodewithJha>)

## 1. The clean-room rule

Stele is a clean-room implementation of behaviour described in public QNX documentation. This rule protects the project and its users, and it is not negotiable.

- **Only public documentation.** Behaviour must come from the public QNX SDP 7.1 PPS Developer's Guide (<https://www.qnx.com/developers/docs/7.1/com.qnx.doc.pps.developer/>), other public QNX documentation, or observation of Stele's own behaviour.
- **No QNX source code**, leaked or otherwise, may be read for the purpose of writing Stele, quoted in an issue or pull request, or added to the repository.
- **No reverse engineering** of QNX binaries or libraries (`pps`, `libpps`, or anything else): no disassembly, decompilation or tracing of their internals to derive Stele's behaviour.
- **Nothing from the SDP in the repository.** No headers, libraries, tools, binaries, generated images or copied documentation text beyond short quotations with a link.
- **QPP is not vendored.** The QNX POSIX Publish Subscribe project is used only through its public interface and built from its own repository by each user.
- **Cite your source.** A pull request that changes PPS-compatible behaviour links the documentation page it is based on, or states that the documentation is silent and adds an open question.

If you have had access to QNX PPS source code, please do not contribute code to the PPS-compatible parts of Stele. Documentation fixes and tests based on public docs are still welcome.

## 2. Development setup

Follow [docs/BUILDING.md](docs/BUILDING.md). You can do most of the work without QNX.

### Quick start on a plain Linux host

You need a C compiler (gcc or clang), GNU make and Python 3.10 or newer. Ubuntu 22.04 and 24.04 are the reference hosts ([BUILDING.md section 3.1](docs/BUILDING.md#31-supported-hosts)); other Linux distributions should work but are not tested, and macOS is not a supported host.

```sh
git clone https://github.com/CodewithJha/stele.git
cd stele
make host sim test      # builds the core and tools, runs every host test (about a minute and a half on an 8-core machine)
```

Everything below is host-only and needs no QNX, no network and no root: the portable core in `src/`, the journal and its power-cut model, the MQTT bridge (against an in-process fake broker; a real Mosquitto is used only if it is installed), `stele-replay`, `stele-sim`, the Inspector server, the fuzz seeds and the unit tests. The real `/pps` resource manager in `src/qnx/`, the conformance suite in `tests/conformance/`, the demo apps and the image scripts in `qnx/` need your own QNX SDP 8.0 and a guest. Issues that need one carry the `qnx-target-needed` label.

### More checks

- host build and tests: `make host sim test asan`; `make CC=clang host test` also has to pass;
- fuzz targets (needs clang): `make fuzz-check` replays the regression inputs; `make fuzz-run T=journal SECONDS=600` runs one target;
- Inspector browser tests: `make ui-test` (needs Playwright);
- cross-build: `source ~/qnx800/qnxsdp-env.sh && make qnx ARCH=x86_64`;
- conformance tests: run `tests/conformance/run.sh` in a QNX 8.0 QEMU guest.

For the cross-build and the guest you need your own QNX SDP 8.0. The free QNX Everywhere programme provides it for non-commercial use. Nothing from it may be committed.

### What CI runs

Three workflows in `.github/workflows/` run on pushes to `master` and on pull requests (Pages runs on pushes to `master` and by hand). Each job can be reproduced locally:

| Workflow and job | What it does | Run it locally |
|---|---|---|
| `ci.yml`, `host` (gcc and clang matrix) | Builds the core, tools and simulator and runs every host test, once with `CC=gcc` and once with `CC=clang`, Python 3.12 | `CC=gcc make -j host sim test`, then `make clean` and `CC=clang make -j host sim test` |
| `ci.yml`, `asan` | Builds and runs the tests under AddressSanitizer and UndefinedBehaviorSanitizer with clang | `CC=clang make -j asan` |
| `ci.yml`, `docker` | Builds the host `Dockerfile`, runs the tests in the image, then runs the demo script in it | `docker build -t stele-host .`, `docker run --rm stele-host`, `docker run --rm stele-host demo/run-demo.sh --no-serve` |
| `ci.yml`, `codelab` | Exports the codelab with the QNX fork of `claat` and checks that the export has steps | `sh codelab/build.sh`, then `grep -c '<google-codelab-step' codelab/build-html/stele-pps-on-qnx8/index.html` (needs git and Go; `CLAAT_SRC` picks where the QNX tools repository is cloned) |
| `codeql.yml`, `Analyze (C)` | CodeQL analysis of the C code, after `make host` (also weekly) | Runs on GitHub only. Locally, `make host` is the build it analyses, and `make asan` catches many of the same memory errors |
| `pages.yml`, `build` and `deploy` | Checks the figures on the site against the evidence files, exports the codelab, assembles the site and publishes it | `python3 site/check-numbers.py`, `sh codelab/build.sh`, `sh site/build.sh _site` (the deploy step runs on GitHub only) |

Before you open a pull request, `make host sim test asan` and `CC=clang make host test` cover the first two jobs.

## 3. Code rules

### C (core, QNX layer, tools)

- C11. Every file compiles with `-std=c11 -Wall -Wextra -Werror` on gcc and clang (host) and on `qcc` (target).
- The portable core (`src/attr.c`, `tree.c`, `delta.c`, `journal.c`, `opts.c`) must not include any QNX header. This is checked by `make host`.
- Public names start with `stele_`. Everything else is `static`.
- Check every return value. Report errors as errno values, as listed in [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) §13.
- Every allocation is bounded by a limit from ARCHITECTURE §10. Never allocate based on an unchecked length from a client, a file or the network.
- No variable-length arrays. No recursion over client-controlled depth.
- Locks follow ARCHITECTURE §7.2: no lock held across `MsgReply()` or any wait for a client.

### Python (test drivers, inspector server)

- Python 3.10 or newer, standard library only.

### Web UI (inspector)

- Plain HTML, CSS and JavaScript (ES2020 modules), no framework and no runtime dependency.
- Every visual decision follows [docs/DESIGN.md](docs/DESIGN.md). Changes to the look start as a change to that file.

## 4. Tests

- Every behaviour change comes with a test. Every bug fix comes with a test that failed before the fix.
- Test IDs follow [docs/TESTING.md](docs/TESTING.md) §2. Numbers are never reused.
- Results in issues and pull requests are reported as counts from Stele's own tests. Do not post performance evaluations or comparisons of QNX-provided software; the QNX licence does not allow it.

### Adding a compatibility test

1. Find the public documentation page that describes the behaviour and note its URL.
2. Add or update the row in [docs/PPS-COMPAT.md](docs/PPS-COMPAT.md): feature, documented behaviour in your own words, Stele status, deviation, test ID.
3. Add the test to `tests/conformance/` with that ID in its TAP description (`ok N - T-XXX-NNN description`).
4. Run the suite in a QNX 8.0 QEMU guest and attach the log (or the relevant lines) to the pull request.
5. If the documentation does not settle the behaviour, add an open question (`Q-NN`) instead of guessing silently.

## 5. Issues, commits and pull requests

### Finding and claiming an issue

- Start with the [good first issue](https://github.com/CodewithJha/stele/labels/good%20first%20issue) label. Those are small, host-only and doable in an afternoon. The pinned roadmap issue lists everything open.
- To claim an issue, leave a short comment saying you are taking it. If nobody has heard from you after two weeks, the maintainer may hand it to someone else. Having an issue claimed does not stop you from asking questions in it.
- Open a draft pull request early if you want feedback. Reference the issue (`Fixes #N`).
- Questions about behaviour that the public QNX documentation does not settle belong in the open questions of [docs/PPS-COMPAT.md](docs/PPS-COMPAT.md#known-deviations-and-open-questions), as a conformance issue.

### Labels

| Label | Meaning |
|---|---|
| `good first issue`, `help wanted` | Small and well described; or the maintainer would like outside help |
| `bug`, `enhancement`, `documentation`, `tests` | The kind of change |
| `conformance` | Stele differs from documented PPS 7.x behaviour, or a row of PPS-COMPAT lacks a test |
| `area:steled`, `area:inspector`, `area:bridge`, `area:replay`, `area:tooling/ci` | Which part of the repository |
| `difficulty:easy`, `difficulty:medium`, `difficulty:hard` | A few hours; a day or two; a week or more |
| `host-only` | Can be done and tested on a plain Linux host |
| `qnx-target-needed` | Needs a QNX 8 guest or hardware and your own SDP |
| `discussion` | An open question or a tracking issue |

### Commits and pull requests

- Small commits, one logical change each.
- The subject is one imperative sentence, capitalised, at most 72 characters, no trailing full stop and no type prefix. Look at `git log --oneline` for the tone: `Make client fsync() work on the steled mount`, `Add the detached soak driver and result generator`.
- The body, when there is one, explains why, not what.
- Evidence files committed under `docs/evidence/` are raw output; say in the commit which command produced them.
- Pull requests describe the change, link the documentation used, list the tests added, and say how they were run.

### Developer Certificate of Origin

External contributions must be signed off under the Developer Certificate of Origin 1.1 (<https://developercertificate.org/>). Signing off certifies that you wrote the change or otherwise have the right to submit it under the project's licence. Use `git commit -s`, which adds a `Signed-off-by:` line with your name and e-mail address.

## 6. Licence

Stele is licensed under the Apache License 2.0. By contributing, you agree that your contribution is licensed under the same terms ([LICENSE](LICENSE), section 5).

## 7. Conduct and security

This project follows the [Code of Conduct](CODE_OF_CONDUCT.md). Be respectful and specific, assume good faith, and keep discussions about the code and the documentation.

Do not report security problems in public issues. Follow [SECURITY.md](SECURITY.md).
