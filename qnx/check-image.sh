#!/bin/sh
# SPDX-License-Identifier: Apache-2.0
# Boot an image built by qnx/build-image.sh with QEMU, run stele-check.sh in the guest over SSH,
# optionally kill steled to see the restart, then stop QEMU. Writes TAP to stdout.
# Usage: qnx/check-image.sh VMDIR [SSH_PORT] [KEY]
# Env: EXPECT_TYPE=stele_t  also check the security type
#      RESTART=1            also kill -9 steled and check that the boot script restarts it
#      KEEP=1               leave the guest running
set -u
VM=${1:?usage: check-image.sh VMDIR [SSH_PORT] [KEY]}
PORT=${2:-2222}
KEY=${3:-${STELE_VM_KEY:-$HOME/.ssh/stele_vm_key}}
HERE=$(cd "$(dirname "$0")" && pwd)
SSH="ssh -i $KEY -o StrictHostKeyChecking=no -o UserKnownHostsFile=/dev/null -o LogLevel=ERROR -o ConnectTimeout=5 -p $PORT root@127.0.0.1"

"$HERE/run-qemu.sh" "$VM" "$PORT" > "$VM/qemu.out" 2>&1 &
QPID=$!
trap 'if [ "${KEEP:-0}" != 1 ]; then kill $(cat "$VM/qemu.pid" 2>/dev/null) 2>/dev/null; wait $QPID 2>/dev/null; fi' EXIT

i=0
until $SSH true 2>/dev/null; do
    i=$((i + 1))
    if [ $i -gt 90 ]; then echo "Bail out! no ssh after 270 s"; exit 1; fi
    sleep 3
done
echo "# guest reachable after about $((i * 3)) s"
# steled is started from the boot script; give it a moment
$SSH 'waitfor /pps 20' 2>/dev/null
$SSH "RESTART=${RESTART:-0} EXPECT_TYPE=${EXPECT_TYPE:-} sh /system/bin/stele-check.sh"
rc=$?

echo "# boot log lines about steled:"
grep -a -i "steled" "$VM/serial.log" | sed 's/^/# /' | head -n 5
exit $rc
