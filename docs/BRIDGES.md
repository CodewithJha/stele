# Stele bridges

Status: MQTT bridge **implemented on the host** (2026-12-07): packet codec, bridge logic, command line, tested against an in-process fake broker and a loopback TCP peer. On a QNX 8.0 guest T-BRG-001 to 008, 033 and 034 pass against a test broker written for this project (10 of 10, [brg-final.tap](evidence/bridge/brg-final.tap)); Phase I1: the same tests also pass against **Mosquitto 2.0.21** (10 of 10 on the guest, [brg-mosquitto-target.tap](evidence/bridge/brg-mosquitto-target.tap); 19 of 19 for T-BRG-032 on the host). Not verified: other brokers, TLS, MQTT 5, user name and password. Phase H: `-e` sends the `br` and `map` events (D-91) and one directory can hold exported and inbound objects through `object =` (D-92). QPP mirror (§4): **built and run against a real QPP 1.1.0** on a QNX 8.0 guest (host tests with a fake QPP: 9 of 9; guest QPP-I1 to I7: 8 of 8, [qpp-mirror-guest.tap](evidence/qpp/qpp-mirror-guest.tap)); QEMU only, no hardware. Details and sources: [design/qpp-mirror.md](design/qpp-mirror.md). Where the code differs from this text, see [DECISIONS](DECISIONS.md) D-19 to D-34.

`stele-bridge` is the migration half of Stele. Existing 7.1-style programs keep writing to `/pps`. The bridge copies the same state to MQTT, and optionally to QNX's POSIX Publish/Subscribe service (QPP), so new code can consume it the new way. Old and new code can then coexist while a team moves one program at a time.

Related: [ARCHITECTURE.md](ARCHITECTURE.md) §2, [INSPECTOR-UI.md](INSPECTOR-UI.md) (the Bridges screen), [SECURITY.md](../SECURITY.md) §6.

Contents

