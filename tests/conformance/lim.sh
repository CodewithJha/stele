#!/bin/sh
# SPDX-License-Identifier: Apache-2.0
# Stele target limits suite (docs/TESTING.md section 9, T-LIM-001 to T-LIM-010). POSIX sh, TAP output.
# Run as root on the QNX 8.0 guest:
#   STELED=/system/bin/steled PROBE=/system/bin/ppsprobe sh lim.sh > lim.tap
# It starts its own steled twice on /pps-lim: first with the default limits (T-LIM-001 to 007, 009)
# and then with small limits (T-LIM-008, T-LIM-010) so that the limits can be reached by one client.
# Expected values come from the test and from docs/ARCHITECTURE.md section 10, not from steled.

STELED=${STELED:-/system/bin/steled}
PROBE=${PROBE:-/system/bin/ppsprobe}
MNT=${MNT:-/pps-lim}
PD=${PD:-/tmp/stele-lim}
T=${TMPDIR:-/tmp}/stele-lim.$$
EV=$T/events.jsonl
SPID=
n=0; bad=0; WHY=
mkdir -p "$T" || exit 1

ok() { n=$((n + 1)); echo "ok $n - $1"; }
nok() { n=$((n + 1)); bad=$((bad + 1)); echo "not ok $n - $1"; [ -n "$WHY" ] && printf '%s\n' "$WHY" | sed 's/^/# /'; }
t() { WHY=; if "$3"; then ok "$1 $2"; else nok "$1 $2"; fi; }
want() { [ "$2" = "$3" ] && return 0; WHY="$WHY$1: expected [$2] got [$3]
"; return 1; }
errof() { sed -n 's/.*rc=-*[0-9]* err=\([A-Z?]*\) ms=.*/\1/p' "$1" | tail -n 1; }
val() { sed -n "s/^$2=\\([0-9]*\\)\$/\\1/p" "$1" | tail -n 1; }

start_steled() { # start_steled args...
    rm -rf "$PD" "$EV" "$T/spid"
    ( sh -c 'echo $$ > "$0"; exec "$@"' "$T/spid" "$STELED" -D -v -m "$MNT" -p "$PD" -e "file:$EV" "$@" > "$T/steled.log" 2>&1 & )
    i=0; while [ ! -s "$T/spid" ] && [ $i -lt 50 ]; do sleep 0.1; i=$((i + 1)); done
    SPID=$(cat "$T/spid")
    i=0; while [ ! -e "$MNT/.all" ] && [ $i -lt 50 ]; do sleep 0.2; i=$((i + 1)); done
    [ -e "$MNT/.all" ] || { echo "Bail out! steled did not attach $MNT"; cat "$T/steled.log"; exit 1; }
}
stop_steled() {
    [ -n "$SPID" ] || return 0
    slay -s TERM "$SPID" > /dev/null 2>&1
    i=0; while [ $i -lt 50 ] && [ -e "$MNT/.all" ]; do sleep 0.2; i=$((i + 1)); done
    SPID=
}
trap 'stop_steled; rm -rf "$T" "$PD"' EXIT

# the lim event for KEY exists in the event file (lines are JSON objects)
has_lim() { grep '"lim"' "$EV" 2> /dev/null | grep -q "\"key\":\"$1\""; }
repeat() { awk -v c="$2" -v n="$1" 'BEGIN { for (i = 0; i < n; i++) printf "%s", c }'; }

echo "TAP version 13"

t_lim_001() {
    mkdir "$MNT/l1" || return 1
    "$PROBE" mkmany "$MNT/l1/o" 5000 > "$T/o" 2> "$T/e"
    made=$(val "$T/o" created)
    ex=$(ls "$MNT/l1" | grep -c '^o[0-9]')
    want "errno of the first failure" ENOSPC "$(errof "$T/e")" || return 1
    want "objects created in l1 equals what ls shows" "$made" "$ex" || return 1
    # directories do not count against the object limit: l1 plus 4096 objects exist
    want "objects created before the failure" 4096 "$made" || return 1
    has_lim objects || { WHY="no lim event with key objects: $(grep '"lim"' "$EV" | tail -n 1)"; return 1; }
    # after deleting one object a new one can be created
    rm "$MNT/l1/o0" && : > "$MNT/l1/again" || { WHY="create after rm failed"; return 1; }
}

t_lim_002() {
    p=$MNT; d=1
    while [ $d -le 16 ]; do
        p=$p/d$d
        "$PROBE" mkdir "$p" 2> "$T/e" > /dev/null
        [ "$(errof "$T/e")" = OK ] || { WHY="mkdir at depth $d failed: $(cat "$T/e")"; return 1; }
        d=$((d + 1))
    done
    "$PROBE" mkdir "$p/d17" 2> "$T/e" > /dev/null
    want "mkdir at depth 17" ENAMETOOLONG "$(errof "$T/e")" || return 1
    "$PROBE" open "$p/obj17" creat 2> "$T/e" > /dev/null
    want "object at depth 17" ENAMETOOLONG "$(errof "$T/e")" || return 1
    has_lim depth || has_lim name || { WHY="no lim event for depth or name"; return 1; }
}

t_lim_003() {
    ok255=$(repeat 255 a); long=$(repeat 256 a)
    "$PROBE" open "$MNT/$ok255" creat 2> "$T/e" > /dev/null
    want "255-byte name" OK "$(errof "$T/e")" || return 1
    "$PROBE" open "$MNT/$long" creat 2> "$T/e" > /dev/null
    want "256-byte name" ENAMETOOLONG "$(errof "$T/e")" || return 1
    has_lim name || { WHY="no lim event with key name"; return 1; }
}

t_lim_004() {
    cat /dev/null > "$MNT/l4" || return 1
    v=$(repeat 8000 x)
    # the subscriber opens in delta mode and never reads; 100 writes of 8 000 bytes are about
    # 800 KB, above the 256 KiB default backlog
    cat > "$T/l4.script" <<EOF
open R r $MNT/l4?delta
read R
open W w $MNT/l4
EOF
    i=0
    while [ $i -lt 100 ]; do echo "write W v::$i$v\n" >> "$T/l4.script"; i=$((i + 1)); done
    echo "read R" >> "$T/l4.script"
    s=$(date +%s)
    "$PROBE" script < "$T/l4.script" > "$T/o" 2> /dev/null
    e=$(date +%s)
    grep -q 'write err' "$T/o" && { WHY="a write failed: $(grep 'write err' "$T/o" | head -n 1)"; return 1; }
    grep -q '^|@l4$' "$T/o" || { WHY="no purge line (|@l4) for the idle subscriber: $(head -c 200 "$T/o")"; return 1; }
    grep -q "^v::99x" "$T/o" || { WHY="the full object after the purge does not hold the last write"; return 1; }
    [ $((e - s)) -lt 60 ] || { WHY="the 100 writes took $((e - s)) s"; return 1; }
}

t_lim_005() {
    "$PROBE" attrs "$MNT/l5" 300 > "$T/o" 2> "$T/e"
    want "written before the failure" 256 "$(val "$T/o" written)" || return 1
    want "errno of the 257th attribute" ENOSPC "$(errof "$T/e")" || return 1
    want "attributes on the object" 256 "$("$PROBE" read "$MNT/l5" 65536 2> /dev/null | grep -c '^a[0-9]')" || return 1
    has_lim attrs || { WHY="no lim event with key attrs"; return 1; }
}

t_lim_006() {
    "$PROBE" bigval "$MNT/l6" big 32768 2> "$T/e" > /dev/null
    want "32768-byte value" OK "$(errof "$T/e")" || return 1
    "$PROBE" bigval "$MNT/l6b" big 32769 2> "$T/e" > /dev/null
    want "32769-byte value" EFBIG "$(errof "$T/e")" || return 1
    has_lim value || { WHY="no lim event with key value"; return 1; }
}

t_lim_007() {
    "$PROBE" bigval "$MNT/l7" a0 32768 2> "$T/e" > /dev/null
    want "first 32 KiB value" OK "$(errof "$T/e")" || return 1
    "$PROBE" bigval "$MNT/l7" a1 32768 2> "$T/e" > /dev/null
    want "second 32 KiB value (object over 64 KiB)" EFBIG "$(errof "$T/e")" || return 1
    "$PROBE" read "$MNT/l7" 65536 2> /dev/null | grep -q '^a1:' && { WHY="a1 was stored although the write failed"; return 1; }
    printf 'small::1\n' >> "$MNT/l7" || { WHY="a small write fails after the rejected one"; return 1; }
    has_lim object || { WHY="no lim event with key object"; return 1; }
}

t_lim_009() {
    cat /dev/null > "$MNT/l9" || return 1
    "$PROBE" openmany "$MNT/l9" 250 > "$T/o" 2> "$T/e"
    want "opens before the failure" 200 "$(val "$T/o" opened)" || return 1
    want "errno of the 201st open" ENFILE "$(errof "$T/e")" || return 1
    has_lim opens || { WHY="no lim event with key opens"; return 1; }
    # another object is not affected by the 200 opens of l9 (the descriptors closed at exit)
    "$PROBE" open "$MNT/l9" 2> "$T/e" > /dev/null
    want "open after the opener exited" OK "$(errof "$T/e")" || return 1
}

# T-LIM-001 first, on a fresh tree: it fills the tree to the object limit
start_steled
t T-LIM-001 "the 4097th object fails with ENOSPC and emits a lim event" t_lim_001
stop_steled
start_steled

t T-LIM-002 "depth 17 fails with ENAMETOOLONG" t_lim_002
t T-LIM-003 "256-byte names fail with ENAMETOOLONG, 255 work" t_lim_003
t T-LIM-004 "a subscriber that never reads is purged at its backlog; the writer is never blocked" t_lim_004
t T-LIM-005 "the 257th attribute fails with ENOSPC" t_lim_005
t T-LIM-006 "a 32 KiB + 1 value fails with EFBIG" t_lim_006
t T-LIM-007 "a write that would make the object exceed 64 KiB fails with EFBIG" t_lim_007
t T-LIM-009 "the 201st open of one object fails with ENFILE" t_lim_009

# ---- small limits: mem 256 KiB, ocbs 40, groups 8 ----
stop_steled
start_steled -L mem=262144,ocbs=40,groups=8

t_lim_008() {
    # values of 30 000 bytes, one per object, until the 256 KiB of object data are used
    i=0; acc=0; lasterr=OK
    while [ $i -lt 20 ]; do
        "$PROBE" bigval "$MNT/m$i" v 30000 2> "$T/e" > /dev/null
        lasterr=$(errof "$T/e")
        [ "$lasterr" = OK ] || break
        acc=$((acc + 30000)); i=$((i + 1))
    done
    want "errno when mem is used up" ENOSPC "$lasterr" || return 1
    [ $acc -le 262144 ] || { WHY="accepted $acc bytes of values, above mem 262144"; return 1; }
    [ $acc -ge 196608 ] || { WHY="refused after only $acc bytes of values (mem 262144)"; return 1; }
    has_lim mem || { WHY="no lim event with key mem"; return 1; }
    # freeing an object frees memory
    rm "$MNT/m0" && "$PROBE" bigval "$MNT/mfree" v 30000 2> "$T/e" > /dev/null
    want "write after rm" OK "$(errof "$T/e")" || return 1
}

t_lim_010() {
    cat /dev/null > "$MNT/c1" || return 1
    "$PROBE" openmany "$MNT/c1" 100 > "$T/o" 2> "$T/e"
    got=$(val "$T/o" opened)
    want "errno when the OCB limit is hit" ENFILE "$(errof "$T/e")" || return 1
    [ "$got" -ge 30 ] && [ "$got" -le 40 ] || { WHY="opened $got descriptors with ocbs=40"; return 1; }
    has_lim ocbs || { WHY="no lim event with key ocbs"; return 1; }
    "$PROBE" openmany "$MNT/.notify" 20 > "$T/o" 2> "$T/e"
    got=$(val "$T/o" opened)
    want "errno when the group limit is hit" ENOSPC "$(errof "$T/e")" || return 1
    want "groups opened before the failure" 8 "$got" || return 1
    has_lim groups || { WHY="no lim event with key groups"; return 1; }
}

t T-LIM-008 "object data never exceeds mem; writes beyond it fail with ENOSPC" t_lim_008
t T-LIM-010 "OCB and group limits" t_lim_010

echo "1..$n"
echo "# $((n - bad)) of $n passed"
[ $bad = 0 ]
