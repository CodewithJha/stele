/* SPDX-License-Identifier: Apache-2.0 */
// Stream screen: the event list from the ring buffer, newest first, with kind
// chips, search, gap rows and a timeline (docs/DESIGN.md 5.3, INSPECTOR-UI 6).
import { app, reduceMotion } from './state.js';
import { h, clear, icon, fmtInt, fmtClock, copyText, toast } from './dom.js';
import { matchEvent } from './query.js';
import { CATS, alwaysVisible, summaryText, summaryNodes, eventMeta } from './evfmt.js';

const ROW_H = 32;
const OVERSCAN = 6;
const TRACK_S = 30;

export class StreamScreen {
  mount(root) {
    this.root = root;
    this.list = [];
    this.key = '';
    this.processed = 0;
    this.rowCache = new Map();
    this.counts = {};
    this.lastDraw = 0;
    this.programmatic = false;
    this.countEl = h('span', { class: 'screen-count num' });
    this.followBtn = h('button', { class: 'btn btn-secondary btn-sm', type: 'button', 'aria-pressed': 'true',
      onclick: () => this.setFollow(!app.streamFilter.follow) });
    this.pauseBtn = h('button', { class: 'btn btn-secondary btn-sm', type: 'button', 'aria-pressed': 'false',
      onclick: () => app.nav.setPaused(!app.paused) });
    this.exportBtn = h('a', { class: 'btn btn-ghost btn-sm', href: app.prefs.redact ? '/api/export?redact=1' : '/api/export', download: '' }, icon('download', 14), 'Export');
    this.chipsEl = h('div', { class: 'chips', role: 'group', 'aria-label': 'Event kinds' });
    this.canvas = h('canvas', { class: 'track-canvas', 'aria-hidden': 'true' });
    this.brush = h('div', { class: 'track-brush', hidden: true });
    this.track = h('div', { class: 'track', tabindex: '0', role: 'group',
      'aria-label': 'Timeline of the last 30 seconds. Drag to select a time window, click a tick to jump to the event.' },
    this.canvas, this.brush);
    this.labels = h('div', { class: 'track-labels num' }, h('span'), h('span'), h('span'));
    this.rowsEl = h('div', { class: 'srows', role: 'list' });
    this.listEl = h('div', { class: 'slist' }, this.rowsEl);
    this.emptyEl = h('div', { class: 'empty-panel', hidden: true });
    root.append(
      h('div', { class: 'screen-head' }, h('h1', { class: 'screen-title' }, 'Stream'), this.countEl,
        h('div', { class: 'head-actions' }, this.followBtn, this.pauseBtn, this.exportBtn)),
      this.chipsEl, this.track, this.labels, this.emptyEl, this.listEl);
    this.onScroll = () => {
      if (!this.programmatic && app.streamFilter.follow && window.scrollY > this.listTop() + 24) this.setFollow(false);
      this.renderRows();
    };
    this.onResize = () => { this.draw(true); this.renderRows(); };
    window.addEventListener('scroll', this.onScroll, { passive: true });
    window.addEventListener('resize', this.onResize);
    this.setupTrack();
    this.renderChips();
    this.rebuild();
    this.syncButtons();
  }

  unmount() {
    window.removeEventListener('scroll', this.onScroll);
    window.removeEventListener('resize', this.onResize);
  }

  listTop() {
    return this.listEl.getBoundingClientRect().top + window.scrollY;
  }

  // ---- filtering -----------------------------------------------------------------

  filterKey() {
    const f = app.streamFilter;
    return [f.cat, f.only, f.win && f.win.from + '-' + f.win.to, app.query, app.prefs.redact].join('|');
  }

  passes(rec, now) {
    const f = app.streamFilter;
    if (f.win && (typeof rec.t !== 'number' || rec.t < f.win.from || rec.t > f.win.to)) return false;
    if (alwaysVisible(rec)) return true;
    if (f.cat !== 'all' && !(rec._c && rec._c.includes(f.cat))) return false;
    if (f.only && rec.k !== f.only) return false;
    if (!app.parsed.empty && !matchEvent(app.parsed, rec, now, () => summaryText(rec, app.prefs.redact))) return false;
    return true;
  }

