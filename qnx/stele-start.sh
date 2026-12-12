#!/bin/sh
# SPDX-License-Identifier: Apache-2.0
# Start steled and restart it when it dies (docs/BUILDING.md section 10).
# It stops for good when steled exits with 0 (orderly stop) or 2 (fatal
# configuration error, for example a lock held by another instance).
# Usage: stele-start.sh [steled arguments]   (run as root; steled drops to uid 450)

if [ -z "$STELED" ]; then
    if [ -x /system/bin/steled ]; then STELED=/system/bin/steled; else STELED=/usr/sbin/steled; fi
fi
DELAY=${STELE_RESTART_DELAY:-0.2}
LOG=${STELE_LOG:-/tmp/steled.log}

while :; do
    "$STELED" -D "$@" >> "$LOG" 2>&1
    rc=$?
    case $rc in
    0)
        echo "stele-start: steled stopped in order" >> "$LOG"
        exit 0
        ;;
    2)
        echo "stele-start: steled exited with a configuration error, not restarting" >> "$LOG"
        exit 2
        ;;
    esac
    echo "stele-start: steled exited with status $rc, restarting in $DELAY s" >> "$LOG"
    sleep "$DELAY"
done
