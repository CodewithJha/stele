# qnx/

Files that run on, or build an image for, the QNX 8.0 target. Everything here was run on QNX SDP 8.0 under QEMU (x86_64, software emulation) on 2026-12-07.

| File | What it does |
|---|---|
| `build-image.sh` | Builds a QEMU image with Stele inside, with `mkqnximage` and snippet files. Never commit the output. |
| `check-image.sh` | Boots an image, runs `stele-check.sh` in the guest over SSH, stops QEMU, prints TAP. |
| `stele-check.sh` | Runs in the guest: `steled` runs, uid and gid 450, abilities, `/pps` works, security type, restart after `kill -9` (T-SEC-001, T-SEC-002, T-SEC-005). |
| `stele-start.sh` | Starts `steled` in a loop and restarts it if it dies. The image calls it at boot. |
| `run-qemu.sh` | Boots a `mkqnximage` output directory with plain QEMU and user-mode networking. |
| `secpol/stele.secpol` | The security policy: types `stele_t`, `stele_bridge_t`, rules for attaching `/pps`. |
| `secpol/make-secure.sh` | Merges `stele.secpol` with the rules `secpolgenerate` collected for the rest of the system into one policy for a `secure` image. |
| `secpol/test-users.secpol` | Rules that only the tests need (non-root users, `on -u`). Not part of the product policy. |

## Build and boot an image

```sh
source ~/qnx800/qnxsdp-env.sh
ssh-keygen -t ed25519 -N '' -f ~/.ssh/stele_vm_key          # once
qnx/build-image.sh -d build/image                            # runs make qnx, then mkqnximage
qnx/check-image.sh build/image 2222 ~/.ssh/stele_vm_key      # boots, checks, stops QEMU
```

To keep the guest running: `qnx/run-qemu.sh build/image 2222 &`, then `ssh -i ~/.ssh/stele_vm_key -p 2222 root@127.0.0.1`. Stop it with `kill $(cat build/image/qemu.pid)`. The guest reaches the host at `10.0.2.2`.

What the image contains: `steled`, `stele-bridge`, `stele-replay`, `stele-sim`, `ppsprobe`, `torture` and the demo apps in `/system/bin`; the test scripts in `/system/share/stele/tests`; `/var/stele` owned by 450:450 with mode 700; and a line in the boot script that runs `stele-start.sh -m /pps -p /var/stele -S group:50 -n image` as uid 450. A boot check of the image without a policy: [docs/evidence/image/boot-check-nopolicy.tap](../docs/evidence/image/boot-check-nopolicy.tap).

Options: `-d VMDIR`, `-k PUBKEY`, `-s no|open|secure`, `-p POLICY`, `-B` (skip `make qnx`).

## With the security policy

A stock guest cannot load a policy at run time, so a policy needs its own image (docs/DECISIONS.md D-77). `secure` mode needs rules for every other process type in the image, and those come from `secpolgenerate`:

```sh
# 1. image in "open" mode: everything allowed, rules are collected
qnx/build-image.sh -d build/image-open -s open
qnx/run-qemu.sh build/image-open 2222 &
# ... run the guest for a while, then:
ssh -i ~/.ssh/stele_vm_key -p 2222 root@127.0.0.1 'cat /dev/secpolgenerate/policy' > generated-open.secpol
kill $(cat build/image-open/qemu.pid)
# 2. merge with Stele's policy and build the secure image (--test-users only for the tests)
qnx/secpol/make-secure.sh generated-open.secpol secure.secpol --test-users
qnx/build-image.sh -d build/image-secure -s secure -p secure.secpol
EXPECT_TYPE=stele_t RESTART=1 qnx/check-image.sh build/image-secure 2222 ~/.ssh/stele_vm_key
```

To compile the policy alone: `secpolcompile -o /tmp/stele.bin qnx/secpol/stele.secpol` (without `-o` it only validates). Evidence: [docs/evidence/secpol/](../docs/evidence/secpol/).

The policy has gaps (docs/DECISIONS.md D-78): the SDP gives every type a set of unprivileged default abilities and the policy cannot remove them.
