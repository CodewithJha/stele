#!/bin/sh
# SPDX-License-Identifier: Apache-2.0
# Runs inside the QNX guest (started by tests/soak/run-soak.sh). It finds steled, runs the
# soak driver against /pps, and leaves its results in $OUT. The write log goes to
# /dev/shmem (the data partition is only 64 MB); the CSV, summary and anomaly file are small.
# Env: DURATION (s), SAMPLE (s), RATE (persistent writes per second), OUT, WLOG_CAP_MB.
DURATION=${DURATION:-10800}
SAMPLE=${SAMPLE:-30}
RATE=${RATE:-40}
OUT=${OUT:-/data/var/tmp/soakout}
WLOG_CAP_MB=${WLOG_CAP_MB:-150}
rm -rf "$OUT"
mkdir -p "$OUT"
echo running > "$OUT/state"
PID=$(pidin -p steled -f a | tail -n 1 | tr -d ' ')
case $PID in
    ''|*[!0-9]*) echo "steled is not running" > "$OUT/error"; echo failed > "$OUT/state"; exit 1 ;;
esac
echo "$PID" > "$OUT/steled.pid"
pidin -p steled -f a | wc -l > "$OUT/steled.threads.start"
pidin -p steled mem | grep -F steled | head -n 24 > "$OUT/steled.mem.start" 2>&1
/tmp/soak --backend fs --mount /pps --persist /var/stele --pid "$PID" --duration "$DURATION" \
    --sample "$SAMPLE" --rate "$RATE" --wlog /dev/shmem/soak-writes.log --wlog-cap-mb "$WLOG_CAP_MB" \
    --csv "$OUT/soak.csv" --summary "$OUT/soak-summary.txt" --anomalies "$OUT/soak-anomalies.log" \
    > "$OUT/soak.out" 2>&1
echo $? > "$OUT/soak.exit"
NOW=$(pidin -p steled -f a | tail -n 1 | tr -d ' ')
pidin -p steled mem | grep -F steled | head -n 24 > "$OUT/steled.mem.end" 2>&1
echo "steled pid at start $PID, at end $NOW" > "$OUT/steled.pid.end"
tail -n 100 /data/var/tmp/steled.log > "$OUT/steled.log.tail" 2>&1
sloginfo 2>/dev/null | grep -i 'stele' | tail -n 100 > "$OUT/slog-steled.txt"
ls -l /var/stele > "$OUT/var-stele.txt" 2>&1
rm -f /dev/shmem/soak-writes.log
echo done > "$OUT/state"
