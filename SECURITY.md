# Security policy

Status: No release exists. The code runs on a Linux host and `steled` has run on a QNX 8.0 guest under QEMU, and the security design below was run in part: the non-root start (uid 450, docs/evidence/day2/pidin-nonroot.log), the `secpol` policy in a rebuilt image and the tests T-SEC-001 to T-SEC-009 (docs/evidence/secpol/), with the gaps listed in section 4. TLS, the bridge under its policy type and the fuzz campaign are not done. This document states how to report vulnerabilities and describes the security design, so that it can be reviewed.

## 1. Supported versions

| Version | Supported |
|---|---|
| `main` branch | yes, best effort |
| released versions | none yet |

When releases exist, this table will list which receive security fixes.

## 2. Reporting a vulnerability

Please do not open a public issue for a security problem.

Use GitHub's private vulnerability reporting: on the repository page, open the **Security** tab and choose **Report a vulnerability**. This creates a private security advisory visible only to you and the maintainer. Private reporting will be enabled when the repository is published.

Please include what you found, how to reproduce it, the affected component (`steled`, `stele-bridge`, `stele-replay`, `stele-inspect`), and the impact you expect. I aim to acknowledge a report within 7 days and to agree a disclosure date with you. During the hackathon period (Dec 2026) replies are best effort.

Maintainer: Priyanshu Jha (<https://github.com/CodewithJha>)

## 3. Threat model

### 3.1 Assets

| Asset | Why it matters |
|---|---|
| Integrity of PPS state (`/pps` objects) | HMI and vehicle-state decisions are made from it |
| Availability of `/pps` | every client depends on one server |
| Persistence files (`/var/stele`) | they define the state after a restart |
| Confidentiality of attribute values | values may hold user data (media history, locations) |
| The developer host running `stele-inspect` | it runs a local web server |

### 3.2 Actors and trust boundaries

| Actor | Where | Trusted? |
|---|---|---|
| Local processes on the target with access to `/pps` | target | partly: limited by file modes, the security policy and Stele's limits |
| Local processes without access | target | no |
| Anyone with write access to `/var/stele` | target | fully (this is equivalent to root over PPS state) |
| Hosts on the network between the target and the MQTT broker or the inspector | network | no |
| Web pages open in the developer's browser | host | no |

### 3.3 Threats and mitigations

| Threat | Component | Mitigation | Residual risk |
|---|---|---|---|
| A client sends malformed or huge writes to crash or exhaust `steled` | `steled` | strict parser, fuzzed (T-FZ-001); size limits on values, writes, objects and memory; bounded allocations | a client allowed to write can still fill its own objects up to the limits |
| A subscriber never reads, growing memory without bound | `steled` | per-OCB backlog with purge; global backlog cap | none beyond the caps |
| A client opens thousands of descriptors | `steled` | 200 per object and 2048 in total | a legitimate client can be refused when a hostile one holds the slots |
| Privilege escalation through `steled` | `steled` | keeps only the pathname ability, locks its ability set, runs as uid 450; security policy type `stele_t` | bugs in `steled` still run with the pathname ability |
| Unauthorised reads or writes of objects | `steled` | POSIX mode bits on every node, checked with `iofunc_check_access()` | no per-attribute access control; no `-A` ACL file |
| Tampering with persistence files | `steled` | directory owned by the `steled` user with mode `0700`; CRC32 detects accidental corruption | CRC32 is not a cryptographic check; anyone with write access to `/var/stele` can forge state; no encryption at rest (`?crypt` not planned) |
| Corrupt journal input crashing recovery | `steled` | recovery validates every length before use; fuzzed (T-FZ-003) | none known |
| Reading attribute values from the event stream | `steled` | stream off by default; `,novalues` redaction | when enabled, values travel unencrypted over UDP |
| Spoofed events misleading the inspector | `stele-inspect` | `--allow` source filter | UDP sources can be spoofed on a shared network; the inspector is a debugging aid, not a control surface |
| A web page attacking the local inspector (cross-site requests) | `stele-inspect` | binds `127.0.0.1` by default; settings changes need a per-process token and a same-origin `Origin` header; no endpoint writes to the target | exposing the server on another address is the user's choice and prints a warning |
| Eavesdropping or injection on MQTT | `stele-bridge` | outbound connections only; inbound writes deny-by-default with an allowlist; the bridge never creates objects; password read from a `0600` file | no TLS: on an untrusted network, state can be read and allowlisted attributes written; use a host-only network |
| Malformed packets from a hostile broker | `stele-bridge` | every remaining length checked against a 128 KiB cap before allocation; codec unit tests; fuzz target if time allows | none known |
| Bridge used to escalate privilege | `stele-bridge` | non-root, no abilities, own policy type `stele_bridge_t` | none known |

## 4. Least privilege and the security policy

`steled` starts with the abilities needed to attach `/pps`, then uses `procmgr_ability()` to deny and lock everything else, and switches to the `stele` user (uid and gid 450). The exact ability list is in [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) §8.

The security policy [qnx/secpol/stele.secpol](qnx/secpol/stele.secpol) defines `stele_t` (`steled`) and `stele_bridge_t` (`stele-bridge`). `stele_t` may attach `/pps` and its subtree, use the pathname and public-channel abilities, and connect to the system logger and the disk driver. `stele_bridge_t` may connect to `stele_t`. It compiles with `secpolcompile`, loads in a `secure` image and `steled` runs as `stele_t` with uid 450 (BUILDING §8, D-77). Tested on 2026-12-07 on a QNX 8.0 guest under QEMU: a non-root user and a root process outside `stele_t` cannot attach a path, mode bits are enforced, `/var/stele` is not listable by others, and another user cannot signal `steled` ([docs/evidence/secpol/](docs/evidence/secpol/)).

Known gap (D-78): under a policy the SDP gives every type a default set of unprivileged abilities, and the `-ability` deny rules did not remove them. `steled` therefore holds `fork`, `spawn`, `map_fixed` and similar abilities that it does not need. None of the privileged abilities is present. The bridge type was not run with a live bridge under the policy.

## 5. Development practices

- C11 with `-Wall -Wextra -Werror`; AddressSanitizer and UndefinedBehaviorSanitizer runs of all host tests.
- Parser, option, filter and journal-recovery fuzz targets (see [docs/TESTING.md](docs/TESTING.md) §8).
- No third-party C code at runtime. The inspector uses only the Python standard library and self-hosted fonts under the SIL Open Font License.

## 6. Known limitations

- No TLS for MQTT and no encryption of the event stream. Planned after the hackathon.
- No encryption at rest and no cryptographic integrity check of persistence files.
- No per-attribute access control.
- A `steled` restart invalidates every client descriptor (see [docs/PPS-COMPAT.md](docs/PPS-COMPAT.md) deviation D-10).
