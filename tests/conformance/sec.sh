#!/bin/sh
# SPDX-License-Identifier: Apache-2.0
# Stele target security tests (docs/TESTING.md section 9, T-SEC-003, T-SEC-004, T-SEC-006 to T-SEC-009).
# T-SEC-001, T-SEC-002 and T-SEC-005 are checked by qnx/stele-check.sh.
# Run as root on a guest booted from a qnx/build-image.sh image, where steled already serves /pps:
#   sh sec.sh > sec.tap          (POLICY=yes when the image was built with -s open or secure)
# Expected values come from the test, not from steled.

MNT=${MNT:-/pps}
STELED=${STELED:-/system/bin/steled}
T=${TMPDIR:-/tmp}/stele-sec.$$
mkdir -p "$T" || exit 1
trap 'rm -rf "$T"' EXIT
n=0; bad=0
ok() { n=$((n + 1)); echo "ok $n - $1"; }
nok() { n=$((n + 1)); bad=$((bad + 1)); echo "not ok $n - $1"; [ -n "$2" ] && printf '%s\n' "$2" | sed 's/^/# /'; }
skip() { n=$((n + 1)); echo "ok $n - $1 # SKIP $2"; }

echo "TAP version 13"
[ -d "$MNT" ] || { echo "Bail out! $MNT is not served"; exit 1; }

# T-SEC-003 (target half): with a policy the guest has a policy id, the policy file validates,
# and steled runs as stele_t.
if [ "${POLICY:-no}" = yes ]; then
    ID=$(secpol -Q 2>&1)
    if secpol -v > "$T/v" 2>&1 && echo "$ID" | grep -q 'policy id:[1-9a-f]'; then
        ok "T-SEC-003 policy is loaded and validates ($ID)"
    else
        nok "T-SEC-003 policy is loaded and validates" "$ID $(cat "$T/v")"
    fi
    TYPE=$(pidin -p steled -f an_ 2>/dev/null | awk 'NR==2 {print $NF}')
    if [ "$TYPE" = stele_t ]; then ok "T-SEC-003 steled runs as stele_t"; else nok "T-SEC-003 steled runs as stele_t" "got [$TYPE]"; fi
else
    skip "T-SEC-003 policy is loaded and validates" "image has no policy"
    skip "T-SEC-003 steled runs as stele_t" "image has no policy"
fi

# The tests below run commands as other users with "on -u". A policy can forbid that for the
# login session; then they are skipped, not passed.
USERS=yes
on -u 1001:1001 true > /dev/null 2>&1 && on -u 1002:1002 true > /dev/null 2>&1 && on -u 1003:1001 true > /dev/null 2>&1 || USERS=no

# T-SEC-004: mode bits. uid 1001 creates an object with mode 0640 (umask 027); uid 1002 is a
# third user (other group); uid 1003 is in the owner's group.
if [ $USERS = no ]; then
    skip "T-SEC-004 mode bits" "on -u is not permitted for this session"
else
# ppsprobe does the I/O: a shell redirect by a non-root user failed with "too many files open in
# shell" under the secure policy (DECISIONS D-77).
PROBE=${PROBE:-/system/bin/ppsprobe}
errof() { sed -n 's/.*rc=-*[0-9]* err=\([A-Z?]*\) ms=.*/\1/p' "$1" | tail -n 1; }
printf 'a:n:1\n' | on -u 1001:1001 sh -c "umask 027; exec $PROBE write $MNT/sec4 -c" > /dev/null 2> "$T/c1"
ls -ln "$MNT/sec4" > "$T/ls" 2>&1
MODE=$(awk '{print $1, $3, $4}' "$T/ls")
printf 'a:n:2\n' | on -u 1002:1002 "$PROBE" write "$MNT/sec4" > /dev/null 2> "$T/w3"; E3=$(errof "$T/w3")
on -u 1002:1002 "$PROBE" read "$MNT/sec4" 65536 > /dev/null 2> "$T/r3"; ER3=$(errof "$T/r3")
on -u 1003:1001 "$PROBE" read "$MNT/sec4" 65536 > "$T/rg" 2> "$T/rg.e"; ERG=$(errof "$T/rg.e")
printf 'a:n:3\n' | on -u 1003:1001 "$PROBE" write "$MNT/sec4" > /dev/null 2> "$T/wg"; EG=$(errof "$T/wg")
printf 'a:n:4\n' | on -u 1001:1001 "$PROBE" write "$MNT/sec4" > /dev/null 2> "$T/wo"; EO=$(errof "$T/wo")
printf '@sec4\na:n:4\n' > "$T/exp"
on -u 1001:1001 "$PROBE" read "$MNT/sec4" 65536 > "$T/final" 2> /dev/null
if [ "$MODE" = "-rw-r----- 1001 1001" ] && [ "$E3" = EACCES ] && [ "$ER3" = EACCES ] && [ "$ERG" = OK ] \
   && grep -q '^a:n:1$' "$T/rg" && [ "$EG" = EACCES ] && [ "$EO" = OK ] && cmp -s "$T/exp" "$T/final"; then
    ok "T-SEC-004 mode 0640: other user gets EACCES on write and read, group member can read but gets EACCES on write, owner can write"