  rebuild() {
    const now = app.model.now();
    this.key = this.filterKey();
    this.list = app.events.filter((r) => this.passes(r, now));
    this.processed = app.events.length ? app.events[app.events.length - 1].ri : 0;
    this.recount();
    this.rowCache.clear();
    clear(this.rowsEl);
    this.refresh();
  }

  recount() {
    const c = { all: app.events.length };
    for (const r of app.events) for (const id of r._c || []) c[id] = (c[id] || 0) + 1;
    this.counts = c;
    this.updateChipCounts();
  }

  // ---- header pieces -------------------------------------------------------------

  renderChips() {
    clear(this.chipsEl);
    const f = app.streamFilter;
    for (const c of CATS) {
      const on = f.cat === c.id && !f.only;
      const b = h('button', { class: 'chip' + (on ? ' selected' : ''), type: 'button', 'data-chip': c.id,
        'aria-pressed': String(on), onclick: () => { f.cat = c.id; f.only = null; this.renderChips(); this.rebuild(); } },
      c.label, h('span', { class: 'chip-count num' }));
      this.chipsEl.append(b);
    }
    if (f.only) {
      this.chipsEl.append(h('button', { class: 'chip selected', type: 'button', 'data-chip': 'only', 'aria-pressed': 'true',
        onclick: () => { f.only = null; this.renderChips(); this.rebuild(); } }, 'only ' + f.only + ' ', icon('x', 12)));
    }
    if (f.win) {
      this.chipsEl.append(h('button', { class: 'chip selected', type: 'button', 'data-chip': 'window', 'aria-pressed': 'true',
        onclick: () => { f.win = null; this.renderChips(); this.rebuild(); } },
      'window ' + fmtClock(f.win.from, false) + '\u2013' + fmtClock(f.win.to, false) + ' ', icon('x', 12)));
    }
    this.updateChipCounts();
  }

  updateChipCounts() {
    for (const b of this.chipsEl.querySelectorAll('.chip[data-chip]')) {
      const id = b.dataset.chip;
      const el = b.querySelector('.chip-count');
      if (el) el.textContent = fmtInt(this.counts[id] || 0);
    }
  }

  setFollow(on) {
    app.streamFilter.follow = on;
    if (on && !app.streamFilter.win) {
      this.programmatic = true;
      window.scrollTo({ top: Math.max(0, this.listTop() - 200), behavior: 'auto' });
      setTimeout(() => { this.programmatic = false; }, 50);
    }
    this.syncButtons();
  }

  syncButtons() {
    const f = app.streamFilter;
    this.followBtn.textContent = 'Follow live: ' + (f.follow ? 'on' : 'off');
    this.followBtn.setAttribute('aria-pressed', String(f.follow));
    this.pauseBtn.textContent = app.paused ? 'Resume' : 'Pause';
    this.pauseBtn.setAttribute('aria-pressed', String(app.paused));
  }

  onPause() { this.syncButtons(); }

  // ---- updates -------------------------------------------------------------------

  update(info) {
    if (this.key !== this.filterKey()) { this.rebuild(); return; }
    const now = app.model.now();
    let added = 0;
    for (const rec of info.batch) {
      if (rec.ri <= this.processed) continue;
      this.processed = rec.ri;
      for (const id of rec._c || []) this.counts[id] = (this.counts[id] || 0) + 1;
      this.counts.all = (this.counts.all || 0) + 1;
      if (this.passes(rec, now)) { this.list.push(rec); added++; }
    }
    // events that fell out of the buffer
    const first = app.events.length ? app.events[0].ri : 0;
    let cut = 0;
    while (cut < this.list.length && this.list[cut].ri < first) cut++;
    if (cut) this.list.splice(0, cut);
    if (added && !app.streamFilter.follow && window.scrollY > this.listTop()) {
      this.programmatic = true;
      window.scrollBy(0, added * ROW_H);
      setTimeout(() => { this.programmatic = false; }, 50);
    }
    this.refresh();
  }

