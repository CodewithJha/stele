# Recheck of quoted numbers, 2026-12-12

Each row is a figure quoted in README.md, docs/, codelab/ or site/ and the evidence file it was compared with. "ok" means the figure matches the file as read on this date. The site figures are also checked by `python3 site/check-numbers.py` (output in site-check-numbers.log). Local links: `python3 tools/check-links.py --external` (link-check.log).

| Claim | Where quoted | Evidence file | Result |
|---|---|---|---|
| Host `make test`: 291 run, 288 pass, 0 fail, 3 skip | README | recheck/host-make-test.log (new run at 89d532a) | fixed, README said 247 / 244 from scan/host-make-test.log |
| `make -B qnx` builds with -Werror | README, BUILDING | recheck/make-qnx.log | ok, exit 0 |
| Conformance 87 of 87, 0 skip | README badge and table, PPS-COMPAT, CHANGELOG, site | target/conformance-enc-nb.tap | ok |
| Limits 10 of 10; replay 6 of 6 | README | target/lim-final.tap, target/rpl-final.tap | ok |
| Bridge 10 of 10 (test broker), 10 of 10 guest and 19 of 19 host (Mosquitto 2.0.21) | README | bridge/brg-final.tap, brg-mosquitto-target.tap, brg-mosquitto-host.tap | ok |
| QPP mirror 8 of 8 guest, 9 host tests with a fake QPP | README, site | qpp/qpp-mirror-guest.tap, recheck/host-make-test.log (test_brg_qpp run 9) | ok |
| Image boot check 6 of 6 / 7 of 7; secpol 7 of 7; restart 9 of 9 | README | image/*.tap, secpol/sec-secure.tap, target/persist-2026-12-07.tap | ok |
| Fuzz 351,705,058 executions, 9 targets, 1 finding fixed | README, site | fuzz/SUMMARY.md | ok |
| libpps fuzz 3,581,028 executions, 0 crashes | LIBPPS, CHANGELOG (3.58M), site | libpps/fuzz-pps-summary.txt | ok |
| libpps 37 of 40 on guest, 40 of 40 on host | site, scan summary | libpps/guest-tests.log (14+16+7+0), libpps/host-make-test.log (16+15+7+2) | ok |
| libpps host suite 288 / 285 / 0 / 3 | LIBPPS | libpps/host-make-test.log, host-make-asan.log | ok (dated run, kept) |
| Codelab host step 290 / 287 / 0 / 3 | codelab | codelab/host-make-test-2026-12-12.log | ok (quotes its own log) |
| 3 h soak: guest 3,034,492 writes, 13,668 KiB, 242 settled samples, 0.00 % | README, site, CHANGELOG | soak-3h-v2/SOAK-RESULT.md | ok |
| 3 h soak host: 3,876,400 writes, spread 0.67 %, drift 0.50 % | README, site, CHANGELOG | soak-3h-v2/SOAK-RESULT.md | ok |
| Earlier soak: 1,442,943 / 2,000,968 writes, 21.37 % / 5.01 % spread | README, CHANGELOG | soak/SOAK-RESULT.md | ok |
| Old-run fit 266.91 KiB per thread, R^2 0.9783, drift +58.5 KiB | README | soak-3h-v2/analysis-old-runs.txt | ok |
| 1 h soak: 981,747 writes, 12,580 KiB, peak 13,348 KiB at 9 threads | README | soak-1h/SOAK-RESULT.md | ok |
| Priority table, both flood counts (updates, missed, late, longest gap) | README | priority/flood1/results.csv, priority/flood2/results.csv (summed by hand) | ok |
| Kill torture 238 cycles, 200,951 acks, 64 objects; power cut 18 cycles, 1,152 objects | site | target/killtorture-2026-12-07.log, target/powercut-always-2026-12-07.log | ok |
| Scan: 3 targets, 342 (35) matches, 9 features, 4 supported and 5 partial, 34 functions | README, site, PPS-COMPAT | scan/summary.md | ok |
| Replay session 223 events | site | site-replay/guest-session.stelerec | ok |
| Phase H 204 / 201, Day 4 182 / 179, QPP-era 234 / 231 | TESTING, evidence README | phaseh/, day4/, qpp/host-make-test.log | ok (historical, each tied to its own log) |
