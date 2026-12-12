/* SPDX-License-Identifier: Apache-2.0 */
// Client-side data source for the Stele Inspector on GitHub Pages.
// The Inspector's own scripts are served unchanged. They ask a server for
// /api/status and /api/events; this file answers both from a recording
// (.stelerec) that was captured on a QNX 8.0 guest. Nothing leaves the browser.
(function () {
  'use strict';
  var REC_URL = 'guest-session.stelerec';
  var LABEL = 'guest recording';
  var GAP_S = 6;            // pause between two rounds of the recording
  var CAPACITY = 50000;
  var realFetch = window.fetch.bind(window);
  var realES = window.EventSource;

  var header = null, rawText = '', events = [];
  var sent = [];            // records already delivered, index = ri - 1
  var listeners = [];
  var lastSentAt = null, wallStart = 0, round = 0, cursor = 0, span = 0, seqSpan = {};
  var timer = null, stopped = false;

  var ready = realFetch(REC_URL, { cache: 'no-store' }).then(function (r) {
    if (!r.ok) throw new Error('recording not found (' + r.status + ')');
    return r.text();
  }).then(function (text) {
    rawText = text;
    var lines = text.split('\n').filter(function (l) { return l.trim(); }).map(function (l) { return JSON.parse(l); });
    header = lines[0];
    events = lines.slice(1);
    span = events.length ? events[events.length - 1].dt : 0;
    events.forEach(function (e) { var s = e.src || header.label; seqSpan[s] = (seqSpan[s] || 0) + 1; });
    wallStart = performance.now();
    schedule();
  });

  function wallT() { return Date.now() / 1000; }

  // Event time is moved to the browser clock so that ages on the Board read as live.
  function build(ev, rd, idx, tNow) {
    var src = ev.src || header.label;
    var out = { v: 1, src: src, seq: 0, t: 0, k: ev.k };
    Object.keys(ev).forEach(function (k) { if (k !== 'dt' && k !== 'src' && k !== 'k') out[k] = ev[k]; });
    var n = 0;
    for (var i = 0; i <= idx; i++) if ((events[i].src || header.label) === src) n++;
    out.seq = n + rd * seqSpan[src];
    out.t = Math.round(tNow * 1000) / 1000;
    out.rt = out.t;
    out.ri = sent.length + 1;
    return out;
  }

  function emit(rec) {
    sent.push(rec);
    lastSentAt = wallT();
    for (var i = 0; i < listeners.length; i++) listeners[i](rec);
  }

  function schedule() {
    if (stopped) return;
    clearTimeout(timer);
    var base = (span + GAP_S) * round;
    var ev = events[cursor];
    var due = wallStart + (base + ev.dt) * 1000;
    timer = setTimeout(tick, Math.max(0, due - performance.now()));
  }

  function tick() {
    var nowP = performance.now();
    var base = (span + GAP_S) * round;
    var n = 0;
    while (cursor < events.length && wallStart + (base + events[cursor].dt) * 1000 <= nowP && n < 500) {
      emit(build(events[cursor], round, cursor, wallT()));
      cursor++; n++;
    }
    if (cursor >= events.length) { cursor = 0; round++; }
    schedule();
  }

  function status() {
    var now = wallT();
    return {
      received: sent.length, malformed: 0,
      last_event_age: lastSentAt === null ? null : Math.round((now - lastSentAt) * 1000) / 1000,
      lost: {}, lost_total: 0,
      buffer: { size: sent.length, capacity: CAPACITY, first: sent.length ? 1 : 0, last: sent.length },
      now: Math.round(now * 1000) / 1000, label: LABEL, udp: null, http: null,
      receiving: lastSentAt !== null && now - lastSentAt < 5, source: 'replay',
      replay: { file: REC_URL, played: sent.length, total: events.length, done: false }
    };
  }

  function json(code, obj) {
    return new Response(JSON.stringify(obj), { status: code, headers: { 'Content-Type': 'application/json' } });
  }

  window.fetch = function (input, init) {
    var url = new URL(typeof input === 'string' ? input : input.url, location.href);
    var p = url.pathname;
    if (p === '/api/status') return ready.then(function () { return json(200, status()); });
    if (p === '/api/settings') return Promise.resolve(json(403, { error: 'This page replays a recording, so there is no server to change.' }));
    return realFetch(input, init);
  };

  function FakeES(url) {
    var self = this;
    var since = parseInt(new URL(url, location.href).searchParams.get('since') || '0', 10) || 0;
    this.readyState = 0;
    this.onopen = this.onmessage = this.onerror = null;
    function deliver(rec) { if (self.onmessage && self.readyState !== 2) self.onmessage({ data: JSON.stringify(rec), lastEventId: String(rec.ri) }); }
    this._l = deliver;
    ready.then(function () {
      if (self.readyState === 2) return;
      self.readyState = 1;
      if (self.onopen) self.onopen({});
      for (var i = since; i < sent.length; i++) deliver(sent[i]);
      listeners.push(deliver);
    }, function () { if (self.onerror) self.onerror({}); });
  }
  FakeES.prototype.close = function () {
    this.readyState = 2;
    var i = listeners.indexOf(this._l);
    if (i >= 0) listeners.splice(i, 1);
  };
  window.EventSource = function (url, opts) {
    if (new URL(url, location.href).pathname === '/api/events') return new FakeES(url);
    return new realES(url, opts);
  };

  // The Export buttons point at /api/export; hand out the recording instead.
  document.addEventListener('click', function (e) {
    var a = e.target.closest && e.target.closest('a[href^="/api/export"]');
    if (!a) return;
    e.preventDefault();
    var blob = new Blob([rawText], { type: 'application/x-ndjson' });
    var l = document.createElement('a');
    l.href = URL.createObjectURL(blob);
    l.download = 'stele-guest-session.stelerec';
    document.body.appendChild(l); l.click(); l.remove();
    setTimeout(function () { URL.revokeObjectURL(l.href); }, 1000);
  }, true);

  // A strip that says what this is, so nobody takes it for a live target.
  function strip() {
    var wrap = document.getElementById('banners');
    if (!wrap) return;
    var d = document.createElement('div');
    d.className = 'banner banner-sim try-strip';
    d.innerHTML = '<span class="banner-icon" aria-hidden="true"><svg viewBox="0 0 24 24" width="16" height="16" fill="none" stroke="currentColor" stroke-width="2"><circle cx="12" cy="12" r="9"/><path d="M12 11v5M12 8h.01"/></svg></span>' +
      '<span><strong>Recorded session, replayed in your browser.</strong> ' +
      '223 events captured from <code>steled</code> on a QNX 8.0 guest (QEMU x86_64, software emulation) on 2026-12-12, with a <code>kill -9</code> and recovery in the middle. ' +
      '<span class="try-more">The recording repeats; no server is involved and nothing is sent anywhere.</span></span>' +
      '<span class="try-actions"><button class="btn btn-secondary btn-sm" type="button" id="try-restart">Restart</button> ' +
      '<a class="btn btn-ghost btn-sm" href="../">Back to site</a></span>';
    wrap.appendChild(d);
    document.body.classList.add('has-banner');
    document.getElementById('try-restart').addEventListener('click', function () { location.reload(); });
  }
  if (document.readyState === 'loading') document.addEventListener('DOMContentLoaded', strip); else strip();
})();
