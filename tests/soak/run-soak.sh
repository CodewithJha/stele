#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# T-SOAK-001 driver: boots a QNX 8.0 guest image, runs the guest soak and the host soak at the
# same time, collects the CSVs and writes SOAK-RESULT.md from them. Meant to be started detached:
#   setsid nohup tests/soak/run-soak.sh > docs/evidence/soak/run.log 2>&1 < /dev/null &
# (OUT=docs/evidence/soak-3h-v2 writes to another directory; the log then goes there too.)
# Env (defaults): SOAK_HOURS=3  SOAK_SECONDS (overrides SOAK_HOURS)  SAMPLE=30  OUT=docs/evidence/soak
#   GUEST_RATE=40 HOST_RATE=60 (persistent writes per second)  SSH_PORT=2231  RUN_GUEST=1 RUN_HOST=1
#   SDP=$HOME/qnx800  KEY=$HOME/.ssh/stele_vm_key  HOST_SYNC=always  HOST_COMPACT_EVERY=600
# Everything big lives in a temporary directory that is removed when the script ends, and QEMU is
# stopped by the same cleanup, on success and on failure.
set -u
HERE=$(cd "$(dirname "$0")/../.." && pwd)
cd "$HERE" || exit 1
SECS=${SOAK_SECONDS:-$(( ${SOAK_HOURS:-3} * 3600 ))}
SAMPLE=${SAMPLE:-30}
OUT=${OUT:-docs/evidence/soak}
GUEST_RATE=${GUEST_RATE:-40}
HOST_RATE=${HOST_RATE:-60}
SSH_PORT=${SSH_PORT:-2231}
RUN_GUEST=${RUN_GUEST:-1}
RUN_HOST=${RUN_HOST:-1}
SDP=${SDP:-$HOME/qnx800}
KEY=${KEY:-$HOME/.ssh/stele_vm_key}
HOST_SYNC=${HOST_SYNC:-always}
HOST_COMPACT_EVERY=${HOST_COMPACT_EVERY:-600}
mkdir -p "$OUT"
OUT=$(cd "$OUT" && pwd)
TMP=$(mktemp -d /tmp/stele-soak.XXXXXX)
SSHO="-i $KEY -o StrictHostKeyChecking=no -o UserKnownHostsFile=/dev/null -o LogLevel=ERROR -o ConnectTimeout=10 -o ServerAliveInterval=30"
ssh_g() { ssh $SSHO -p "$SSH_PORT" root@127.0.0.1 "$@"; }
log() { echo "$(date -u +%Y-%m-%dT%H:%M:%SZ) run-soak: $*"; }
HPID=
QPID=

cleanup() {
    [ -n "$HPID" ] && kill "$HPID" 2>/dev/null
    if [ -f "$TMP/image/qemu.pid" ]; then kill "$(cat "$TMP/image/qemu.pid")" 2>/dev/null; fi
    [ -n "$QPID" ] && { sleep 2; kill "$QPID" 2>/dev/null; wait "$QPID" 2>/dev/null; }
    if [ -f "$TMP/image/qemu.pid" ] && kill -0 "$(cat "$TMP/image/qemu.pid")" 2>/dev/null; then
        kill -9 "$(cat "$TMP/image/qemu.pid")" 2>/dev/null
    fi
    rm -rf "$TMP"
    log "temporary files removed, qemu stopped"
}
trap cleanup EXIT
trap 'log "terminated"; exit 143' TERM INT

fetch_guest() {
    for f in soak.csv soak-summary.txt soak-anomalies.log soak.out soak.exit state steled.pid steled.pid.end \
             steled.log.tail slog-steled.txt var-stele.txt steled.mem.start steled.mem.end steled.threads.start error; do
        ssh_g "cat /data/var/tmp/soakout/$f" > "$OUT/guest-$f.new" 2>/dev/null && mv "$OUT/guest-$f.new" "$OUT/guest-$f" || rm -f "$OUT/guest-$f.new"
    done
}

START=$(date -u +%Y-%m-%dT%H:%M:%SZ)
echo "$START" > "$OUT/started.txt"
log "start, $SECS s per variant, guest=$RUN_GUEST host=$RUN_HOST, out $OUT"
rm -f "$OUT"/guest-* "$OUT"/host-* "$OUT/SOAK-RESULT.md"

