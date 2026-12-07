# Building and running Stele

Status: **Host parts run, target parts planned.** Section 4 (host build and tests) and section 9 (host tools) were followed on a Linux host and work; the clean-clone log is [evidence/day3/clean-clone-host.log](evidence/day3/clean-clone-host.log). Sections 5 to 8 and 10 (cross-build, QEMU, `steled`, security policy, SDP checks) have **not** been run: the QNX SDP is not installed on my development host, and `make qnx`, `make image`, `qnx/` and `steled` do not exist yet. Anything about QNX tools that I have not checked on SDP 8.0 is marked "to be verified against SDP 8.0". Logs of real runs go into [docs/evidence/](evidence/README.md).

Target of record for the hackathon: **QNX SDP 8.0, QEMU x86_64 guest built with `mkqnximage`, toolchain `qcc` (GCC-based) from the SDP.**

Contents

1. [What you need](#1-what-you-need)
2. [Obtaining the QNX SDP](#2-obtaining-the-qnx-sdp)
3. [Host prerequisites](#3-host-prerequisites)
4. [Host build and tests](#4-host-build-and-tests)
5. [Cross-building for QNX 8.0](#5-cross-building-for-qnx-80)
6. [QEMU target](#6-qemu-target)
7. [Running Stele on the target](#7-running-stele-on-the-target)
8. [Security policy](#8-security-policy)
9. [Host tools](#9-host-tools)
10. [Day 1 checks](#10-day-1-checks)
11. [Troubleshooting](#11-troubleshooting)
12. [Clean-clone dry run](#12-clean-clone-dry-run)

## 1. What you need

| Item | Required for | Cost |
|---|---|---|
| x86-64 Linux host, Ubuntu 22.04 or 24.04 recommended | everything | free |
| QNX SDP 8.0 through a QNX Everywhere licence | cross-building and the QEMU image | free for non-commercial use |
| QEMU (`qemu-system-x86_64`), KVM if available | running the target | free |
| GNU make, gcc or clang, git | building | free |
| clang with libFuzzer (or AFL++) | fuzzing on the host | free |
| Python 3.10 or newer | test drivers, `stele-inspect` | free |
| Mosquitto broker and clients | MQTT bridge demo | free |

No paid service, API key or proprietary tool is needed beyond the free SDP licence.

## 2. Obtaining the QNX SDP

This repository does not contain, and will never redistribute, any part of the QNX SDP: no headers, libraries, tools, binaries or generated system images. Each user obtains the SDP from QNX under their own licence.

1. Create a myQNX account (sign-up is linked from the QNX Everywhere page in step 2).
2. Request a free non-commercial QNX Everywhere licence: <https://qnx.software/en/developers/get-started/qnx-everywhere>. The licence can take up to about an hour to appear in the account.
3. Download QNX Software Center (QSC) for Linux from the myQNX downloads area and install it.
4. Start QSC, sign in with your myQNX credentials, and install **QNX Software Development Platform 8.0** with the licence from step 2. The default install directory used in this guide is `~/qnx800`; adjust paths if yours differs.
5. In every shell where you build for QNX, load the SDP environment:

```sh
source ~/qnx800/qnxsdp-env.sh
echo "$QNX_HOST" "$QNX_TARGET"
which qcc mkqnximage
```

`qnxsdp-env.sh` sets `QNX_HOST`, `QNX_TARGET` and `PATH` so that `qcc`, `mkqnximage` and the other SDP tools are found.

Some users report that QSC sign-in is the step most likely to fail. The QNX Developer forums and the QNX Discord linked from the hackathon resources page are the places to ask.

## 3. Host prerequisites

### 3.1 Supported hosts

| Host | Status for SDP 8.0 | Status for Stele's scripts |
|---|---|---|
| Ubuntu 22.04 LTS, 24.04 LTS (x86-64) | officially supported SDP host | the reference host |
| RHEL 9 (x86-64) | officially supported SDP host | expected to work, untested |
| Windows 10/11 (x86-64) | officially supported SDP host | host-only parts may work under WSL; not a goal |
| Debian 12 or 13 | not on the supported list | unofficial; may work; fallback is an Ubuntu 22.04 container or chroot (unverified) |
| macOS, any ARM host | not supported by SDP 8.0 | not supported; QNX publishes its own guidance for macOS through Docker |

### 3.2 Packages (Ubuntu)

```sh
sudo apt update
sudo apt install build-essential clang lld make git python3 \
                 qemu-system-x86 qemu-utils \
                 mosquitto mosquitto-clients
```

Optional: `afl++` for a second fuzzer, `shellcheck` for the test scripts.

### 3.3 KVM

`mkqnximage` QEMU images run much faster with KVM.

```sh
ls -l /dev/kvm                        # must exist
groups | grep -w kvm || sudo usermod -aG kvm "$USER"   # then log out and in
```

If the host is itself a virtual machine, KVM needs nested virtualisation enabled by the provider. Without it, QEMU falls back to software emulation (TCG). TCG works but is several times slower, so boot takes longer and timing-sensitive demos (the priority demo) become less meaningful. Whether `mkqnximage --run` selects KVM automatically or needs an option is to be verified against SDP 8.0; with plain QEMU the options are `-accel kvm` or `-accel tcg`.

## 4. Host build and tests

The portable core and the host tools have no QNX dependency, so this part works on any Linux host without the SDP. Checked on Debian 13 with gcc 14 and clang, Python 3.13 (see the clean-clone log).

```sh
git clone https://github.com/CodewithJha/stele.git
cd stele

make host            # builds build/host/libstelecore.a, stele-bridge, stele-replay and the test binaries
make sim             # builds build/host/bin/stele-sim and build/host/bin/stele-replay
make test            # builds if needed, then runs every C test (TAP) and the Python tests in tests/py/
make asan            # same tests with AddressSanitizer and UndefinedBehaviorSanitizer (about 10 minutes)
make CC=clang host test   # same with clang
make ui-test         # headless-browser tests of the inspector; needs the Python package playwright and Chrome,
                     # otherwise prints 4 TAP SKIP lines and exits 0
make fuzz            # builds the libFuzzer targets in build/fuzz/ (needs clang with libFuzzer; says so and skips otherwise)
make fuzz-run T=attr SECONDS=600    # runs one fuzz target for 10 minutes (target names: the fuzz_*.c files in tests/fuzz/)
make clean           # removes build/
```

`make test` and `make asan` print one count line per test program and a `TOTAL tests run ...` line. On the last fresh run (gcc) the total was 182 tests, 179 passed, 0 failed, 3 skipped: T-PER-017 and T-PER-018 need the QNX target, and T-BRG-032 needs a real Mosquitto broker. Without Mosquitto installed it is skipped.

Compiler flags for every C file: `-std=c11 -Wall -Wextra -Werror -O2`, plus `-g` for test builds. The core compiles without warnings with gcc and with clang (NFR-10 in [PRD.md](PRD.md)); `make CC=clang host test` was run.

Build outputs go to `build/`, which `.gitignore` lists (together with `__pycache__/` and `*.pyc`).

## 5. Cross-building for QNX 8.0

**Not run.** The `qnx` and `image` make targets, `qnx/` and `steled` do not exist yet; this section is the intended workflow.

```sh
source ~/qnx800/qnxsdp-env.sh
make qnx ARCH=x86_64         # build/x86_64/steled, stele-bridge, stele-replay, demo apps
make qnx ARCH=aarch64le      # optional build check, not part of the hackathon target
```

The `qnx` target calls `qcc` with the variant for the architecture:

| `ARCH` | `qcc` variant | Status |
|---|---|---|
| `x86_64` | `-Vgcc_ntox86_64` | target of record |
| `aarch64le` | `-Vgcc_ntoaarch64le` | optional build check on Day 4 |

`qcc -V` lists the variants installed with the SDP. Whether socket functions need `-lsocket` on 8.0 is to be verified against SDP 8.0; the `Makefile` will add it only if needed.

## 6. QEMU target

### 6.1 Build and boot a stock image

```sh
source ~/qnx800/qnxsdp-env.sh
mkdir -p ~/stele-vm && cd ~/stele-vm
mkqnximage --help                     # read the options for your SDP version first
mkqnximage --type=qemu --arch=x86_64 --build
mkqnximage --run
```

`mkqnximage` creates the image in the current directory. The exact options for SSH, networking and adding files differ between SDP releases and are to be verified against SDP 8.0 with `mkqnximage --help`. The default user names and passwords of the generated image are listed in its output and documentation; they are not repeated here.

### 6.2 Path A: copy Stele into a running guest (works with a stock image)

```sh
# Host
GUEST=<guest address shown by mkqnximage>
scp build/x86_64/steled build/x86_64/stele-bridge build/x86_64/stele-replay root@$GUEST:/tmp/
scp qnx/stele-start.sh root@$GUEST:/tmp/
```

### 6.3 Path B: image with Stele built in (planned)

`make image` will wrap `mkqnximage` and add:

- the binaries under `/usr/sbin` (`steled`) and `/usr/bin` (`stele-bridge`, `stele-replay`, demo apps);
- `qnx/stele-start.sh`, run from the image's start-up script;
- a `stele` user and group with ID 450, and `/var/stele` owned by them with mode `0700`;
- `/etc/stele/bridge.conf` from `qnx/bridge.conf`;
- the compiled security policy (§8), if enabled.

The mechanism (`mkqnximage` snippet directories or a custom `image.build` passed to `mkifs`) is to be verified against SDP 8.0 on Day 2. The planned files are `qnx/image.build` and `qnx/mkqnximage/` snippets.

### 6.4 Networking

Stele's examples assume the guest reaches the host at `10.0.2.2`, which is the host address under QEMU user-mode networking. If the `mkqnximage` QEMU setup uses a bridged or TAP network instead, use the host's address on that network everywhere `10.0.2.2` appears (`steled -e`, `bridge.conf`). To find it from the guest, look at the default route (`route show` or `netstat -rn`, to be verified against SDP 8.0).

## 7. Running Stele on the target

### 7.1 Manual start (Path A)

```sh
# Guest, as root
mkdir -p /var/stele
chown 450:450 /var/stele
chmod 700 /var/stele
/tmp/steled -m /pps -p /var/stele -S group:50 -U 450:450 -n qemu1 -e udp:10.0.2.2:5599 -D -v &

ls /pps
mkdir -p /pps/demo
echo "temp_c:n:21.5" >> /pps/demo/hello
cat /pps/demo/hello
pidin -p steled        # the user column should show 450, not 0 (exact pidin options to be verified)
```

Expected output of `cat` (planned):

```text
@hello
temp_c:n:21.5
```

### 7.2 Start at boot with restart (Path B)

`qnx/stele-start.sh` (planned) runs `steled` in the foreground in a loop. If `steled` exits with a non-zero status or is killed, the script writes a line to the system log and starts it again after 200 ms. An orderly `SIGTERM` stops the loop. QNX's System Launch and Monitor (`slm`) could replace the loop; whether `slm` is available and suitable in the 8.0 QEMU image is to be verified against SDP 8.0.

### 7.3 The bridge

```sh
# Host
mosquitto -c demo/mosquitto.conf        # listener 1883 on all interfaces, anonymous, lab use only
mosquitto_sub -h 127.0.0.1 -t 'stele/qemu1/state/#' -v

# Guest
stele-bridge -c /etc/stele/bridge.conf -D -v
```

## 8. Security policy

`qnx/secpol/stele.secpol` (planned) defines the types `stele_t` and `stele_bridge_t` and the abilities each may use (see [SECURITY.md](../SECURITY.md) §4). The intended workflow:

```sh
# Host or guest, with the SDP tools
secpolcompile -o stele.secpol.bin qnx/secpol/stele.secpol
```

How a compiled policy is loaded at boot on 8.0 (and whether `mkqnximage` has an option for it), and how a process is started in a given type, are to be verified against SDP 8.0 on Day 4. Until then, `steled` drops privileges itself with `procmgr_ability()` and `-U`, which works without a policy.

## 9. Host tools

All commands here are run from the repository root after `make host sim`. They need only Python 3 (standard library) and the built binaries. They were run on the host; none has been run against a QNX target.

```sh
# Simulator: scripted HVAC, media or flood scenario; writes events and a recording (not QNX, see D-40)
build/host/bin/stele-sim hvac --seed 7 --duration 12 --events file:/tmp/ev.jsonl --record /tmp/hvac.stelerec

# Replay: print what a recording would write (dry run), or write it into a /pps mount
build/host/bin/stele-replay -n -s 0 tests/data/hvac-session.stelerec
build/host/bin/stele-replay -s 1 -m /pps tests/data/hvac-session.stelerec     # target only, not run

# Bridge dry run: reads objects under the configured mount and prints what it would publish
build/host/bin/stele-bridge -c bridge.conf -n -D -v      # bridge.conf: see BRIDGES.md section 5; qnx/bridge.conf does not exist yet

# Inspector (Python standard library only)
python3 tools/stele-inspect/server.py --udp 0.0.0.0:5599 --http 127.0.0.1:8088 --label qemu-x86_64
# open http://127.0.0.1:8088
# Replay a recording in the inspector instead of listening: server.py --replay FILE [--speed N] [--loop]
# Send a recording over UDP to a running inspector:        python3 tools/stele-inspect/feed.py FILE

# If the host firewall blocks UDP from the guest (Ubuntu with ufw enabled; not tested here)
sudo ufw allow 5599/udp
```

`stele-sim`, `stele-replay -n`, `stele-bridge -n`, `server.py` and `feed.py` were run (the codelab capture is [evidence/codelab/host-steps.log](evidence/codelab/host-steps.log)). The `stele-bridge` dry run needs a mount directory with object files and an empty `.all?delta` file in it, as the codelab shows; there is no `/pps` on a plain host. The inspector's `--serial` option is refused ("not implemented in this build"). The browser tests need `make ui-test` with Playwright, which was not installed on the machine used for this guide, so that target only printed its 4 skips here.

## 10. Day 1 checks

These checks confirm the project's premise and the toolchain. Their raw output will be saved under `docs/evidence/day1/` (the planned file names are listed in [evidence/README.md](evidence/README.md)).

```sh
source ~/qnx800/qnxsdp-env.sh
qcc -V 2>&1 | head
find "$QNX_TARGET" -iname '*pps*' | sort
ls "$QNX_TARGET"/x86_64/usr/sbin "$QNX_TARGET"/x86_64/usr/bin 2>/dev/null | grep -i pps || echo "no pps binaries found"
find "$QNX_TARGET" -path '*include*' -name 'pps.h'
```

If a `pps` service binary turns out to exist in SDP 8.0, the README's premise changes and the README, PRD and video script are updated the same day. Stele's other value (crash-safe persistence, bridges, inspector) stays, but the framing would change.

## 11. Troubleshooting

All entries are **unverified**: they list likely problems and first things to try, not observed failures.

| Symptom | Likely cause | First thing to try |
|---|---|---|
| QSC sign-in fails | myQNX credentials, network, or a QSC issue | sign in on the website first; ask on the QNX forums or Discord |
| SDP 8.0 not offered in QSC | licence not yet active | wait up to an hour after the QNX Everywhere request |
| `qcc: command not found` | environment not loaded | `source ~/qnx800/qnxsdp-env.sh` in the same shell |
| `qcc` cannot find a variant | wrong `ARCH` or target not installed | `qcc -V`; install the target in QSC |
| QEMU: `Could not access KVM kernel module` | no KVM or no permission | check `/dev/kvm`; join the `kvm` group; or use TCG |
| Guest very slow | TCG emulation | enable nested virtualisation or use a bare-metal host |
| `steled: resmgr_attach: Operation not permitted` | started without the pathname ability | start as root (it drops privileges itself) or with the security policy type |
| `steled: /var/stele: locked by pid N` | another `steled` running on the same directory | stop it, or use a different `-p` |
| `steled` refuses to start: `snapshot invalid` | damaged persistence files | inspect `/var/stele`; start with `-R` to quarantine them and start empty |
| No events in the inspector | wrong host address, firewall, or `-e` missing | check `steled -e`; check the guest's route to the host; allow UDP 5599 |
| Bridge stays in `backoff` | broker not reachable from the guest | Mosquitto 2.x listens on loopback by default; use the demo config |
| `python3: SyntaxError` in the inspector | Python older than 3.10 | install Python 3.10 or newer |

## 12. Clean-clone dry run

On Dec 13, the whole guide is followed from a fresh clone in a new directory, on a host where the SDP is installed but nothing from earlier sessions is reused. Every step that needs a correction is fixed in this file the same day. The checklist:

1. `git clone` into a new directory; no files copied from the working tree.
2. §4 host build and tests pass.
3. §5 cross-build succeeds for `x86_64`.
4. §6 image builds and boots; §7 manual start works; `cat` output matches.
5. Conformance suite runs on the guest and its log is saved to `docs/evidence/`.
6. Inspector shows live events; bridge publishes to Mosquitto.
7. Time taken and any deviations noted in `docs/evidence/dry-run.md`.
