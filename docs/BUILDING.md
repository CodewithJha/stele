# Building and running Stele

Status: **Host and QNX parts run (2026-12-07).** Sections 4 and 9 (host) and sections 5, 6, 7.1, 7.2 and 10 (cross-build, QEMU, `steled`, restart script, SDP checks) were followed on this host and on a QNX 8.0 x86_64 guest under QEMU (TCG, no KVM access). The logs are in [evidence/](evidence/README.md). Day 4 added Path B (`qnx/build-image.sh`, §6.3), the security policy (§8) and the bridge on the guest (§7.3, against a test broker, not Mosquitto). Not run: the AArch64 target (only a build check ran), a real Mosquitto broker. Anything about QNX tools that no log covers is marked "to be verified against SDP 8.0".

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
make fuzz-run T=attr SECONDS=600    # runs one fuzz target for 10 minutes (target names: the fuzz_*.c files in tests/fuzz/;
                                    # work files go to /tmp/stele-fuzz, change with FUZZ_WORK=)
make fuzz-check      # replays the committed fuzz seeds and regression inputs once (see docs/TESTING.md section 8)
make clean           # removes build/
```

`make test` and `make asan` print one count line per test program and a `TOTAL tests run ...` line. On the last fresh run (gcc) the total was 222 tests, 220 passed, 0 failed, 2 skipped: T-PER-017 and T-PER-018 need the QNX target. T-BRG-032 needs a `mosquitto` binary (with `mosquitto_sub` and `mosquitto_pub`; `/usr/sbin` is searched too) and is skipped without one; it starts its own broker from `tests/support/mosquitto-test.conf` on a free loopback port and stops it again.

Compiler flags for every C file: `-std=c11 -Wall -Wextra -Werror -O2`, plus `-g` for test builds. The core compiles without warnings with gcc and with clang (NFR-10 in [PRD.md](PRD.md)); `make CC=clang host test` was run.

Build outputs go to `build/`, which `.gitignore` lists (together with `__pycache__/` and `*.pyc`).

## 5. Cross-building for QNX 8.0

Run on 2026-12-07 with SDP 8.0 (`qcc` 12.2.0).

```sh
source ~/qnx800/qnxsdp-env.sh        # sets QNX_HOST and QNX_TARGET, puts qcc on PATH
make qnx                             # QNX_ARCH=x86_64 is the default
make qnx QNX_ARCH=aarch64le          # optional build check
```

`make qnx` writes to `build/qnx-$(QNX_ARCH)/bin/`: `steled`, `stele-bridge`, `stele-replay`, `stele-sim`, `ppsprobe`, and one `demo-<dir>-<name>` binary per file in `demo/*/` (for example `demo-hvac-hvac-sim`). It compiles the portable core and `src/qnx/` with `qcc -V<variant> -Wall -Wextra -Werror`. `make qnx-clean` removes the directory. The host targets (`make host test asan`) do not compile `src/qnx/`.

| `QNX_ARCH` | `qcc` variant | Status |
|---|---|---|
| `x86_64` | `-Vgcc_ntox86_64` | target of record; all binaries build, `steled` runs |
| `aarch64le` | `-Vgcc_ntoaarch64le` | all binaries build (checked 2026-12-07); never run |

Notes from the 8.0 build (D-65): link with `-lsocket -lm`; the QNX layer is compiled with `-std=gnu11` and the core with `-std=c11`.

## 6. QEMU target

### 6.1 Build and boot a stock image

Run on 2026-12-07. `mkqnximage` creates the image in the current directory.

```sh
source ~/qnx800/qnxsdp-env.sh
ssh-keygen -t ed25519 -N '' -f ~/.ssh/stele_vm_key             # key for the guest's root login
mkdir -p ~/stele-vm && cd ~/stele-vm
mkqnximage --type=qemu --arch=x86_64 --noprompt \
           --users=root:qnxuser --ssh-ident=$HOME/.ssh/stele_vm_key.pub --build
```

`--users=root:qnxuser` gives root a login (the first attempt with `--users=stele` left root without one, and the guest's PAM configuration then refused root over SSH). The image is `output/ifs.bin` plus `output/disk-qemu.vmdk`. The exact image contents are generated by the SDP and are not stored in this repository.

`mkqnximage --run` did not work on this host: it printed `Cannot find brctl` because it sets up a bridge. Use the script in this repository instead, which starts plain QEMU with user-mode networking:

```sh
qnx/run-qemu.sh ~/stele-vm 2222        # serial console in ~/stele-vm/serial.log; stop with: kill $(cat ~/stele-vm/qemu.pid)
ssh -i ~/.ssh/stele_vm_key -p 2222 root@127.0.0.1
```

The script uses KVM when `/dev/kvm` is writable and TCG otherwise. On this host `/dev/kvm` exists but is root-only, so every run so far used TCG. The guest reaches "Startup complete" about 45 s after QEMU starts. Guest facts that matter for the scripts: the shell is `sh`/`ksh`; there is no `kill` or `ps` (use `slay` and `pidin`); `/tmp` is on the qnx6 data partition; the image has `awk`, `sed`, `sort`, `cmp`, `od`, `curl`, `timeout`, `on`, `scp` and `sshd`. The boot log is [evidence/day2/boot.log](evidence/day2/boot.log).

### 6.2 Path A: copy Stele into a running guest (works with a stock image)

```sh
# Host, from the repository root
scp -i ~/.ssh/stele_vm_key -P 2222 build/qnx-x86_64/bin/steled build/qnx-x86_64/bin/ppsprobe \
    tests/conformance/run.sh tests/conformance/persist.sh qnx/stele-start.sh root@127.0.0.1:/tmp/
ssh -i ~/.ssh/stele_vm_key -p 2222 root@127.0.0.1 chmod +x /tmp/steled /tmp/ppsprobe /tmp/stele-start.sh
```

### 6.3 Path B: image with Stele built in

Run on 2026-12-07 (D-88). `qnx/build-image.sh` runs `make qnx`, then `mkqnximage` with snippet files, and writes the image to `build/image` (not committed). See [qnx/README.md](../qnx/README.md) for options.

```sh
source ~/qnx800/qnxsdp-env.sh
qnx/build-image.sh -d build/image
qnx/check-image.sh build/image 2222 ~/.ssh/stele_vm_key
```

The image contains:

- the binaries (`steled`, `stele-bridge`, `stele-replay`, `stele-sim`, `ppsprobe`, `torture`, the demo apps) in `/system/bin`, and `qnx/stele-start.sh` and `qnx/stele-check.sh` next to them;
- the test scripts (`run.sh`, `persist.sh`, `killtorture.sh`, `sec.sh`, `lim.sh`, `rpl.sh`) in `/system/share/stele/tests`;
- `/var/stele` with owner and group 450 and mode `0700`;
- a line at the end of the boot script that starts `stele-start.sh -m /pps -p /var/stele -S group:50 -n image` (as `-U 450:450`, or in type `stele_t` under a policy) and waits for `/pps`.

Not in the image: a `/etc/stele/bridge.conf` (the bridge is started by hand), a `stele` entry in the user database (the ID 450 is used as a number).

Boot check of the image without a policy, run once for real: [evidence/image/boot-check-nopolicy.tap](evidence/image/boot-check-nopolicy.tap): `steled` was running from boot as uid and gid 450, `ls /pps` worked, a value written and read back, and after `kill -9` the boot script started it again. The image boots to `ssh` in about 25 s under TCG.

### 6.4 Networking

With `qnx/run-qemu.sh` the guest uses QEMU user-mode networking: the host is `10.0.2.2` from the guest, and the guest's SSH port is forwarded to `127.0.0.1:<port>` on the host. Stele's examples (`steled -e udp:10.0.2.2:5599`, `bridge.conf`) assume this. The UDP event stream to the host ran once this way on 2026-12-07 (D-76): `steled -e udp:10.0.2.2:5599` on the guest, `python3 tools/stele-inspect/server.py --udp 0.0.0.0:5599` on the host; with a bridged or TAP network, use the host's address on that network instead.

## 7. Running Stele on the target

### 7.1 Manual start (Path A)

```sh
# Guest, as root. steled creates /var/stele, hands it to uid 450 and drops privileges itself.
/tmp/steled -m /pps -p /var/stele -S group:50 -U 450:450 -n qemu1      # daemonizes
# for a foreground run with a log: /tmp/steled -D -v -m /pps -p /var/stele -e file:/tmp/ev.jsonl

ls -a /pps
mkdir -p /pps/demo
echo "temp_c:n:21.5" >> /pps/demo/hello
cat /pps/demo/hello
pidin -p steled -F '%a %N uid=%U gid=%V euid=%W'     # uid 450
```

Output of `cat`, as run ([evidence/day2/first-run.log](evidence/day2/first-run.log)):

```text
@hello
temp_c:n:21.5
```

Stop with `slay -s TERM steled` (orderly: snapshot written, journal emptied). Options: `-m` mount, `-p` state directory, `-S always|group:<ms>|none`, `-U uid:gid`, `-L key=value,...` limits, `-t` threads, `-P` priority, `-e` event sink, `-n` label, `-R` quarantine bad persistence files, `-D` foreground, `-v` verbose. Exit status 2 means a fatal configuration error (for example the lock is held); `qnx/stele-start.sh` does not retry it.

`procmgr_daemon()` returns a positive value (8) on success on SDP 8.0, so only a negative return is an error (D-63).

### 7.2 Start at boot with restart

`qnx/stele-start.sh` runs `steled -D` in a loop. If `steled` exits with a status other than 0 or 2, or is killed, it writes a line to `/tmp/steled.log` (`STELE_LOG`) and starts it again after 0.2 s (`STELE_RESTART_DELAY`). Exit status 0 (orderly `SIGTERM`) and 2 (configuration error) end the loop. Run as root: `STELED=/tmp/steled sh /tmp/stele-start.sh -m /pps -p /var/stele &`. `tests/conformance/persist.sh` exercises it ([evidence/target/persist-2026-12-07.tap](evidence/target/persist-2026-12-07.tap)). Path B puts it into the image's boot script (§6.3, checked by `qnx/check-image.sh` with a `kill -9`, T-SEC-005). QNX's System Launch and Monitor (`slm`) is not used.

### 7.2a Target tests

```sh
# Guest, as root, after copying the files (§6.2)
cd /tmp && sh run.sh > conformance.tap      # 40 TAP lines; starts its own steled on /pps-test, state in /tmp/stele-test
cd /tmp && sh persist.sh > persist.tap      # orderly restart and kill -9, 9 checks
```

The runner starts its own `steled` on `/pps-test`, so a running `steled` on `/pps` is not disturbed. It takes about 75 s under TCG.

The torture runs: `BUDGET=900 sh /tmp/killtorture.sh` on the guest (T-PC-010, needs `/tmp/steled` and `/tmp/torture`), and on the host `python3 tests/powercut/qemu_torture.py --vm ~/stele-vm --port 2222 --sync always --budget 600 --log OUT.log` (T-PC-020; `--sync group:50` for T-PC-021). The script boots, kills and reboots the guest from the same disk and needs `/tmp/stele_vm_key`. `qnx/run-qemu.sh` opens the disk as raw (D-75).

### 7.3 The bridge

The bridge was run on the guest against `tests/support/minibroker.py` (D-86) and, in Phase I1, against Mosquitto 2.0.21 installed with `sudo apt-get install -y mosquitto mosquitto-clients` (the package's system service is not needed; run the broker yourself). The guest suite against Mosquitto: `tests/conformance/brg_target.py --broker mosquitto --long` (port 1883). By hand:

```sh
# Host
mosquitto -c tests/support/mosquitto-test.conf   # listener 1883 0.0.0.0 and allow_anonymous true (Mosquitto 2.x needs both); test only
mosquitto_sub -h 127.0.0.1 -t 'stele/qemu1/state/#' -v

# Guest
stele-bridge -c /etc/stele/bridge.conf -D -v
```

As run (T-BRG-001 to T-BRG-008, [evidence/bridge/](evidence/bridge/)):

```sh
python3 tests/conformance/brg_target.py --long --key ~/.ssh/stele_vm_key --log OUT.log   # host; guest on port 2222
```

An inbound path must not be inside an exported directory unless the exports there are `object =` entries that do not cover it (D-92), and `-e` sends the bridge's `br` and `map` events (D-91).

### 7.4 Replay, limits and security tests on the guest

```sh
# Guest, as root, image from qnx/build-image.sh
sh /system/share/stele/tests/rpl.sh     # T-RPL-001 to 005, own steled on /pps-rpl, about 15 s
sh /system/share/stele/tests/lim.sh     # T-LIM-001 to 010, own steled on /pps-lim
POLICY=yes sh /system/share/stele/tests/sec.sh   # T-SEC-003, 004, 006 to 009 (POLICY=no on an image without policy)
```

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

These checks confirm the project's premise and the toolchain. The script is [evidence/day1/sdp-check.sh](evidence/day1/sdp-check.sh) and its raw output is [evidence/day1/sdp-check.log](evidence/day1/sdp-check.log) (run 2026-12-07).

```sh
source ~/qnx800/qnxsdp-env.sh
qcc -V 2>&1 | head
find "$QNX_TARGET" -iname '*pps*' | sort
find "$QNX_TARGET" -path '*include*' -name 'pps.h'
```

Result: SDP 8.0 has no `pps` service binary, no `libpps` and no `pps.h`. The only matches for `*pps*` were `tpm2_changepps` (an unrelated TPM tool) and a migration document. `qcc` builds a hello world for `x86_64` (an ELF for QNX). The stock QEMU image boots (§6.1). Gate G0 is met. The README's premise stands.

## 11. Troubleshooting

Entries marked *(observed)* were seen during the 2026-12-07 runs; the others are **unverified**: likely problems and first things to try.

| Symptom | Likely cause | First thing to try |
|---|---|---|
| QSC sign-in fails | myQNX credentials, network, or a QSC issue | sign in on the website first; ask on the QNX forums or Discord |
| SDP 8.0 not offered in QSC | licence not yet active | wait up to an hour after the QNX Everywhere request |
| `qcc: command not found` | environment not loaded | `source ~/qnx800/qnxsdp-env.sh` in the same shell |
| `mkqnximage --run`: `Cannot find brctl` *(observed)* | it wants a bridge and root | use `qnx/run-qemu.sh` (§6.1) |
| SSH as root is refused although the key is installed *(observed)* | the image was built with `--users=stele`, which gave root no login | rebuild with `--users=root:qnxuser` |
| `fsync` on a directory fails with `EINVAL` *(observed)* | the directory was opened with `O_DIRECTORY` | open with `O_RDONLY` (fixed in `src/journal.c`, D-58) |
| `ionotify()` pulse never arrives *(observed)* | the client did not call `MsgRegisterEvent(&event, fd)` | register the event first (D-61) |
| `qcc` cannot find a variant | wrong `QNX_ARCH` or target not installed | `qcc -V`; install the target in QSC |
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
7. Time taken and any deviations noted in `docs/evidence/dry-run.md`.## 8. Security policy

`qnx/secpol/stele.secpol` defines the types `stele_t` and `stele_bridge_t`, the pathname rules for `/pps` and the connections `steled` needs (see [SECURITY.md](../SECURITY.md) §4). It was compiled, loaded into a rebuilt image and tested on 2026-12-07 (D-77, D-78, D-79):

```sh
secpolcompile -o /tmp/stele.bin qnx/secpol/stele.secpol     # host; without -o it only validates; exit 0
```

Loading: `mkqnximage --secpol=open|secure --policy=PATH` builds an image whose start-up script loads the policy (`secpolpush`) and starts services in a type with `on -T <type>`. A stock guest has no policy and cannot load one at run time. The recipe is in [qnx/README.md](../qnx/README.md). On the guest: `secpol -Q` shows the policy ID and `secpol -v` validates it; `secpol -f capability -t stele_t` dumps what the type may do; `pidin -f an_` shows the type of every process (`steled` is `stele_t`).

Results: [evidence/secpol/](evidence/secpol/): compile log, the dump from the guest, `sec-secure.tap` (7 of 7: policy loaded, `steled` in `stele_t`, mode bits, a non-root user and root outside `stele_t` cannot attach a path, `/var/stele` not listable, `steled` cannot be killed by another user), [image/boot-check-secure.tap](evidence/image/boot-check-secure.tap) (7 of 7). Limits: under a policy every type keeps a set of unprivileged default abilities (`fork`, `spawn`, `map_fixed` and others); deny rules did not remove them (D-78). The policy for the bridge type was not exercised with a running bridge.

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

These checks confirm the project's premise and the toolchain. The script is [evidence/day1/sdp-check.sh](evidence/day1/sdp-check.sh) and its raw output is [evidence/day1/sdp-check.log](evidence/day1/sdp-check.log) (run 2026-12-07).

```sh
source ~/qnx800/qnxsdp-env.sh
qcc -V 2>&1 | head
find "$QNX_TARGET" -iname '*pps*' | sort
find "$QNX_TARGET" -path '*include*' -name 'pps.h'
```

Result: SDP 8.0 has no `pps` service binary, no `libpps` and no `pps.h`. The only matches for `*pps*` were `tpm2_changepps` (an unrelated TPM tool) and a migration document. `qcc` builds a hello world for `x86_64` (an ELF for QNX). The stock QEMU image boots (§6.1). Gate G0 is met. The README's premise stands.

## 11. Troubleshooting

Entries marked *(observed)* were seen during the 2026-12-07 runs; the others are **unverified**: likely problems and first things to try.

| Symptom | Likely cause | First thing to try |
|---|---|---|
| QSC sign-in fails | myQNX credentials, network, or a QSC issue | sign in on the website first; ask on the QNX forums or Discord |
| SDP 8.0 not offered in QSC | licence not yet active | wait up to an hour after the QNX Everywhere request |
| `qcc: command not found` | environment not loaded | `source ~/qnx800/qnxsdp-env.sh` in the same shell |
| `mkqnximage --run`: `Cannot find brctl` *(observed)* | it wants a bridge and root | use `qnx/run-qemu.sh` (§6.1) |
| SSH as root is refused although the key is installed *(observed)* | the image was built with `--users=stele`, which gave root no login | rebuild with `--users=root:qnxuser` |
| `fsync` on a directory fails with `EINVAL` *(observed)* | the directory was opened with `O_DIRECTORY` | open with `O_RDONLY` (fixed in `src/journal.c`, D-58) |
| `ionotify()` pulse never arrives *(observed)* | the client did not call `MsgRegisterEvent(&event, fd)` | register the event first (D-61) |
| `qcc` cannot find a variant | wrong `QNX_ARCH` or target not installed | `qcc -V`; install the target in QSC |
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
