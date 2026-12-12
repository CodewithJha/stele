#!/bin/sh
# SPDX-License-Identifier: Apache-2.0
# Target tests for the pulse-timer group commit and for dead-client cleanup (docs/DECISIONS.md D-113).
# POSIX sh, TAP output, run as root on the QNX guest:
#   STELED=/tmp/steled PROBE=/tmp/ppsprobe sh dead.sh > dead.tap
# It starts its own steled on /pps-dead. Expected values come from this script (the pids it
# killed, the writes it made) and from the process manager's figures for steled, not from steled.

STELED=${STELED:-/tmp/steled}
PROBE=${PROBE:-/tmp/ppsprobe}
MNT=${MNT:-/pps-dead}
PD=${PD:-/tmp/stele-dead}
T=${TMPDIR:-/tmp}/stele-dead.$$
EV=$T/events.jsonl
K=${K:-8}
SPID=
n=0; pass=0; fail=0
mkdir -p "$T" || exit 1

ok() { n=$((n + 1)); pass=$((pass + 1)); echo "ok $n - $1"; }
nok() { n=$((n + 1)); fail=$((fail + 1)); echo "not ok $n - $1"; shift; for l in "$@"; do echo "# $l"; done; }

launch_steled() {
    rm -f "$T/spid" "$EV"
    ( sh -c 'echo $$ > "$0"; exec "$@"' "$T/spid" "$STELED" -D -v -m "$MNT" -p "$PD" -e "file:$EV" "$@" > "$T/steled.log" 2>&1 & )
    i=0; while [ ! -s "$T/spid" ] && [ $i -lt 50 ]; do sleep 0.1; i=$((i + 1)); done
    SPID=$(cat "$T/spid")
    i=0; while [ ! -e "$MNT/.all" ] && [ $i -lt 50 ]; do sleep 0.2; i=$((i + 1)); done
}
stop_steled() {
    [ -n "$SPID" ] || return 0
    slay -s TERM "$SPID" > /dev/null 2>&1
    i=0; while [ $i -lt 50 ] && [ -e "$MNT/.all" ]; do sleep 0.2; i=$((i + 1)); done
    SPID=
}
trap 'stop_steled; rm -rf "$T"' EXIT

# pi FIELD : private_kb or threads of steled, from the process manager
pi() { "$PROBE" procinfo "$SPID" | tr ' ' '\n' | sed -n "s/^$1=//p"; }

# steled's own list of open descriptors, from its newest "sync" event (sent every second):
# [ocb, state, queued bytes] per descriptor. count_state STATE counts the ones in that state.
last_sync() { grep '"k":"sync"' "$EV" | tail -n 1; }
count_state() { last_sync | grep -o "\"$1\"" | wc -l | tr -d ' '; }
# wait_sync STATE COUNT : poll until the newest sync event has COUNT descriptors in STATE (at most 6 s)
wait_sync() {
    i=0
    while [ $i -lt 30 ]; do
        [ "$(count_state "$1")" = "$2" ] && return 0
        sleep 0.2; i=$((i + 1))
    done
    return 1
}
wait_empty() {
    i=0
    while [ $i -lt 30 ]; do
        last_sync | grep -q '"ocbs":\[\]' && return 0
        sleep 0.2; i=$((i + 1))
    done
    return 1
}

echo "# stele dead-client and group-commit checks on $(uname -srm), $(date)"
rm -rf "$PD"

# ---- T-GRP-001: group commit by the pulse timer ----------------------------
launch_steled "-S" "group:50"
[ -n "$SPID" ] && [ -e "$MNT/.all" ] || { echo "Bail out! steled did not start"; cat "$T/steled.log"; exit 1; }

t_grp_001() {
    N=60
    k=1
    while [ $k -le $N ]; do printf 'seq:n:%d\n' $k > "$MNT/g$((k % 4))"; k=$((k + 1)); done
    sleep 1
    recs=$(grep '"k":"j"' "$EV" | sed -n 's/.*"rec":\([0-9]*\).*/\1/p' | awk '{s += $1} END {print s + 0}')
    syncs=$(grep -c '"k":"j"' "$EV")
    echo "# $N acknowledged writes; fsync events: $syncs; records made durable: $recs"
    [ "$recs" -ge "$N" ] || { echo "# fewer records durable than writes"; return 1; }
    [ "$syncs" -ge 1 ] && [ "$syncs" -lt "$N" ] || { echo "# fsyncs were not grouped"; return 1; }
}
if t_grp_001; then ok "T-GRP-001 60 group-mode writes are made durable by the timer, in fewer fsyncs than writes"; else nok "T-GRP-001 group commit"; fi

t_grp_002() {
    ! grep -q 'falling back' "$T/steled.log"
}
if t_grp_002; then ok "T-GRP-002 the persist thread runs on the pulse timer (no fallback message)"; else nok "T-GRP-002 timer fallback" "$(cat "$T/steled.log")"; fi

t_grp_003() {
    # a write that is idle for longer than the group interval must still be synced by the timer alone
    before=$(grep -c '"k":"j"' "$EV")
    printf 'seq:n:1000\n' > "$MNT/g9"
    sleep 0.5
    after=$(grep -c '"k":"j"' "$EV")
    echo "# fsync events before $before, after $after"
    [ "$after" -gt "$before" ]
}
if t_grp_003; then ok "T-GRP-003 one isolated write is synced within 500 ms with no other traffic"; else nok "T-GRP-003 isolated write"; fi

# ---- dead clients ---------------------------------------------------------
BIG=$(awk 'BEGIN { s = ""; for (i = 0; i < 2000; i++) s = s "x"; print s }')
printf 'v::%s\n' "$BIG" > "$MNT/w"

