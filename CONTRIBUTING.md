# Contributing to Stele

Thank you for your interest. Stele is a working hackathon-stage project: `steled` runs on QNX 8.0 under QEMU, and the host tools and tests are in the repository. The README's [Status and limits](README.md#status-and-limits) lists what is not done. The most useful contributions are: answers to the open questions in [docs/PPS-COMPAT.md](docs/PPS-COMPAT.md#known-deviations-and-open-questions) from people who have used QNX 7.1 PPS, conformance gaps (a behaviour of 7.1 PPS that Stele gets wrong), tests, and corrections to the docs.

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

Follow [docs/BUILDING.md](docs/BUILDING.md). In short:

- host build and tests: `make host sim test asan` (no QNX needed); `make CC=clang host test` also has to pass;
- fuzz targets (needs clang): `make fuzz-check` replays the regression inputs; `make fuzz-run T=journal SECONDS=600` runs one target;
- Inspector browser tests: `make ui-test` (needs Playwright);
- cross-build: `source ~/qnx800/qnxsdp-env.sh && make qnx ARCH=x86_64`;
- conformance tests: run `tests/conformance/run.sh` in a QNX 8.0 QEMU guest.

You need your own QNX SDP 8.0. The free QNX Everywhere programme provides it for non-commercial use.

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

## 5. Commits and pull requests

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
