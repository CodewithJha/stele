#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# Capture a kernel trace of a ?wait reader blocked on steled's deferred reply (_RESMGR_NOREPLY)
# and released by a write (MsgReply), then decode it with traceprinter (docs/ARCHITECTURE.md 6.3).
# Boots a QNX 8.0 x86_64 guest from its own image directory, runs tracelogger on the guest, copies
# the .kev back, decodes it on the host and writes the evidence files. Needs the SDP and the ssh key.
# Usage: qnx/trace-wait.sh [OUTDIR]     (default docs/evidence/trace)
# Env: SDP=$HOME/qnx800  KEY=$HOME/.ssh/stele_vm_key  SSH_PORT=2241  IMG=<dir outside the repo>
#      REUSE_IMG=1 uses an existing image in $IMG instead of building one.
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd)
OUT=${1:-$HERE/docs/evidence/trace}
SDP=${SDP:-$HOME/qnx800}
KEY=${KEY:-$HOME/.ssh/stele_vm_key}
SSH_PORT=${SSH_PORT:-2241}
TMP=$(mktemp -d /tmp/stele-trace.XXXXXX)
IMG=${IMG:-$TMP/image}
SSHO="-i $KEY -o StrictHostKeyChecking=no -o UserKnownHostsFile=/dev/null -o LogLevel=ERROR -o ConnectTimeout=10"
ssh_g() { ssh $SSHO -p "$SSH_PORT" root@127.0.0.1 "$@"; }
log() { echo "trace-wait: $*"; }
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
if [ "${REUSE_IMG:-0}" != 1 ]; then
    (cd "$HERE" && make qnx && qnx/build-image.sh -B -d "$IMG") > "$OUT/build.log" 2>&1
fi
"$HERE/qnx/run-qemu.sh" "$IMG" "$SSH_PORT" > "$TMP/qemu.out" 2>&1 < /dev/null &
QPID=$!
i=0
until ssh_g true 2>/dev/null; do
    i=$((i + 1)); [ $i -gt 120 ] && { log "guest did not come up"; exit 1; }
    sleep 3
done
ssh_g 'waitfor /pps 30'

# Guest side. tracelogger -s 3 stops by itself; -F2 drops interrupt events to keep the file small.
# The reader drains the current value first (ppsprobe readtmo ... 1), then blocks in its second read.
ssh_g 'sh -s' > "$OUT/guest-run.log" 2>&1 <<'GUEST'
set -u
mkdir -p /pps/trace
echo 'a:n:1' > /pps/trace/w
rm -f /dev/shmem/wait.kev
tracelogger -F2 -s 3 -f /dev/shmem/wait.kev &
TL=$!
sleep 0.5
ppsprobe readtmo '/pps/trace/w?wait' 8000 1 > /tmp/reader.out 2> /tmp/reader.err &
RP=$!
sleep 1
sh -c 'echo "writer pid: $$"; echo a:n:2 >> /pps/trace/w'
wait $RP
echo "steled pid: $(pidin -p steled -f a | tail -n 1 | tr -d ' ')"
echo "reader pid: $RP"
echo "reader output:"; cat /tmp/reader.out
echo "reader result:"; cat /tmp/reader.err
wait $TL
ls -l /dev/shmem/wait.kev
GUEST
scp $SSHO -P "$SSH_PORT" root@127.0.0.1:/dev/shmem/wait.kev "$OUT/wait.kev" > /dev/null
log "kev: $(wc -c < "$OUT/wait.kev") bytes"

SPID=$(sed -n 's/^steled pid: //p' "$OUT/guest-run.log" | head -n 1)
RPID=$(sed -n 's/^reader pid: //p' "$OUT/guest-run.log" | head -n 1)
WPID=$(sed -n 's/^writer pid: //p' "$OUT/guest-run.log" | head -n 1)
echo "steled=$SPID reader=$RPID writer=$WPID" > "$OUT/pids.txt"
# The full decode is large; it is kept only with KEEP_FULL=1.
FULL=$TMP/traceprinter-full.txt
[ "${KEEP_FULL:-0}" = 1 ] && FULL=$OUT/traceprinter-full.txt
traceprinter -f "$OUT/wait.kev" -p 'e:%06e t:%014t CPU:%02C %-16Z:%-18z' > "$FULL"
log "decoded $(wc -l < "$FULL") lines"
python3 "$HERE/qnx/trace-wait-excerpt.py" "$FULL" "$SPID" "$RPID" "$WPID" > "$OUT/traceprinter-excerpt.txt"
log "excerpt: $OUT/traceprinter-excerpt.txt"
