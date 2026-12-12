#!/bin/sh
# SPDX-License-Identifier: Apache-2.0
# Boot check inside the guest: is steled running as uid/gid 450 with the two abilities, and does
# /pps work? Prints TAP. Exit status 1 when a check fails.
# Usage (guest, as root): stele-check.sh [MOUNT]      default MOUNT is /pps
# Set EXPECT_TYPE=stele_t to also check the security type (image built with -s open or secure).
MNT=${1:-/pps}
n=0; bad=0
ok() { n=$((n + 1)); echo "ok $n - $1"; }
nok() { n=$((n + 1)); bad=$((bad + 1)); echo "not ok $n - $1"; [ -n "$2" ] && echo "# $2"; }

echo "TAP version 13"
# 1 steled is running
LINE=$(pidin -p steled -F "%a %N uid=%U gid=%V euid=%W egid=%X" 2>/dev/null | awk 'NR==2 {print}')
if [ -n "$LINE" ]; then ok "steled is running"; else nok "steled is running"; fi
echo "# $LINE"

# 2 non-root ids
if echo "$LINE" | awk '{ if ($0 ~ /uid= *450 gid= *450 euid= *450 egid= *450/) exit 0; exit 1 }'; then
    ok "T-SEC-001 steled runs with uid, gid, euid and egid 450"
else
    nok "T-SEC-001 steled runs with uid, gid, euid and egid 450" "$LINE"
fi

# 3 abilities a non-root process may use (column N), lines look like: "pathspace  RNL-"
ABIL=$(pidin -p steled -F "%a %28n %k" 2>/dev/null | awk 'NF == 2 && $2 ~ /^.N/ {print $1}' | sort | tr '\n' ' ')
# Under a security policy QNX also gives every type the abilities it does not treat as
# privileged (DECISIONS D-77); no privileged one may appear.
WANT="pathspace public_channel "
[ -n "$EXPECT_TYPE" ] && WANT="fork map_fixed pathspace pgrp prot_exec prot_write_and_exec public_channel rconstraint runstate_burst sigev_thread spawn untrusted_exec "
if [ "$ABIL" = "$WANT" ]; then
    ok "T-SEC-002 steled holds only the expected abilities for non-root use ($WANT)"
else
    nok "T-SEC-002 steled holds only the expected abilities for non-root use" "got: $ABIL"
fi

# 4 /pps lists
if ls -a "$MNT" > /dev/null 2>&1; then ok "ls $MNT works"; else nok "ls $MNT works"; fi

# 5 write and read back
D=$MNT/stele-check
mkdir -p "$D" 2>/dev/null
echo "temp_c:n:21.5" >> "$D/probe" 2>/dev/null
GOT=$(cat "$D/probe" 2>/dev/null | tr '\n' '|')
if [ "$GOT" = "@probe|temp_c:n:21.5|" ]; then ok "write and read back an object"; else nok "write and read back an object" "got: $GOT"; fi
rm -f "$D/probe"; rmdir "$D" 2>/dev/null

# 6 security type
if [ -n "$EXPECT_TYPE" ]; then
    T=$(pidin -p steled -f an_ 2>/dev/null | awk 'NR==2 {print $NF}')
    if [ "$T" = "$EXPECT_TYPE" ]; then ok "steled runs as security type $EXPECT_TYPE"; else nok "steled runs as security type $EXPECT_TYPE" "got: $T"; fi
fi
# 7 the boot script restarts steled after SIGKILL (T-SEC-005); only with RESTART=1 because it
# interrupts /pps for a moment
if [ "${RESTART:-0}" = 1 ]; then
    OLD=$(pidin -p steled -F "%a" 2>/dev/null | awk 'NR==2 {print $1}')
    slay -s KILL steled > /dev/null 2>&1
    sleep 4
    NEW=$(pidin -p steled -F "%a" 2>/dev/null | awk 'NR==2 {print $1}')
    if [ -n "$NEW" ] && [ "$NEW" != "$OLD" ] && ls "$MNT" > /dev/null 2>&1; then
        ok "T-SEC-005 steled restarted after kill -9 (pid $OLD, then $NEW) and $MNT answers"
    else
        nok "T-SEC-005 steled restarted after kill -9" "old=$OLD new=$NEW"
    fi
fi
echo "1..$n"
[ "$bad" = 0 ]
