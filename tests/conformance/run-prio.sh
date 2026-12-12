#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# Host driver for T-PRIO-001: builds the QNX binaries and an image, boots it with qnx/run-qemu.sh,
# runs tests/conformance/prio.sh on the guest in each mode, copies the logs and CSVs to OUT and
# stops QEMU. Run it detached; it takes about REPEAT x 3 x (DURATION + WARM + 30) s plus boot.
# Env: DURATION=60 WARM=10 REPEAT=3 (rounds; modes are interleaved) FLOODERS=1 MODES="prio control quiet" OUT=docs/evidence/priority SSH_PORT=2241
#      SDP=$HOME/qnx800 KEY=$HOME/.ssh/stele_vm_key
set -u
HERE=$(cd "$(dirname "$0")/../.." && pwd)
cd "$HERE" || exit 1
DURATION=${DURATION:-60}
WARM=${WARM:-10}
MODES=${MODES:-prio control quiet}
REPEAT=${REPEAT:-3}
FLOODERS=${FLOODERS:-1}
OUT=${OUT:-docs/evidence/priority}
SSH_PORT=${SSH_PORT:-2241}
SDP=${SDP:-$HOME/qnx800}
KEY=${KEY:-$HOME/.ssh/stele_vm_key}
mkdir -p "$OUT"
OUT=$(cd "$OUT" && pwd)
TMP=$(mktemp -d /tmp/stele-prio.XXXXXX)
SSHO="-i $KEY -o StrictHostKeyChecking=no -o UserKnownHostsFile=/dev/null -o LogLevel=ERROR -o ConnectTimeout=10"
ssh_g() { ssh $SSHO -p "$SSH_PORT" root@127.0.0.1 "$@"; }
log() { echo "$(date -u +%Y-%m-%dT%H:%M:%SZ) run-prio: $*"; }
QPID=
cleanup() {
    if [ -f "$TMP/image/qemu.pid" ]; then kill "$(cat "$TMP/image/qemu.pid")" 2>/dev/null; fi
    [ -n "$QPID" ] && { sleep 2; kill "$QPID" 2>/dev/null; wait "$QPID" 2>/dev/null; }
    rm -rf "$TMP"
    log "temporary files removed, qemu stopped"
}
trap cleanup EXIT
trap 'log terminated; exit 143' TERM INT

# shellcheck disable=SC1091
. "$SDP/qnxsdp-env.sh" > /dev/null 2>&1
{ make qnx && qnx/build-image.sh -B -d "$TMP/image"; } > "$OUT/build.log" 2>&1 || { log "image build failed, see $OUT/build.log"; exit 1; }
qnx/run-qemu.sh "$TMP/image" "$SSH_PORT" > "$TMP/qemu.out" 2>&1 < /dev/null &
QPID=$!
cp "$TMP/qemu.out" "$OUT/qemu-start.txt" 2>/dev/null
i=0
until ssh_g true 2>/dev/null; do
    i=$((i + 1))
    [ $i -gt 120 ] && { log "guest did not come up"; exit 1; }
    sleep 3
done
ssh_g 'waitfor /pps 30'
scp $SSHO -P "$SSH_PORT" tests/conformance/prio.sh root@127.0.0.1:/tmp/ > /dev/null 2>&1
r=1
while [ $r -le "$REPEAT" ]; do
    for m in $MODES; do
        t=$m-$r
        log "run $t start"
        ssh_g "DURATION=$DURATION WARM=$WARM FLOODERS=$FLOODERS sh /tmp/prio.sh $m /tmp/prio-out $t" > "$OUT/$t.run.txt" 2>&1
        echo "exit $?" >> "$OUT/$t.run.txt"
        for f in conditions flood1.log flood2.log flood3.log flood4.log pub.log sub.log csv final state; do
            ssh_g "cat /tmp/prio-out/$t.$f" > "$OUT/$t.$f" 2>/dev/null || rm -f "$OUT/$t.$f"
        done
        log "run $t end"
    done
    r=$((r + 1))
done
{
    head -n 1 "$TMP/qemu.out"
    echo "host cpus: $(nproc)"
    echo "qemu: $(qemu-system-x86_64 --version | head -n 1)"
    echo "guest smp 2, 1G (qnx/run-qemu.sh)"
} > "$OUT/host.txt"