# one round: K ?wait readers and K .all?delta subscribers that never read, 200 writes that fill
# the subscriber queues, then SIGKILL of all of them. Prints the pids to $T/pids.
spawn_round() {
    : > "$T/pids"
    k=0
    while [ $k -lt $K ]; do
        "$PROBE" hold "$MNT/w?wait" read > "$T/h-w$k" 2>&1 &
        "$PROBE" hold "$MNT/.all?delta" > "$T/h-d$k" 2>&1 &
        k=$((k + 1))
    done
    i=0
    while [ $i -lt 50 ] && [ "$(cat "$T"/h-w* "$T"/h-d* 2> /dev/null | grep -c '^HOLD')" -lt $((2 * K)) ]; do sleep 0.2; i=$((i + 1)); done
    cat "$T"/h-w* "$T"/h-d* | sed -n 's/^HOLD //p' > "$T/pids"
    j=0
    while [ $j -lt 200 ]; do printf 'v::%s%d\n' "$BIG" $j > "$MNT/w"; j=$((j + 1)); done
}
kill_round() {
    for p in $(cat "$T/pids"); do slay -s KILL "$p" > /dev/null 2>&1; done
    sleep 0.3
    rm -f "$T"/h-w* "$T"/h-d*
}

ROUNDS=5
echo "# steled before any client: private_kb=$(pi private_kb) threads=$(pi threads); open descriptors in its sync event: $(last_sync | grep -o '"ocbs":.*')"
: > "$T/allpids"
r=1
while [ $r -le $ROUNDS ]; do
    spawn_round
    wait_sync waiting $K; W=$(count_state waiting)
    wait_sync pending $K; P=$(count_state pending)
    echo "# round $r, $((2 * K)) clients alive: sync event lists $W waiting and $P pending; private_kb=$(pi private_kb)"
    echo "# round $r, sync event: $(last_sync | cut -c1-300)"
    [ $r = 1 ] && { W1=$W; P1=$P; }
    cat "$T/pids" >> "$T/allpids"
    kill_round
    wait_empty; E=$?
    echo "# round $r, clients killed: sync event lists $(last_sync | grep -o '"ocbs":.*'); private_kb=$(pi private_kb)"
    [ $r = 1 ] && E1=$E
    eval "KB$r=\$(pi private_kb)"
    EMPTY_LAST=$E
    r=$((r + 1))
done

t_dead_001() { [ "$W1" = "$K" ] && [ "$P1" = "$K" ]; }
if t_dead_001; then ok "T-DEAD-001 before the kill steled listed $K held ?wait reads and $K delta subscribers with queued data"; else nok "T-DEAD-001 precondition" "waiting=$W1 pending=$P1 expected $K each"; fi

t_dead_002() { [ "$E1" = 0 ] && [ "$EMPTY_LAST" = 0 ]; }
if t_dead_002; then ok "T-DEAD-002 after kill -9 of $((2 * K)) clients steled lists no open descriptors (first and last round)"; else nok "T-DEAD-002 descriptors left" "$(last_sync)"; fi

t_dead_003() {
    # every open that came from a killed pid has a matching close event
    opens=0; closed=0; bad=""
    for p in $(sort -u "$T/allpids"); do
        for o in $(grep '"k":"open"' "$EV" | grep "\"pid\":$p," | sed -n 's/.*"ocb":\([0-9]*\),.*/\1/p'); do
            opens=$((opens + 1))
            if grep -q "\"k\":\"close\",\"ocb\":$o}" "$EV"; then closed=$((closed + 1)); else bad="$bad $o"; fi
        done
    done
    echo "# opens by killed pids: $opens, with a close event: $closed"
    [ "$opens" -ge $((6 * K)) ] && [ "$opens" = "$closed" ]
}
if t_dead_003; then ok "T-DEAD-003 every descriptor of a killed client got a close event in steled"; else nok "T-DEAD-003 close events" "unclosed ocbs:$bad"; fi

t_dead_004() {
    # The allocator keeps freed memory, so the figure moves up and down by some hundred KiB. A
    # round that leaked its queues would add 8 * 140980 bytes (about 1100 KiB) each time.
    echo "# private_kb after each round: $KB1 $KB2 $KB3 $KB4 $KB5"
    [ $((KB5 - KB1)) -le 256 ]
}
if t_dead_004; then ok "T-DEAD-004 steled memory is not higher after 5 rounds of killed clients than after the first (limit +256 KiB; a leak would add about 1100 KiB per round)"; else nok "T-DEAD-004 memory" "KB1=$KB1 KB2=$KB2 KB3=$KB3 KB4=$KB4 KB5=$KB5"; fi

t_dead_005() {
    # the killed ?wait readers left no waiter behind: a new reader is released by exactly one write
    "$PROBE" readtmo "$MNT/w?wait" 3000 1 > "$T/new" 2> "$T/new.err" &
    rp=$!
    sleep 0.5
    printf 'v::after\n' > "$MNT/w"
    wait $rp
    echo "# new reader: $(tr '\n' ' ' < "$T/new.err")"
    grep -q 'err=OK' "$T/new.err" && ! grep -q 'rc=0 ' "$T/new.err"
}
if t_dead_005; then ok "T-DEAD-005 steled still serves a new ?wait reader (released by a write) after the others were killed"; else nok "T-DEAD-005 new reader" "$(cat "$T/new" "$T/new.err")"; fi

t_dead_006() { [ -n "$(pi threads)" ] && ! grep -qi 'error\|fail' "$T/steled.log"; }
if t_dead_006; then ok "T-DEAD-006 steled is still running and logged no error"; else nok "T-DEAD-006 steled state" "$(tail -n 5 "$T/steled.log")"; fi

echo "1..$n"
echo "# tests $n, pass $pass, fail $fail"
[ $fail = 0 ]
