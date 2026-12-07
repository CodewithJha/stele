#!/bin/sh
# Captures the host steps of codelab/stele-codelab.md. Run from the repo root after "make host sim".
B=build/host/bin
W=/tmp/stele-codelab
rm -rf $W; mkdir -p $W/pps/demo/hvac
run() { printf '\n$ %s\n' "$*"; sh -c "$*" 2>&1; printf '[exit %s]\n' "$?"; }
echo "# Stele codelab, host steps. Raw capture."
echo "# date:   $(date '+%Y-%m-%d %H:%M:%S %z')"
echo "# host:   $(uname -srm), $(. /etc/os-release; echo $PRETTY_NAME), gcc $(gcc -dumpversion), $(python3 --version)"
echo "# target: Linux host only (no QNX, no QEMU)"
echo "# commit: $(git rev-parse --short HEAD)$(git diff --quiet HEAD -- src tools tests include Makefile || echo ' (+ uncommitted code changes)')"
echo "# Everything below is the simulator, replay and bridge on a Linux host. None of it ran on QNX."
run "$B/stele-sim hvac --seed 7 --duration 12 --events file:$W/events.jsonl --record $W/mine.stelerec"
run "wc -l $W/events.jsonl $W/mine.stelerec"
run "cmp $W/mine.stelerec tests/data/hvac-session.stelerec && echo identical"
run "grep '\"k\":\"w\"' $W/events.jsonl | head -2 | cut -c1-210"
run "$B/stele-replay -n -s 0 $W/mine.stelerec | head -8"
run "$B/stele-replay -n -s 0 $W/mine.stelerec | tail -1"
printf '@status\ntemp_c:n:21.5\nsetpoint_c:n:22.0\nfan:n:1\nmode::auto\n' > $W/pps/demo/hvac/status
touch "$W/pps/demo/hvac/.all?delta"
printf '[bridge]\nmount = %s/pps\nlabel = qemu1\n\n[export]\npath = %s/pps/demo/hvac/**\n\n[mqtt]\nenabled = yes\nbroker = 127.0.0.1:1883\n' $W $W > $W/bridge.conf
run "cat $W/pps/demo/hvac/status"
run "timeout 2 $B/stele-bridge -c $W/bridge.conf -n -D -v 2>&1 | grep 'would publish'"
run "$B/stele-sim hvac --seed 7 --duration 20 --persist $W/state --crash --events file:$W/crash.jsonl"
run "ls $W/state"
run "grep -o '\"k\":\"rc\"[^}]*' $W/crash.jsonl | cut -c1-120"
run "python3 tools/stele-inspect/server.py --udp 127.0.0.1:15599 --http 127.0.0.1:18088 > $W/inspect.log 2>&1 & echo started; sleep 1"
run "python3 tools/stele-inspect/feed.py --to 127.0.0.1:15599 tests/data/hvac-session.stelerec"
run "sleep 1; curl -s http://127.0.0.1:18088/api/status | cut -c1-140"
pkill -f "stele-inspect/server.py --udp 127.0.0.1:15599" 2>/dev/null
printf '#include <fcntl.h>\nint main(void) {\n    int fd = open("/pps/demo/hvac/status?wait,delta", O_RDONLY);\n    int g = open("/pps/media/.all?deltadir,f=title", O_RDONLY);\n    (void)fd; (void)g; return 0;\n}\n' > $W/myapp.c
run "grep -rnoE '\"/pps[^\"]*\"' $W/myapp.c"
run "grep -rnoE '[?][a-z]+([=,][a-z0-9=,]+)*' $W/myapp.c"