# make comes with the SDP when the system has none
command -v make > /dev/null 2>&1 || PATH="$SDP/host/linux/x86_64/usr/bin:$PATH"
make host > "$OUT/build.log" 2>&1 || { log "make host failed"; }
if [ "$RUN_GUEST" = 1 ]; then
    # shellcheck disable=SC1091
    . "$SDP/qnxsdp-env.sh" > /dev/null 2>&1
    { make qnx && qnx/build-image.sh -B -d "$TMP/image"; } >> "$OUT/build.log" 2>&1 || { log "guest image build failed"; RUN_GUEST=0; echo "image build failed" > "$OUT/guest-error"; }
fi

if [ "$RUN_GUEST" = 1 ]; then
    qnx/run-qemu.sh "$TMP/image" "$SSH_PORT" > "$TMP/qemu.out" 2>&1 < /dev/null &
    QPID=$!
    i=0
    until ssh_g true 2>/dev/null; do
        i=$((i + 1))
        if [ $i -gt 120 ]; then log "guest did not come up"; RUN_GUEST=0; echo "guest did not boot" > "$OUT/guest-error"; break; fi
        sleep 3
    done
fi
if [ "$RUN_GUEST" = 1 ]; then
    ssh_g 'waitfor /pps 30' 2>/dev/null
    scp $SSHO -P "$SSH_PORT" build/qnx-x86_64/bin/soak tests/soak/guest-soak.sh root@127.0.0.1:/tmp/ > /dev/null 2>&1
    ssh_g 'chmod +x /tmp/soak; DURATION='"$SECS"' SAMPLE='"$SAMPLE"' RATE='"$GUEST_RATE"' nohup sh /tmp/guest-soak.sh > /dev/null 2>&1 < /dev/null &'
    log "guest soak started"
fi
if [ "$RUN_HOST" = 1 ]; then
    mkdir -p "$TMP/host-persist"
    build/host/bin/soak --backend core --persist "$TMP/host-persist" --duration "$SECS" --sample "$SAMPLE" \
        --rate "$HOST_RATE" --sync "$HOST_SYNC" --compact-every "$HOST_COMPACT_EVERY" --wlog "$TMP/host-writes.log" \
        --csv "$OUT/host-soak.csv" --summary "$OUT/host-soak-summary.txt" --anomalies "$OUT/host-soak-anomalies.log" \
        > "$OUT/host-soak.out" 2>&1 &
    HPID=$!
    log "host soak started (pid $HPID)"
fi

# counted in sleeps, not wall-clock time: the monotonic clock is what the drivers use for their duration
maxloops=$(( SECS / 60 + 40 ))
n=0
while :; do
    sleep 60
    n=$((n + 1))
    host_done=1; guest_done=1
    if [ "$RUN_HOST" = 1 ] && kill -0 "$HPID" 2>/dev/null; then host_done=0; fi
    if [ "$RUN_GUEST" = 1 ]; then
        st=$(ssh_g 'cat /data/var/tmp/soakout/state' 2>/dev/null)
        [ "$st" = done ] || [ "$st" = failed ] || guest_done=0
        [ $((n % 5)) = 0 ] && fetch_guest
    fi
    [ $host_done = 1 ] && [ $guest_done = 1 ] && break
    if [ $n -gt $maxloops ]; then log "waited $n minutes, collecting what exists"; break; fi
done
[ "$RUN_HOST" = 1 ] && [ -n "$HPID" ] && { wait "$HPID" 2>/dev/null; echo $? > "$OUT/host-soak.exit"; HPID=; }
[ "$RUN_GUEST" = 1 ] && fetch_guest
echo "$(date -u +%Y-%m-%dT%H:%M:%SZ)" > "$OUT/finished.txt"
python3 tests/soak/mkresult.py "$OUT" "$SECS" "$SAMPLE" > "$OUT/SOAK-RESULT.md" 2> "$OUT/mkresult.err" || log "mkresult failed"
log "done; result in $OUT/SOAK-RESULT.md"
