#!/bin/sh
# SPDX-License-Identifier: Apache-2.0
# Boot the mkqnximage output directory with plain QEMU and user-mode networking.
# mkqnximage --run wants a bridge (brctl, root); this needs neither.
# The disk is opened as raw (the .vmdk is a flat descriptor of the same file): QEMU rewrites
# a vmdk descriptor on every open, and after about 17 boots the 512-byte descriptor
# overflowed and the guest no longer found its file systems (D-75).
# Usage: [QEMU_EXTRA="-icount shift=auto"] qnx/run-qemu.sh VMDIR [HOST_SSH_PORT]
# QEMU_EXTRA adds options to the QEMU command line (split on spaces, no quoting).
# The serial console is logged to VMDIR/serial.log and also offered on the
# unix socket VMDIR/serial.sock. Stop with: kill $(cat VMDIR/qemu.pid)
set -eu
VM=${1:?usage: run-qemu.sh VMDIR [SSH_PORT]}
PORT=${2:-2222}
cd "$VM"
if [ -w /dev/kvm ]; then ACCEL="-enable-kvm -cpu host"; else ACCEL="-accel tcg -cpu max"; fi
echo "accel: $ACCEL" >&2
rm -f serial.sock
exec qemu-system-x86_64 $ACCEL -smp 2 -m 1G -nographic \
  -pidfile qemu.pid -kernel output/ifs.bin \
  -drive file=output/disk-qemu,format=raw,if=ide,id=drv0 \
  -netdev user,id=net0,hostfwd=tcp:127.0.0.1:${PORT}-:22 \
  -device virtio-net-pci,netdev=net0,mac=52:54:00:83:05:29 \
  -object rng-random,filename=/dev/urandom,id=rng0 -device virtio-rng-pci,rng=rng0 \
  -chardev socket,id=s0,path=serial.sock,server=on,wait=off,logfile=serial.log \
  -serial chardev:s0 -monitor none ${QEMU_EXTRA:-}