  refresh() {
    const n = this.list.length;
    this.listEl.style.height = n * ROW_H + 'px';
    const total = app.events.length;
    const rate = app.arrivals.reduce((s, a) => s + a[1], 0) / 2;
    const text = fmtInt(total) + ' events' + (n !== total ? ' \u00b7 ' + fmtInt(n) + ' shown' : '') +
      (app.conn.lastEventHost != null ? ' \u00b7 ' + fmtInt(rate) + '/s' : '');
    if (this.countEl.textContent !== text) this.countEl.textContent = text;
    this.listEl.dataset.total = String(n);
    this.updateChipCounts();
    this.renderEmpty();
    this.renderRows();
    this.draw();
  }

  renderEmpty() {
    let kind = '';
    if (!app.events.length) kind = app.conn.state === 'live' || app.conn.state === 'connecting' ? 'No events yet' : 'No events yet';
    else if (!this.list.length) kind = 'No events match the filters';
    const showEmpty = !!kind;
    this.emptyEl.hidden = !showEmpty;
    this.listEl.hidden = this.list.length === 0;
    if (showEmpty && this.emptyEl.dataset.kind !== kind) {
      this.emptyEl.dataset.kind = kind;
      clear(this.emptyEl).append(h('div', { class: 'big-zero num' }, '0'), h('p', { class: 'empty-line' }, kind));
    }
  }

  renderRows() {
    const n = this.list.length;
    if (!n) { clear(this.rowsEl); return; }
    const top = this.listEl.getBoundingClientRect().top;
    const first = Math.max(0, Math.floor(-top / ROW_H) - OVERSCAN);
    const last = Math.min(n - 1, Math.ceil((-top + window.innerHeight) / ROW_H) + OVERSCAN);
    this.rowsEl.style.transform = 'translateY(' + first * ROW_H + 'px)';
    this.firstIdx = first;
    this.lastIdx = last;
    const wanted = [];
    for (let i = first; i <= last; i++) {
      const rec = this.list[n - 1 - i];
      if (!rec) break;
      let el = this.rowCache.get(rec.ri);
      if (!el) { el = this.makeRow(rec); this.rowCache.set(rec.ri, el); }
      wanted.push(el);
    }
    let ref = this.rowsEl.firstElementChild;
    for (const el of wanted) {
      if (ref === el) ref = ref.nextElementSibling; else this.rowsEl.insertBefore(el, ref);
    }
    while (ref) { const nx = ref.nextElementSibling; ref.remove(); ref = nx; }
    if (this.rowCache.size > 600) {
      const keep = new Set(wanted);
      for (const [k, el] of this.rowCache) if (!keep.has(el)) this.rowCache.delete(k);
    }
  }

  makeRow(rec) {
    const k = rec.k;
    const redact = app.prefs.redact;
    if (k === 'gap') {
      return h('div', { class: 'srow srow-gap', role: 'listitem', tabindex: '-1', 'data-k': 'gap', 'data-ri': rec.ri },
        h('span', { class: 's-time mono num' }, fmtClock(rec.t)), h('span', { class: 's-kind mono' }, '--'),
        h('span', { class: 's-text' }, icon('alert', 14), summaryText(rec)),
        h('span', { class: 's-meta mono dim' }, rec.src));
    }
    if (k === 'bad') {
      return h('div', { class: 'srow srow-bad', role: 'listitem', tabindex: '-1', 'data-k': 'bad', 'data-ri': rec.ri },
        h('span', { class: 's-time mono num' }, fmtClock(rec.rt)), h('span', { class: 's-kind mono' }, '!'),
        h('span', { class: 's-text mono' }, icon('alert', 14), 'malformed event (' + rec.len + ' B): ' + rec.raw),
        h('span', { class: 's-meta mono dim' }, ''));
    }
    const o = rec.p && app.model.objects.has(rec.p);
    const path = rec.p
      ? (o ? h('button', { class: 's-path mono link', type: 'button', tabindex: '-1', title: rec.p,
        onclick: (e) => { e.stopPropagation(); app.nav.openObject(rec.p, e.currentTarget); } }, rec.p)
        : h('span', { class: 's-path mono', title: rec.p }, rec.p))
      : h('span', { class: 's-path mono dim' }, rec.src && k !== 'hello' ? '' : '');
    const row = h('div', { class: 'srow', role: 'listitem', tabindex: '-1', 'data-k': k, 'data-ri': rec.ri,
      'aria-label': fmtClock(rec.t) + ' ' + k + ' ' + (rec.p || '') + ' ' + summaryText(rec, redact) },
    h('span', { class: 's-time mono num' }, fmtClock(rec.t)), h('span', { class: 's-kind mono' }, k), path,
    h('span', { class: 's-sum mono' }, summaryNodes(rec, redact)),
    h('span', { class: 's-meta mono dim' }, eventMeta(rec)));
    row.addEventListener('keydown', (e) => {
      if (e.key === 'Enter' && o) { e.preventDefault(); app.nav.openObject(rec.p, row); }
    });
    return row;
  }

