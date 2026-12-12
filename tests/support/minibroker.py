#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Minimal MQTT 3.1.1 broker for testing stele-bridge. Python standard library only.

This is a test fixture, not a general broker. It exists because no Mosquitto is installed
on the development host. It implements what the bridge uses: CONNECT, PUBLISH at QoS 0 and 1
with retained messages, SUBSCRIBE with the + and # wildcards, PINGREQ and DISCONNECT. QoS 2,
wills, sessions and authentication are not implemented.

It can be used in two ways:
  * as a module (tests/conformance/brg_target.py): Broker.log holds every packet the broker
    received or sent, Broker.retained holds the retained messages, hold_acks withholds PUBACKs,
    inject() delivers a message to the subscribers, stop() closes everything like a broker restart;
  * from the command line: minibroker.py [-p PORT] prints each packet to stdout; a line
    'pub TOPIC PAYLOAD' on stdin delivers a message to the subscribers.
"""
import socket
import struct
import sys
import threading
import time


def enc_len(n):
    out = bytearray()
    while True:
        b = n % 128
        n //= 128
        if n:
            b |= 0x80
        out.append(b)
        if not n:
            return bytes(out)


def enc_str(s):
    if isinstance(s, str):
        s = s.encode()
    return struct.pack(">H", len(s)) + s


def topic_matches(filt, topic):
    f = filt.split("/")
    t = topic.split("/")
    for i, part in enumerate(f):
        if part == "#":
            return True
        if i >= len(t):
            return False
        if part != "+" and part != t[i]:
            return False
    return len(f) == len(t)


class Client:
    def __init__(self, broker, sock, addr):
        self.broker = broker
        self.sock = sock
        self.addr = addr
        self.client_id = ""
        self.subs = []              # (filter, qos)
        self.next_pid = 1
        self.wlock = threading.Lock()
        self.alive = True

    def send(self, first, body=b""):
        data = bytes([first]) + enc_len(len(body)) + body
        with self.wlock:
            try:
                self.sock.sendall(data)
            except OSError:
                self.alive = False

    def recv_exact(self, n):
        buf = b""
        while len(buf) < n:
            chunk = self.sock.recv(n - len(buf))
            if not chunk:
                raise EOFError
            buf += chunk
        return buf

    def read_packet(self):
        first = self.recv_exact(1)[0]
        mult, n = 1, 0
        while True:
            b = self.recv_exact(1)[0]
            n += (b & 0x7F) * mult
            if not b & 0x80:
                break
            mult *= 128
        return first, self.recv_exact(n) if n else b""

    def deliver(self, topic, payload, qos, retain):
        pid = 0
        first = 0x30 | (qos << 1) | (1 if retain else 0)
        body = enc_str(topic)
        if qos:
            pid = self.next_pid
            self.next_pid = self.next_pid % 65535 + 1
            body += struct.pack(">H", pid)
        self.broker.record("out", "PUBLISH", client=self.client_id, topic=topic, payload=payload,
                           qos=qos, retain=retain, pid=pid)
        self.send(first, body + payload)
        return pid

    def run(self):
        b = self.broker
        try:
            while self.alive:
                first, body = self.read_packet()
                ptype = first >> 4
                if ptype == 1:
                    self.on_connect(body)
                elif ptype == 3:
                    self.on_publish(first, body)
                elif ptype == 4:
                    pid = struct.unpack(">H", body[:2])[0]
                    b.record("in", "PUBACK", client=self.client_id, pid=pid)
                elif ptype == 8:
                    self.on_subscribe(body)
                elif ptype == 12:
                    b.record("in", "PINGREQ", client=self.client_id)
                    if not b.silent:
                        self.send(0xD0)
                        b.record("out", "PINGRESP", client=self.client_id)
                elif ptype == 14:
                    b.record("in", "DISCONNECT", client=self.client_id)
                    break
                else:
                    b.record("in", "UNKNOWN", client=self.client_id, first=first)
        except (EOFError, OSError):
            pass
        finally:
            self.alive = False
            try:
                self.sock.close()
            except OSError:
                pass
            b.drop(self)

    def on_connect(self, body):
        name_len = struct.unpack(">H", body[:2])[0]
        name = body[2:2 + name_len]
        level, flags, keepalive = struct.unpack(">BBH", body[2 + name_len:6 + name_len])
        pos = 6 + name_len
        cl = struct.unpack(">H", body[pos:pos + 2])[0]
        self.client_id = body[pos + 2:pos + 2 + cl].decode("utf-8", "replace")
        self.broker.record("in", "CONNECT", client=self.client_id, proto=name.decode(), level=level,
                           flags=flags, keepalive=keepalive)
        rc = 0 if name == b"MQTT" and level == 4 else 1
        self.send(0x20, bytes([0, rc]))
        self.broker.record("out", "CONNACK", client=self.client_id, rc=rc)

    def on_publish(self, first, body):
        qos = (first >> 1) & 3
        retain = bool(first & 1)
        tl = struct.unpack(">H", body[:2])[0]
        topic = body[2:2 + tl].decode("utf-8", "replace")
        pos = 2 + tl
        pid = 0
        if qos:
            pid = struct.unpack(">H", body[pos:pos + 2])[0]
            pos += 2
        payload = body[pos:]
        b = self.broker
        b.record("in", "PUBLISH", client=self.client_id, topic=topic, payload=payload, qos=qos,
                 retain=retain, pid=pid, dup=bool(first & 8))
        if retain:
            with b.lock:
                if payload:
                    b.retained[topic] = payload
                else:
                    b.retained.pop(topic, None)
        if qos == 1:
            if b.hold_acks:
                with b.lock:
                    b.held.append((self, pid))
            else:
                self.send(0x40, struct.pack(">H", pid))
                b.record("out", "PUBACK", client=self.client_id, pid=pid)
        b.forward(self, topic, payload, qos)

    def on_subscribe(self, body):
        pid = struct.unpack(">H", body[:2])[0]
        pos = 2
        granted = []
        filters = []
        while pos < len(body):
            fl = struct.unpack(">H", body[pos:pos + 2])[0]
            filt = body[pos + 2:pos + 2 + fl].decode("utf-8", "replace")
            q = body[pos + 2 + fl] & 3
            pos += 3 + fl
            g = min(q, 1)
            granted.append(g)
            filters.append((filt, g))
            self.broker.record("in", "SUBSCRIBE", client=self.client_id, topic=filt, qos=q, pid=pid)
        self.subs.extend(filters)
        self.send(0x90, struct.pack(">H", pid) + bytes(granted))
        self.broker.record("out", "SUBACK", client=self.client_id, pid=pid, granted=granted)
        with self.broker.lock:
            ret = sorted(self.broker.retained.items())
        for topic, payload in ret:
            for filt, g in filters:
                if topic_matches(filt, topic):
                    self.deliver(topic, payload, min(g, 1), True)
                    break


class Broker:
    def __init__(self, port, host="0.0.0.0", echo=False):
        self.port = port
        self.host = host
        self.echo = echo
        self.lock = threading.Lock()
        self.log = []               # dicts, in order
        self.retained = {}
        self.clients = []
        self.held = []
        self.hold_acks = False      # do not answer QoS 1 PUBLISH with PUBACK
        self.silent = False         # do not answer PINGREQ
        self.t0 = time.monotonic()
        self.listener = None
        self.running = False

    def record(self, direction, ptype, **kw):
        e = {"t": time.monotonic() - self.t0, "dir": direction, "type": ptype}
        e.update(kw)
        with self.lock:
            self.log.append(e)
        if self.echo:
            show = dict(e)
            if isinstance(show.get("payload"), bytes):
                show["payload"] = show["payload"][:60]
            print("%.3f %s" % (e["t"], show), flush=True)

    def start(self):
        s = socket.socket()
        s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        s.bind((self.host, self.port))
        s.listen(8)
        self.listener = s
        self.running = True
        threading.Thread(target=self._accept, daemon=True).start()
        return self

    def _accept(self):
        while self.running:
            try:
                sock, addr = self.listener.accept()
            except OSError:
                return
            c = Client(self, sock, addr)
            with self.lock:
                self.clients.append(c)
            threading.Thread(target=c.run, daemon=True).start()

    def drop(self, c):
        with self.lock:
            if c in self.clients:
                self.clients.remove(c)

    def stop(self):
        """Close the listener and every connection, like a broker that went away."""
        self.running = False
        if self.listener:
            try:
                self.listener.shutdown(socket.SHUT_RDWR)    # wakes the blocked accept()
            except OSError:
                pass
            try:
                self.listener.close()
            except OSError:
                pass
        with self.lock:
            cl = list(self.clients)
        for c in cl:
            c.alive = False
            try:
                c.sock.shutdown(socket.SHUT_RDWR)
            except OSError:
                pass
            try:
                c.sock.close()
            except OSError:
                pass

    def release_acks(self):
        with self.lock:
            held, self.held = self.held, []
        self.hold_acks = False
        for c, pid in held:
            c.send(0x40, struct.pack(">H", pid))
            self.record("out", "PUBACK", client=c.client_id, pid=pid)

    def forward(self, origin, topic, payload, qos):
        with self.lock:
            cl = list(self.clients)
        for c in cl:
            if c is origin:
                continue
            for filt, g in c.subs:
                if topic_matches(filt, topic):
                    c.deliver(topic, payload, min(g, qos), False)
                    break

    def inject(self, topic, payload, qos=1):
        """Deliver a message to every matching subscriber, as if another client had published it."""
        if isinstance(payload, str):
            payload = payload.encode()
        n = 0
        with self.lock:
            cl = list(self.clients)
        for c in cl:
            for filt, g in c.subs:
                if topic_matches(filt, topic):
                    c.deliver(topic, payload, min(g, qos), False)
                    n += 1
                    break
        return n

    def publishes(self, direction="in", topic=None, since=0):
        with self.lock:
            return [e for e in self.log[since:] if e["type"] == "PUBLISH" and e["dir"] == direction
                    and (topic is None or e["topic"] == topic)]

    def mark(self):
        with self.lock:
            return len(self.log)


if __name__ == "__main__":
    port = 1883
    if len(sys.argv) > 2 and sys.argv[1] == "-p":
        port = int(sys.argv[2])
    br = Broker(port, echo=True).start()
    print("minibroker listening on port %d; stdin lines 'pub TOPIC PAYLOAD' inject a message" % port,
          flush=True)
    try:
        for line in sys.stdin:
            parts = line.rstrip("\n").split(" ", 2)
            if len(parts) == 3 and parts[0] == "pub":
                print("inject to %d subscriber(s)" % br.inject(parts[1], parts[2]), flush=True)
        time.sleep(1)       # end of stdin: stop
        br.stop()
    except KeyboardInterrupt:
        br.stop()