else
    nok "T-SEC-004 mode bits" "mode=[$MODE] other-write=$E3 other-read=$ER3 group-read=$ERG group-write=$EG owner-write=$EO final=[$(tr '\n' '|' < "$T/final")]"
fi
rm -f "$MNT/sec4"
fi

# T-SEC-006: a process that is not root cannot attach a path (no pathspace ability).
if [ $USERS = no ]; then
    skip "T-SEC-006 uid 1001 cannot attach a path" "on -u is not permitted for this session"
else
    on -u 1001:1001 "$STELED" -D -m /pps-sec6 -S none -U 1001:1001 > "$T/a6" 2>&1 &
    P6=$!
    sleep 2
    # the refusal must come from steled's own resmgr_attach, not from "on"
    if ! ls -d /pps-sec6 > /dev/null 2>&1 && grep -q '^steled: resmgr_attach /pps-sec6: Operation not permitted' "$T/a6"; then
        ok "T-SEC-006 uid 1001 cannot attach a path ($(head -n 1 "$T/a6"))"
    else
        nok "T-SEC-006 uid 1001 cannot attach a path" "log: $(cat "$T/a6")"
        slay -s TERM "$P6" > /dev/null 2>&1
    fi
    wait $P6 2> /dev/null
fi

# T-SEC-007: with a policy, root in the login session (not type stele_t) cannot attach either.
if [ "${POLICY:-no}" = yes ]; then
    "$STELED" -D -m /pps-sec7 -S none -U 0:0 > "$T/a7" 2>&1 &
    P7=$!
    sleep 2
    if ! ls -d /pps-sec7 > /dev/null 2>&1 && grep -q '^steled: resmgr_attach /pps-sec7: Operation not permitted' "$T/a7"; then
        ok "T-SEC-007 root outside stele_t cannot attach a path ($(head -n 1 "$T/a7"))"
    else
        nok "T-SEC-007 root outside stele_t cannot attach a path" "log: $(cat "$T/a7")"
        slay -s TERM "$P7" > /dev/null 2>&1
    fi
    wait $P7 2> /dev/null
else
    skip "T-SEC-007 root outside stele_t cannot attach a path" "image has no policy"
fi

# T-SEC-008: the state directory belongs to uid 450 with mode 0700; another user cannot read it.
SLS=$(ls -ldn /var/stele | awk '{print $1, $3, $4}')
if [ $USERS = yes ]; then on -u 1001:1001 ls /var/stele > "$T/s8" 2>&1; RC8=$?; else RC8=0; : > "$T/s8"; fi
if [ $USERS = no ]; then
    skip "T-SEC-008 /var/stele is private" "on -u is not permitted for this session"
elif [ "$SLS" = "drwx------ 450 450" ] && [ $RC8 != 0 ] && ! grep -q '^on:' "$T/s8"; then
    ok "T-SEC-008 /var/stele is drwx------ 450:450 and uid 1001 cannot list it"
else
    nok "T-SEC-008 /var/stele is private" "ls=[$SLS] other-ls rc=$RC8 $(cat "$T/s8")"
fi

# T-SEC-009: another user cannot stop steled.
BEFORE=$(pidin -p steled -F "%a" | awk 'NR==2 {print $1}')
[ $USERS = yes ] && on -u 1001:1001 slay -s KILL steled > "$T/s9" 2>&1
sleep 1
AFTER=$(pidin -p steled -F "%a" | awk 'NR==2 {print $1}')
if [ $USERS = no ]; then
    skip "T-SEC-009 another user cannot kill steled" "on -u is not permitted for this session"
elif [ -n "$BEFORE" ] && [ "$BEFORE" = "$AFTER" ]; then
    ok "T-SEC-009 uid 1001 cannot kill steled (pid $BEFORE still running)"
else
    nok "T-SEC-009 uid 1001 cannot kill steled" "before=$BEFORE after=$AFTER"
fi

echo "1..$n"
[ $bad = 0 ]
