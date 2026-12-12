#!/bin/sh
# SPDX-License-Identifier: Apache-2.0
# Stele target conformance runner (docs/TESTING.md section 4). POSIX sh, TAP output.
# Run as root on the QNX 8.0 guest:
#   STELED=/tmp/steled PROBE=/tmp/ppsprobe sh run.sh > conformance.tap
# It starts its own steled on /pps-test with state in /tmp/stele-test and stops it
# at the end. Expected values come from the test itself, not from steled.

STELED=${STELED:-/tmp/steled}
PROBE=${PROBE:-/tmp/ppsprobe}
MNT=${MNT:-/pps-test}
PD=${PD:-/tmp/stele-test}
T=${TMPDIR:-/tmp}/stele-run.$$
EV=$T/events.jsonl
SPID=

n=0
pass=0
fail=0
WHY=

mkdir -p "$T" || exit 1

ok() { n=$((n + 1)); pass=$((pass + 1)); echo "ok $n - $1"; }
nok() {
    n=$((n + 1)); fail=$((fail + 1)); echo "not ok $n - $1"
    [ -n "$WHY" ] && printf '%s\n' "$WHY" | sed 's/^/# /'
}

# t ID "description" function : the function returns 0 for pass and may set WHY
t() {
    WHY=
    if "$3"; then ok "$1 $2"; else nok "$1 $2"; fi
}

want() { # want "label" expected actual
    if [ "$2" != "$3" ]; then
        WHY="$WHY$1: expected [$2] got [$3]
"
        return 1
    fi
    return 0
}

