#!/bin/sh
# SPDX-License-Identifier: Apache-2.0
# QPP mirror tests on the QNX 8.0 guest against a REAL QPP service (QPP-I1 to QPP-I7, docs/design/qpp-mirror.md
# section 4). POSIX sh, TAP output. Run as root on the guest:
#   QPP=/tmp/qpp BRIDGE=/tmp/stele-bridge STELED=/tmp/steled sh qpp.sh > qpp.tap
# QPP is built from its public source and copied in at run time; it is not part of this repository.
# The script starts its own QPP on /dev/qpp-test and its own steled on /pps-qpp-test, and stops them
# at the end. Expected values come from the test itself, not from the bridge.

QPP=${QPP:-/tmp/qpp}
BRIDGE=${BRIDGE:-/tmp/stele-bridge}
STELED=${STELED:-/tmp/steled}
QM=${QM:-/dev/qpp-test}
PM=${PM:-/pps-qpp-test}
PD=${PD:-/tmp/stele-qpp-test}
T=${TMPDIR:-/tmp}/stele-qpp.$$
EV=$T/events.jsonl
QR=$QM/stele/demo
n=0; bad=0; WHY=
QPID=; SPID=; BPID=
mkdir -p "$T" || exit 1

ok() { n=$((n + 1)); echo "ok $n - $1"; }
nok() { n=$((n + 1)); bad=$((bad + 1)); echo "not ok $n - $1"; [ -n "$WHY" ] && printf '%s\n' "$WHY" | sed 's/^/# /'; }
t() { WHY=; if "$3"; then ok "$1 $2"; else nok "$1 $2"; fi; }
want() { [ "$2" = "$3" ] && return 0; WHY="$WHY$1: expected [$2] got [$3]
"; return 1; }

launch() { # launch PIDVAR LOGFILE cmd args...
    pv=$1; lf=$2; shift 2
    rm -f "$T/pid"
    ( sh -c 'echo $$ > "$0"; exec "$@"' "$T/pid" "$@" > "$lf" 2>&1 & )
    i=0; while [ ! -s "$T/pid" ] && [ $i -lt 50 ]; do sleep 0.1; i=$((i + 1)); done
    eval "$pv=\$(cat $T/pid)"
}
killp() { [ -n "$1" ] && slay -s TERM "$1" > /dev/null 2>&1; }
start_qpp() { rm -f "$T/qpp.pid"; launch QPID "$T/qpp.log" "$QPP" -m "$QM" -l INF; i=0; while [ ! -d "$QM" ] && [ $i -lt 50 ]; do sleep 0.1; i=$((i + 1)); done; }
stop_qpp() { killp "$QPID"; QPID=; i=0; while [ -e "$QM" ] && [ $i -lt 50 ]; do sleep 0.1; i=$((i + 1)); done; }
start_steled() { launch SPID "$T/steled.log" "$STELED" -D -m "$PM" -p "$PD"; i=0; while [ ! -e "$PM/.all" ] && [ $i -lt 50 ]; do sleep 0.2; i=$((i + 1)); done; }
stop_steled() { killp "$SPID"; SPID=; i=0; while [ -e "$PM/.all" ] && [ $i -lt 50 ]; do sleep 0.2; i=$((i + 1)); done; }
start_bridge() { launch BPID "$T/bridge.log" "$BRIDGE" -c "$T/bridge.conf" -D -v -e "file:$EV"; }
cleanup() { killp "$BPID"; sleep 1; killp "$SPID"; killp "$QPID"; sleep 1; rm -rf "$T" "$PD"; }
trap cleanup EXIT

cat > "$T/bridge.conf" <<EOF
[bridge]
mount = $PM
label = qpptest
[export]
path = $PM/demo/**
[mqtt]
enabled = no
[qpp]
enabled = yes
mount = $QM
root = $QM/stele
EOF

qget() { cat "$QR/$1?text" 2>/dev/null | tr -d '\000\n'; }
# last qpp br event: field name -> value (numbers and strings without quotes)
qbr() { grep '"link":"qpp"' "$EV" | tail -n 1 | sed -n 's/.*"'"$1"'":"\{0,1\}\([^,"}]*\).*/\1/p'; }
wait_qbr() { # wait_qbr field value seconds
    i=0; while [ $i -lt $(($3 * 5)) ]; do [ "$(qbr "$1")" = "$2" ] && return 0; sleep 0.2; i=$((i + 1)); done; return 1
}
num_eq() { awk -v a="$1" -v b="$2" 'BEGIN { exit !(a != "" && a + 0 == b + 0) }'; }
wait_val() { # wait_val path expected seconds   (string compare)
    i=0; while [ $i -lt $(($3 * 5)) ]; do [ "$(qget "$1")" = "$2" ] && return 0; sleep 0.2; i=$((i + 1)); done; return 1
}
wait_num() { i=0; while [ $i -lt $(($3 * 5)) ]; do num_eq "$(qget "$1")" "$2" && return 0; sleep 0.2; i=$((i + 1)); done; return 1; }
nfiles() { ls "$QR" 2>/dev/null | while read -r o; do ls "$QR/$o" 2>/dev/null; done | wc -l | tr -d ' '; }

# The attribute set of QPP-I1: objects o0..o9, attributes a0..a9.
# a0 to a3 are numbers (QPP double), a4 and a5 booleans, a6 to a9 text.
val_of() { # val_of obj attr -> PPS line
    o=$1; a=$2
    case $a in
    a[0-3]) echo "$a:n:$((o * 10 + ${a#a})).25";;
    a4) echo "$a:b:true";;
    a5) echo "$a:b:false";;
    *) echo "$a::text $o $a";;
    esac
}
fill() {
    o=0
    while [ $o -lt 10 ]; do
        : > "$PM/demo/o$o"
        for a in a0 a1 a2 a3 a4 a5 a6 a7 a8 a9; do val_of "$o" "$a" >> "$PM/demo/o$o"; done
        o=$((o + 1))
    done
}
check_all() { # every value of the I1 set, read back from the QPP files
    ok_all=0; o=0
    while [ $o -lt 10 ]; do
        for a in a0 a1 a2 a3 a4 a5 a6 a7 a8 a9; do
            line=$(val_of "$o" "$a"); v=${line#*:*:}
            got=$(qget "o$o/$a")
            case $a in
            a[0-3]) num_eq "$got" "$v" || { WHY="$WHY o$o/$a: expected $v got [$got]
"; ok_all=1; };;
            *) [ "$got" = "$v" ] || { WHY="$WHY o$o/$a: expected [$v] got [$got]
"; ok_all=1; };;
            esac
        done
        o=$((o + 1))
    done
    return $ok_all
}

echo "TAP version 13"
start_qpp
[ -d "$QM" ] || { echo "Bail out! QPP did not appear at $QM"; cat "$T/qpp.log"; exit 1; }
rm -rf "$PD"; start_steled
[ -e "$PM/.all" ] || { echo "Bail out! steled did not attach $PM"; cat "$T/steled.log"; exit 1; }
mkdir -p "$PM/demo"
fill
: > "$EV"
start_bridge
wait_qbr published 100 20

i1() {
    want "published counter" 100 "$(qbr published)" || return 1
    check_all || return 1
    want "files" 100 "$(nfiles)" || return 1
    want "datatype a0" double "$(cat "$QR/o0/a0?metadata=datatype" | tr -d '\000\n')" || return 1
    want "datatype a4" boolean "$(cat "$QR/o0/a4?metadata=datatype" | tr -d '\000\n')" || return 1
    want "datatype a9" string "$(cat "$QR/o0/a9?metadata=datatype" | tr -d '\000\n')" || return 1
    want "rejected" 0 "$(qbr rejected)" || return 1
}
t QPP-I1 "100 attributes written through steled show up in the QPP value files with the chosen datatypes" i1

# changes after the first sync arrive as one write each
i1b() {
    echo "a0:n:99.25" >> "$PM/demo/o0"
    echo "a6::changed" >> "$PM/demo/o0"
    echo "a4:b:false" >> "$PM/demo/o0"
    wait_num o0/a0 99.25 10 && wait_val o0/a6 changed 10 && wait_val o0/a4 false 10
}
t QPP-I1 "later changes reach the value files" i1b

i2() {
    stop_qpp
    want "state while QPP is away" waiting "$(sleep 3; qbr state)" || return 1
    echo "a1:n:55.5" >> "$PM/demo/o1"            # a change while QPP is away
    start_qpp
    wait_qbr state connected 25 || { WHY="no reconnect, state [$(qbr state)]"; return 1; }
    wait_num o1/a1 55.5 15 || { WHY="o1/a1 [$(qget o1/a1)]"; return 1; }
    num_eq "$(qget o0/a0)" 99.25 || { WHY="o0/a0 [$(qget o0/a0)]"; return 1; }
    want "files after resync" 100 "$(nfiles)" || return 1
    want "resyncs seen as waiting then connected" 1 "$(grep -c '"link":"qpp","state":"waiting"' "$EV" | awk '{print ($1 >= 1)}')" || return 1
}
t QPP-I2 "QPP stopped and started: the mirror waits, then writes the full current state again" i2

i3() {
    stop_steled
    sleep 2
    start_steled
    echo "a2:n:123.75" >> "$PM/demo/o2"
    wait_num o2/a2 123.75 20 || { WHY="o2/a2 [$(qget o2/a2)] state [$(qbr state)]"; return 1; }
    wait_qbr state connected 10 || return 1
    want "files" 100 "$(nfiles)" || return 1
}
t QPP-I3 "steled restarted: the mirror reopens its streams, resyncs and keeps mirroring" i3

i4() {
    echo "-a9" >> "$PM/demo/o3"
    i=0; while [ -e "$QR/o3/a9" ] && [ $i -lt 50 ]; do sleep 0.2; i=$((i + 1)); done
    [ ! -e "$QR/o3/a9" ] || { WHY="a9 file still there after attribute delete"; return 1; }
    rm "$PM/demo/o4"
    i=0; while [ -e "$QR/o4" ] && [ $i -lt 50 ]; do sleep 0.2; i=$((i + 1)); done
    [ ! -e "$QR/o4" ] || { WHY="o4 directory still there after object delete: $(ls -a "$QR/o4")"; return 1; }
    want "stale" 0 "$(qbr stale)" || return 1
    want "files" 89 "$(nfiles)" || return 1
}
t QPP-I4 "an attribute and an object deleted in PPS are unlinked in QPP (unlink and rmdir work, nothing left stale)" i4

i5() {
    echo "a0:n:abc" >> "$PM/demo/o0"
    echo "a4:b:maybe" >> "$PM/demo/o0"
    echo "a1:n:1.5" >> "$PM/demo/o0"
    wait_num o0/a1 1.5 10 || return 1
    sleep 2
    num_eq "$(qget o0/a0)" 99.25 || { WHY="a0 changed to [$(qget o0/a0)]"; return 1; }
    want "a4" false "$(qget o0/a4)" || return 1
    want "type_conflicts" 2 "$(qbr type_conflicts)" || return 1
}
t QPP-I5 "a later value that does not fit the datatype is skipped and counted, the old value stays" i5

i6() {
    echo "x.y::1" >> "$PM/demo/o5"
    : > "$PM/demo/p.q"; echo "z::1" >> "$PM/demo/p.q"
    echo "ok_attr::fine" >> "$PM/demo/o5"
    wait_val o5/ok_attr fine 10 || return 1
    sleep 2
    [ ! -e "$QR/o5/x.y" ] || { WHY="file with a dot was created"; return 1; }
    [ ! -e "$QR/p.q" ] || { WHY="directory with a dot was created"; return 1; }
    want "rejected" 2 "$(qbr rejected)" || return 1
    want "state" connected "$(qbr state)" || return 1
}
t QPP-I6 "names QPP refuses (a dot in an attribute or object name) are skipped and counted, other values continue" i6

# Not a pass/fail on the limit itself: records what real QPP does with growing string values.
echo "# string size probe (PPS object o6, attribute big):"
for sz in 500 1500 2500 4000 8000 16000 60000; do
    awk -v n="$sz" 'BEGIN { s = ""; for (i = 0; i < n; i++) s = s "x"; print "big::" s }' > "$T/big.txt"
    if ! cat "$T/big.txt" >> "$PM/demo/o6" 2> "$T/big.err"; then echo "#   $sz bytes: PPS write refused: $(cat "$T/big.err")"; continue; fi
    sleep 1.5
    got=$(qget o6/big | wc -c | tr -d ' ')
    echo "#   $sz bytes: QPP holds $got bytes, rejected counter $(qbr rejected), last_error $(qbr last_error)"
done
i7() {
    echo "a3:n:7.75" >> "$PM/demo/o7"
    wait_num o7/a3 7.75 10 || { WHY="mirror stopped after the size probe, state [$(qbr state)]"; return 1; }
}
t QPP-I7 "the mirror is still working after the size probe" i7

echo "1..$n"
echo "# $((n - bad)) passed, $bad failed"
[ $bad -eq 0 ]
