#!/bin/sh
# SPDX-License-Identifier: Apache-2.0
# T-PRIO-001 on the QNX guest. Needs steled running on /pps and the demo programs on PATH
# (demo-flood-flood, demo-flood-gauge; qnx/build-image.sh puts them in /system/bin).
# Usage: sh prio.sh MODE [OUTDIR [TAG]]   (files are OUTDIR/TAG.*, TAG defaults to MODE)
#   prio     flood at 8, gauge publisher at 20, subscriber at 21   (the test)
#   control  flood, publisher and subscriber all at 8              (control run)
#   quiet    publisher 20 and subscriber 21, no flood              (reference for the run's own jitter)
# Env: DURATION (s of gauge traffic, default 60; 100 updates per second), WARM (s the flood runs
# alone first, default 10), FLOODPRIO (8), PUBPRIO (20), SUBPRIO (21), FLOODERS (flood processes, default 1).
MODE=${1:-prio}
OUT=${2:-/tmp/prio-out}
DURATION=${DURATION:-60}
WARM=${WARM:-10}
FP=${FLOODPRIO:-8}
PP=${PUBPRIO:-20}
SP=${SUBPRIO:-21}
FLOODERS=${FLOODERS:-1}
case $MODE in
prio) ;;
control) PP=$FP; SP=$FP ;;
quiet) ;;
*) echo "usage: prio.sh prio|control|quiet [OUTDIR]" >&2; exit 2 ;;
esac
COUNT=$((DURATION * 100))
mkdir -p "$OUT"
P="$OUT/${3:-$MODE}"
rm -f "$P".*
FLOOD=demo-flood-flood
GAUGE=demo-flood-gauge
{
    echo "mode $MODE"
    echo "date $(date -u +%Y-%m-%dT%H:%M:%SZ)"
    echo "duration_s $DURATION warm_s $WARM"
    echo "prio flood $FP pub $PP sub $SP flooders $FLOODERS"
    echo "uname $(uname -a)"
} > "$P.conditions"
rm -f /pps/demo/gauge/speed /pps/demo/flood/bulk 2>/dev/null
if [ "$MODE" != quiet ]; then
    FPIDS=
    n=1
    while [ $n -le "$FLOODERS" ]; do
        $FLOOD $((WARM + DURATION + 4)) "$FP" 4096 > "$P.flood$n.log" 2>&1 &
        FPIDS="$FPIDS $!"
        n=$((n + 1))
    done
    sleep "$WARM"
fi
$GAUGE sub "$COUNT" "$SP" "$P.csv" > "$P.sub.log" 2>&1 &
SPID=$!
sleep 1
$GAUGE pub "$COUNT" "$PP" > "$P.pub.log" 2>&1 &
PPID2=$!
wait $PPID2
wait $SPID
FINAL=$(cat /pps/demo/gauge/speed 2>/dev/null | grep '^seq' )
echo "final object value after run: $FINAL" > "$P.final"
if [ "$MODE" != quiet ]; then
    wait $FPIDS
fi
echo done > "$P.state"
cat "$P.pub.log" "$P.sub.log"
