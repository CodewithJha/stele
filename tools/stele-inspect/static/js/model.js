/* SPDX-License-Identifier: Apache-2.0 */
// Browser data model of the inspector (docs/INSPECTOR-UI.md section 5).
// Pure logic: no DOM. The server keeps only raw events; everything else is
// rebuilt here from the event stream, so the same code also drives the
// Replay screen.

export const WRITE_WINDOW_S = 10;
export const HISTORY_MAX = 60;
export const EVENT_LOG_MAX = 200;
export const DELETED_LINGER_MS = 2000;

export function dirname(p) {
  const i = p.lastIndexOf('/');
  return i <= 0 ? '/' : p.slice(0, i);
}
export function basename(p) {
  return p.slice(p.lastIndexOf('/') + 1);
}

function cmpPath(a, b) {
  const da = dirname(a), db = dirname(b);
  if (da !== db) return da < db ? -1 : 1;
  const na = basename(a), nb = basename(b);
  return na < nb ? -1 : na > nb ? 1 : 0;
}

export class Model {
  constructor() {
    this.reset();
  }

  reset() {
    this.sources = new Map();
    this.objects = new Map();
    this.dirs = new Set();
    this.ocbs = new Map();          // key (src#ocb) -> ocb
    this.ocbByPath = new Map();     // path -> Set of ocb
    this.journal = new Map();       // src -> journal state
    this.bridges = new Map();       // src|link -> last br event
    this.maps = new Map();          // topic map entries
    this.limits = new Map();        // key -> {count, path, pid, err, t}
    this.objEvents = new Map();     // path -> last events touching it
    this.wakes = [];                // target times, one per woken descriptor
    this.touched = new Set();       // object paths changed since last take()
    this.ocbTouched = false;
    this.bad = 0;
    this.count = 0;
    this.lastT = 0;
    this.lastArrival = performance.now();
    this.fixedNow = null;
    this.pulse = 0;
    this._sorted = null;
  }

  /** Target time "now": the newest event time plus the host time elapsed
   * since it arrived, so ages keep running while the stream is quiet. The
   * Replay screen pins it to the playhead. */
  now() {
    if (this.fixedNow != null) return this.fixedNow;
    return this.lastT + (performance.now() - this.lastArrival) / 1000;
  }

  take() {
    const t = this.touched;
    this.touched = new Set();
    return t;
  }

  source(name) {
    let s = this.sources.get(name);
    if (!s) {
      s = { src: name, pid: null, mount: null, sync: null, dir: null, boot: null, limits: null,
            mode: null, ver: null, lost: 0, lastSeq: 0, skew: null, lastT: 0, gaps: [] };
      this.sources.set(name, s);
    }
    return s;
  }

  isSim() {
    for (const s of this.sources.values()) if (s.mode === 'sim') return true;
    return false;
  }

  ensureObject(path, src, t) {
    let o = this.objects.get(path);
    if (!o) {
      o = { path, src, attrs: new Map(), q: '', np: false, ver: null, lastChange: null, created: t,
            deletedAt: null, deletedHost: null, truncatedAt: null, partial: false, awaiting: false,
            writes: [], nwrites: 0, errors: 0, _keep: null };
      this.objects.set(path, o);
      this._sorted = null;
      this.addDirs(dirname(path));
    }
    return o;
  }

  addDirs(p) {
    while (p && p !== '/' && !this.dirs.has(p)) {
      this.dirs.add(p);
      p = dirname(p);
    }
  }

  setAttr(o, name, enc, value, qual, t, vt, vl) {
    let a = o.attrs.get(name);
    const isNew = !a;
    if (isNew) {
      a = { name, enc, value, qual, last: t, history: [], writes: 0, cut: 0, vl: null };
      o.attrs.set(name, a);
    }
    const changed = isNew || a.value !== value || a.enc !== enc || a.vl !== (vl || null);
    a.enc = enc;
    a.qual = qual;
    a.value = value;
    a.cut = vt || 0;
    a.vl = vl || null;
    a.writes++;
    if (changed) {
      a.last = t;
      a.history.push({ t, v: value, vl: a.vl });
      if (a.history.length > HISTORY_MAX) a.history.shift();
    }
    return changed;
  }

