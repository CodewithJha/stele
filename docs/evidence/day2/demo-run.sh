#!/bin/sh
# Demo apps on the QNX 8.0 guest (docs/evidence/day2/demo-run.log).
# Needs /tmp/steled and the demo-* binaries from "make qnx" in /tmp.
echo "# $(date) on $(uname -srm)"
slay -f steled > /dev/null 2>&1; sleep 1
rm -rf /var/stele
/tmp/steled -m /pps -p /var/stele
sleep 1
echo '$ demo-hvac-hvac-sim 9 &      (climate unit, 9 s)'
/tmp/demo-hvac-hvac-sim 9 &
echo '$ demo-hvac-hvac-panel 9 &    (text display, 9 s)'
/tmp/demo-hvac-hvac-panel 9 > /tmp/panel.out 2>&1 &
sleep 3
echo '$ demo-hvac-hvac-ctl 18 2 cool'
/tmp/demo-hvac-hvac-ctl 18 2 cool
sleep 7
wait
echo '--- panel output (every change the display saw)'
cat /tmp/panel.out
echo '$ cat /pps/demo/hvac/status'
cat /pps/demo/hvac/status
echo '$ cat /pps/demo/hvac/control'
cat /pps/demo/hvac/control
echo '$ cat /pps/demo/hvac/zone2'
cat /pps/demo/hvac/zone2
echo '$ demo-media-media-player 3'
/tmp/demo-media-media-player 3
echo '$ cat /pps/demo/media/PlayCurrent'
cat /pps/demo/media/PlayCurrent
echo '$ priority demo: gauge subscriber and publisher at 21, flood at 5 (counts only)'
/tmp/demo-flood-gauge sub 100 21 &
sleep 1
/tmp/demo-flood-gauge pub 100 21 &
/tmp/demo-flood-flood 20000 &
wait
echo '$ ls -la /pps/demo'
ls -la /pps/demo
slay -s TERM steled
