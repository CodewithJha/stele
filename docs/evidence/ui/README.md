# Inspector screenshots

Screenshots of `stele-inspect` taken from a headless Chrome 156. Each is a 1440 x 900 viewport; the `-mobile` twin is 390 x 844. They show the dark theme, the default. `board-light.png` shows the light theme (Settings, Theme, Light).

Exception: `board-guest.png` was fed by a real QNX 8.0 guest (QEMU, TCG) running `steled -e udp:10.0.2.2:5599`; it was taken with `tests/ui/screenshot_guest.py` and the inspector label `qemu-x86_64` (D-76). Every other picture below comes from `stele-sim` (the host simulator, `hello.mode` is `"sim"`, so the page shows its simulation banner) or from a recording in `tests/data`. There is no QNX target behind any of these pictures. The numbers are the simulator's, not measurements of Stele on a target.

## How they were made

Two inspectors run on the host: A on UDP 5599 with HTTP 8088 (all screens), B on UDP 55991 with HTTP 8089 (empty state, no events ever sent).

```sh
python3 tools/stele-inspect/server.py --label sim1
python3 tools/stele-inspect/server.py --http 127.0.0.1:8089 --udp 127.0.0.1:55991 --label sim1

mkdir /tmp/sj
build/host/bin/stele-sim hvac  --seed 7 --duration 20 --persist /tmp/sj --crash --events udp:127.0.0.1:5599
build/host/bin/stele-sim media --seed 5 --duration 20 --loop 2 --label media1 --events udp:127.0.0.1:5599
build/host/bin/stele-sim flood --seed 3 --duration 10 --loop 2 --label flood1 --events udp:127.0.0.1:5599
python3 tools/stele-inspect/feed.py tests/data/inspector-session.stelerec --src lab1 --drop 40
python3 tools/stele-inspect/feed.py tests/data/inspector-session.stelerec --src live1 --speed 1   # three times, in the background
```

`stele-sim` sends as fast as it can, so each run arrives as a burst. `feed.py --drop 40` leaves out every 40th event of the recording but keeps the sequence numbers, which gives the Stream real gap rows. The flood scenario also loses datagrams of its own on the loopback socket (about 1 000 of 4 500 in these runs, shown by its own gap rows and in Settings); that loss is real, not staged. The `live1` feed plays the recording at real time so the connection pill reads live while the pictures are taken. The picture of each screen was then taken by loading `#/board`, `#/board/obj/%2Fpps%2Fdemo%2Fhvac%2Fstatus`, `#/stream`, `#/persistence`, `#/subscribers`, `#/bridges`, `#/replay` (with `tests/data/inspector-session.stelerec` opened and the playhead at 70 %) and `#/settings`.

Several sources share one page, so the Subscribers and Persistence screens list the same simulated process more than once: `sim1` (the hvac run), `lab1` and `live1` (the recording). The `br`, `map`, `pg` and `lim` events in the recording are hand-written lines (see tests/data/README.md), so the Bridges picture shows them, not a run of `stele-bridge`.

## Pictures

| File | Shows |
|---|---|
| `board.png` | Board: object tiles with attribute rows, sparklines for numeric attributes, encoding badges, subscriber and write-rate footers, directory chips |
| `board-drawer.png` | the object drawer for `/pps/demo/hvac/status`: PPS text as `cat` prints it, attribute table, open descriptors, event log |
| `stream.png` | Stream filtered to `lab1`: kind chips with counts, the 30-second timeline, event rows |
| `stream-gap.png` | Stream scrolled to a gap row (amber, "events lost") between the events around the loss |
| `persistence.png` | Persistence: journal size, records, generation, last fsync, compactions, torn bytes, snapshot card, fsync cadence, recovery history |
| `subscribers.png` | Subscribers: state chips, the 60-second wake histogram, one row per descriptor with a state pill and a wake sparkline |
| `bridges.png` | Bridges: MQTT card (connected), QPP card ("stretch · off"), topic map |
| `replay.png` | Replay with a recording loaded: film strip, scrubber, speed chips, the Board rebuilt at the playhead, and the `stele-replay` command to copy |
| `settings.png` | Settings: connection, per-source lost datagrams and clock skew, display preferences |
| `board-light.png` | the Board in the light theme, same data as `board.png` |
| `empty-state.png` | Board with no events received |
| `*-mobile.png` | the same screens at 390 x 844 with the bottom bar and single-column tiles |

The clock skew on Settings is large (minus 156 000 000 s or so) because the simulator's virtual clock starts at 2026-12-09 and the host clock is not set to that date. It is the real difference the page computes.
