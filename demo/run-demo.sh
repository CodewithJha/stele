#!/bin/sh
# SPDX-License-Identifier: Apache-2.0
# One-command host demo, no QNX needed: builds the host tools, runs the simulator,
# a replay dry run and a bridge dry run, then serves the Inspector.
#
#   demo/run-demo.sh                 serve the Inspector until Ctrl-C
#   demo/run-demo.sh --no-serve      run the steps and exit (used by tests and CI)
#   STELE_DEMO_PORT=9000 demo/run-demo.sh    pick another HTTP port (default 8088)
#   STELE_DEMO_HOST=0.0.0.0 demo/run-demo.sh  listen on all interfaces (needed inside a container)
#
# Needs a C compiler, GNU make and Python 3. Work files go to a temporary directory.
set -eu

SERVE=1
case "${1:-}" in
    --no-serve) SERVE=0 ;;
    "") ;;
    -h|--help) sed -n 3,11p "$0" | sed 's/^# \{0,1\}//'; exit 0 ;;
    *) echo "run-demo.sh: unknown option $1" >&2; exit 2 ;;
esac

ROOT=$(cd "$(dirname "$0")/.." && pwd)
PORT=${STELE_DEMO_PORT:-8088}
HOST=${STELE_DEMO_HOST:-127.0.0.1}
cd "$ROOT"

for tool in cc python3; do
    command -v "$tool" > /dev/null 2>&1 || { echo "run-demo.sh: $tool not found" >&2; exit 1; }
done
MAKE=
# GNU make also ships with the QNX SDP, for hosts without one
[ -n "${QNX_HOST:-}" ] && PATH="$PATH:$QNX_HOST/usr/bin"
for m in make gmake; do
    command -v "$m" > /dev/null 2>&1 && { MAKE=$m; break; }
done
[ -n "$MAKE" ] || { echo "run-demo.sh: GNU make not found" >&2; exit 1; }

W=$(mktemp -d "${TMPDIR:-/tmp}/stele-demo.XXXXXX")
INSPECT_PID=
cleanup() {
    [ -n "$INSPECT_PID" ] && kill "$INSPECT_PID" 2> /dev/null || true
    rm -rf "$W"
}
trap cleanup EXIT
trap 'exit 130' INT TERM

say() { printf '\n== %s\n' "$*"; }

say "1/4 build the host tools"
"$MAKE" -s host sim > "$W/build.log" 2>&1 || { cat "$W/build.log" >&2; echo "run-demo.sh: build failed" >&2; exit 1; }
BIN=$ROOT/build/host/bin

say "2/4 simulator: scripted HVAC scenario (not QNX, no real /pps)"
"$BIN/stele-sim" hvac --seed 7 --duration 12 --events "file:$W/events.jsonl" --record "$W/hvac.stelerec"

say "3/4 replay dry run: what the recording would write into /pps"
"$BIN/stele-replay" -n -s 0 "$W/hvac.stelerec" | tail -n 6

say "4/4 bridge dry run: what would be published to MQTT (nothing is sent)"
mkdir -p "$W/pps/demo/hvac"
printf '@status\ntemp_c:n:21.5\nsetpoint_c:n:22.0\nfan:n:1\nmode::auto\n' > "$W/pps/demo/hvac/status"
: > "$W/pps/demo/hvac/.all?delta"
cat > "$W/bridge.conf" <<CFG
[bridge]
mount = $W/pps
label = demo

[export]
path = $W/pps/demo/hvac/**

[mqtt]
enabled = yes
broker = 127.0.0.1:1883
CFG
timeout 2 "$BIN/stele-bridge" -c "$W/bridge.conf" -n -D -v 2>&1 | grep 'would publish' || true

if [ "$SERVE" -eq 0 ]; then
    say "done (--no-serve)"
    exit 0
fi

say "Inspector"
python3 tools/stele-inspect/server.py --udp 127.0.0.1:0 --http "$HOST:$PORT" \
    --label "host-demo" --replay "$W/hvac.stelerec" --loop &
INSPECT_PID=$!
sleep 1
kill -0 "$INSPECT_PID" 2> /dev/null || { echo "run-demo.sh: the Inspector did not start (is port $PORT in use? set STELE_DEMO_PORT)" >&2; exit 1; }
echo
echo "Open the Inspector at:  http://127.0.0.1:$PORT"
echo "It is replaying the simulator recording in a loop. Press Ctrl-C to stop."
wait "$INSPECT_PID"
