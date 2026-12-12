#!/bin/sh
# SPDX-License-Identifier: Apache-2.0
# Stele target replay suite (docs/INSPECTOR-UI.md section 10, T-RPL-001 to T-RPL-005). POSIX sh, TAP output.
# Run as root on the QNX 8.0 guest:
#   STELED=/system/bin/steled REPLAY=/system/bin/stele-replay sh rpl.sh > rpl.tap
# It starts its own steled on /pps-rpl, records a known sequence of operations with stele-replay -r,
# and replays the recording. Expected values come from the operations the test performs, not from
# the recording.

STELED=${STELED:-/system/bin/steled}
REPLAY=${REPLAY:-/system/bin/stele-replay}
MNT=${MNT:-/pps-rpl}
PD=${PD:-/tmp/stele-rpl}
T=${TMPDIR:-/tmp}/stele-rpl.$$
REC=$T/session.stelerec
SPID=
n=0; bad=0; WHY=
mkdir -p "$T" || exit 1

ok() { n=$((n + 1)); echo "ok $n - $1"; }
nok() { n=$((n + 1)); bad=$((bad + 1)); echo "not ok $n - $1"; [ -n "$WHY" ] && printf '%s\n' "$WHY" | sed 's/^/# /'; }
t() { WHY=; if "$3"; then ok "$1 $2"; else nok "$1 $2"; fi; }
want() { [ "$2" = "$3" ] && return 0; WHY="$WHY$1: expected [$2] got [$3]
"; return 1; }
now_ms() { echo $(( $(date +%s%N) / 1000000 )); }

start_steled() {
    rm -rf "$PD" "$T/spid"
    ( sh -c 'echo $$ > "$0"; exec "$@"' "$T/spid" "$STELED" -D -m "$MNT" -p "$PD" > "$T/steled.log" 2>&1 & )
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

# One line per recorded entry: kind and path
kinds() { sed -n 's/^{"dt":[0-9.]*,"k":"\([a-z]*\)","p":"\([^"]*\)".*/\1 \2/p' "$1"; }
wlines() { grep '"k":"w"' "$1" | sed 's/^{"dt":[0-9.]*,"k":"w","p":"\([^"]*\)","a":\(.*\),"d":\[\]}$/\1 \2/'; }

# The state of directory $1: object names, and the attributes of each
state() {
    for f in $(ls "$1" | sort); do
        printf '%s:' "$f"
        cat "$1/$f" | grep -v '^@' | tr '\n' ' '
        echo
    done
}

# Operations performed under the recorder. A shell redirect truncates and then writes.
ops() {
    d=$1
    : > $d/a; sleep 0.3
    echo x:n:1 > $d/a; sleep 0.3
    : > $d/b; sleep 0.3
    echo x:n:2 > $d/a; sleep 0.3
    : > $d/c; sleep 0.3
    echo y::hi > $d/c; sleep 0.3
    rm $d/c; sleep 0.3
    : > $d/a; sleep 0.3
    echo m::done > $d/b; sleep 0.3
}
WANT_KINDS="cr /pps-rpl/d/a
tr /pps-rpl/d/a
w /pps-rpl/d/a
cr /pps-rpl/d/b
tr /pps-rpl/d/a
w /pps-rpl/d/a
cr /pps-rpl/d/c
tr /pps-rpl/d/c
w /pps-rpl/d/c
rm /pps-rpl/d/c
tr /pps-rpl/d/a
tr /pps-rpl/d/b
w /pps-rpl/d/b"
WANT_STATE="a:
b:m::done "

echo "TAP version 13"
start_steled

t_rpl_001() {
    mkdir "$MNT/d" || return 1
    "$REPLAY" -m "$MNT" -r "$MNT/d" -o "$REC" -d 7 > "$T/rec.out" 2>&1 &
    RP=$!
    sleep 1
    ops "$MNT/d"
    wait $RP
    want "recorder exit" 0 $? || return 1
    want "recorded entries" "$WANT_KINDS" "$(kinds "$REC")" || return 1
    want "attributes of the writes" '/pps-rpl/d/a [["x","n","1",""]]
/pps-rpl/d/a [["x","n","2",""]]
/pps-rpl/d/c [["y","","hi",""]]
/pps-rpl/d/b [["m","","done",""]]' "$(wlines "$REC")" || return 1
    head -n 1 "$REC" | grep -q '"source":"stele-replay"' || { WHY="header line: $(head -n 1 "$REC")"; return 1; }
    grep -q 'recorded 13 lines (0 purges, 0 bad delta lines)' "$T/rec.out" || { WHY="summary: $(cat "$T/rec.out")"; return 1; }
    want "state after the run" "$WANT_STATE" "$(state "$MNT/d")" || return 1
}
t T-RPL-001 "recorded entries match the operations performed under the recorder" t_rpl_001

# A recording holds the objects below the directory it was made in, not the directory itself; the replay
# creates the missing directories (docs/DECISIONS.md D-84, D-90). Tests that need the old state start empty.
reset_tree() { rm -rf "$MNT/d" "$MNT/e" 2> /dev/null; }

t_rpl_002() {
    reset_tree
    s=$(now_ms)
    "$REPLAY" -s 1 -m "$MNT" "$REC" > "$T/r1.out" 2>&1
    rc=$?
    e=$(now_ms)
    el=$((e - s))
    want "exit status" 0 $rc || return 1
    want "state after replay" "$WANT_STATE" "$(state "$MNT/d")" || return 1
    grep -q 'applied 13, ignored 0, skipped 0 (cut or redacted), late [0-9]* (>' "$T/r1.out" || { WHY="summary: $(cat "$T/r1.out")"; return 1; }
    # the recording spans about 3.6 s; at -s 1 the replay takes about as long
    [ $el -ge 3300 ] && [ $el -lt 9000 ] || { WHY="elapsed $el ms, expected 3300 to 9000"; return 1; }
    echo "# replay at -s 1 took $el ms: $(tail -n 1 "$T/r1.out")"
    "$REPLAY" -s 1 -m "$MNT" "$T/missing.stelerec" > /dev/null 2> "$T/r1.err"
    want "exit status for a missing file" 1 $? || return 1
    # a write that fails: the mount point of the recorded paths does not exist (and is never created)
    "$REPLAY" -s 0 -m "$MNT" --remap "$MNT/d=/pps-rpl-none/d" "$REC" > /dev/null 2> "$T/r1.err"
    want "exit status when a write fails (no mount point)" 2 $? || return 1
    # the guest reports ENOSYS ("Function not implemented") for mkdir below a missing top-level directory, not ENOENT
    grep -q "$REC:2: write failed: " "$T/r1.err" || { WHY="message: $(cat "$T/r1.err")"; return 1; }
    [ ! -e /pps-rpl-none ] || { WHY="/pps-rpl-none was created"; return 1; }
}
t T-RPL-002 "replay at -s 1 applies the lines in order, keeps real time, reports late, exit codes 0, 1, 2" t_rpl_002

t_rpl_003() {
    reset_tree
    s=$(now_ms)
    "$REPLAY" -s 4 -m "$MNT" "$REC" > "$T/r4.out" 2>&1
    want "exit status at -s 4" 0 $? || return 1
    e=$(now_ms); el4=$((e - s))
    want "state after -s 4" "$WANT_STATE" "$(state "$MNT/d")" || return 1
    [ $el4 -ge 800 ] && [ $el4 -lt 2600 ] || { WHY="elapsed at -s 4: $el4 ms, expected 800 to 2600"; return 1; }
    reset_tree
    s=$(now_ms)
    "$REPLAY" -s 0 -m "$MNT" "$REC" > "$T/r0.out" 2>&1
    want "exit status at -s 0" 0 $? || return 1
    e=$(now_ms); el0=$((e - s))
    want "state after -s 0" "$WANT_STATE" "$(state "$MNT/d")" || return 1
    [ $el0 -lt 1500 ] || { WHY="elapsed at -s 0: $el0 ms, expected under 1500"; return 1; }
    grep -q 'applied 13' "$T/r0.out" || { WHY="summary: $(cat "$T/r0.out")"; return 1; }
    echo "# -s 4 took $el4 ms, -s 0 took $el0 ms (recording length about 3600 ms)"
}
t T-RPL-003 "speed 4 shortens the run to a quarter, speed 0 does not sleep" t_rpl_003

t_rpl_004() {
    reset_tree
    "$REPLAY" -s 0 -m "$MNT" --remap "$MNT/d=$MNT/e" "$REC" > "$T/rm.out" 2>&1
    want "exit status" 0 $? || return 1
    want "state under the new path" "$WANT_STATE" "$(state "$MNT/e")" || return 1
    want "the original directory" "" "$(ls "$MNT/d" 2> /dev/null)" || return 1
}
t T-RPL-004 "--remap writes under the new path only" t_rpl_004

t_rpl_005() {
    reset_tree
    "$REPLAY" -n -s 0 -m "$MNT" "$REC" > "$T/dry.out" 2> "$T/dry.err"
    want "exit status" 0 $? || return 1
    want "objects in d" "" "$(ls "$MNT/d" 2> /dev/null)" || return 1
    want "dry run output" "create obj /pps-rpl/d/a
truncate /pps-rpl/d/a
write /pps-rpl/d/a x:n:1
create obj /pps-rpl/d/b
truncate /pps-rpl/d/a
write /pps-rpl/d/a x:n:2
create obj /pps-rpl/d/c
truncate /pps-rpl/d/c
write /pps-rpl/d/c y::hi
remove obj /pps-rpl/d/c
truncate /pps-rpl/d/a
truncate /pps-rpl/d/b
write /pps-rpl/d/b m::done" "$(grep -v '^stele-replay:' "$T/dry.out")" || return 1
    grep -q 'applied 13' "$T/dry.out" || { WHY="summary: $(cat "$T/dry.out")"; return 1; }
}
t T-RPL-005 "-n prints the writes and performs none" t_rpl_005

t_rpl_007() {
    reset_tree
    "$REPLAY" -n -s 0 -m "$MNT" "$REC" > /dev/null 2>&1
    want "exit status of -n" 0 $? || return 1
    [ ! -e "$MNT/d" ] || { WHY="-n created $MNT/d"; return 1; }
    "$REPLAY" -s 0 -m "$MNT" --remap "$MNT/d=$MNT/x/y/z" "$REC" > "$T/mk.out" 2>&1
    want "exit status with missing directories" 0 $? || return 1
    want "directories created" "y
z" "$(ls "$MNT/x"; ls "$MNT/x/y")" || return 1
    want "state in the deepest directory" "$WANT_STATE" "$(state "$MNT/x/y/z")" || return 1
    "$REPLAY" -s 0 -m "$MNT" --remap "$MNT/d=$MNT/x/y/z" "$REC" > "$T/mk2.out" 2>&1
    want "second replay, directories exist" 0 $? || return 1
    rm -rf "$MNT/x" 2> /dev/null
    return 0
}
t T-RPL-007 "replay creates missing target directories; -n creates nothing" t_rpl_007

echo "1..$n"
[ $bad -eq 0 ] || exit 1
exit 0
