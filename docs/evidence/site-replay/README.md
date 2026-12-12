# site-replay: the guest session behind "Try it in your browser"

A recording of the event stream of `steled` on a QNX 8.0 guest. The Pages site replays it in the Inspector, in the browser, with no server (`site/try-shim.js`).

What it is: 223 events over 27.2 s, captured on 2026-12-12 on a QNX 8.0 x86_64 guest under QEMU (TCG, software emulation, no KVM). The guest image came from `qnx/build-image.sh` (log: `image-build.log`). `guest-session.sh` ran on the guest: it stopped the image's own `steled`, started `steled -m /pps -p /var/stele-rec -S group:50 -e udp:10.0.2.2:55993`, ran the HVAC demo (`hvac-sim`, `hvac-panel`, `hvac-ctl 18 2 cool`) and the media player, killed `steled` with `slay -s KILL`, started it again on the same journal directory (recovery replayed 43 records, `clean` false), ran `hvac-sim` once more and stopped `steled` with TERM. On the host, `tools/stele-inspect/server.py --udp 0.0.0.0:55993 --record` received the datagrams. The inspector counted 0 lost datagrams (`lost_total` 0 in its status). The guest's `seq` starts again at 1 when `steled` restarts, which is the one discontinuity in the file.

| File | What it is |
|---|---|
| `guest-session.stelerec` | the recording the Inspector writes (`--record`); this is what the site plays |
| `guest-session.sse` | raw `/api/events` output of the same run (curl), the same events with the server's `ri` and `rt` |
| `guest-session.sh` | the script that ran on the guest |
| `run.log` | the console output of that script as printed over ssh, and the tail of the panel output |
| `inspector.log` | the host inspector's stdout (it only says where it listened) |
| `image-build.log`, `guest-serial.log` | image build output and the guest's serial console |

Not in this run: there was no flood, gauge or bridge run, so the Bridges screen shows "no events". A first attempt used the mount `/pps-ev`; the demos open `/pps/demo/...` and failed, so that attempt is not kept. The event `src` is `noname`, the default instance name of this `steled`.

The browser changes the event times: the shim moves each event's `t` to the browser clock so ages on the Board read as live, and repeats the recording with a pause between rounds (as `stele-inspect --replay --loop` does). The `.stelerec` file itself is unchanged.
