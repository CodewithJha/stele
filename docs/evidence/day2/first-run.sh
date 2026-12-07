#!/bin/sh
# First run of steled on the QNX 8.0 guest (docs/evidence/day2/first-run.log).
# Run as root on the guest: sh first-run.sh > first-run.log 2>&1
# Needs /tmp/steled (from "make qnx"). Uses the real mount point /pps and state /var/stele.
STELED=${STELED:-/tmp/steled}
echo "# $(date) on $(uname -srm)"
echo "\$ rm -rf /var/stele; steled -m /pps -p /var/stele   (daemonizes)"
rm -rf /var/stele
$STELED -m /pps -p /var/stele
sleep 1
echo "\$ pidin -p steled -F '%a %I %N uid=%U gid=%V euid=%W'"
pidin -p steled -F '%a %N uid=%U gid=%V euid=%W' | sed -n '1,3p'
echo "\$ pidin -p steled -F '%a %28n %k'   (R root, N non-root, L locked)"
pidin -p steled -F '%a %28n %k'
echo "\$ ls -la /var/stele"
ls -la /var/stele
echo "\$ ls -la /pps"
ls -la /pps
echo "\$ mkdir /pps/demo"
mkdir /pps/demo
echo "\$ echo 'temp_c:n:21.5' >> /pps/demo/room"
echo 'temp_c:n:21.5' >> /pps/demo/room
echo "\$ printf 'mode::auto\ntemp_c:n:22\n' >> /pps/demo/room"
printf 'mode::auto\ntemp_c:n:22\n' >> /pps/demo/room
echo "\$ cat /pps/demo/room"
cat /pps/demo/room
echo "\$ ls -la /pps/demo"
ls -la /pps/demo
echo "\$ cat '/pps/demo/room?wait,delta'  (in the background; two writes follow)"
( cat '/pps/demo/room?wait,delta' > /tmp/fr-wait.out 2>&1 & )
sleep 1
echo 'temp_c:n:23' >> /pps/demo/room
sleep 0.5
echo '-mode' >> /pps/demo/room
sleep 0.5
slay -f cat
cat /tmp/fr-wait.out
echo "\$ cat /pps/demo/room"
cat /pps/demo/room
echo "\$ rm /pps/demo/room; rmdir /pps/demo; ls /pps"
rm /pps/demo/room; rmdir /pps/demo; ls /pps
echo "\$ slay -s TERM steled"
slay -s TERM steled
sleep 1
pidin -p steled | sed -n '1,3p'
echo "\$ ls -la /var/stele"
ls -la /var/stele
