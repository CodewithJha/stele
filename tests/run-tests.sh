#!/bin/sh
# Usage: run-tests.sh <tap-dir> <test-binary>...
# Runs each TAP test program, keeps its output in <tap-dir>, prints one count
# line per program and a total. Exits non-zero if any test failed or any
# program exited non-zero.
dir=$1
shift
mkdir -p "$dir"
status=0
total=0; pass=0; fail=0; skip=0
for t in "$@"; do
    name=$(basename "$t")
    out="$dir/$name.tap"
    "$t" > "$out" 2>&1
    rc=$?
    n=$(grep -c '^\(not \)\{0,1\}ok ' "$out")
    f=$(grep -c '^not ok ' "$out")
    s=$(grep -c '# SKIP' "$out")
    p=$((n - f - s))
    printf '%-24s run %4d  pass %4d  fail %3d  skip %3d  exit %d\n' "$name" "$n" "$p" "$f" "$s" "$rc"
    if [ "$f" -ne 0 ] || [ "$rc" -ne 0 ]; then
        status=1
        grep -E '^(not ok|# )' "$out" | grep -v '^# \(suite: \|tests [0-9]\)' | head -40
    fi
    total=$((total + n)); pass=$((pass + p)); fail=$((fail + f)); skip=$((skip + s))
done
printf 'TOTAL tests run %d  passed %d  failed %d  skipped %d\n' "$total" "$pass" "$fail" "$skip"
exit $status