  logEvent(path, ev) {
    let l = this.objEvents.get(path);
    if (!l) this.objEvents.set(path, l = []);
    l.push(ev);
    if (l.length > EVENT_LOG_MAX) l.shift();
  }

  /** Applies one event record (with ri, rt from the server). */
  apply(ev) {
    this.count++;
    const t = typeof ev.t === 'number' ? ev.t : null;
    if (t != null && t >= this.lastT) {
      this.lastT = t;
      this.lastArrival = performance.now();
    }
    const k = ev.k;
    if (k === 'bad') { this.bad++; return; }
    const srcName = ev.src || '?';
    const src = this.source(srcName);
    if (k === 'gap') {
      src.lost += ev.to - ev.from + 1;
      src.gaps.push(ev);
      return;
    }
    if (typeof ev.seq === 'number') src.lastSeq = ev.seq;
    if (t != null) src.lastT = t;
    if (typeof ev.rt === 'number' && t != null) src.skew = ev.rt - t;
    const fn = this['on_' + k];
    if (fn) fn.call(this, ev, src, t);
    if (ev.p && (k === 'w' || k === 'cr' || k === 'rm' || k === 'tr' || k === 'open' || k === 'wk' ||
                 k === 'pg' || k === 'lim')) this.logEvent(ev.p, ev);
  }

  on_hello(ev, src, t) {
    const prev = src.pid;
    src.pid = ev.pid; src.mount = ev.mount; src.sync = ev.sync; src.dir = ev.dir;
    src.boot = ev.boot; src.limits = ev.limits; src.ver = ev.ver;
    src.mode = typeof ev.mode === 'string' ? ev.mode : null;
    if (prev != null && prev !== ev.pid) {
      // a new process: descriptors cannot survive, objects wait for their obj resync
      for (const o of [...this.ocbs.values()]) if (o.src === src.src) this.dropOcb(o);
      for (const o of this.objects.values()) if (o.src === src.src) { o.awaiting = true; this.touched.add(o.path); }
      this.ocbTouched = true;
    }
  }

  on_obj(ev, src, t) {
    const o = this.ensureObject(ev.p, src.src, t);
    o.deletedAt = null; o.deletedHost = null;
    if (!ev.part || ev.part === 1) o._keep = new Set();
    const keep = o._keep || (o._keep = new Set());
    const vt = ev.vt, vl = ev.vl;
    (ev.a || []).forEach((e, i) => {
      keep.add(e[0]);
      this.setAttr(o, e[0], e[1], e[2], e[3], t, vt && vt[i], vl && vl[i]);
    });
    if (!ev.parts || ev.part === ev.parts) {
      for (const name of [...o.attrs.keys()]) if (!keep.has(name)) o.attrs.delete(name);
      o._keep = null;
    }
    o.ver = ev.ver; o.q = ev.q || ''; o.np = !!ev.np;
    o.partial = false; o.awaiting = false;
    if (o.lastChange == null) o.lastChange = t;
    this.touched.add(o.path);
  }

  on_w(ev, src, t) {
    const existed = this.objects.has(ev.p);
    const o = this.ensureObject(ev.p, src.src, t);
    if (!existed) o.partial = true;
    o.deletedAt = null; o.deletedHost = null;
    const vt = ev.vt, vl = ev.vl;
    (ev.a || []).forEach((e, i) => this.setAttr(o, e[0], e[1], e[2], e[3], t, vt && vt[i], vl && vl[i]));
    for (const name of ev.d || []) o.attrs.delete(name);
    if (typeof ev.np === 'boolean') o.np = ev.np;
    o.lastChange = t;
    o.nwrites++;
    o.writes.push(t);
    if (o.writes.length > 4000) o.writes.splice(0, o.writes.length - 2000);
    this.touched.add(o.path);
  }

  on_cr(ev, src, t) {
    if (ev.type === 'dir') { this.dirs.add(ev.p); this.addDirs(dirname(ev.p)); return; }
    const o = this.ensureObject(ev.p, src.src, t);
    o.deletedAt = null; o.deletedHost = null;
    if (o.lastChange == null) o.lastChange = t;
    this.touched.add(o.path);
  }

