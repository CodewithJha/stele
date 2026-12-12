#!/bin/sh
# SPDX-License-Identifier: Apache-2.0
# T-PC-010: kill -9 torture (docs/TESTING.md section 6.2). Run as root on the
# QNX guest:  STELED=/tmp/steled TORT=/tmp/torture sh killtorture.sh
# Each cycle: start steled (-S always), start the writer on the 64 torture
# objects, wait a random 1 to 4 s, kill -9 steled and the writer, restart
# steled, verify against the ACK log. The ACK log is the oracle: an ACK line is
# printed only after write() returned, and with -S always an acknowledged write
# is durable. Runs until BUDGET seconds have passed and prints real counts.
STELED=${STELED:-/tmp/steled}
TORT=${TORT:-/tmp/torture}
MNT=${MNT:-/pps-tort}
PD=${PD:-/tmp/stele-tort}
ACK=${ACK:-/tmp/torture-ack.log}
BUDGET=${BUDGET:-900}
SLOG=/tmp/torture-steled.log

rm -rf "$PD" "$ACK" "$SLOG"
start=$(date +%s)
c=0
fails=0
while :; do
    now=$(date +%s)
    [ $((now - start)) -ge "$BUDGET" ] && break
    c=$((c + 1))
    "$STELED" -D -m "$MNT" -p "$PD" -S always >> "$SLOG" 2>&1 &
    spid=$!
    i=0
    while [ ! -e "$MNT/.all" ] && [ $i -lt 100 ]; do sleep 0.1; i=$((i + 1)); done
    if [ ! -e "$MNT/.all" ]; then
        echo "cycle $c: steled did not attach"
        fails=$((fails + 1))
        break
    fi
    "$TORT" write "$MNT" >> "$ACK" 2>&1 &
    wpid=$!
    sleep $((RANDOM % 4 + 1))
    slay -s KILL steled > /dev/null 2>&1
    slay -s KILL torture > /dev/null 2>&1
    wait $wpid > /dev/null 2>&1
    wait $spid > /dev/null 2>&1
    "$STELED" -D -m "$MNT" -p "$PD" -S always >> "$SLOG" 2>&1 &
    spid=$!
    i=0
    while [ ! -e "$MNT/.all" ] && [ $i -lt 100 ]; do sleep 0.1; i=$((i + 1)); done
    if [ ! -e "$MNT/.all" ]; then
        echo "cycle $c: steled did not re-attach"
        fails=$((fails + 1))
        break
    fi
    out=$("$TORT" verify "$MNT" "$ACK")
    echo "cycle $c: $(echo "$out" | tail -n 1)"
    if echo "$out" | grep -q 'BAD\|BACK\|NONPREFIX'; then
        fails=$((fails + 1))
        echo "cycle $c FAILED:"
        echo "$out"
    fi
    slay -s KILL steled > /dev/null 2>&1
    wait $spid > /dev/null 2>&1
done
acks=$(grep -c '^ACK' "$ACK")
echo "T-PC-010 done: cycles=$c acks=$acks failed_verifies=$fails budget=${BUDGET}s"
[ "$fails" = 0 ]