  // ---- timeline ------------------------------------------------------------------

  range() {
    const f = app.streamFilter;
    if (f.win) return [f.win.from, f.win.to];
    const now = app.model.now();
    return [now - TRACK_S, now];
  }

  draw(force) {
    const t = performance.now();
    if (!force && t - this.lastDraw < 200) return;
    this.lastDraw = t;
    const cv = this.canvas;
    const w = this.track.clientWidth, hgt = this.track.clientHeight;
    if (!w) return;
    const dpr = window.devicePixelRatio || 1;
    if (cv.width !== Math.round(w * dpr) || cv.height !== Math.round(hgt * dpr)) {
      cv.width = Math.round(w * dpr); cv.height = Math.round(hgt * dpr);
    }
    const ctx = cv.getContext('2d');
    ctx.setTransform(dpr, 0, 0, dpr, 0, 0);
    ctx.clearRect(0, 0, w, hgt);
    const cs = getComputedStyle(document.documentElement);
    const col = cs.getPropertyValue('--text-secondary').trim() || '#aeabab';
    const sel = cs.getPropertyValue('--change').trim() || '#3384fc';
    const warn = cs.getPropertyValue('--warning').trim() || '#cf9200';
    const [t0, t1] = this.range();
    const span = Math.max(0.001, t1 - t0);
    this.ticks = [];
    const padX = 16, usable = w - padX * 2;
    const vis0 = this.list.length ? this.list[Math.max(0, this.list.length - 1 - (this.lastIdx || 0))] : null;
    const vis1 = this.list.length ? this.list[Math.max(0, this.list.length - 1 - (this.firstIdx || 0))] : null;
    for (let i = this.list.length - 1; i >= 0; i--) {
      const r = this.list[i];
      const rt = r.t;
      if (typeof rt !== 'number') continue;
      if (rt < t0) break;
      if (rt > t1) continue;
      const x = padX + ((rt - t0) / span) * usable;
      const inView = vis0 && vis1 && r.ri >= vis0.ri && r.ri <= vis1.ri;
      const big = r.k === 'w' && (r.a || []).length > 4;
      ctx.fillStyle = r.k === 'gap' ? warn : inView ? sel : col;
      ctx.globalAlpha = inView ? 1 : 0.65;
      const hh = r.k === 'gap' ? hgt - 16 : big ? 20 : 14;
      ctx.fillRect(Math.round(x), (hgt - hh) / 2, big || r.k === 'gap' ? 2 : 1, hh);
      this.ticks.push({ x, ri: r.ri, i });
    }
    ctx.globalAlpha = 1;
    const sp = this.labels.children;
    if (app.streamFilter.win) {
      sp[0].textContent = fmtClock(t0, true); sp[1].textContent = ''; sp[2].textContent = fmtClock(t1, true);
    } else {
      sp[0].textContent = '-' + TRACK_S + ' s'; sp[1].textContent = '-' + TRACK_S / 2 + ' s'; sp[2].textContent = 'now';
    }
  }