  on_rm(ev, src, t) {
    if (ev.type === 'dir') { this.dirs.delete(ev.p); return; }
    const o = this.objects.get(ev.p);
    if (!o) return;
    o.deletedAt = t;
    o.deletedHost = performance.now();
    this.touched.add(o.path);
  }

  on_tr(ev, src, t) {
    const o = this.ensureObject(ev.p, src.src, t);
    o.attrs.clear();
    o.truncatedAt = performance.now();
    o.lastChange = t;
    this.touched.add(o.path);
  }

  /** Removes objects whose "Deleted" state has lasted long enough. */
  sweep(hostNow = performance.now()) {
    const gone = [];
    for (const o of this.objects.values()) {
      if (o.deletedHost != null && hostNow - o.deletedHost >= DELETED_LINGER_MS) gone.push(o.path);
    }
    for (const p of gone) this.objects.delete(p);
    if (gone.length) this._sorted = null;
    return gone;
  }

  indexOcb(o) {
    let s = this.ocbByPath.get(o.path);
    if (!s) this.ocbByPath.set(o.path, s = new Set());
    s.add(o);
  }

  dropOcb(o) {
    this.ocbs.delete(o.key);
    const s = this.ocbByPath.get(o.path);
    if (s) { s.delete(o); if (!s.size) this.ocbByPath.delete(o.path); }
    this.ocbTouched = true;
    this.touched.add(o.path);
  }

  on_open(ev, src, t) {
    const key = src.src + '#' + ev.ocb;
    const old = this.ocbs.get(key);
    if (old) this.dropOcb(old);
    const o = { key, src: src.src, ocb: ev.ocb, pid: ev.pid, tid: ev.tid, prio: ev.prio, path: ev.p,
                kind: ev.kind, mode: ev.mode, opts: ev.opts || [], filter: ev.f, limit: ev.bl,
                grp: ev.grp, backlog: 0, state: 'idle', wakes: [], openedT: t, lastSeen: t,
                missed: 0, unknown: false, stub: false, pulse: 0, purged: 0 };
    this.ocbs.set(key, o);
    this.indexOcb(o);
    this.ocbTouched = true;
    this.touched.add(ev.p);
  }

  on_close(ev, src) {
    const o = this.ocbs.get(src.src + '#' + ev.ocb);
    if (o) this.dropOcb(o);
  }

  on_wt(ev, src, t) {
    const o = this.ocbs.get(src.src + '#' + ev.ocb);
    if (!o) return;
    o.state = 'waiting'; o.waitingSince = t; o.unknown = false; o.missed = 0; o.lastSeen = t;
    this.ocbTouched = true;
    this.touched.add(o.path);
  }

  on_wk(ev, src, t) {
    for (const id of ev.ocbs || []) {
      const o = this.ocbs.get(src.src + '#' + id);
      this.wakes.push(t);
      if (!o) continue;
      o.state = 'idle'; o.wakes.push(t); o.pulse = ++this.pulse; o.lastSeen = t;
      if (o.wakes.length > 600) o.wakes.splice(0, o.wakes.length - 300);
      this.touched.add(o.path);
    }
    if (this.wakes.length > 20000) this.wakes.splice(0, 10000);
    this.ocbTouched = true;
    if (ev.p) this.touched.add(ev.p);
  }

  on_pg(ev, src, t) {
    const o = this.ocbs.get(src.src + '#' + ev.ocb);
    if (!o) return;
    o.state = 'purged'; o.purged += ev.dropped || 0; o.lastSeen = t;
    this.ocbTouched = true;
    this.touched.add(o.path);
  }

  on_sync(ev, src, t) {
    if (!ev.part || ev.part === 1) src._seen = new Set();
    const seen = src._seen || (src._seen = new Set());
    for (const e of ev.ocbs || []) {
      const key = src.src + '#' + e[0];
      seen.add(key);
      let o = this.ocbs.get(key);
      if (!o) {
        // reported but never seen opening: the open datagram was lost
        o = { key, src: src.src, ocb: e[0], pid: null, tid: null, prio: null, path: null, kind: null,
              mode: null, opts: [], filter: null, limit: null, grp: null, backlog: 0, state: 'idle',
              wakes: [], openedT: t, lastSeen: t, missed: 0, unknown: false, stub: true, pulse: 0, purged: 0 };
        this.ocbs.set(key, o);
      }
      o.state = e[1]; o.backlog = e[2]; o.lastSeen = t; o.missed = 0; o.unknown = false;
      if (o.path) this.touched.add(o.path);
    }
    if (!ev.parts || ev.part === ev.parts) {
      for (const o of this.ocbs.values()) {
        if (o.src !== src.src || seen.has(o.key) || t - o.openedT <= 1) continue;
        if (++o.missed >= 3) o.unknown = true;
      }
      src._seen = null;
    }
    this.ocbTouched = true;
  }