# result-line fields printed by ppsprobe on stderr: rc=<n> err=<NAME> ms=<t>
field() { sed -n 's/.*rc=\(-*[0-9]*\) err=\([A-Z?]*\) ms=\([0-9]*\).*/\'"$2"'/p' "$1" | tail -n 1; }
rcof() { field "$1" 1; }
errof() { field "$1" 2; }
msof() { field "$1" 3; }

sorted() { sort "$1"; }

# steled runs outside this shell's job list, so a plain "wait" below never waits for it
launch_steled() { # launch_steled LOGFILE args...
    lf=$1; shift
    rm -f "$T/spid"
    ( sh -c 'echo $$ > "$0"; exec "$@"' "$T/spid" "$STELED" -D -v "$@" > "$lf" 2>&1 & )
    i=0
    while [ ! -s "$T/spid" ] && [ $i -lt 50 ]; do sleep 0.1; i=$((i + 1)); done
    SPID=$(cat "$T/spid")
    i=0
    while [ ! -e "$MNT/.all" ] && [ $i -lt 50 ]; do sleep 0.2; i=$((i + 1)); done
}

start_steled() {
    rm -rf "$PD" "$EV"
    launch_steled "$T/steled.log" -m "$MNT" -p "$PD" -e "file:$EV" "$@"
}

stop_steled() {
    [ -n "$SPID" ] || return 0
    slay -s TERM "$SPID" > /dev/null 2>&1
    i=0
    while [ $i -lt 50 ] && [ -e "$MNT/.all" ]; do sleep 0.2; i=$((i + 1)); done
    SPID=
}

trap 'stop_steled; rm -rf "$T"' EXIT

sk=0
skip() { n=$((n + 1)); sk=$((sk + 1)); echo "ok $n - $1 # SKIP $2"; }

# stop and start steled again without wiping the state directory (T-OPT-005, T-QUAL-001..003)
restart_steled() {
    stop_steled
    rm -f "$EV"
    launch_steled "$T/steled.log" -m "$MNT" -p "$PD" -e "file:$EV"
    [ -e "$MNT/.all" ] || { echo "Bail out! steled did not re-attach $MNT"; cat "$T/steled.log"; exit 1; }
}

# bg_after SECONDS cmd... : run a command in the background after a delay
bg_after() { d=$1; shift; ( sleep "$d"; "$@" ) > /dev/null 2>&1 & }

# ---- T-OBJ ---------------------------------------------------------------

t_obj_001() {
    [ -d "$MNT" ] || { WHY="$MNT is not a directory"; return 1; }
    ls -a "$MNT" > "$T/ls" 2>&1 || { WHY=$(cat "$T/ls"); return 1; }
    grep -q '^\.all$' "$T/ls" && grep -q '^\.notify$' "$T/ls" || { WHY=$(cat "$T/ls"); return 1; }
}

t_obj_002() {
    printf 'a:n:1\nb::text\n' > "$MNT/o2" || return 1
    printf '@o2\na:n:1\nb::text\n' > "$T/exp"
    cat "$MNT/o2" > "$T/got" 2>&1
    cmp -s "$T/exp" "$T/got" || { WHY=$(cat "$T/got"); return 1; }
}

t_obj_003() {
    printf 'e1::plain text\ne2:c:c\ne3:b:true\ne4:n:-12.5\ne5:b64:aGk=\ne6:json:{"k":[1,2]}\ne7:myenc:x y\ne8::\n' > "$MNT/o3" || return 1
    printf '@o3\n' > "$T/exp"
    printf 'e1::plain text\ne2:c:c\ne3:b:true\ne4:n:-12.5\ne5:b64:aGk=\ne6:json:{"k":[1,2]}\ne7:myenc:x y\ne8::\n' >> "$T/exp"
    cat "$MNT/o3" > "$T/got"
    cmp -s "$T/exp" "$T/got" || { WHY=$(cat "$T/got"); return 1; }
}

# PPS does not interpret encodings (7.1 "Attribute syntax"): values that are not valid base64,
# JSON, numbers or booleans come back byte for byte, and only the first two colons delimit.
t_obj_014() {
    printf '%s\n' \
        'j1:json:{"a":[1,2,{"b":null}],"u":"http://x:80/"}' \
        'j2:json:{not json' \
        'j3:json:' \
        'b1:b64:aGVsbG8gd29ybGQ=' \
        'b2:b64:+/+/ab==' \
        'b3:b64:!!! not base64 !!!' \
        'n1:n:not a number' \
        'b4:b:maybe' \
        'c1:c:tab\t and \n and lone \' \
        's1::a:b:c: d' > "$T/exp14.body" || return 1
    { printf '@o14\n'; cat "$T/exp14.body"; } > "$T/exp"
    cat "$T/exp14.body" > "$MNT/o14" || return 1
    cat "$MNT/o14" > "$T/got"
    cmp -s "$T/exp" "$T/got" || { WHY=$(cat "$T/got"); return 1; }
    printf 'j1:b64:AAEC\n' >> "$MNT/o14" || return 1
    cat "$MNT/o14" > "$T/got"
    grep -qx 'j1:b64:AAEC' "$T/got" && ! grep -q '^j1:json:' "$T/got" || { WHY=$(cat "$T/got"); return 1; }
}

t_obj_004() {
    bad=0
    for name in 'bad@name' 'bad?name' 'a b/c'; do
        # "a b/c" names a missing directory, the others contain forbidden characters
        ( cat /dev/null > "$MNT/$name" ) 2> /dev/null && { bad=1; WHY="$WHY created [$name]
"; }
    done
    for line in '1a:n:1' 'a-b:n:1' 'a b:n:1' ':n:1' 'a:UP:1' 'a:n'; do
        printf '%s\n' "$line" | "$PROBE" write "$MNT/o4" -c 2> "$T/e" > /dev/null
        [ "$(errof "$T/e")" = EINVAL ] || { bad=1; WHY="$WHY line [$line]: $(cat "$T/e")
"; }
    done
    [ $bad = 0 ]
}

t_obj_005() {
    mkdir "$MNT/d5" || return 1
    "$PROBE" readtmo "$MNT/d5/.all?wait,delta" 3000 0 > "$T/o5a" 2> /dev/null &
    p1=$!
    sleep 0.5
    cat /dev/null > "$MNT/d5/obj5"
    wait $p1
    want create "+@obj5" "$(grep '^+@' "$T/o5a")" || return 1
    "$PROBE" readtmo "$MNT/d5/.all?wait,delta" 3000 1 > "$T/o5b" 2> /dev/null &
    p1=$!
    sleep 0.5
    rm "$MNT/d5/obj5"
    wait $p1
    want delete "-@obj5" "$(grep '^-@' "$T/o5b")" || return 1
    rm -f "$MNT/d5/obj5"; rmdir "$MNT/d5"
}

t_obj_006() {
    mkdir "$MNT/d6" || return 1
    [ -d "$MNT/d6" ] && [ -e "$MNT/d6/.all" ] || { WHY="no .all in new directory"; return 1; }
}

t_obj_007() {
    mkdir "$MNT/d7" || return 1
    cat /dev/null > "$MNT/d7/x"
    rmdir "$MNT/d7" 2> "$T/e"; r1=$?
    [ $r1 != 0 ] && [ -d "$MNT/d7" ] || { WHY="rmdir of non-empty directory succeeded"; return 1; }
    grep -qi 'not empty' "$T/e" || { WHY="$(cat "$T/e")"; return 1; }
    rm "$MNT/d7/x"
    rmdir "$MNT/d7" || { WHY="rmdir of empty directory failed"; return 1; }
    [ ! -e "$MNT/d7" ]
}

t_obj_008() {
    printf 'a:n:1\n' > "$MNT/o8" && rm "$MNT/o8" && [ ! -e "$MNT/o8" ]
}

t_obj_009() {
    mkdir "$MNT/d9"; cat /dev/null > "$MNT/o9a"; cat /dev/null > "$MNT/o9b"
    ls -a "$MNT" > "$T/ls"
    for w in . .. .all .notify o9a o9b d9; do
        grep -qx -- "$w" "$T/ls" || { WHY="missing $w in: $(cat "$T/ls" | tr '\n' ' ')"; return 1; }
    done
    ls -a "$MNT/d9" > "$T/ls"
    grep -qx .all "$T/ls" && ! grep -qx .notify "$T/ls" || { WHY="d9: $(cat "$T/ls" | tr '\n' ' ')"; return 1; }
}

t_obj_010() {
    printf 'a:n:1\nb::xy\n' > "$MNT/o10"
    "$PROBE" stat "$MNT/o10" > "$T/st" 2> /dev/null
    sz=$(sed -n 's/.*size=\([0-9]*\).*/\1/p' "$T/st")
    mt=$(sed -n 's/.*mtime=\([0-9]*\).*/\1/p' "$T/st")
    exp=$(cat "$MNT/o10" | wc -c | tr -d ' ')
    want size "$exp" "$sz" || return 1
    now=$(date +%s)
    [ -n "$mt" ] && [ "$mt" -le $((now + 1)) ] && [ "$mt" -ge $((now - 60)) ] || { WHY="mtime $mt, now $now"; return 1; }
    sleep 2
    printf 'c:n:1\n' >> "$MNT/o10"
    "$PROBE" stat "$MNT/o10" > "$T/st2" 2> /dev/null
    mt2=$(sed -n 's/.*mtime=\([0-9]*\).*/\1/p' "$T/st2")
    [ "$mt2" -gt "$mt" ] || { WHY="mtime did not advance: $mt -> $mt2"; return 1; }
}

t_obj_011() {
    printf 'z:n:1\ny:n:2\nx:n:3\n' > "$MNT/o11"
    cat "$MNT/o11" | tail -n +2 | sort > "$T/got"
    printf 'x:n:3\ny:n:2\nz:n:1\n' > "$T/exp"
    cmp -s "$T/exp" "$T/got" || { WHY=$(cat "$T/got"); return 1; }
}

t_obj_012() {
    bad=0
    for name in .hidden .all2 .x; do
        ( cat /dev/null > "$MNT/$name" ) 2> /dev/null && { bad=1; WHY="$WHY created $name
"; }
    done
    mkdir "$MNT/.dir" 2> /dev/null && { bad=1; WHY="$WHY mkdir .dir
"; }
    [ $bad = 0 ]
}

t_obj_013() {
    "$PROBE" open "$MNT/ox13" excl 2> "$T/e" > /dev/null
    want "O_CREAT|O_EXCL on a missing object" OK "$(errof "$T/e")" || return 1
    [ -e "$MNT/ox13" ] || { WHY="the object does not exist after the successful open"; return 1; }
    "$PROBE" open "$MNT/ox13" excl 2> "$T/e" > /dev/null
    want "O_CREAT|O_EXCL on an existing object" EEXIST "$(errof "$T/e")" || return 1
    [ "$(ls "$MNT" | grep -c '^ox13$')" = 1 ]
}

# ---- T-WR ----------------------------------------------------------------

t_wr_001() {
    printf 'a:n:1\nb:n:2\n' > "$MNT/w1"
    printf 'b:n:20\nc:n:3\n' >> "$MNT/w1"
    printf 'a:n:1\nb:n:20\nc:n:3\n' > "$T/exp"
    cat "$MNT/w1" | tail -n +2 | sort > "$T/got"
    cmp -s "$T/exp" "$T/got" || { WHY=$(cat "$T/got"); return 1; }
}

t_wr_002() {
    printf 'a:n:1\n' > "$MNT/w2"
    "$PROBE" read "$MNT/w2?wait,delta" 65536 1 > /dev/null 2>&1   # prime: nothing, just open and close
    printf 'p:n:1\nq:n:2\nr:n:3\n' | "$PROBE" write "$MNT/w2" 2> "$T/e"
    want rc 18 "$(rcof "$T/e")" || return 1
    cat "$MNT/w2" | tail -n +2 | sort | tr '\n' ' ' > "$T/got"
    want state "a:n:1 p:n:1 q:n:2 r:n:3 " "$(cat "$T/got")"
}

t_wr_003() {
    printf 'a:n:1\n' > "$MNT/w3"
    printf 'p:n:9\nbad name:n:1\n' | "$PROBE" write "$MNT/w3" 2> "$T/e"
    want err EINVAL "$(errof "$T/e")" || return 1
    want state "@w3 a:n:1 " "$(cat "$MNT/w3" | tr '\n' ' ')"
}

t_wr_004() {
    cat /dev/null > "$MNT/w4"
    "$PROBE" writeloop "$MNT/w4" 600 0 > "$T/wa" &
    pa=$!
    "$PROBE" writeloop "$MNT/w4" 600 100000 > "$T/wb" &
    pb=$!
    "$PROBE" torn "$MNT/w4" 600 > "$T/torn"
    wait $pa; wait $pb
    cat "$T/wa" "$T/wb" "$T/torn" | sed 's/^/# /'
    grep -q 'torn=0' "$T/torn" && grep -q 'failed=0' "$T/wa" && grep -q 'failed=0' "$T/wb" \
        || { WHY=$(cat "$T/torn"); return 1; }
}

t_wr_005() {
    printf 'a:n:1\nb:n:2\n' > "$MNT/w5"
    printf -- '-a\n' >> "$MNT/w5"
    want state "@w5 b:n:2 " "$(cat "$MNT/w5" | tr '\n' ' ')"
}

t_wr_006() {
    printf 'a:n:1\n' > "$MNT/w6"
    "$PROBE" readtmo "$MNT/w6?wait" 3000 1 > "$T/o" 2> /dev/null &
    p=$!
    sleep 0.5
    cat /dev/null > "$MNT/w6"
    wait $p
    grep -qx '#@w6' "$T/o" || { WHY="reader got: $(cat "$T/o")"; return 1; }
    want state "@w6 " "$(cat "$MNT/w6" | tr '\n' ' ')"
}

t_wr_007() {
    printf 'a:n:1\n' > "$MNT/w7"
    "$PROBE" readtmo "$MNT/w7?wait" 3000 1 > "$T/o" 2> /dev/null &
    p=$!
    sleep 0.5
    "$PROBE" ftrunc "$MNT/w7" 2> "$T/e"
    wait $p
    want rc 0 "$(rcof "$T/e")" || return 1
    grep -qx '#@w7' "$T/o" || { WHY="reader got: $(cat "$T/o")"; return 1; }
    want state "@w7 " "$(cat "$MNT/w7" | tr '\n' ' ')"
}

t_wr_008() {
    bad=0
    printf 'ok:n:1\n' > "$MNT/w8"
    awk 'BEGIN { for (i = 0; i < 4000; i++) printf "a%d::%s\n", i % 200, "xxxxxxxxxxxxxxxxxxxxxxxxxxxxxx" }' > "$T/big"
    "$PROBE" write "$MNT/w8" < "$T/big" 2> "$T/e" > /dev/null
    want "write over 64 KiB" EFBIG "$(errof "$T/e")" || bad=1
    awk 'BEGIN { printf "v::"; for (i = 0; i < 33000; i++) printf "x"; printf "\n" }' > "$T/big2"
    "$PROBE" write "$MNT/w8" < "$T/big2" 2> "$T/e" > /dev/null
    want "value over 32 KiB" EFBIG "$(errof "$T/e")" || bad=1
    want state "@w8 ok:n:1 " "$(cat "$MNT/w8" | tr '\n' ' ')" || bad=1
    [ $bad = 0 ]
}

t_wr_009() {
    printf 'a:n:1\nb:n:2\n' > "$MNT/w9"
    printf 'c:n:3\n' > "$MNT/w9"
    want after-trunc-write "@w9 c:n:3 " "$(cat "$MNT/w9" | tr '\n' ' ')" || return 1
    printf 'd:n:4\n' >> "$MNT/w9"
    want after-append "c:n:3 d:n:4 " "$(cat "$MNT/w9" | tail -n +2 | sort | tr '\n' ' ')"
}

t_wr_010() {
    bad=0
    printf 'a:n:1\n' | "$PROBE" write "$MNT/.all" 2> "$T/e" > /dev/null
    want ".all" EINVAL "$(errof "$T/e")" || bad=1
    printf 'a:n:1\n' | "$PROBE" write "$MNT/.notify" 2> "$T/e" > /dev/null
    [ "$(rcof "$T/e")" = -1 ] || { WHY="$WHY .notify write succeeded
"; bad=1; }
    printf 'x:n:1\n' > "$MNT/w10"
    printf '@w10\ny:n:2\n' | "$PROBE" write "$MNT/w10" 2> "$T/e" > /dev/null
    want "own @ line" 0 "$([ "$(rcof "$T/e")" -ge 0 ] && echo 0 || echo 1)" || bad=1
    printf '@other\nz:n:3\n' | "$PROBE" write "$MNT/w10" 2> "$T/e" > /dev/null
    want "foreign @ line" EINVAL "$(errof "$T/e")" || bad=1
    want state "x:n:1 y:n:2 " "$(cat "$MNT/w10" | tail -n +2 | sort | tr '\n' ' ')" || bad=1
    [ $bad = 0 ]
}

# ---- T-RD ----------------------------------------------------------------

t_rd_001() {
    printf 'a:n:1\nb::hello\n' > "$MNT/r1"
    "$PROBE" msgsize "$MNT/r1" 5 4096 > "$T/o" 2> "$T/e"
    grep -q 'small: rc=-1 err=EMSGSIZE' "$T/e" || { WHY=$(cat "$T/e"); return 1; }
    printf '@r1\na:n:1\nb::hello\n' > "$T/exp"
    cmp -s "$T/exp" "$T/o" || { WHY="second read: $(cat "$T/o")"; return 1; }
}

t_rd_002() {
    printf 'a:n:1\n' > "$MNT/r2"
    "$PROBE" read "$MNT/r2" 65536 3 > "$T/o" 2> "$T/e"
    want content "@r2 a:n:1 " "$(cat "$T/o" | tr '\n' ' ')" || return 1
    want rc 0 "$(rcof "$T/e")" || return 1
    cat "$MNT/r2" > /dev/null    # cat terminates (the runner would hang otherwise)
}

t_rd_003() {
    cat /dev/null > "$MNT/r3"
    "$PROBE" writeloop "$MNT/r3" 500 0 > /dev/null &
    pa=$!
    "$PROBE" torn "$MNT/r3" 10000 > "$T/torn"
    wait $pa
    sed 's/^/# /' "$T/torn"
    grep -q 'reads=10000 .*torn=0' "$T/torn" || { WHY=$(cat "$T/torn"); return 1; }
}

t_rd_004() {
    printf 'a:n:1\nb::hello\n' > "$MNT/r4"
    "$PROBE" seek "$MNT/r4" > "$T/o" 2> "$T/e"
    cat "$MNT/r4" > "$T/exp"
    grep -q 'lseek=5 err=OK' "$T/e" || { WHY=$(cat "$T/e"); return 1; }
    cmp -s "$T/exp" "$T/o" || { WHY="read after lseek differs: $(cat "$T/o")"; return 1; }
}

t_rd_005() {
    printf 'a:n:1\n' > "$MNT/r5"
    "$PROBE" delrw "$MNT/r5" > "$T/o" 2> "$T/e"
    grep -q 'read after delete: rc=5' "$T/e" && grep -qx -- '-@r5' "$T/o" \
        && grep -q 'second read after delete: rc=0' "$T/e" && [ "$(errof "$T/e")" = ENOENT ] \
        || { WHY=$(cat "$T/e" "$T/o"); return 1; }
}

# A plain open does not block: nothing new reads as 0 bytes at once (a blocking read would run into
# the 2 s timeout of the probe and show err=ETIMEDOUT), a change by another descriptor reads once as the object.
t_rd_006() {
    "$PROBE" script > "$T/o" 2> "$T/e" <<EOF
open W wc $MNT/rd6
write W a:n:1\n
open R r $MNT/rd6
readtmo R 2000
readtmo R 2000
readtmo R 2000
write W a:n:2\nb::x\n
readtmo R 2000
readtmo R 2000
EOF
    printf '%s\n' '[R read]' '@rd6' 'a:n:1' '[R empty]' '[R empty]' '[R read]' '@rd6' 'a:n:2' 'b::x' '[R empty]' > "$T/exp"
    cmp -s "$T/exp" "$T/o" || { WHY=$(cat "$T/o" "$T/e"); return 1; }
    slow=$(sed -n 's/^R ms=\([0-9]*\)$/\1/p' "$T/e" | awk '$1 >= 1000' | wc -l)
    [ "$slow" -eq 0 ] || { WHY="a read took 1 s or more: $(cat "$T/e")"; return 1; }
}

# ---- T-WAIT --------------------------------------------------------------

t_wait_001() {
    printf 'a:n:1\n' > "$MNT/q1"
    ( sleep 0.7; printf 'a:n:2\n' >> "$MNT/q1" ) &
    "$PROBE" readtmo "$MNT/q1?wait" 2000 1 > "$T/o" 2> "$T/e"
    wait
    ms=$(msof "$T/e")
    [ "$(rcof "$T/e")" -gt 0 ] && [ "$ms" -ge 500 ] && [ "$ms" -lt 2000 ] \
        && grep -qx 'a:n:2' "$T/o" || { WHY="ms=$ms $(cat "$T/e" "$T/o")"; return 1; }
}

blockmode() { # blockmode fcntl|ioctl
    printf 'a:n:1\n' > "$MNT/q$2"
    ( sleep 0.7; printf 'a:n:2\n' >> "$MNT/q$2" ) &
    "$PROBE" blockmode "$MNT/q$2" "$1" 3000 > "$T/o" 2> "$T/e"
    wait
    ms=$(msof "$T/e")
    grep -q '^before: rc=0' "$T/e" || { WHY="before: $(cat "$T/e")"; return 1; }
    [ "$(rcof "$T/e")" -gt 0 ] && [ "$ms" -ge 500 ] && [ "$ms" -lt 3000 ] \
        && grep -qx 'a:n:2' "$T/o" || { WHY="ms=$ms $(cat "$T/e" "$T/o")"; return 1; }
}
t_wait_002() { blockmode fcntl 2; }
t_wait_003() { blockmode ioctl 3; }

t_wait_004() {
    printf 'a:n:1\n' > "$MNT/q4"
    for i in 1 2 3; do "$PROBE" readtmo "$MNT/q4?wait" 4000 1 > "$T/o$i" 2> "$T/e$i" & done
    sleep 1
    printf 'a:n:2\n' >> "$MNT/q4"
    wait
    for i in 1 2 3; do
        want "reader $i" "a:n:2" "$(grep -c . "$T/o$i" | tr -d ' ')x$(grep -c '^a:n:2$' "$T/o$i" | tr -d ' ')" > /dev/null
        [ "$(grep -c '^a:n:2$' "$T/o$i")" = 1 ] && [ "$(rcof "$T/e$i")" -gt 0 ] \
            || { WHY="$WHY reader $i: $(cat "$T/o$i" "$T/e$i")
"; return 1; }
    done
    # exactly once: steled's own wake event lists three waiters for this write
    grep '"k":"wk".*"p":"'"$MNT"'/q4"' "$EV" | tail -n 1 | grep -q '"n":3' \
        || { WHY="wk event: $(grep '"k":"wk".*q4' "$EV" | tail -n 1)"; return 1; }
}

t_wait_005() {
    printf 'a:n:1\n' > "$MNT/q5"
    "$PROBE" readtmo "$MNT/q5?wait" 3000 1 > "$T/o1" 2> /dev/null &
    p1=$!
    sleep 0.5
    cat /dev/null > "$MNT/q5"
    wait $p1
    grep -qx '#@q5' "$T/o1" || { WHY="truncate: $(cat "$T/o1")"; return 1; }
    "$PROBE" readtmo "$MNT/q5?wait" 3000 1 > "$T/o2" 2> /dev/null &
    p2=$!
    sleep 0.5
    rm "$MNT/q5"
    wait $p2
    grep -qx -- '-@q5' "$T/o2" || { WHY="delete: $(cat "$T/o2")"; return 1; }
}

t_wait_006() {
    printf 'a:n:1\n' > "$MNT/q6"
    "$PROBE" eintr "$MNT/q6?wait" 1 > /dev/null 2> "$T/e"
    want err EINTR "$(errof "$T/e")" || return 1
    [ "$(msof "$T/e")" -lt 3000 ] || { WHY="took $(msof "$T/e") ms"; return 1; }
}

t_wait_007() {
    printf 'a:n:1\n' > "$MNT/q7"
    "$PROBE" waitreader "$MNT/q7?wait" 10 p10 > "$T/w10" 2> /dev/null &
    "$PROBE" waitreader "$MNT/q7?wait" 21 p21 > "$T/w21" 2> /dev/null &
    "$PROBE" waitreader "$MNT/q7?wait" 15 p15 > "$T/w15" 2> /dev/null &
    sleep 2
    grep -c READY "$T/w10" "$T/w21" "$T/w15" | tr '\n' ' ' > "$T/ready"
    printf 'a:n:2\n' >> "$MNT/q7"
    wait
    # order of wake-up as steled recorded it: ocb numbers in the wk event, priorities from the open events
    wk=$(grep '"k":"wk".*"p":"'"$MNT"'/q7"' "$EV" | tail -n 1 | sed 's/.*"ocbs":\[\([0-9,]*\)\].*/\1/')
    order=
    for o in $(echo "$wk" | tr ',' ' '); do
        pr=$(grep '"k":"open","ocb":'"$o"',' "$EV" | sed 's/.*"prio":\([0-9]*\),.*/\1/')
        order="$order$pr "
    done
    # order in which the readers ran after their replies, by their own clocks
    rorder=$(for l in w10 w21 w15; do sed -n 's/^GOT \(p[0-9]*\) \([0-9]*\) rc=\(-*[0-9]*\).*/\2 \1/p' "$T/$l"; done | sort -n | sed 's/^[0-9]* //' | tr '\n' ' ')
    echo "# steled wake order (priorities): $order"
    echo "# readers' own order: $rorder"
    want "steled wake order" "21 15 10 " "$order" || return 1
    want "reader order" "p21 p15 p10 " "$rorder"
}

# ---- T-ION ---------------------------------------------------------------

t_ion_001_002() {
    printf 'a:n:1\n' > "$MNT/i1"
    ( sleep 0.5; printf 'a:n:2\n' >> "$MNT/i1" ) &
    ( sleep 0.9; printf 'a:n:3\n' >> "$MNT/i1" ) &
    "$PROBE" ionotify "$MNT/i1" 3000 700 > "$T/o" 2> "$T/e"
    wait
    cat "$T/o" | sed 's/^/# /'
    grep -q '^ARMED ready=0' "$T/o" && grep -q '^PULSE1 ms=' "$T/o" || { WHY="no pulse on change"; return 1; }
    ION1=ok
    grep -q '^NOPULSE2' "$T/o" && grep -q '^REARM ready=1' "$T/o" || { WHY="second pulse without re-arm, or not ready on re-arm"; return 1; }
}

t_ion_001() {
    t_ion_001_002 && return 0
    return 1
}

t_ion_003() {
    printf 'a:n:1\n' > "$MNT/i3"
    "$PROBE" poll "$MNT/i3" 400 1 > "$T/o1" 2> "$T/e1"
    want idle "poll n=0 revents=" "$(head -n 1 "$T/o1" | sed 's/ *$//')" || return 1
    [ "$(msof "$T/e1")" -ge 300 ] || { WHY="returned after $(msof "$T/e1") ms"; return 1; }
    ( sleep 0.5; printf 'a:n:2\n' >> "$MNT/i3" ) &
    "$PROBE" poll "$MNT/i3" 3000 1 > "$T/o2" 2> "$T/e2"
    wait
    want ready "poll n=1 revents=POLLIN POLLRDNORM" "$(head -n 1 "$T/o2")" || return 1
    [ "$(msof "$T/e2")" -lt 2500 ] || { WHY="woke after $(msof "$T/e2") ms"; return 1; }
}

t_ion_004() {
    printf 'a:n:1\n' > "$MNT/i4"
    "$PROBE" select "$MNT/i4" 400 1 > "$T/o1" 2> "$T/e1"
    want idle "select n=0 set=0" "$(head -n 1 "$T/o1")" || return 1
    ( sleep 0.5; printf 'a:n:2\n' >> "$MNT/i4" ) &
    "$PROBE" select "$MNT/i4" 3000 1 > "$T/o2" 2> "$T/e2"
    wait
    want ready "select n=1 set=1" "$(head -n 1 "$T/o2")"
}

t_ion_005() {
    printf 'a:n:1\n' > "$MNT/i5"
    "$PROBE" indep "$MNT/i5" > "$T/o" 2> /dev/null
    want "fd1 drained, fd2 not" "fd1=0 fd2=1" "$(head -n 1 "$T/o")"
}

# ---- T-DELTA --------------------------------------------------------------

t_delta_001() {
    "$PROBE" script > "$T/o" 2> /dev/null <<EOF
open W wc $MNT/dl1
write W a:n:1\nb:n:2\n
open R r $MNT/dl1?delta
read R
EOF
    printf '%s\n' '[R read]' '@dl1' 'a:n:1' 'b:n:2' > "$T/exp"
    cmp -s "$T/exp" "$T/o" || { WHY=$(cat "$T/o"); return 1; }
}

t_delta_002() {
    "$PROBE" script > "$T/o" 2> /dev/null <<EOF
open W wc $MNT/dl2
write W a:n:1\n
open R r $MNT/dl2?delta
read R
write W b:n:2\n
read R
EOF
    printf '%s\n' '[R read]' '@dl2' 'a:n:1' '[R read]' '@dl2' 'b:n:2' > "$T/exp"
    cmp -s "$T/exp" "$T/o" || { WHY=$(cat "$T/o"); return 1; }
}

t_delta_003() {
    "$PROBE" script > "$T/o" 2> /dev/null <<EOF
open W wc $MNT/dl3
write W a:n:1\nb:n:2\n
open R r $MNT/dl3?delta
read R
write W -b\n
read R
EOF
    printf '%s\n' '[R read]' '@dl3' 'a:n:1' 'b:n:2' '[R read]' '@dl3' '-b' > "$T/exp"
    cmp -s "$T/exp" "$T/o" || { WHY=$(cat "$T/o"); return 1; }
}

t_delta_004() {
    "$PROBE" script > "$T/o" 2> /dev/null <<EOF
open W wc $MNT/dl4
write W k:n:1\n
open R r $MNT/dl4?delta
read R
write W k:n:2\n
read R
write W k:n:3\n
read R
EOF
    printf '%s\n' '[R read]' '@dl4' 'k:n:1' '[R read]' '@dl4' 'k:n:2' '[R read]' '@dl4' 'k:n:3' > "$T/exp"
    cmp -s "$T/exp" "$T/o" || { WHY=$(cat "$T/o"); return 1; }
}

t_delta_005() {
    "$PROBE" script > "$T/o" 2> /dev/null <<EOF
open W wc $MNT/dl5
write W k:n:0\n
open R r $MNT/dl5?delta
read R
write W k:n:1\n
write W k:n:2\n
write W k:n:3\n
read R
EOF
    printf '%s\n' '[R read]' '@dl5' 'k:n:0' '[R read]' '@dl5' 'k:n:1' '@dl5' 'k:n:2' '@dl5' 'k:n:3' > "$T/exp"
    cmp -s "$T/exp" "$T/o" || { WHY=$(cat "$T/o"); return 1; }
}

t_delta_006() {
    cat /dev/null > "$MNT/dl6" || return 1
    "$PROBE" script > "$T/o" 2> /dev/null <<EOF
open RW rw $MNT/dl6?delta
read RW
write RW s:n:1\n
read RW
open W w $MNT/dl6
write W f:n:2\n
read RW
EOF
    printf '%s\n' '[RW read]' '@dl6' '[RW empty]' '[RW read]' '@dl6' 'f:n:2' > "$T/exp"
    cmp -s "$T/exp" "$T/o" || { WHY=$(cat "$T/o"); return 1; }
}

t_delta_007() {
    v=$(awk 'BEGIN { for (i = 0; i < 700; i++) printf "x" }')
    "$PROBE" script > "$T/o" 2> /dev/null <<EOF
open W wc $MNT/dl7
open R r $MNT/dl7?delta,backlog=1
read R
write W v1::$v\n
write W v2::$v\n
read R
EOF
    grep -q '^|@dl7$' "$T/o" || { WHY="no purge line: $(head -4 "$T/o" | cut -c1-40)"; return 1; }
    grep -q "v2::$v" "$T/o" || { WHY="full object missing after the purge line"; return 1; }
    grep -q "v1::$v" "$T/o" || { WHY="full object incomplete after the purge line"; return 1; }
}

t_delta_008() {
    cat /dev/null > "$MNT/dl8" || return 1
    "$PROBE" script > "$T/o" 2> /dev/null <<EOF
open RD r $MNT/dl8?delta
open RF r $MNT/dl8
read RD
read RF
open W w $MNT/dl8
write W x:n:1\ny:n:2\n
read RD
read RF
write W z:n:3\n
read RD
read RF
EOF
    printf '%s\n' '[RD read]' '@dl8' '[RF read]' '@dl8' \
        '[RD read]' '@dl8' 'x:n:1' 'y:n:2' '[RF read]' '@dl8' 'x:n:1' 'y:n:2' \
        '[RD read]' '@dl8' 'z:n:3' '[RF read]' '@dl8' 'x:n:1' 'y:n:2' 'z:n:3' > "$T/exp"
    cmp -s "$T/exp" "$T/o" || { WHY=$(cat "$T/o"); return 1; }
}

# ---- T-ALL ----------------------------------------------------------------

t_all_001() {
    mkdir "$MNT/ad1" || return 1
    "$PROBE" script > "$T/o" 2> /dev/null <<EOF
open W wc $MNT/ad1/a1
write W p:n:1\n
close W
open W wc $MNT/ad1/a2
write W p:n:2\n
close W
open A r $MNT/ad1/.all
read A
read A
read A
open W1 w $MNT/ad1/a1
open W2 w $MNT/ad1/a2
write W2 k:n:1\n
write W1 k:n:1\n
write W2 k:n:2\n
read A
read A
read A
EOF
    printf '%s\n' '[A read]' '@a1' 'p:n:1' '[A read]' '@a2' 'p:n:2' '[A empty]' \
        '[A read]' '@a2' 'p:n:2' 'k:n:2' '[A read]' '@a1' 'p:n:1' 'k:n:1' '[A empty]' > "$T/exp"
    cmp -s "$T/exp" "$T/o" || { WHY=$(cat "$T/o"); return 1; }
}

t_all_002() {
    mkdir "$MNT/ad2" || return 1
    "$PROBE" script > "$T/o" 2> /dev/null <<EOF
open W wc $MNT/ad2/x
write W a:n:1\n
close W
open W wc $MNT/ad2/y
write W b:n:2\n
close W
open A r $MNT/ad2/.all?delta
read A
open W w $MNT/ad2/x
write W n:n:1\n
close W
open W w $MNT/ad2/y
write W m:n:2\n
close W
read A
EOF
    printf '%s\n' '[A read]' '@x' 'a:n:1' '@y' 'b:n:2' '[A read]' '@x' 'n:n:1' '@y' 'm:n:2' > "$T/exp"
    cmp -s "$T/exp" "$T/o" || { WHY=$(cat "$T/o"); return 1; }
}

t_all_003() {
    mkdir "$MNT/ad3" || return 1
    "$PROBE" script > "$T/o" 2> /dev/null <<EOF
open A r $MNT/ad3/.all?delta
read A
open W wc $MNT/ad3/nc
read A
write W a:n:1\n
read A
open T wt $MNT/ad3/nc
read A
unlink $MNT/ad3/nc
read A
EOF
    printf '%s\n' '[A empty]' '[A read]' '+@nc' '[A read]' '@nc' 'a:n:1' \
        '[A read]' '#@nc' '[A read]' '-@nc' > "$T/exp"
    cmp -s "$T/exp" "$T/o" || { WHY=$(cat "$T/o"); return 1; }
}

t_all_004() {
    mkdir "$MNT/ad4" || return 1
    "$PROBE" script > "$T/o" 2> /dev/null <<EOF
open W wc $MNT/ad4/e1
write W a:n:1\n
close W
open A r $MNT/ad4/.all?deltadir
read A
open W w $MNT/ad4/e1
write W a:n:2\n
close W
read A
open W wc $MNT/ad4/e2
read A
close W
unlink $MNT/ad4/e2
read A
EOF
    printf '%s\n' '[A read]' '+e1' '[A empty]' '[A read]' '+e2' '[A read]' '-e2' > "$T/exp"
    cmp -s "$T/exp" "$T/o" || { WHY=$(cat "$T/o"); return 1; }
}

t_all_005() {
    mkdir "$MNT/ad5" "$MNT/ad5/sd" || return 1
    "$PROBE" script > "$T/o" 2> /dev/null <<EOF
open A r $MNT/ad5/.all?delta
read A
open W wc $MNT/ad5/sd/inner
write W a:n:1\n
close W
read A
EOF
    printf '%s\n' '[A empty]' '[A empty]' > "$T/exp"
    cmp -s "$T/exp" "$T/o" || { WHY=$(cat "$T/o"); return 1; }
}

t_all_006() {
    mkdir "$MNT/ad6" || return 1
    printf 'temp_c:n:0\n' > "$MNT/ad6/f1" || return 1
    printf 'temp_c:n:0\n' > "$MNT/ad6/f2" || return 1
    "$PROBE" script > "$T/o" 2> /dev/null <<EOF
open A r $MNT/ad6/.all?delta,f=temp_c
read A
open W1 w $MNT/ad6/f1
open W2 w $MNT/ad6/f2
write W1 temp_c:n:20\n
write W2 other:n:1\n
write W2 temp_c:n:21\n
read A
EOF
    printf '%s\n' '[A read]' '@f1' 'temp_c:n:0' '@f2' 'temp_c:n:0' \
        '[A read]' '@f1' 'temp_c:n:20' '@f2' 'temp_c:n:21' > "$T/exp"
    cmp -s "$T/exp" "$T/o" || { WHY=$(cat "$T/o"); return 1; }
}

# ---- T-NTF ----------------------------------------------------------------

t_ntf_001() {
    "$PROBE" script > "$T/o" 2> /dev/null <<EOF
open NF r $MNT/.notify
readid NF
close NF
EOF
    id=$(sed -n '2p' "$T/o")
    [ "$(sed -n '1p' "$T/o")" = '[NF read]' ] || { WHY=$(cat "$T/o"); return 1; }
    case $id in ''|*[!0-9]*) WHY="group id [$id] is not decimal"; return 1 ;; esac
    [ "$(printf %s "$id" | wc -c)" -lt 16 ] || { WHY="group id [$id] too long"; return 1; }
}

t_ntf_002() {
    printf 'a:n:1\n' > "$MNT/m1" || return 1
    "$PROBE" script > "$T/o" 2> /dev/null <<EOF
open NF r $MNT/.notify
readid NF
open M1 r $MNT/m1?notify=%ID%:hvac
read M1
read NF
open W w $MNT/m1
write W a:n:2\n
read NF
EOF
    id=$(sed -n '2p' "$T/o")
    printf '%s\n' '[NF read]' "$id" '[M1 read]' '@m1' 'a:n:1' \
        '[NF read]' "$id:hvac" '[NF read]' "$id:hvac" > "$T/exp"
    cmp -s "$T/exp" "$T/o" || { WHY=$(cat "$T/o"); return 1; }
}

t_ntf_003() {
    printf 'b:n:2\n' > "$MNT/m2" || return 1
    "$PROBE" script > "$T/o" 2> /dev/null <<EOF
open NF r $MNT/.notify
readid NF
open M1 r $MNT/m2?notify=%ID%:fan
read M1
read NF
close M1
read NF
EOF
    id=$(sed -n '2p' "$T/o")
    printf '%s\n' '[NF read]' "$id" '[M1 read]' '@m2' 'b:n:2' \
        '[NF read]' "$id:fan" '[NF read]' "-$id:fan" > "$T/exp"
    cmp -s "$T/exp" "$T/o" || { WHY=$(cat "$T/o"); return 1; }
}

t_ntf_004() {
    printf 'k:n:1\n' > "$MNT/n1" || return 1
    printf 'k:n:2\n' > "$MNT/n2" || return 1
    printf 'k:n:3\n' > "$MNT/n3" || return 1
    "$PROBE" script > "$T/o" 2> /dev/null <<EOF
open NF r $MNT/.notify
readid NF
open M1 r $MNT/n1?notify=%ID%:v1
open M2 r $MNT/n2?notify=%ID%:v2
open M3 r $MNT/n3?notify=%ID%:v3
read M1
read M2
read M3
read NF
open W1 w $MNT/n1
write W1 x:n:1\n
open W3 w $MNT/n3
write W3 x:n:3\n
read NF
EOF
    id=$(sed -n '2p' "$T/o")
    c1=$(grep -c "$id:v1" "$T/o"); c2=$(grep -c "$id:v2" "$T/o"); c3=$(grep -c "$id:v3" "$T/o")
    [ "$c1" = 2 ] && [ "$c2" = 1 ] && [ "$c3" = 2 ] \
        || { WHY="v1=$c1 v2=$c2 v3=$c3 (want 2, 1, 2): $(cat "$T/o")"; return 1; }
}

t_ntf_005() {
    "$PROBE" script > "$T/o" 2> /dev/null <<EOF
try M r $MNT/m1?notify=98765:x
EOF
    printf '%s\n' '[M open err=EINVAL]' > "$T/exp"
    cmp -s "$T/exp" "$T/o" || { WHY=$(cat "$T/o"); return 1; }
}

# ---- T-OPT ----------------------------------------------------------------

t_opt_001() {
    printf 'a:n:1\n' > "$MNT/oo1" || return 1
    "$PROBE" script > "$T/o" 2> /dev/null <<EOF
open R r $MNT/oo1
open W w $MNT/oo1
open M rw $MNT/oo1?opens
read M
read M
write M _opens::5,5\n
close W
read M
read R
EOF
    # R is O_RDONLY, W is O_WRONLY, M is O_RDWR: 2 readers and 2 writers, then 2,1.
    # M's first read is the notice for its own open, then comes the object.
    printf '%s\n' '[M read]' '%@oo1.2,2' '[M read]' '@oo1' 'a:n:1' '_opens::2,2' \
        '[M write err=EPERM]' '[M read]' '%@oo1.2,1' '[R read]' '@oo1' 'a:n:1' '_opens::2,1' > "$T/exp"
    cmp -s "$T/exp" "$T/o" || { WHY=$(cat "$T/o"); return 1; }
}

t_opt_002() {
    printf 'a:n:1\n' > "$MNT/oo2" || return 1
    "$PROBE" script > "$T/o" 2> /dev/null <<EOF
open F r $MNT/oo2?opens
read F
read F
open A rw $MNT/oo2
read F
open B w $MNT/oo2
read F
close A
read F
close B
read F
read F
EOF
    printf '%s\n' '[F read]' '%@oo2.1,0' '[F read]' '@oo2' 'a:n:1' '_opens::1,0' \
        '[F read]' '%@oo2.2,1' '[F read]' '%@oo2.2,2' \
        '[F read]' '%@oo2.1,1' '[F read]' '%@oo2.1,0' '[F empty]' > "$T/exp"
    cmp -s "$T/exp" "$T/o" || { WHY=$(cat "$T/o"); return 1; }
}

# the two examples of the "opens" option in the 7.1 text: O_RDWR with ?opens gives %@name.1,1
# on the first read, then an O_WRONLY open gives %@name.1,2
t_opt_008() {
    printf 'a:n:1\n' > "$MNT/oo8" || return 1
    "$PROBE" script > "$T/o" 2> /dev/null <<EOF
open M rw $MNT/oo8?opens
read M
read M
open W w $MNT/oo8
read M
close W
read M
EOF
    printf '%s\n' '[M read]' '%@oo8.1,1' '[M read]' '@oo8' 'a:n:1' '_opens::1,1' \
        '[M read]' '%@oo8.1,2' '[M read]' '%@oo8.1,1' > "$T/exp"
    cmp -s "$T/exp" "$T/o" || { WHY=$(cat "$T/o"); return 1; }
}

t_opt_003() {
    cat /dev/null > "$MNT/oc3" || return 1
    "$PROBE" script > "$T/o" 2> /dev/null <<EOF
open RW rw $MNT/oc3?delta,reflect,verbose=1
read RW
write RW z:n:1\n
read RW
EOF
    printf '%s\n' '[RW read]' '@oc3' '[RW read]' '@oc3' 'z:n:1' > "$T/exp"
    cmp -s "$T/exp" "$T/o" || { WHY=$(cat "$T/o"); return 1; }
}

t_opt_004() {
    cat /dev/null > "$MNT/oc4" || return 1
    "$PROBE" script > "$T/o" 2> /dev/null <<EOF
open RW rw $MNT/oc4?delta,reflect
read RW
write RW z:n:9\n
read RW
write RW z:n:10\n
read RW
EOF
    printf '%s\n' '[RW read]' '@oc4' '[RW read]' '@oc4' 'z:n:9' '[RW read]' '@oc4' 'z:n:10' > "$T/exp"
    cmp -s "$T/exp" "$T/o" || { WHY=$(cat "$T/o"); return 1; }
}

t_opt_006() {
    bad=0
    cat /dev/null > "$MNT/ob6" || return 1
    "$PROBE" open "$MNT/ob6?delta,backlog=4097" > /dev/null 2> "$T/e"
    want "backlog 4097" EINVAL "$(errof "$T/e")" || bad=1
    "$PROBE" open "$MNT/ob6?delta,backlog=0" > /dev/null 2> "$T/e"
    want "backlog 0" EINVAL "$(errof "$T/e")" || bad=1
    "$PROBE" open "$MNT/ob6?delta,backlog=4096" > /dev/null 2> "$T/e"
    [ "$(rcof "$T/e")" -ge 0 ] || { WHY="$WHY backlog 4096: $(cat "$T/e")"; bad=1; }
    v=$(awk 'BEGIN { for (i = 0; i < 700; i++) printf "x" }')
    "$PROBE" script > "$T/o" 2> /dev/null <<EOF
open R r $MNT/ob6?delta,backlog=1
read R
open W w $MNT/ob6
write W v1::$v\n
write W v2::$v\n
read R
EOF

    grep -q '^|@ob6$' "$T/o" || { WHY="$WHY backlog=1 did not purge: $(head -4 "$T/o" | cut -c1-40)"; bad=1; }
    [ $bad = 0 ]
}

t_opt_007() {
    printf 'a:n:1\n' > "$MNT/ov7" || return 1
    "$PROBE" open "$MNT/ov7?verbose=3" > /dev/null 2> "$T/e" || return 1
    [ "$(rcof "$T/e")" -ge 0 ] || { WHY="open failed: $(cat "$T/e")"; return 1; }
    sleep 0.5
    grep '"k":"open"' "$EV" | grep "\"p\":\"$MNT/ov7\"" | grep -q 'verbose=3' \
        || { WHY="open event: $(grep ov7 "$EV" | tail -n 1)"; return 1; }
}

t_opt_010() {
    bad=0
    for o in bogus wiat; do
        "$PROBE" open "$MNT/oo10?$o" > /dev/null 2> "$T/e"
        want "?$o" EINVAL "$(errof "$T/e")" || bad=1
    done
    for o in crypt=x server flow cred hiwater critical; do
        "$PROBE" open "$MNT/oo10?$o" > /dev/null 2> "$T/e"
        want "?$o" ENOTSUP "$(errof "$T/e")" || bad=1
    done
    [ $bad = 0 ]
}

# ---- T-FLT ----------------------------------------------------------------

t_flt_001() {
    cat /dev/null > "$MNT/f1" || return 1
    "$PROBE" script > "$T/o" 2> /dev/null <<EOF
open R r $MNT/f1?delta,f=temp_c
read R
open W w $MNT/f1
write W temp_c:n:20\n
read R
write W fan:n:3\n
read R
EOF
    printf '%s\n' '[R read]' '@f1' '[R read]' '@f1' 'temp_c:n:20' '[R empty]' > "$T/exp"
    cmp -s "$T/exp" "$T/o" || { WHY=$(cat "$T/o"); return 1; }
}

t_flt_002() {
    printf 'temp_c:n:5\n' > "$MNT/f2" || return 1
    "$PROBE" script > "$T/o" 2> /dev/null <<EOF
open R r $MNT/f2?delta,f=-temp_c
read R
open W w $MNT/f2
write W -temp_c\n
read R
write W temp_c:n:6\n
read R
EOF
    printf '%s\n' '[R read]' '@f2' 'temp_c:n:5' '[R read]' '@f2' '-temp_c' '[R empty]' > "$T/exp"
    cmp -s "$T/exp" "$T/o" || { WHY=$(cat "$T/o"); return 1; }
}

t_flt_003() {
    cat /dev/null > "$MNT/f3" || return 1
    "$PROBE" script > "$T/o" 2> /dev/null <<EOF
open R r $MNT/f3?delta,f=temp_c<20
read R
open W w $MNT/f3
write W temp_c:n:15\n
read R
write W temp_c:n:25\n
read R
write W temp_c:n:19\n
read R
EOF
    printf '%s\n' '[R read]' '@f3' '[R read]' '@f3' 'temp_c:n:15' '[R empty]' \
        '[R read]' '@f3' 'temp_c:n:19' > "$T/exp"
    cmp -s "$T/exp" "$T/o" || { WHY=$(cat "$T/o"); return 1; }
}

t_flt_004() {
    cat /dev/null > "$MNT/f4" || return 1
    "$PROBE" script > "$T/o" 2> /dev/null <<EOF
open R1 r $MNT/f4?delta,f=a<=10
open R2 r $MNT/f4?delta,f=a>10
open R3 r $MNT/f4?delta,f=a>=10
read R1
read R2
read R3
open W w $MNT/f4
write W a:n:10\n
write W a:n:11\n
write W a:n:5\n
read R1
read R2
read R3
EOF
    printf '%s\n' '[R1 read]' '@f4' '[R2 read]' '@f4' '[R3 read]' '@f4' \
        '[R1 read]' '@f4' 'a:n:10' '@f4' 'a:n:5' \
        '[R2 read]' '@f4' 'a:n:11' \
        '[R3 read]' '@f4' 'a:n:10' '@f4' 'a:n:11' > "$T/exp"
    cmp -s "$T/exp" "$T/o" || { WHY=$(cat "$T/o"); return 1; }
}

t_flt_005() {
    cat /dev/null > "$MNT/f5" || return 1
    "$PROBE" script > "$T/o" 2> /dev/null <<EOF
open RA r $MNT/f5?delta,f=mode=auto
open RB r $MNT/f5?delta,f=mode!=auto
open RC r $MNT/f5?delta,f=mode==auto
read RA
read RB
read RC
open W w $MNT/f5
write W mode::auto\n
write W mode::manual\n
read RA
read RB
read RC
EOF
    printf '%s\n' '[RA read]' '@f5' '[RB read]' '@f5' '[RC read]' '@f5' \
        '[RA read]' '@f5' 'mode::auto' \
        '[RB read]' '@f5' 'mode::manual' \
        '[RC read]' '@f5' 'mode::auto' > "$T/exp"
    cmp -s "$T/exp" "$T/o" || { WHY=$(cat "$T/o"); return 1; }
}

t_flt_006() {
    cat /dev/null > "$MNT/f6" || return 1
    "$PROBE" script > "$T/o" 2> /dev/null <<EOF
open R r $MNT/f6?delta,f=s=a\+b
read R
open W w $MNT/f6
write W s::a+b\n
read R
write W s::ab\n
read R
EOF
    printf '%s\n' '[R read]' '@f6' '[R read]' '@f6' 's::a+b' '[R empty]' > "$T/exp"
    cmp -s "$T/exp" "$T/o" || { WHY=$(cat "$T/o"); return 1; }
}

t_flt_007() {
    cat /dev/null > "$MNT/f7" || return 1
    "$PROBE" script > "$T/o" 2> /dev/null <<EOF
open R r $MNT/f7?delta,f=temp_c+fan
read R
open W w $MNT/f7
write W temp_c:n:1\n
read R
write W fan:n:2\n
read R
write W other:n:3\n
read R
EOF
    printf '%s\n' '[R read]' '@f7' '[R read]' '@f7' 'temp_c:n:1' '[R read]' '@f7' 'fan:n:2' '[R empty]' > "$T/exp"
    cmp -s "$T/exp" "$T/o" || { WHY=$(cat "$T/o"); return 1; }
}

t_flt_008() {
    cat /dev/null > "$MNT/f8" || return 1
    "$PROBE" script > "$T/o" 2> /dev/null <<EOF
open RF r $MNT/f8?f=temp_c
open RD r $MNT/f8?delta,f=temp_c
read RF
read RD
open W w $MNT/f8
write W temp_c:n:20\nfan:n:3\n
read RF
read RD
write W other:n:1\n
read RF
EOF
    printf '%s\n' '[RF read]' '@f8' '[RD read]' '@f8' \
        '[RF read]' '@f8' 'temp_c:n:20' 'fan:n:3' \
        '[RD read]' '@f8' 'temp_c:n:20' \
        '[RF empty]' > "$T/exp"
    cmp -s "$T/exp" "$T/o" || { WHY=$(cat "$T/o"); return 1; }
}

# ---- T-QUAL ---------------------------------------------------------------

# shared setup for the restart tests: T-OPT-005 runs it and T-QUAL-001..003
# check the outcome of the same restart
qual_setup() {
    printf 'p::1\n[n]tmp:n:5\n' > "$MNT/nq1" || return 1
    printf '[n]@nq2\na::1\n' > "$MNT/nq2" || return 1
    printf '[n]@nq3\na::1\n' > "$MNT/nq3" || return 1
    printf '[-n]@nq3\n' >> "$MNT/nq3" || return 1
    "$PROBE" open "$MNT/onp?nopersist" creat > /dev/null 2> /dev/null || return 1
    printf 'x:n:1\n' > "$MNT/onp" || return 1
}

t_qual_001() {
    printf '%s\n' '@nq1' 'p::1' > "$T/exp"
    cat "$MNT/nq1" > "$T/got" 2>&1
    cmp -s "$T/exp" "$T/got" || { WHY="[n] attribute survived the restart: $(cat "$T/got")"; return 1; }
}

t_qual_002() {
    [ ! -e "$MNT/nq2" ] || { WHY="[n] object survived the restart"; return 1; }
}

t_qual_003() {
    printf '%s\n' '@nq3' 'a::1' > "$T/exp"
    cat "$MNT/nq3" > "$T/got" 2>&1
    cmp -s "$T/exp" "$T/got" || { WHY=$(cat "$T/got"); return 1; }
}

t_qual_004() {
    printf 'p::1\n[n]tmp:n:5\n' > "$MNT/qu4" || return 1
    printf '%s\n' '@qu4' 'p::1' '[n]tmp:n:5' > "$T/exp"
    cat "$MNT/qu4" > "$T/got"
    cmp -s "$T/exp" "$T/got" || { WHY=$(cat "$T/got"); return 1; }
    printf 'tmp:n:6\n' >> "$MNT/qu4"
    printf '%s\n' '@qu4' 'p::1' '[n]tmp:n:6' > "$T/exp"
    cat "$MNT/qu4" > "$T/got"
    cmp -s "$T/exp" "$T/got" || { WHY="qualifier lost on rewrite: $(cat "$T/got")"; return 1; }
    printf '[-n]tmp:n:7\n' >> "$MNT/qu4"
    printf '%s\n' '@qu4' 'p::1' 'tmp:n:7' > "$T/exp"
    cat "$MNT/qu4" > "$T/got"
    cmp -s "$T/exp" "$T/got" || { WHY="[-n] did not clear the qualifier: $(cat "$T/got")"; return 1; }
}

t_opt_005() {
    qual_setup || { WHY="setup failed"; return 1; }
    [ -e "$MNT/onp" ] || { WHY="?nopersist object was not created"; return 1; }
    restart_steled
    [ ! -e "$MNT/onp" ] || { WHY="?nopersist object survived the restart"; return 1; }
    [ -e "$MNT/nq1" ] || { WHY="persistent control object is missing after the restart"; return 1; }
}

# T-QUAL-005 to 008 run one after the other on the same object
t_qual_005() {
    printf '[i]tools::hammer,\n' > "$MNT/qu5" || return 1
    printf '%s\n' '@qu5' 'tools::hammer,' > "$T/exp"
    cat "$MNT/qu5" > "$T/got"
    cmp -s "$T/exp" "$T/got" || { WHY=$(cat "$T/got"); return 1; }
}

t_qual_006() {
    printf '[i]tools::saw,\n' >> "$MNT/qu5" || return 1
    printf '[-i]tools::hammer,\n' >> "$MNT/qu5" || return 1
    printf '%s\n' '@qu5' 'tools::saw,' > "$T/exp"
    cat "$MNT/qu5" > "$T/got"
    cmp -s "$T/exp" "$T/got" || { WHY=$(cat "$T/got"); return 1; }
}

t_qual_007() {
    printf '[i]tools::saw,\n' >> "$MNT/qu5" || return 1
    printf '%s\n' '@qu5' 'tools::saw,' > "$T/exp"
    cat "$MNT/qu5" > "$T/got"
    cmp -s "$T/exp" "$T/got" || { WHY="duplicate item added: $(cat "$T/got")"; return 1; }
}

t_qual_008() {
    printf '[i]tools::,\n' >> "$MNT/qu5" || return 1
    printf '%s\n' '@qu5' 'tools::saw,,' > "$T/exp"
    cat "$MNT/qu5" > "$T/got"
    cmp -s "$T/exp" "$T/got" || { WHY="null item: $(cat "$T/got")"; return 1; }
}
# ---- run ------------------------------------------------------------------

echo "# stele conformance run on $(uname -srm), $(date)"
start_steled
[ -e "$MNT/.all" ] || { echo "Bail out! steled did not attach $MNT"; cat "$T/steled.log"; exit 1; }
echo "# $(head -n 1 "$T/steled.log")"

t T-OBJ-001 "$MNT is attached and listable" t_obj_001
t T-OBJ-002 "cat of an object prints @name and one line per attribute" t_obj_002
t T-OBJ-003 "values with every documented encoding and a custom one round-trip" t_obj_003
t T-OBJ-004 "invalid object and attribute names are rejected" t_obj_004
t T-OBJ-005 "create and delete produce +@name and -@name for openers" t_obj_005
t T-OBJ-006 "mkdir creates a directory with .all" t_obj_006
t T-OBJ-007 "rmdir works on empty and fails on non-empty directories" t_obj_007
t T-OBJ-008 "rm deletes an object" t_obj_008
t T-OBJ-009 "ls -a lists objects, .all and .notify at the root" t_obj_009
t T-OBJ-010 "stat reports size and modification time" t_obj_010
t T-OBJ-011 "attribute order is not relied on (sorted comparison)" t_obj_011
t T-OBJ-012 "names starting with . are rejected" t_obj_012
t T-OBJ-013 "O_CREAT|O_EXCL creates a missing object and fails with EEXIST on an existing one" t_obj_013
t T-OBJ-014 "encodings are passed through unchanged, invalid json and base64 included" t_obj_014
t T-WR-001 "echo >> adds and replaces attributes, keeps others" t_wr_001
t T-WR-002 "a multi-line write() is applied as one unit" t_wr_002
t T-WR-003 "a write with one invalid line changes nothing and fails with EINVAL" t_wr_003
t T-WR-004 "two writers in tight loops never produce a mixed object" t_wr_004
t T-WR-005 "-name deletes an attribute" t_wr_005
t T-WR-006 "O_TRUNC clears the object and sends #@name" t_wr_006
t T-WR-007 "ftruncate() clears the object" t_wr_007
t T-WR-008 "writes larger than the write or value limit fail with EFBIG" t_wr_008
t T-WR-009 "shell > truncates then writes; >> merges" t_wr_009
t T-WR-010 "writes to .all fail; @name lines follow C-62" t_wr_010
t T-RD-001 "a too small read buffer fails with EMSGSIZE, the next read returns the full unit" t_rd_001
t T-RD-002 "a second read with no change returns 0; cat terminates" t_rd_002
t T-RD-003 "10000 reads during concurrent writes never return a torn object" t_rd_003
t T-RD-004 "lseek() succeeds and does not change what is read" t_rd_004
t T-RD-005 "after deletion reads return 0 and writes fail with ENOENT" t_rd_005
t T-RD-006 "a plain open reads without blocking: nothing new returns 0 at once" t_rd_006
t T-WAIT-001 "?wait read blocks until a change" t_wait_001
t T-WAIT-002 "clearing O_NONBLOCK with fcntl() makes reads block" t_wait_002
t T-WAIT-003 "ioctl(FIONBIO, 0) makes reads block" t_wait_003
t T-WAIT-004 "a change wakes every waiting reader exactly once" t_wait_004
t T-WAIT-005 "truncation and deletion wake waiting readers with #@name and -@name" t_wait_005
t T-WAIT-006 "a signal ends a waiting read with EINTR" t_wait_006
t T-WAIT-007 "waiting readers at priorities 10, 21, 15 are woken in order 21, 15, 10" t_wait_007
t T-ION-001 "ionotify() pulse fires on a change; no second pulse until re-armed (T-ION-002)" t_ion_001
t T-ION-003 "poll() returns POLLIN and POLLRDNORM when readable, times out when not" t_ion_003
t T-ION-004 "select() behaves the same" t_ion_004
t T-ION-005 "two descriptors on one object have independent readiness" t_ion_005

t T-DELTA-001 "the first delta read returns all attributes" t_delta_001
t T-DELTA-002 "later delta reads return only changed attributes" t_delta_002
t T-DELTA-003 "deleted attributes appear as -name" t_delta_003
t T-DELTA-004 "each write produces one block, in order" t_delta_004
t T-DELTA-005 "several blocks are returned in one read when they fit" t_delta_005
t T-DELTA-006 "a descriptor does not receive its own changes without ?reflect" t_delta_006
t T-DELTA-007 "exceeding ?backlog=1 produces |@name followed by the full object" t_delta_007
t T-DELTA-008 "full and delta descriptors on one object each follow their mode" t_delta_008
t T-ALL-001 ".all in full mode returns one changed object per read, in change order" t_all_001
t T-ALL-002 ".all?delta returns blocks for several objects" t_all_002
t T-ALL-003 ".all receives +@, -@ and #@ for objects in its directory" t_all_003
t T-ALL-004 "?deltadir returns +name and -name only" t_all_004
t T-ALL-005 ".all ignores directories and objects in subdirectories" t_all_005
t T-ALL-006 ".all?delta,f=temp_c filters across objects" t_all_006
t T-NTF-001 "the first read of .notify returns a short group ID" t_ntf_001
t T-NTF-002 "a member makes <id>:<value> readable when it has data" t_ntf_002
t T-NTF-003 "closing the member makes -<id>:<value> readable" t_ntf_003
t T-NTF-004 "three members in one group are indicated independently" t_ntf_004
t T-NTF-005 "an unknown group ID fails with EINVAL" t_ntf_005
t T-OPT-001 "?opens maintains _opens::r,w" t_opt_001
t T-OPT-002 "%@name.r,w notifications on open and close, the opener's own open included" t_opt_002
t T-OPT-008 "the documented ?opens example gives %@name.1,1 and then %@name.1,2" t_opt_008
t T-OPT-003 "comma-separated options combine" t_opt_003
t T-OPT-004 "?reflect delivers the descriptor's own changes" t_opt_004
t T-OPT-006 "?backlog sets the limit; values above 4096 KiB fail" t_opt_006
t T-OPT-007 "?verbose=3 is accepted and appears in the open event" t_opt_007
t T-OPT-010 "unknown options fail with EINVAL; documented but unsupported options fail with ENOTSUP" t_opt_010
t T-FLT-001 "f=temp_c delivers only changes to temp_c" t_flt_001
t T-FLT-002 "f=-temp_c delivers deletions of temp_c" t_flt_002
t T-FLT-003 "f=temp_c<20 integer comparison" t_flt_003
t T-FLT-004 "<=, > and >=" t_flt_004
t T-FLT-005 "string =, == and !=" t_flt_005
t T-FLT-006 "backslash-plus escape in a compared value" t_flt_006
t T-FLT-007 "several attrspecs joined with +" t_flt_007
t T-FLT-008 "full mode with a matching filter returns the whole object; delta mode only the listed attributes" t_flt_008
t T-QUAL-004 "reads show [n] only when set" t_qual_004
t T-QUAL-005 "[i]tools::hammer, adds an item" t_qual_005
t T-QUAL-006 "[-i]tools::hammer, removes an item" t_qual_006
t T-QUAL-007 "duplicate items are ignored" t_qual_007
t T-QUAL-008 "null items are allowed" t_qual_008
t T-OPT-005 "?nopersist object is gone after a restart" t_opt_005
t T-QUAL-001 "[n] attribute is gone after a restart; others remain" t_qual_001
t T-QUAL-002 "[n] on the object line makes the object non-persistent" t_qual_002
t T-QUAL-003 "[-n] makes the object persistent again" t_qual_003

stop_steled

# ---- T-PER-017, T-PER-018 -------------------------------------------------

t_per_017() {
    D=$T/none-state
    rm -rf "$D"
    launch_steled "$T/s17.log" -m "$MNT" -p "$D" -S none
    mkdir "$MNT/p"; printf 'a:n:1\n' > "$MNT/p/o"; printf 'b:n:2\n' >> "$MNT/p/o"; rm "$MNT/p/o"; rmdir "$MNT/p"
    stop_steled
    files=$(ls -A "$D" 2> /dev/null | tr '\n' ' ')
    want "files under the state directory" "" "$files" || { WHY="$WHY log: $(cat "$T/s17.log")"; return 1; }
}

t_per_018() {
    D=$T/lock-state
    rm -rf "$D"
    launch_steled "$T/s18a.log" -m "$MNT" -p "$D"
    "$STELED" -D -v -m /pps-test2 -p "$D" > "$T/s18b.log" 2>&1
    rc=$?
    echo "# second steled exit code $rc: $(tail -n 1 "$T/s18b.log")"
    stop_steled
    [ $rc = 2 ] && grep -qi 'lock' "$T/s18b.log" || { WHY="rc=$rc: $(cat "$T/s18b.log")"; return 1; }
}

t T-PER-017 "-S none writes nothing under the state directory" t_per_017
t T-PER-018 "a second steled on the same directory exits with the lock error (exit code 2)" t_per_018

echo "1..$n"
echo "# tests $n, pass $pass, fail $fail, skip $sk"
[ $fail = 0 ]
