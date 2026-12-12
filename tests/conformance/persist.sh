#!/bin/sh
# SPDX-License-Identifier: Apache-2.0
# Target persistence checks: orderly restart and kill -9 (docs/TESTING.md T-PER-014 target part,
# and a small manual version of T-PC-010). POSIX sh, TAP output, run as root on the QNX guest:
#   STELED=/tmp/steled START=/tmp/stele-start.sh sh persist.sh > persist.tap
# The expected state is computed by this script from its own write loop, not read back from steled.

STELED=${STELED:-/tmp/steled}
START=${START:-/tmp/stele-start.sh}
MNT=/pps-per
PD=/tmp/stele-per
LOG=/tmp/stele-per.log
export STELED STELE_LOG=$LOG
N=${N:-40}
n=0; pass=0; fail=0

ok() { n=$((n + 1)); pass=$((pass + 1)); echo "ok $n - $1"; }
nok() { n=$((n + 1)); fail=$((fail + 1)); echo "not ok $n - $1"; shift; for l in "$@"; do echo "# $l"; done; }

wait_up() { i=0; while [ ! -e "$MNT/.all" ] && [ $i -lt 100 ]; do sleep 0.1; i=$((i + 1)); done; [ -e "$MNT/.all" ]; }
wait_down() { i=0; while [ -e "$MNT/.all" ] && [ $i -lt 100 ]; do sleep 0.1; i=$((i + 1)); done; [ ! -e "$MNT/.all" ]; }

start() { ( "$START" -m "$MNT" -p "$PD" "$@" > /dev/null 2>&1 & ); wait_up; }

# the model: object k holds seq=k*7+ROUND and v=text-k-ROUND
write_round() { # write_round ROUND
    k=1
    while [ $k -le $N ]; do
        printf 'seq:n:%d\nv::text-%d-%d\n' $((k * 7 + $1)) $k $1 > "$MNT/obj$k"
        k=$((k + 1))
    done
}

verify_round() { # verify_round ROUND -> number of objects that differ from the model
    bad=0
    k=1
    while [ $k -le $N ]; do
        printf '@obj%d\nseq:n:%d\nv::text-%d-%d\n' $k $((k * 7 + $1)) $k $1 > /tmp/stele-per.exp
        cat "$MNT/obj$k" > /tmp/stele-per.got 2> /dev/null
        cmp -s /tmp/stele-per.exp /tmp/stele-per.got || bad=$((bad + 1))
        k=$((k + 1))
    done
    count=$(ls "$MNT" | grep -c '^obj')
    echo "# verify round $1: $N expected, $count present, $bad differ"
    [ "$bad" = 0 ] && [ "$count" = "$N" ]
}

echo "# stele persistence checks on $(uname -srm), $(date)"
rm -rf "$PD" "$LOG"

# ---- orderly restart ------------------------------------------------------
start -S always
if wait_up; then ok "steled started under stele-start.sh"; else nok "steled started" "$(cat $LOG)"; exit 1; fi
write_round 1
verify_round 1 && ok "M-1a $N objects written and read back before the restart" || nok "M-1a read back"
slay -s TERM steled > /dev/null 2>&1
if wait_down; then ok "M-1b SIGTERM stops steled and the mount disappears"; else nok "M-1b stop"; fi
sleep 0.5
echo "# state dir after orderly stop:"; ls -l "$PD" | sed 's/^/#   /'
jsize=$(ls -l "$PD"/journal 2> /dev/null | awk 'NR==1 {print $5}')
grep -q 'stopped in order' "$LOG" && ok "M-1c stele-start.sh saw exit status 0 and did not restart" || nok "M-1c" "$(tail -n 3 $LOG)"
start -S always
verify_round 1 && ok "M-1d after the orderly restart all objects equal the model" || nok "M-1d state after orderly restart"
tail -n 3 "$LOG" | sed 's/^/# log: /'

# ---- kill -9 ---------------------------------------------------------------
write_round 2
verify_round 2 && ok "M-2a round 2 written (every write acknowledged)" || nok "M-2a"
old=$(slay -p steled | head -n 1)
slay -s KILL steled > /dev/null 2>&1
sleep 0.1
wait_up
new=$(slay -p steled | head -n 1)
[ -n "$new" ] && [ "$new" != "$old" ] && ok "M-2b steled was killed (pid $old) and restarted by stele-start.sh (pid $new)" || nok "M-2b restart" "old=$old new=$new" "$(tail -n 4 $LOG)"
verify_round 2 && ok "M-2c after kill -9 and restart every acknowledged write is present (-S always)" || nok "M-2c state after kill -9"
grep 'recovery' "$LOG" | tail -n 2 | sed 's/^/# log: /'

# ---- kill -9 during a write loop, default group sync ----------------------
slay -s TERM steled > /dev/null 2>&1; wait_down; sleep 0.3
start
write_round 3
sleep 0.5
slay -s KILL steled > /dev/null 2>&1
sleep 0.1
wait_up
verify_round 3 && ok "M-3 group sync: writes older than the sync window survive kill -9" || nok "M-3 state after kill -9 (group sync)"

slay -s TERM steled > /dev/null 2>&1
wait_down
echo "1..$n"
echo "# tests $n, pass $pass, fail $fail"
[ $fail = 0 ]