1. [Overview](#1-overview)
2. [Process and command line](#2-process-and-command-line)
3. [MQTT bridge](#3-mqtt-bridge)
4. [QPP mirror (stretch)](#4-qpp-mirror-stretch)
5. [Configuration file](#5-configuration-file)
6. [Failure behaviour](#6-failure-behaviour)
7. [Security](#7-security)
8. [Events](#8-events)
9. [Limits](#9-limits)
10. [Open questions](#10-open-questions)

## 1. Overview

```mermaid
flowchart LR
  subgraph Target["QNX 8.0 target"]
    APP["7.1-style publisher<br/>writes /pps/demo/hvac/status"]
    STL["steled<br/>/pps"]
    BRG["stele-bridge"]
    QPPS["QPP service<br/>/dev/qpp (stretch)"]
    NEW["New QPP client"]
  end
  subgraph Host["Host or network"]
    MOS["MQTT broker<br/>10.0.2.2:1883"]
    SUBM["MQTT subscriber<br/>mosquitto_sub"]
    INS["stele-inspect"]
  end
  APP -- "write" --> STL
  BRG -- "open .all?delta and read" --> STL
  BRG -- "PUBLISH state, retained" --> MOS
  MOS -- "PUBLISH set (allowlisted)" --> BRG
  BRG -- "write control attributes" --> STL
  MOS --> SUBM
  BRG -- "create and write value files" --> QPPS
  QPPS --> NEW
  BRG -- "br and map events over UDP" --> INS
```

Data flow, outbound: the bridge opens `.all?delta` on every exported directory and blocks in `read()`. Each delta block becomes one MQTT PUBLISH per changed attribute, and (if enabled) one QPP value-file write per changed attribute.

Data flow, inbound: the bridge subscribes to `<prefix>/set/#`. A message on an allowlisted topic becomes one `write()` of one attribute into the matching `/pps` object.

## 2. Process and command line

`stele-bridge` is a separate, single-threaded C11 process using `poll()` over the PPS descriptors and the MQTT socket. It does not link any QNX-specific library beyond the C library and sockets. It links Stele's portable PPS text parser (`libstelecore.a`) to decode delta blocks.

| Option | Default | Meaning |
|---|---|---|
| `-c <file>` | `/etc/stele/bridge.conf` | configuration file (§5) |
| `-e <spec>` | from the config | event stream for the inspector: `udp:<host>:<port>`, `file:<path>` or `-` (standard output), each with an optional `,novalues`. The bridge sends its `br` and `map` events (section 8) with `src` `<label>/bridge`, through the same serialiser as `steled`; it sends no other kind and no `hello`. `serial:` is parsed but refused as not implemented (D-42). Before D-91 the option was parsed and ignored (D-85). The `-v` log line `br state=... published=...` is still written |
| `-n` | off | dry run: log what would be published, connect to nothing |
| `-D` | off | stay in the foreground |
| `-v` | 0 | verbosity, repeatable |

Planned start-up line in the QEMU image:

```sh
stele-bridge -c /etc/stele/bridge.conf
```

## 3. MQTT bridge

### 3.1 Client scope

The bridge contains its own minimal MQTT 3.1.1 client (OASIS standard, <https://docs.oasis-open.org/mqtt/mqtt/v3.1.1/mqtt-v3.1.1.html>), written for Stele, with no third-party library. Keeping it small (target under 1 000 lines) makes it reviewable and fuzzable.

| Packet | Direction | Implemented | Notes |
|---|---|---|---|
| CONNECT | client to broker | yes | protocol level 4, clean session 1, keep alive (default 30 s), client ID, optional user name and password, will message |
| CONNACK | broker to client | yes | any non-zero return code is a connection failure; code 4 or 5 is reported as "auth failed" |
| PUBLISH | both | yes | QoS 0 and 1, retain flag; inbound QoS 0 and 1 |
| PUBACK | both | yes | for QoS 1 |
| SUBSCRIBE / SUBACK | client to broker / back | yes | one subscription: `<prefix>/set/#` at QoS 1; a SUBACK failure code (0x80) disables inbound and is reported |
| PINGREQ / PINGRESP | client to broker / back | yes | sent when nothing was sent for the keep-alive interval; no PINGRESP within the keep-alive interval closes the connection |
| DISCONNECT | client to broker | yes | on orderly shutdown |
| PUBREC, PUBREL, PUBCOMP (QoS 2) | - | no | inbound QoS 2 is downgraded by the broker to the subscription QoS (1) |
| UNSUBSCRIBE / UNSUBACK | - | no | not needed |
| TLS | - | no | plain TCP only; see §7 |

Encoding details that the client must get right: the remaining-length field is a variable-length integer of 1 to 4 bytes (maximum 268 435 455), strings are a 2-byte big-endian length followed by UTF-8 bytes, and packet identifiers are non-zero 16-bit values. The decoder rejects any remaining length above the bridge's own packet limit (128 KiB) before allocating.

### 3.2 Topic mapping

| PPS | MQTT topic |
|---|---|
| attribute `temp_c` of `/pps/demo/hvac/status` | `stele/qemu1/state/demo/hvac/status/temp_c` |
| object `/pps/demo/hvac/status` as a whole (optional, `object_topics = yes`) | `stele/qemu1/object/demo/hvac/status` |
| inbound write to attribute `setpoint_c` of `/pps/demo/hvac/control` | `stele/qemu1/set/demo/hvac/control/setpoint_c` |
| bridge availability | `stele/qemu1/status` (`online` / `offline`, retained; `offline` is the will message) |

Rules:

- The prefix is `stele/<label>` by default, where `<label>` is the `-n` label used by `steled` (`qemu1` in the examples). It can be changed with `prefix` in the config.
- The path is the object path relative to the mount point. Directory separators map to MQTT topic levels.
- PPS object names may contain characters that MQTT forbids in published topics (`+`, `#`) or that are awkward (`%`, spaces). The bridge percent-encodes `%` as `%25`, `+` as `%2B`, `#` as `%23` and space as `%20`, and decodes them on inbound topics. Attribute names are limited to letters, digits, `_` and `.`, so they never need encoding.
- Topics longer than 65 535 bytes cannot exist in MQTT; the `name` and `depth` limits of `steled` keep topics far below that.

### 3.3 Payload

| `payload` setting | Payload of a state message | Example for `temp_c:n:22.0` |
|---|---|---|
| `raw` (default) | the attribute value bytes, unchanged | `22.0` |
| `json` | a JSON object with value, encoding and Stele's change sequence number | `{"v":"22.0","enc":"n","seq":1204}` |

The `raw` payload is meant for dashboards and simple consumers. The `json` payload keeps the encoding, so a consumer can tell `:n:` numbers from `::` strings, and the sequence number lets it detect gaps. In `json` mode the value is always a JSON string, because PPS encodings are not interpreted by Stele.

The object topic, when enabled, carries the full object in PPS text (`@status\ntemp_c:n:22.0\n...`), so that a consumer can parse it with any PPS text parser.

### 3.4 Retained state and deletions

State topics are published with the retain flag by default (`retain = yes`). A client that subscribes later receives the current value of every attribute at once, which matches the PPS idea that an object holds state rather than a stream of events.

| PPS change | MQTT action |
|---|---|
| attribute set | PUBLISH retained value |
| attribute deleted (`-name` in a delta block) | PUBLISH a zero-length retained payload, which removes the retained message (MQTT 3.1.1 §3.3.1.3) |
| object truncated (`#@name`) | zero-length retained payload for every attribute the bridge had published for that object |
| object deleted (`-@name`) | same as truncation, and the object is removed from the topic map |
| purge (`\|@name` followed by the full object) | republish every attribute of the object; zero-length payload for attributes that disappeared |

### 3.5 QoS and in-flight messages

- `qos = 0` or `qos = 1` (default 1) applies to every state message.
- At QoS 1 the bridge keeps up to 16 unacknowledged PUBLISH packets in flight. When the window is full, it stops reading from `/pps` until a PUBACK arrives. Delta blocks then accumulate in `steled` and, if the bridge falls far behind, the bridge's OCB is purged (`|@name`), after which it republishes the object. The bridge therefore never needs an unbounded queue of its own: `steled`'s backlog limit is the queue.
- A PUBLISH that is not acknowledged within 20 s causes a reconnect. After reconnecting, the bridge does not resend old packets. It republishes current state instead (§3.8). Because state topics are retained, the latest value is what matters, and old intermediate values are not replayed.

This makes the bridge "at least the latest value", not "every intermediate value". Consumers that need every change should use the `json` payload and check `seq` for gaps, or use `stele-replay` recordings.

### 3.6 Inbound writes

Inbound is off unless the config lists paths under `[inbound]`.

| Check | Failure behaviour |
|---|---|
| topic starts with `<prefix>/set/` | ignored (cannot happen with the single subscription) |
| object path is in the inbound allowlist (exact path or a `/**` subtree pattern) | dropped, counter `rejected` incremented, `br` event with the reason |
| attribute name is valid | dropped and counted |
| payload contains no newline and no NUL and fits the `value` limit | dropped and counted |
| `write()` to `/pps` succeeds | the errno is counted and reported |

The bridge writes `<attr>:<enc>:<payload>\n`, where `<enc>` comes from the allowlist entry (`enc = n` for a numeric setpoint) or is empty by default. It never creates objects: the target object must exist. In `json` mode, inbound payloads must be `{"v":"..."}`, optionally with `"enc"`.

### 3.7 Loop prevention

Two mechanisms prevent a value from bouncing between `/pps` and the broker.

1. **Separate namespaces.** The bridge publishes only under `<prefix>/state/` and `<prefix>/object/`, and subscribes only to `<prefix>/set/#`. Its own publications never arrive on its subscription.
2. **Echo suppression.** When the bridge writes an inbound value into `/pps`, `steled` produces a delta block for the bridge's `.all` descriptor like for any other change. That change is published on the state topic, which is correct: it confirms the new state. To avoid confusing a second bridge that might mirror the same broker back into another `/pps`, the bridge remembers `(path, attribute, value hash)` for its own inbound writes for 2 s and marks the matching state publication with `"src":"bridge"` in `json` mode. A bridge configured to import from another Stele instance ignores state messages carrying its own client ID in `src`.

Two bridges must not be configured to import each other's `state` topics into the same objects that they export. The config loader rejects an `[inbound]` path that is also exported under the same prefix. Directory entries (`path`) cover every object in the directory (and below it with `/**`), so an inbound object in such a directory is refused. Object entries (`object`) cover only the named object, so one directory can hold exported state and writable inbound objects (D-92); an inbound entry equal to an exported object, or a `/**` inbound entry above one, is still refused.

### 3.8 Keep alive, reconnect and resynchronisation

| Event | Bridge action |
|---|---|
| TCP connect fails, CONNACK refused, PINGRESP or PUBACK timeout, socket error | close the socket; state `backoff`; wait, then reconnect |
| Backoff schedule | 1, 2, 4, 8, 16, 30, 30, ... seconds, each multiplied by a random factor between 0.8 and 1.2; reset to 1 s after a connection has stayed up for 60 s |
| Connected (CONNACK 0) | publish `online` to `<prefix>/status`; subscribe to `<prefix>/set/#` if inbound is enabled; then **resync**: publish the current value of every exported attribute as retained |
| While disconnected | keep reading `/pps` so `steled` does not purge the bridge's OCB unnecessarily; remember only the latest value per attribute (a dirty set bounded by the exported attribute count); publish the dirty set on reconnect as part of the resync |
| Orderly stop (`SIGTERM`) | publish `offline` retained, DISCONNECT, close |
| Crash | the broker publishes the will message `offline` after the keep-alive expires |

Resync reads each exported object in full mode, so it also corrects anything lost during a purge.

### 3.9 Example session (planned)

```sh
# Host: a local broker for the demo (Mosquitto 2.x needs an explicit listener)
mosquitto -c tests/support/mosquitto-test.conf            # listener 1883 0.0.0.0, allow_anonymous true, test only

# Host: watch every state change
mosquitto_sub -h 127.0.0.1 -t 'stele/qemu1/state/#' -v

# Target: publish as a 7.1 app would
echo "temp_c:n:22.0" >> /pps/demo/hvac/status

# Expected on the host
stele/qemu1/state/demo/hvac/status/temp_c 22.0

# Host: change the setpoint through the allowlisted inbound topic
mosquitto_pub -h 127.0.0.1 -t 'stele/qemu1/set/demo/hvac/control/setpoint_c' -m 21.0

# Target: the HVAC demo sees the change
cat /pps/demo/hvac/control
@control
setpoint_c:n:21.0
```

The demo broker configuration allows anonymous access on purpose, for a host-only lab network. It must not be used on a shared network (§7).

## 4. QPP mirror (stretch)

### 4.1 What QPP is

QPP, the QNX POSIX Publish Subscribe project, is QNX's open-source file-based pub/sub service: <https://github.com/qnx/qnx-posix-publish-subscribe>. It is a resource manager (default mount `/dev/qpp`, changeable with `--mount`/`-m`) that holds typed value files, optional control and metadata files, and supports runtime creation of directories and topics through standard POSIX calls. The checked facts (source paths in the QPP repository at commit `b5ca892f`, and results on the guest) are in [design/qpp-mirror.md](design/qpp-mirror.md) section 1.

The repository's `LICENSE.md` is Apache-2.0, while the README header carries an "All rights reserved" notice. Because of that ambiguity, and because Stele must not redistribute anything it does not need to, **Stele never vendors, copies or redistributes QPP source code or binaries**. Users who want the mirror clone and build QPP themselves, as its README describes (`make` after sourcing `qnxsdp-env.sh`, or Meson inside a QNX QuickStart Target Image). Stele only talks to a running QPP service through its public file interface.

### 4.2 Mapping

| PPS | QPP |
|---|---|
| directory `/pps/demo/hvac/` | directory `/dev/qpp/stele/demo/hvac/` created with `mkdir` |
| object `/pps/demo/hvac/status` | directory `/dev/qpp/stele/demo/hvac/status/` |
| attribute `temp_c` | value file `/dev/qpp/stele/demo/hvac/status/temp_c`, created with `open(".../temp_c?datatype=double,text", O_CREAT \| O_WRONLY, 0644)` (verified on a real QPP) |
| attribute value change | one `write()` of the value text plus a NUL to the value file opened with `?datatype=<type>,text` |
| attribute deleted, object deleted | `unlink()` of the value file; for an object, its value files and then `rmdir()` of the directory. QPP supports both (checked on the guest, QPP-I4). If one fails, the entry is left and the `stale` counter increments |

The root (`/dev/qpp/stele`) is configurable and must lie under `[qpp] mount`. Stele does not need a separate QPP instance. The mirror never creates the mount. QPP rejects any path with a `.` or `?`, so such attribute or object names are skipped and counted as `rejected`.

### 4.3 Types

QPP fixes a value file's datatype at creation, while PPS encodings are untyped hints. The bridge picks a QPP type the first time it sees an attribute:

| PPS encoding | First value | QPP datatype | Later values that do not fit |
|---|---|---|---|
| `:n:` | parses as a decimal number | `double` | counted as `type_conflicts`, not written |
| `:b:` | `true` or `false` | `boolean` (QPP's name; `bool` is refused) | counted, not written |
| `::` and every other encoding (`:c:`, `:b64:`, `:json:`, custom) | anything | `string` | always fit |

A type conflict is reported in the `br` event and on the inspector's Bridges screen ("type conflicts"). The mirror is one-way (PPS to QPP) in the hackathon scope. A two-way mirror is post-hackathon work.

### 4.4 Status and fallback

QPP built with the SDP 8.0 toolchain and ran on the guest, so the fallback was not needed. The mirror stays off by default (`[qpp] enabled = no`), and the inspector shows the QPP card as "stretch · off" until the bridge sends `link:"qpp"` events. With MQTT disabled and QPP enabled, the bridge runs as a QPP-only mirror. If QPP is absent at start or goes away, the mirror waits and resyncs; MQTT is unaffected. Not done: hardware, QPP static (catalog) mode, QPP control files, a two-way mirror.

## 5. Configuration file

Format: INI-style, one `key = value` per line, `#` comments, sections in brackets. Unknown keys are an error, so typos are caught at start-up.

```ini
# /etc/stele/bridge.conf (example; the loader accepts it)

[bridge]
mount        = /pps
label        = qemu1
events       = udp:10.0.2.2:5599

[export]
# Directories whose .all?delta streams are exported. "/**" includes subdirectories.
# "path" exports a directory (every object in it); "/**" includes subdirectories.
path = /pps/demo/media/**
path = /pps/demo/gauge/**
# "object" exports one object. The rest of its directory is not exported, so the
# directory can also hold an inbound object (section 3.7, D-92).
object = /pps/demo/hvac/status

[mqtt]
enabled      = yes
broker       = 10.0.2.2:1883
client_id    = stele-qemu1
prefix       = stele/qemu1
qos          = 1
retain       = yes
payload      = raw
object_topics = no
keepalive    = 30
username     =
password_file =

[inbound]
# Objects that MQTT clients may write to, with the encoding to use. /pps/demo/hvac holds both
# the exported "status" and the writable "control". An entry that is, or lies under, an
# exported directory or object is refused at start-up (loop prevention).
allow = /pps/demo/hvac/control enc=n

[qpp]
enabled      = no
mount        = /dev/qpp
root         = /dev/qpp/stele
```

| Section | Key | Default | Meaning |
|---|---|---|---|
| `bridge` | `mount` | `/pps` | where `steled` is mounted |
| `bridge` | `label` | host name | used in the default prefix and client ID |
| `bridge` | `events` | off | event stream for the inspector |
| `export` | `path` (repeatable) | none | directories or subtrees to export; nothing is exported by default |
| `export` | `object` (repeatable) | none | one object to export (`/pps/dir/name`, no `/**`). The bridge reads the `.all?delta` of the object's directory and publishes only the named objects. It may share a directory with `[inbound]` entries |
| `mqtt` | `enabled` | `yes` | MQTT on or off |
| `mqtt` | `broker` | none | `host:port`; numeric IPv4 or a name resolved once per connect |
| `mqtt` | `client_id` | `stele-<label>` | MQTT client ID, at most 23 bytes for maximum broker compatibility |
| `mqtt` | `prefix` | `stele/<label>` | topic prefix |
| `mqtt` | `qos` | 1 | 0 or 1 |
| `mqtt` | `retain` | `yes` | retain state messages |
| `mqtt` | `payload` | `raw` | `raw` or `json` |
| `mqtt` | `object_topics` | `no` | also publish whole objects |
| `mqtt` | `keepalive` | 30 | seconds, 5 to 600 |
| `mqtt` | `username` | empty | sent only if set |
| `mqtt` | `password_file` | empty | file containing the password; must be mode `0600` and owned by the bridge user, or the bridge refuses to start |
| `inbound` | `allow` (repeatable) | none | `<object path or subtree> [enc=<encoding>]` |
| `qpp` | `enabled` | `no` | QPP mirror on or off |
| `qpp` | `mount` | `/dev/qpp` | QPP mount point (QPP's `-m`); never created by the bridge |
| `qpp` | `root` | `/dev/qpp/stele` | QPP directory to mirror into; must be under `mount`, no `.` or `?` |

## 6. Failure behaviour

| Failure | Behaviour | Visible as |
|---|---|---|
| Broker unreachable or refuses | backoff and reconnect (§3.8); `/pps` reading continues with a latest-value dirty set | `br` state `backoff`, `last_error`, `backoff_s` |
| Authentication refused (CONNACK 4 or 5) | backoff capped at 30 s, never faster; error logged once per minute | `br` state `auth_failed` |
| Bridge falls behind and its OCB is purged | republish the purged object | `br` counter `purges` |
| `steled` restarts | every `/pps` descriptor fails; the bridge closes them, retries opening `.all` every 500 ms, then resyncs | `br` state `pps_lost`, then `connected` |
| Inbound write rejected by `steled` (`EACCES`, `ENOENT`, `EINVAL`, limit errors) | message dropped and counted | `br` counter `rejected`, `last_error` |
| Malformed MQTT packet from the broker | connection closed, backoff | `br` `last_error` = `protocol` |
| QPP type conflict | value skipped and counted | `br` counter `type_conflicts` |
| QPP service not running | mirror waits (state `waiting`) until it appears; checked every 5 s; a QPP that comes back empty is refilled by a full resync | QPP card `waiting for /dev/qpp` |
| QPP refuses a name or a write | value skipped and counted | `br` counters `rejected`, `last_error` |
| QPP unlink or rmdir fails | entry left in place | `br` counter `stale` |
| Config file invalid | exit with a message naming the line | start-up log |

## 7. Security

- **Network exposure.** The bridge only makes outbound TCP connections. It does not listen on any port.
- **No TLS in this scope.** MQTT runs over plain TCP, so anyone on the network path can read state and, if inbound is enabled and the broker allows it, write allowlisted attributes. The supported setup for the hackathon is a host-only network between QEMU and the developer's machine. Production use would need TLS and broker-side ACLs, which are listed as post-hackathon work in [SECURITY.md](../SECURITY.md).
- **Least privilege.** The bridge runs as its own non-root user under the `stele_bridge_t` security-policy type, with no process-manager abilities. It needs read access to exported objects and write access only to inbound objects, granted through normal file modes.
- **Inbound is deny-by-default.** Nothing is writable from MQTT unless listed under `[inbound]`, and the bridge never creates objects.
- **Secrets.** Passwords are read from a separate file with strict permissions, never from the command line (which `pidin` would show) and never logged. The event stream reports `auth_failed`, not the credentials.
- **Input validation.** Every MQTT packet length is checked before allocation, and the packet decoder is a fuzz target candidate alongside the PPS parser.

## 8. Events

The bridge sends events to the inspector with the same envelope as `steled` (see [INSPECTOR-UI.md](INSPECTOR-UI.md) §3), with `src` set to `<label>/bridge`.

| Kind | When | Fields |
|---|---|---|
| `br` | on every state change and at most once per second with counters | `link` (`mqtt` or `qpp`), `state` (`connecting`, `connected`, `backoff`, `auth_failed`, `pps_lost`, `off`, `waiting`), `broker`, `client_id`, `root`, `published`, `acked`, `inflight`, `inbound`, `rejected`, `reconnects`, `purges`, `type_conflicts`, `stale`, `last_error`, `backoff_s` |
| `map` | when a new attribute is first published or mirrored | `p` PPS path, `attr`, `topic` (MQTT topic or QPP path), `retain`, `qos`, `qpp_type` |

These feed the Bridges screen described in [DESIGN.md](DESIGN.md) §5.6, which shows for example `broker 10.0.2.2:1883 · client stele-qemu1` and the topic map line `/pps/demo/hvac/status temp_c -> stele/qemu1/state/demo/hvac/status/temp_c (retained, qos 1)`.

## 9. Limits

| Limit | Value | Reason |
|---|---|---|
| In-flight QoS 1 messages | 16 | bounds memory; `steled` backlog provides back-pressure |
| MQTT packet size, either direction | 128 KiB | above the largest PPS value (32 KiB) plus topic; rejects hostile lengths early |
| Exported attributes tracked | 65 536 | bounds the topic map and dirty set |
| Echo-suppression window | 2 s, 1 024 entries | enough for interactive control writes |
| Reconnect backoff cap | 30 s | quick recovery without hammering a broker |

## 10. Open questions

| ID | Question | Plan |
|---|---|---|
| B-1 | Does QPP allow `unlink()` of runtime-created value files and directories? | Answered: yes for value files (`rm`), and `rmdir` for empty directories (QPP-I4, [qpp-api-probe.log](evidence/qpp/qpp-api-probe.log)) |
| B-2 | What is the QPP limit on string value size? | Open. 4000 bytes were held in full (QPP-I7); larger strings are refused by PPS before QPP sees them. No cap is applied by the mirror |
| B-3 | Should the bridge support MQTT 5 user properties for encoding and sequence instead of JSON payloads? | Post-hackathon |
| B-4 | Should inbound support creating objects? | No for now; revisit with an explicit allowlist flag |
