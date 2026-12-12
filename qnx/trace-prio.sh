#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# T-PRIO-001 retry: the priority demo under QEMU with -icount shift=auto (virtual time follows the
# executed instructions, not host scheduling), with a tracelogger capture of each run.
# Boots its own image in a temporary directory, runs tests/conformance/prio.sh on the guest in each
# mode, takes a 3 s kernel trace inside every run, copies logs and .kev files to OUT and stops QEMU.
# Usage: qnx/trace-prio.sh [OUTDIR]     (default docs/evidence/priority/icount)
# Env: DURATION=20 WARM=5 MODES="prio control quiet" SSH_PORT=2242 SDP=$HOME/qnx800 KEY=$HOME/.ssh/stele_vm_key
#      QEMU_EXTRA="-icount shift=auto"
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd)
OUT=${1:-$HERE/docs/evidence/priority/icount}
DURATION=${DURATION:-20}
WARM=${WARM:-5}
MODES=${MODES:-prio control quiet}
SSH_PORT=${SSH_PORT:-2242}
SDP=${SDP:-$HOME/qnx800}
KEY=${KEY:-$HOME/.ssh/stele_vm_key}
export QEMU_EXTRA=${QEMU_EXTRA:--icount shift=auto}
TMP=$(mktemp -d /tmp/stele-prio-trace.XXXXXX)
IMG=$TMP/image
SSHO="-i $KEY -o StrictHostKeyChecking=no -o UserKnownHostsFile=/dev/null -o LogLevel=ERROR -o ConnectTimeout=10"
ssh_g() { ssh $SSHO -p "$SSH_PORT" root@127.0.0.1 "$@"; }
log() { echo "$(date -u +%Y-%m-%dT%H:%M:%SZ) trace-prio: $*"; }
QPID=
cleanup() {
    if [ -f "$IMG/qemu.pid" ]; then kill "$(cat "$IMG/qemu.pid")" 2>/dev/null || true; fi
    [ -n "$QPID" ] && { sleep 2; kill "$QPID" 2>/dev/null || true; wait "$QPID" 2>/dev/null || true; }
    if [ -f "$IMG/qemu.pid" ] && kill -0 "$(cat "$IMG/qemu.pid")" 2>/dev/null; then kill -9 "$(cat "$IMG/qemu.pid")" 2>/dev/null || true; fi
    rm -rf "$TMP"
    log "guest stopped, temporary files removed"
}
trap cleanup EXIT
mkdir -p "$OUT"
OUT=$(cd "$OUT" && pwd)

command -v make > /dev/null 2>&1 || PATH="$SDP/host/linux/x86_64/usr/bin:$PATH"
# shellcheck disable=SC1091
. "$SDP/qnxsdp-env.sh" > /dev/null 2>&1
(cd "$HERE" && make qnx && qnx/build-image.sh -B -d "$IMG") > "$OUT/build.log" 2>&1
"$HERE/qnx/run-qemu.sh" "$IMG" "$SSH_PORT" > "$TMP/qemu.out" 2>&1 < /dev/null &
QPID=$!
i=0
until ssh_g true 2>/dev/null; do
    i=$((i + 1)); [ $i -gt 200 ] && { log "guest did not come up"; exit 1; }
    sleep 3
done
ssh_g 'waitfor /pps 60'
{
    head -n 1 "$TMP/qemu.out"
    echo "qemu extra: $QEMU_EXTRA"
    echo "host cpus: $(nproc)"
    echo "qemu: $(qemu-system-x86_64 --version | head -n 1)"
    echo "guest smp 2, 1G (qnx/run-qemu.sh)"
} > "$OUT/host.txt"
scp $SSHO -P "$SSH_PORT" "$HERE/tests/conformance/prio.sh" root@127.0.0.1:/tmp/ > /dev/null 2>&1
for m in $MODES; do
    log "run $m start"
    ssh_g "sh -s" > "$OUT/$m.run.txt" 2>&1 <<GUEST || true
set -u
rm -f /dev/shmem/$m.kev
DURATION=$DURATION WARM=$WARM sh /tmp/prio.sh $m /tmp/prio-out $m > /tmp/$m.stdout 2>&1 &
RP=\$!
sleep $((WARM + 4))
echo "pids before trace:"; pidin -f ajn | grep -E "demo-flood|steled" || true
tracelogger -F2 -s 3 -f /dev/shmem/$m.kev
wait \$RP
cat /tmp/$m.stdout
ls -l /dev/shmem/$m.kev
GUEST
    for f in conditions flood1.log pub.log sub.log csv final state; do
        ssh_g "cat /tmp/prio-out/$m.$f" > "$OUT/$m.$f" 2>/dev/null || rm -f "$OUT/$m.$f"
    done
    scp $SSHO -P "$SSH_PORT" root@127.0.0.1:/dev/shmem/$m.kev "$OUT/$m.kev" > /dev/null 2>&1 || log "no kev for $m"
    log "run $m end"
done
