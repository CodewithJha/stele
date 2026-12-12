#!/bin/sh
slay -f stele-start.sh >/dev/null 2>&1; slay -f steled >/dev/null 2>&1; sleep 1
rm -rf /var/stele-rec; mkdir /var/stele-rec
echo "# $(date) $(uname -srm)"
/system/bin/steled -m /pps -p /var/stele-rec -S group:50 -e udp:10.0.2.2:55993 &
sleep 2
/system/bin/demo-hvac-hvac-sim 14 &
/system/bin/demo-hvac-hvac-panel 14 > /tmp/panel.out 2>&1 &
sleep 4
/system/bin/demo-hvac-hvac-ctl 18 2 cool
sleep 3
/system/bin/demo-media-media-player 3
sleep 4
wait
echo killing steled
slay -s KILL steled; sleep 1
/system/bin/steled -m /pps -p /var/stele-rec -S group:50 -e udp:10.0.2.2:55993 &
sleep 3
/system/bin/demo-hvac-hvac-sim 4 &
sleep 7
slay -s TERM steled; sleep 1
echo done