  on_lim(ev, src, t) {
    let l = this.limits.get(ev.key);
    if (!l) this.limits.set(ev.key, l = { key: ev.key, count: 0 });
    l.count++; l.path = ev.p; l.pid = ev.pid; l.err = ev.err; l.t = t;
  }

  journalOf(src) {
    let j = this.journal.get(src.src);
    if (!j) {
      this.journal.set(src.src, j = { src: src.src, j: null, cp: null, rc: null, rcs: [], fsyncs: [],
                                      nj: 0, compactions: 0, error: null, errors: [] });
    }
    return j;
  }
  on_j(ev, src, t) {
    const j = this.journalOf(src);
    j.j = ev; j.nj++; j.fsyncs.push(t);
    if (j.fsyncs.length > 2000) j.fsyncs.splice(0, 1000);
  }
  on_cp(ev, src) {
    const j = this.journalOf(src);
    j.cp = ev; j.compactions++;
  }
  on_rc(ev, src) {
    const j = this.journalOf(src);
    j.rc = ev; j.rcs.push(ev);
    if (j.rcs.length > 50) j.rcs.shift();
  }
  on_journal_error(ev, src) {
    const j = this.journalOf(src);
    j.error = ev; j.errors.push(ev);
  }

  on_br(ev, src, t) {
    this.bridges.set(src.src + '|' + ev.link, Object.assign({ t }, ev));
  }
  on_map(ev, src, t) {
    this.maps.set([src.src, ev.p, ev.attr, ev.topic].join('|'), Object.assign({ t }, ev));
  }

  // ---- views ---------------------------------------------------------------

  sortedObjects() {
    if (!this._sorted) this._sorted = [...this.objects.keys()].sort(cmpPath);
    return this._sorted.map((p) => this.objects.get(p));
  }

  /** Subscriber counts of a tile: descriptors on the object plus ".all"
   * descriptors on its directory. */
  counts(path) {
    let subs = 0, waiting = 0;
    const add = (set, kindAll) => {
      if (!set) return;
      for (const o of set) {
        if (kindAll && o.kind !== 'all') continue;
        subs++;
        if (o.state === 'waiting' && !o.unknown) waiting++;
      }
    };
    add(this.ocbByPath.get(path), false);
    add(this.ocbByPath.get(dirname(path)), true);
    return { subs, waiting };
  }

  ocbsOf(path) {
    const out = [];
    for (const o of this.ocbByPath.get(path) || []) out.push(o);
    for (const o of this.ocbByPath.get(dirname(path)) || []) if (o.kind === 'all') out.push(o);
    return out;
  }

  /** Writes per second over the last 10 target seconds. */
  wps(o) {
    const now = this.now();
    const from = now - WRITE_WINDOW_S;
    let n = 0;
    for (let i = o.writes.length - 1; i >= 0 && o.writes[i] >= from; i--) n++;
    return n / WRITE_WINDOW_S;
  }

  directories() {
    const set = new Set();
    for (const o of this.objects.values()) set.add(dirname(o.path));
    return [...set].sort();
  }

  ocbList() {
    return [...this.ocbs.values()];
  }
}

/** The object as "cat" prints it: object line, then the attributes in
 * insertion order. */
export function ppsText(o, redactFn) {
  const q = o.q || (o.np ? 'n' : '');
  const lines = ['' + (q ? '[' + q + ']' : '') + '@' + basename(o.path)];
  for (const a of o.attrs.values()) {
    const v = redactFn ? redactFn(a) : a.value;
    lines.push((a.qual ? '[' + a.qual + ']' : '') + a.name + ':' + a.enc + ':' + v);
  }
  return lines.join('\n');
}
