id: stele-pps-on-qnx8
title: Run a PPS app on QNX 8.0 with Stele
summary: Move a QNX 7.1 style PPS app to QNX 8.0 with Stele, a clean-room PPS resource manager. Kill the server and keep the state, then bridge the state to MQTT.
categories: Porting & Open Source, Getting Started
tags: intermediate
platforms: QEMU, x86_64 Linux host
published: 2026-12-12
featured: false
status: published
authors: Priyanshu Jha
feedback_link: https://github.com/CodewithJha/stele/issues

# Run a PPS app on QNX 8.0 with Stele

## Overview
Duration: 4:00

PPS (Persistent Publish/Subscribe) kept system state as small text objects under `/pps`. Programs used plain `open()`, `read()` and `write()`. The QNX SDP 8.0 release notes list PPS as discontinued: "PPS and PiPS: Discontinued, alternative: MQTT, RabbitMQ and FastDDS" ([notice](https://qnx.com/developers/docs/relnotes8.0/com.qnx.doc.discontinuation_notice/topic/general.html)).

[Stele](https://github.com/CodewithJha/stele) is an independent, clean-room project. It implements a documented subset of PPS behaviour as a resource manager (`steled`). It is not PPS and does not claim to be identical to it. The differences are listed in [docs/PPS-COMPAT.md](https://github.com/CodewithJha/stele/blob/master/docs/PPS-COMPAT.md).

The goal of this codelab: **run an unchanged 7.1 style HVAC app on QNX 8.0, then bridge its state to MQTT.**

### What you'll learn

- Why a PPS app fails on a stock QNX 8.0 image, and what `steled` changes.
- How to build Stele and run its host tests, with and without QNX.
- How to start `steled` as a non-root user and run the app unchanged.
- How the state survives a `SIGKILL` of the server.
- How to publish the state to MQTT with `stele-bridge`, and accept one inbound write.

### What you'll need

- An x86-64 Linux host (Ubuntu 22.04 or 24.04 was used), with GNU make, gcc, Python 3 and git.
- For the TARGET steps only: QNX SDP 8.0 on the host, and a QNX 8.0 x86_64 QEMU guest. A free non-commercial license is enough.
- A reading knowledge of C and a Linux shell.
- About 75 minutes in total. The HOST-only steps take about 35 minutes and need no QNX software.

### How the steps are labelled

Every step says where it runs.

- **HOST** steps run on the Linux host only. They use the Stele simulator (`stele-sim`) in place of `steled`. The simulator is not QNX.
- **TARGET** steps ran on QNX SDP 8.0 in a QEMU guest on 2026-12-07 (software emulation, no KVM).

Positive
: All output shown is copied from real logs in [docs/evidence/codelab/](https://github.com/CodewithJha/stele/tree/master/docs/evidence/codelab). HOST output was reproduced again on 2026-12-12 (the simulator, replay, bridge dry run and inspector commands). TARGET output was not re-run for this edit.

Negative
: The QPP mirror was run on the guest against a real QPP; step `Mirror into QPP` shows it. The MQTT steps use a small test broker, not Mosquitto.

## System Set Up
Duration: 6:00

### HOST

Clone the repository and build the host tools. No QNX software is needed for this.

```bash
git clone https://github.com/CodewithJha/stele.git
cd stele
make host sim
```

The host binaries are in `build/host/bin/` (`stele-sim`, `stele-replay`, `stele-bridge` and the tests).

### TARGET

The TARGET steps need the QNX SDP 8.0 environment and a QEMU guest. Load the SDP, create a stock image and boot it. `mkqnximage --run` needs a network bridge, so start QEMU with the script in the repository instead. The full procedure is in [docs/BUILDING.md](https://github.com/CodewithJha/stele/blob/master/docs/BUILDING.md) sections 2 and 6.

```bash
source ~/qnx800/qnxsdp-env.sh
ssh-keygen -t ed25519 -N '' -f ~/.ssh/stele_vm_key
mkdir -p ~/stele-vm && cd ~/stele-vm
mkqnximage --type=qemu --arch=x86_64 --noprompt            --users=root:qnxuser --ssh-ident=$HOME/.ssh/stele_vm_key.pub --build
cd - && qnx/run-qemu.sh ~/stele-vm 2223
```

Positive
: `qnx/run-qemu.sh` uses KVM if `/dev/kvm` is writable and software emulation otherwise. The logs in this codelab used software emulation, so they say nothing about speed.

## Boot a QNX 8.0 target (TARGET)
Duration: 3:00

Log in to the guest over SSH and check the system.

```bash
ssh -i ~/.ssh/stele_vm_key -p 2223 root@127.0.0.1
uname -a
```

Real output ([step1-boot.log](https://github.com/CodewithJha/stele/blob/master/docs/evidence/codelab/step1-boot.log)):

```text
$ uname -a
QNX noname 8.0.0 2026/10/30-09:10:05EDT x86pc x86_64
```

## Watch the 7.1 app fail (TARGET)
Duration: 3:00

In the guest, look for `/pps` and run the unmodified HVAC apps (copied to `/tmp` in the next step; the sources are in [demo/hvac/](https://github.com/CodewithJha/stele/tree/master/demo/hvac)). They only use `open`, `read`, `write` and `poll`.

Real output ([step2-fail.log](https://github.com/CodewithJha/stele/blob/master/docs/evidence/codelab/step2-fail.log)):

```text
$ ls /pps
ls: /pps: No such file or directory
$ /tmp/demo-hvac-hvac-ctl 22 1 auto
hvac-ctl: open: No such file or directory
$ /tmp/demo-hvac-hvac-panel 2
hvac-panel: open: No such file or directory
```

A stock 8.0 image has no `/pps`, so the apps fail on the first `open()`.

## Build Stele (HOST and TARGET)
Duration: 8:00

### HOST: run the tests

```bash
make host sim test
```

The last line of the recorded run ([host-make-test-2026-12-11.log](https://github.com/CodewithJha/stele/blob/master/docs/evidence/codelab/host-make-test-2026-12-11.log); the count changes as tests are added):

```text
TOTAL tests run 224  passed 221  failed 0  skipped 3
```

The 3 skipped tests are T-PER-017 and T-PER-018 (target only) and T-BRG-032 (needs a real Mosquitto broker).

### TARGET: cross-build and copy

The build uses `-Werror`. Run it on the host with the SDP loaded:

```bash
source ~/qnx800/qnxsdp-env.sh
make qnx
ls -l build/qnx-x86_64/bin/steled build/qnx-x86_64/bin/stele-bridge build/qnx-x86_64/bin/stele-replay build/qnx-x86_64/bin/ppsprobe
scp -i ~/.ssh/stele_vm_key -P 2223 build/qnx-x86_64/bin/steled build/qnx-x86_64/bin/ppsprobe     build/qnx-x86_64/bin/stele-bridge root@127.0.0.1:/tmp/
scp -i ~/.ssh/stele_vm_key -P 2223 build/qnx-x86_64/bin/demo-hvac-hvac-* root@127.0.0.1:/tmp/
```

Real output of the `ls` ([step3-build.log](https://github.com/CodewithJha/stele/blob/master/docs/evidence/codelab/step3-build.log)):

```text
-rwxr-xr-x 1 box box  99840 Dec  7 20:46 build/qnx-x86_64/bin/ppsprobe
-rwxr-xr-x 1 box box 285744 Dec  7 20:46 build/qnx-x86_64/bin/stele-bridge
-rwxr-xr-x 1 box box 380520 Dec  7 20:46 build/qnx-x86_64/bin/stele-replay
-rwxr-xr-x 1 box box 524120 Dec  7 20:46 build/qnx-x86_64/bin/steled
```

## Start steled (TARGET)
Duration: 4:00

In the guest, as root, create the state directory and start `steled`. It starts as root, keeps only the abilities it needs, and switches to user 450.

```bash
mkdir -p /var/stele && chown 450:450 /var/stele && chmod 700 /var/stele
(/tmp/steled -m /pps -p /var/stele -S group:50 -U 450:450 -n qemu1 -D -v > /tmp/steled.log 2>&1 &)
ls -a /pps
pidin -p steled -F '%a %n uid=%U gid=%V euid=%W egid=%X'
head -n 4 /tmp/steled.log
```

Real output ([step4-steled.log](https://github.com/CodewithJha/stele/blob/master/docs/evidence/codelab/step4-steled.log); the process ID differs on every run):

```text
.
..
.all
.notify
demo
     pid name                          uid=       uid gid=       gid euid=      euid egid=      egid
 1921046 tmp/steled                    uid=       450 gid=       450 euid=       450 egid=       450
steled: serving /pps (uid 450, sync group:50, recovery clean)
```

The `demo` directory was left by an earlier run on the same state directory. On a fresh state directory you see only the first four entries. The `pidin` header repeats the field names; the numbers are the user and group IDs.

## Simulate the HVAC app (HOST)
Duration: 8:00

There is no real `/pps` on the host. The simulator runs the HVAC scenario against Stele's real object tree in one process and records what happened.

Run it for 12 virtual seconds:

```bash
build/host/bin/stele-sim hvac --seed 7 --duration 12     --events file:/tmp/hvac-events.jsonl --record /tmp/hvac.stelerec
```

```text
stele-sim: Stele host simulator (mode sim): in-process tree, virtual clock.
stele-sim: this is not QNX, there is no real /pps and no real-time scheduling.
stele-sim: scenario=hvac seed=7 loops=1 duration=12.0s writes=63 reads=25
stele-sim: events: 132 sent, 0 split, 0 cut, 0 too big, 0 send errors
```

The same seed gives the same file as the one committed in the repository:

```bash
cmp /tmp/hvac.stelerec tests/data/hvac-session.stelerec && echo identical
```

```text
identical
```

Print what the recording would write to `/pps`, without writing anything:

```bash
build/host/bin/stele-replay -n -s 0 /tmp/hvac.stelerec | head -8
```

```text
create dir /pps/demo
create dir /pps/demo/hvac
create obj /pps/demo/hvac/control
write /pps/demo/hvac/control setpoint_c:n:22.0 fan:n:1 mode::auto
create obj /pps/demo/hvac/status
write /pps/demo/hvac/status temp_c:n:21.5 setpoint_c:n:22.0 fan:n:1 mode::auto ac:b:false
create obj /pps/demo/hvac/zone2
write /pps/demo/hvac/zone2 temp_c:n:20.8
```

## Run the app unchanged (TARGET)
Duration: 5:00

In the guest, start the simulated sensor and the panel, then set a new setpoint with `hvac-ctl`. The panel subscribes with `?wait,delta` and prints a block for each change.

```bash
(/tmp/demo-hvac-hvac-sim 9 > /tmp/sim.out 2>&1 &) ; (/tmp/demo-hvac-hvac-panel 9 > /tmp/panel.out 2>&1 &)
sleep 1; /tmp/demo-hvac-hvac-ctl 18 2 cool; sleep 9; cat /tmp/panel.out
```

Real output ([step5-hvac.log](https://github.com/CodewithJha/stele/blob/master/docs/evidence/codelab/step5-hvac.log)). After `hvac-ctl` sets the setpoint to 18, the temperature walks down one degree per second. There are 10 blocks in the log; these are the first one and the one where the air conditioning stops:

```text
--- status change
@status
temp_c:n:24.0
setpoint_c:n:21.0
fan:n:1
mode::auto
ac:b:true
--- status change
@status
temp_c:n:18.0
setpoint_c:n:18.0
fan:n:2
mode::cool
ac:b:false
```

Positive
: The three apps in `demo/hvac/` were not changed. Only the server below `/pps` is new.

## Watch it in the Inspector (HOST)
Duration: 5:00

The Inspector is a local web page that shows the event stream. Start it on loopback ports:

```bash
python3 tools/stele-inspect/server.py --udp 127.0.0.1:15599 --http 127.0.0.1:18088
```

In a second terminal, send the recording to it:

```bash
python3 tools/stele-inspect/feed.py --to 127.0.0.1:15599 tests/data/hvac-session.stelerec
```

```text
feed: sent 132 events, left out 0
```

Check that the server received every event:

```bash
curl -s http://127.0.0.1:18088/api/status | cut -c1-60
```

```text
{"received":132,"malformed":0,"last_event_age":1.017,"lost":
```

The `last_event_age` value differs on every run. Open <http://127.0.0.1:18088> in a browser, then stop the server with Ctrl-C. The picture below is a screenshot from an earlier simulator run (not from QNX); more are in [docs/evidence/ui/](https://github.com/CodewithJha/stele/tree/master/docs/evidence/ui).

![Inspector board view fed by the simulator](img/inspector-board.png)

## Crash and recover (HOST and TARGET)
Duration: 6:00

### HOST: simulated crash with the real journal

The simulator can use Stele's real journal, drop the in-memory tree halfway like a crash, then recover from disk.

```bash
build/host/bin/stele-sim hvac --seed 7 --duration 20 --persist /tmp/stele-state --crash     --events file:/tmp/crash-events.jsonl
grep -o '"k":"rc"[^}]*' /tmp/crash-events.jsonl | cut -c1-120
```

The last two lines of the simulator, then the two recovery events:

```text
stele-sim: persistence: 41 j, 2 cp, 2 rc (clean=0), 0 errors
stele-sim: events: 258 sent, 0 split, 0 cut, 0 too big, 0 send errors
"k":"rc","boot":1,"gen":0,"replayed":0,"torn":0,"result":"ok","quarantine":null,"clean":true
"k":"rc","boot":2,"gen":1,"replayed":58,"torn":0,"result":"ok","quarantine":null,"clean":false
```

The second start found an unclean stop, replayed 58 journal records and found no torn record. This is a simulated crash on a Linux file system. It says nothing about a real `kill -9` or power cut on QNX.

### TARGET: SIGKILL on the guest

Use the image built by `qnx/build-image.sh`. It starts `steled` at boot through `qnx/stele-start.sh`, which restarts the server if it dies. Write a value, kill the server and read the value back:

```bash
echo 'setpoint_c:n:21.0' >> /pps/demo/hvac/control
pidin -p steled -F '%a %n uid=%U'
slay -s KILL steled; sleep 4
pidin -p steled -F '%a %n uid=%U'
cat /pps/demo/hvac/control
```

Real output ([step6-crash.log](https://github.com/CodewithJha/stele/blob/master/docs/evidence/codelab/step6-crash.log)). The process ID changed (13852693 before, 14426133 after), the user ID is still 450, and the value is still there:

```text
     pid name                          uid=       uid
13852693 system/bin/steled    uid=       450
     pid name                          uid=       uid
14426133 system/bin/steled    uid=       450
@control
setpoint_c:n:21.0
fan:n:1
mode::auto
```

Negative
: Descriptors do not survive a restart (PPS-COMPAT deviation D-10), so apps need a reopen loop. The torture and power-cut runs are in [docs/TESTING.md](https://github.com/CodewithJha/stele/blob/master/docs/TESTING.md) section 9.

## Bridge to MQTT (HOST and TARGET)
Duration: 8:00

### HOST: dry run, no broker

With `-n` (dry run) the bridge reads objects and prints what it would publish. It connects to nothing. Here it reads plain files that stand in for `/pps`.

```bash
mkdir -p /tmp/fakepps/demo/hvac
printf '@status
temp_c:n:21.5
setpoint_c:n:22.0
fan:n:1
mode::auto
' > /tmp/fakepps/demo/hvac/status
touch '/tmp/fakepps/demo/hvac/.all?delta'
cat > /tmp/fakepps/bridge.conf <<'EOF'
[bridge]
mount = /tmp/fakepps
label = qemu1

[export]
path = /tmp/fakepps/demo/hvac/**

[mqtt]
enabled = yes
broker = 127.0.0.1:1883
EOF
timeout 2 build/host/bin/stele-bridge -c /tmp/fakepps/bridge.conf -n -D -v 2>&1 | grep 'would publish'
```

The empty file `.all?delta` stands in for the PPS directory stream, as in the bridge test suite.

```text
stele-bridge: would publish stele/qemu1/state/demo/hvac/status/temp_c retain=1 qos=1 bytes=4 payload=21.5
stele-bridge: would publish stele/qemu1/state/demo/hvac/status/setpoint_c retain=1 qos=1 bytes=4 payload=22.0
stele-bridge: would publish stele/qemu1/state/demo/hvac/status/fan retain=1 qos=1 bytes=1 payload=1
stele-bridge: would publish stele/qemu1/state/demo/hvac/status/mode retain=1 qos=1 bytes=4 payload=auto
```

The topic names are described in [docs/BRIDGES.md](https://github.com/CodewithJha/stele/blob/master/docs/BRIDGES.md) section 3.2.

### TARGET: publish to a test broker

Mosquitto was not installed on the test host, so this run used `tests/support/minibroker.py`, a small MQTT 3.1.1 broker written for the tests. **It is not Mosquitto.** The broker runs on the host. The guest reaches it at `10.0.2.2`. The config on the guest (`/tmp/bridge.conf`):

```ini
[bridge]
mount = /pps
label = qemu1

[export]
path = /pps/demo/hvac/**

[mqtt]
broker = 10.0.2.2:18831
qos = 1
```

```bash
python3 tests/support/minibroker.py -p 18831          # host, prints every packet
stele-bridge -D -v -c /tmp/bridge.conf                 # guest
printf 'temp_c:n:22.4
' >> /pps/demo/hvac/status      # guest, a few seconds later
```

Real output ([step7-mqtt.log](https://github.com/CodewithJha/stele/blob/master/docs/evidence/codelab/step7-mqtt.log), full packet log in [step7-broker-full.log](https://github.com/CodewithJha/stele/blob/master/docs/evidence/codelab/step7-broker-full.log)). The broker received retained QoS 1 publications (topic and payload shown, other fields cut):

```text
stele/qemu1/state/demo/hvac/status/temp_c      21.5
stele/qemu1/state/demo/hvac/status/setpoint_c  21.0
stele/qemu1/state/demo/hvac/status/fan         1
stele/qemu1/state/demo/hvac/status/mode        auto
...
stele/qemu1/state/demo/hvac/status/temp_c      22.4    (after the write)
```

The bridge log on the guest ended with:

```text
stele-bridge: br state=connected published=10 acked=10 inflight=0 inbound=0 rejected=0 reconnects=0 purges=0
```

Positive
: The bridge's MQTT client was tested against an in-process fake broker and, separately, against Mosquitto 2.0.21 in its test suite. The codelab run itself used the test broker.

## Move one consumer off PPS (TARGET)
Duration: 5:00

Now accept a write from MQTT. Use a second bridge config on the guest with no `[export]` and an `[inbound]` section:

```ini
[bridge]
mount = /pps
label = qemu1

[mqtt]
broker = 10.0.2.2:18831
qos = 1

[inbound]
allow = /pps/demo/hvac/control enc=n
```

The test broker stands in for `mosquitto_pub` and delivers one message:

```bash
echo 'pub stele/qemu1/set/demo/hvac/control/setpoint_c 23.0' | python3 tests/support/minibroker.py -p 18831   # host
cat /pps/demo/hvac/control                                                                                       # guest
```

Real output ([step8-inbound.log](https://github.com/CodewithJha/stele/blob/master/docs/evidence/codelab/step8-inbound.log)). The setpoint was `21.0` before and is `23.0` after, and the bridge counted one inbound message:

```text
@control                          @control
setpoint_c:n:21.0     -->         setpoint_c:n:23.0
fan:n:1                           fan:n:1
mode::auto                        mode::auto

stele-bridge: br state=connected published=0 acked=0 inflight=0 inbound=1 rejected=0 reconnects=0 purges=0
```

(The two columns join the "before" and "after" `cat` outputs from the log.)

Negative
: The bridge refuses an inbound path inside an exported directory, so this run needed two configs (D-87). Since D-92 one config can export `object = /pps/demo/hvac/status` and allow `/pps/demo/hvac/control` inbound ([BRIDGES.md](https://github.com/CodewithJha/stele/blob/master/docs/BRIDGES.md) section 5). Test T-BRG-034 covers that on the guest; this codelab step was not re-run with it.

## Mirror into QPP
Duration: 5:00

The bridge can mirror the same state one way into QPP value files. This was built and run on the QNX 8.0 QEMU guest against a real QPP 1.1.0 that was built from its own repository (commit `b5ca892`). QPP is not part of Stele and is not copied into it.

The bridge config. MQTT is off, and `mount` is where QPP is mounted. The demo uses its own mount names so it does not touch other services:

```ini
[bridge]
mount = /pps-qpp-demo
label = qppdemo

[export]
path = /pps-qpp-demo/demo/**

[mqtt]
enabled = no

[qpp]
enabled = yes
mount = /dev/qpp-demo
root = /dev/qpp-demo/stele
```

Build QPP and run the demo script ([demo/qpp-mirror-demo.sh](https://github.com/CodewithJha/stele/blob/master/demo/qpp-mirror-demo.sh)):

```bash
# On the host: build QPP from its own repository (not part of Stele), copy it to the guest
source ~/qnx800/qnxsdp-env.sh
git clone https://github.com/qnx/qnx-posix-publish-subscribe qpp-src   # the run used commit b5ca892
make -C qpp-src -j3                                                   # builds qpp-src/qpp/nto/x86_64/o/qpp
scp -P 2222 qpp-src/qpp/nto/x86_64/o/qpp root@127.0.0.1:/tmp/qpp
scp -P 2222 demo/qpp-mirror-demo.sh root@127.0.0.1:/tmp/
# On the guest: the script starts its own QPP, steled and bridge, then stops them
QPP=/tmp/qpp STELED=/tmp/steled BRIDGE=/tmp/stele-bridge sh /tmp/qpp-mirror-demo.sh
```

Real output ([qpp-mirror-demo.out](https://github.com/CodewithJha/stele/blob/master/docs/evidence/qpp/qpp-mirror-demo.out), trimmed here to the key lines). PPS `:n:` becomes a `double`, `:b:` a `boolean`, and `::` a `string`. QPP reads a double back with six decimals:

```text
== QPP tree under /dev/qpp-demo/stele/demo
/dev/qpp-demo/stele/demo:
hvac
lobby

/dev/qpp-demo/stele/demo/hvac:
name
on
temp_c
hvac/temp_c = 21.500000   (datatype double)
hvac/on = true   (datatype boolean)
hvac/name = kitchen   (datatype string)
lobby/temp_c = 19.250000   (datatype double)

== change a value, then delete an object in PPS
hvac/temp_c = 23.000000
/dev/qpp-demo/stele/demo:
hvac

== QPP service stopped and started again: the mirror writes the state again
mirror back after about 6 s
hvac/temp_c = 23.000000
```

The guest test suite for this step has 8 TAP tests and all pass against the real QPP ([qpp-mirror-guest.tap](https://github.com/CodewithJha/stele/blob/master/docs/evidence/qpp/qpp-mirror-guest.tap)). The raw checks of QPP's file interface are in [qpp-api-probe.log](https://github.com/CodewithJha/stele/blob/master/docs/evidence/qpp/qpp-api-probe.log).

Negative
: Limits: QEMU only, not hardware. QPP refuses names with a `.` or `?` (such attributes are skipped and counted). Datatype `boolean` is spelled that way, not `bool`. QPP's own limit on string size was not found: 4000 bytes were held in full, and larger values never got past PPS. The QPP static (catalog) mode and control files were not used.

## Audit your own code (HOST)
Duration: 4:00

Find the PPS paths and options your code uses, then check each against [docs/PPS-COMPAT.md](https://github.com/CodewithJha/stele/blob/master/docs/PPS-COMPAT.md). This example uses a small sample file:

```bash
cat > /tmp/myapp.c <<'EOF'
#include <fcntl.h>
int main(void) {
    int fd = open("/pps/demo/hvac/status?wait,delta", O_RDONLY);
    int g = open("/pps/media/.all?deltadir,f=title", O_RDONLY);
    (void)fd; (void)g; return 0;
}
EOF
grep -rnoE '"/pps[^"]*"' /tmp/myapp.c
grep -rnoE '[?][a-z]+([=,][a-z0-9=,]+)*' /tmp/myapp.c
```

```text
3:"/pps/demo/hvac/status?wait,delta"
4:"/pps/media/.all?deltadir,f=title"
3:?wait,delta
4:?deltadir,f=title
```

Look up each option (`wait`, `delta`, `deltadir`, `f=`) in the PPS-COMPAT matrix and write down its status and its "Verified" column. That column says `no` for rows that need QNX.

## Wrap-up
Duration: 2:00

What ran, and what did not:

- Stage 1, run unchanged: the three HVAC apps worked against `steled` on a QNX 8.0 QEMU guest.
- Stage 2, bridge: ran on the guest against a test broker written for this project, in both directions. It was not run against Mosquitto in this codelab.
- Stage 3, QPP: the one-way mirror ran on the guest against a real QPP 1.1.0 (step `Mirror into QPP`). QPP code was not ported; no app was rewritten for QPP.
- These runs used software emulation. They say nothing about speed.

Clean up the host files:

```bash
rm -rf /tmp/hvac* /tmp/crash-events.jsonl /tmp/stele-state /tmp/fakepps /tmp/myapp.c
```

### Where to go next

- [PPS-COMPAT](https://github.com/CodewithJha/stele/blob/master/docs/PPS-COMPAT.md): what is and is not compatible.
- [BRIDGES](https://github.com/CodewithJha/stele/blob/master/docs/BRIDGES.md): the MQTT topics and configuration.
- [TESTING](https://github.com/CodewithJha/stele/blob/master/docs/TESTING.md): the test and soak evidence.
- [Stele repository](https://github.com/CodewithJha/stele): source and issues.