  setupTrack() {
    let drag = null;
    const xOf = (e) => e.clientX - this.track.getBoundingClientRect().left;
    this.track.addEventListener('pointerdown', (e) => {
      if (e.button !== 0) return;
      this.track.setPointerCapture(e.pointerId);
      drag = { x0: xOf(e), x1: xOf(e) };
    });
    this.track.addEventListener('pointermove', (e) => {
      if (!drag) return;
      drag.x1 = xOf(e);
      const a = Math.min(drag.x0, drag.x1), b = Math.max(drag.x0, drag.x1);
      this.brush.hidden = b - a < 4;
      this.brush.style.left = a + 'px';
      this.brush.style.width = (b - a) + 'px';
    });
    const end = (e) => {
      if (!drag) return;
      const d = drag;
      drag = null;
      this.brush.hidden = true;
      const a = Math.min(d.x0, d.x1), b = Math.max(d.x0, d.x1);
      const w = this.track.clientWidth;
      const [t0, t1] = this.range();
      const toT = (x) => t0 + (Math.min(Math.max(x - 16, 0), w - 32) / (w - 32)) * (t1 - t0);
      if (b - a >= 4) {
        app.streamFilter.win = { from: toT(a), to: toT(b) };
        app.streamFilter.follow = false;
        this.renderChips(); this.rebuild(); this.syncButtons();
      } else if (this.ticks) {
        let best = null;
        for (const t of this.ticks) if (Math.abs(t.x - a) <= 6 && (!best || Math.abs(t.x - a) < Math.abs(best.x - a))) best = t;
        if (best) this.scrollToRi(best.ri);
      }
    };
    this.track.addEventListener('pointerup', end);
    this.track.addEventListener('pointercancel', () => { drag = null; this.brush.hidden = true; });
    this.track.addEventListener('keydown', (e) => {
      if (e.key === 'Escape' && app.streamFilter.win) { app.streamFilter.win = null; this.renderChips(); this.rebuild(); e.stopPropagation(); }
    });
  }

  scrollToRi(ri) {
    const n = this.list.length;
    let idx = -1;
    for (let i = n - 1; i >= 0; i--) if (this.list[i].ri === ri) { idx = n - 1 - i; break; }
    if (idx < 0) return;
    this.setFollow(false);
    this.programmatic = true;
    window.scrollTo({ top: this.listTop() + idx * ROW_H - window.innerHeight / 3, behavior: 'auto' });
    setTimeout(() => { this.programmatic = false; }, 50);
    this.renderRows();
    const el = this.rowCache.get(ri);
    if (el) { el.classList.add('srow-hit'); setTimeout(() => el.classList.remove('srow-hit'), 1500); el.focus({ preventScroll: true }); }
  }

  // ---- ticks and hooks -------------------------------------------------------------

  tick() {
    if (this.key !== this.filterKey()) return this.rebuild();
    if (app.events.length && this.counts.all !== app.events.length) this.recount();
    const f = app.streamFilter;
    if (!app.parsed.empty && app.parsed.terms.some((t) => t.type === 'changed')) this.rebuild();
    else { this.refresh(); }
    this.draw(true);
  }

  onQuery() { this.rebuild(); }
  onPrefs() {
    this.exportBtn.setAttribute('href', app.prefs.redact ? '/api/export?redact=1' : '/api/export');
    this.rebuild();
  }
  onReset() { this.rebuild(); }

  onKey(e) {
    if (e.key === 'j' || e.key === 'k' || e.key === 'ArrowDown' || e.key === 'ArrowUp') {
      const dir = e.key === 'j' || e.key === 'ArrowDown' ? 1 : -1;
      const rows = [...this.rowsEl.children];
      const i = rows.indexOf(document.activeElement);
      const n = rows[i < 0 ? (dir > 0 ? 0 : rows.length - 1) : i + dir];
      if (n) { n.focus(); e.preventDefault(); }
    }
  }
}
