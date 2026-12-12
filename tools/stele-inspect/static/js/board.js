/* SPDX-License-Identifier: Apache-2.0 */
// Board screen: a masonry of object tiles (docs/DESIGN.md 4.3, 4.4, 5.1).
import { app, reduceMotion, shownValue, togglePin, encLabel } from './state.js';
import { h, clear, icon, svgEl, fmtAgo, fmtInt, copyText, toast, openMenu } from './dom.js';
import { dirname, basename, ppsText } from './model.js';
import { matchObject } from './query.js';

const EASE_OUT = 'cubic-bezier(.25,.25,0,1)';
const EASE_EXPO = 'cubic-bezier(.16,1,.3,1)';
const EASE_QUINT = 'cubic-bezier(.22,1,.36,1)';
const MAX_ROWS = 12;
const ROW_UNIT = 4;
const VIRTUALISE_ABOVE = 300;

export function midTruncate(dir, max = 30) {
  const full = dir === '/' ? '/' : dir + '/';
  if (full.length <= max) return full;
  const seg = dir.split('/').filter(Boolean);
  let last = seg.slice(-1);
  let i = seg.length - 2;
  while (i > 0 && ('/' + seg[0] + '/\u2026/' + [seg[i]].concat(last).join('/') + '/').length <= max) {
    last = [seg[i]].concat(last);
    i--;
  }
  return '/' + seg[0] + '/\u2026/' + last.join('/') + '/';
}

function fmtWps(w) {
  return (w >= 10 ? Math.round(w) : w.toFixed(1)) + ' w/s';
}

function pluralSubs(n) {
  return n + (n === 1 ? ' sub' : ' subs');
}

// ---- masonry -----------------------------------------------------------------------

class Masonry {
  constructor(grid) {
    this.grid = grid;
    this.gap = 16;
    this.ro = new ResizeObserver((entries) => {
      for (const e of entries) this.place(e.target);
    });
  }
  readGap() {
    const g = parseFloat(getComputedStyle(this.grid).getPropertyValue('--grid-gap'));
    this.gap = isFinite(g) ? g : 16;
  }
  observe(el) { this.ro.observe(el); }
  unobserve(el) { this.ro.unobserve(el); }
  place(el) {
    if (el.classList.contains('tile--leaving')) return;
    const hgt = el.offsetHeight;
    if (!hgt) return;
    el.style.gridRowEnd = 'span ' + Math.ceil((hgt + this.gap) / ROW_UNIT);
  }
  layoutAll() {
    this.readGap();
    for (const el of this.grid.children) if (el.classList.contains('tile')) this.place(el);
  }
  disconnect() { this.ro.disconnect(); }
}

// ---- tile --------------------------------------------------------------------------

let tileSeq = 0;

class Tile {
  constructor(board, obj) {
    this.board = board;
    this.path = obj.path;
    this.rows = new Map();
    this.created = performance.now();
    this.lastPulse = 0;
    this.sub = '';
    const id = 'tile-name-' + (++tileSeq);
    this.dirEl = h('span', { class: 'tile-dir mono' });
    this.pinGlyph = h('span', { class: 'tile-pinned', 'aria-hidden': 'true', hidden: true }, icon('pin', 14));
    this.nameEl = h('h3', { class: 'tile-name', id }, basename(obj.path));
    this.agoEl = h('span', { class: 'tile-ago num' });
    this.flagEl = h('div', { class: 'tile-flag', hidden: true });
    this.list = h('dl', { class: 'attrs' });
    this.moreEl = h('button', { class: 'tile-more', type: 'button', hidden: true,
      onclick: (e) => { e.stopPropagation(); this.open(); } });
    this.subsEl = h('span', { class: 'subs num' });
    this.ring = h('i', { class: 'ring' });
    this.dot = h('i', { class: 'wdot' }, this.ring);
    this.waitEl = h('span', { class: 'waiting num' });
    this.wpsEl = h('span', { class: 'wps num' });
    this.hiEl = h('span', { class: 'hirate', hidden: true }, 'high rate');
    this.npEl = h('span', { class: 'np-badge mono', hidden: true, 'data-tip': 'Not persistent', 'aria-label': 'Not persistent' }, '[n]');
    this.foot = h('footer', { class: 'tile-foot' },
      this.subsEl, h('span', { class: 'sep', 'aria-hidden': 'true' }, '\u00b7'),
      h('span', { class: 'wait-wrap' }, this.dot, this.waitEl), h('span', { class: 'sep', 'aria-hidden': 'true' }, '\u00b7'),
      this.wpsEl, this.hiEl, this.npEl);
    this.pinBtn = h('button', { class: 'pin-pill', type: 'button', 'aria-pressed': 'false',
      'aria-label': 'Pin ' + obj.path, onclick: (e) => { e.stopPropagation(); togglePin(this.path); } }, 'Pin');
    this.el = h('article', { class: 'tile', tabindex: '0', 'aria-labelledby': id, 'data-path': obj.path,
      title: obj.path },
      this.pinBtn,
      h('header', { class: 'tile-head' }, h('div', { class: 'tile-dirrow' }, this.pinGlyph, this.dirEl),
        h('div', { class: 'tile-namerow' }, this.nameEl, this.agoEl)),
      this.flagEl, this.list, this.moreEl, this.foot);
    this.el.removeAttribute('title');
    this.dirEl.textContent = midTruncate(dirname(obj.path));
    this.dirEl.title = dirname(obj.path) + '/';
    this.el.addEventListener('click', () => this.open());
    this.el.addEventListener('keydown', (e) => {
      if (e.target !== this.el) return;
      if (e.key === 'Enter' || e.key === ' ') { e.preventDefault(); this.open(); }
      else if (e.key === 'ContextMenu' || (e.key === 'F10' && e.shiftKey)) {
        e.preventDefault();
        const r = this.el.getBoundingClientRect();
        this.menu(r.left + 24, r.top + 24);
      }
    });
    this.el.addEventListener('contextmenu', (e) => { e.preventDefault(); this.menu(e.clientX, e.clientY); });
  }

  open() { app.nav.openObject(this.path, this.el); }

  menu(x, y) {
    const o = app.model.objects.get(this.path);
    const pinned = app.pins.has(this.path);
    openMenu(x, y, [
      { label: pinned ? 'Unpin' : 'Pin', fn: () => togglePin(this.path) },
      { label: 'Open details', fn: () => this.open() },
      { label: 'Copy path', fn: async () => { await copyText(this.path); toast('Copied', 'success'); } },
      { label: 'Copy as PPS text', disabled: !o, fn: async () => { await copyText(ppsText(o, shownValue2)); toast('Copied', 'success'); } },
      { label: 'Copy cat command', fn: async () => { await copyText('cat ' + this.path + '?wait,delta'); toast('Copied', 'success'); } },
      { label: 'Filter Stream to this object', fn: () => { app.nav.setSearch('path:' + this.path); app.nav.go('stream'); } },
      { label: 'Hide directory', fn: () => this.board.hideDir(dirname(this.path)) },
    ], this.el);
  }

  makeRow(a) {
    const val = h('span', { class: 'val mono' });
    const spark = h('span', { class: 'spark-slot', hidden: true });
    const badge = h('span', { class: 'enc-badge mono' });
    const name = h('dt', { class: 'aname mono' });
    const el = h('div', { class: 'arow', 'data-attr': a.name }, name, h('dd', { class: 'aval' }, val, spark, badge));
    return { el, name, val, spark, badge, text: null, enc: null, sparkSig: '', lastFlash: 0, bt: 0, hint: null };
  }

  flash(row, silent) {
    const now = performance.now();
    el_bar(row);
    if (silent || reduceMotion()) return;
    if (now - row.lastFlash < 250) return;
    row.lastFlash = now;
    row.val.animate([{ backgroundColor: 'color-mix(in srgb, var(--change) 24%, transparent)' }, { backgroundColor: 'transparent' }],
      { duration: 450, easing: EASE_OUT });
  }

  drawSpark(row, a) {
    const nums = [];
    for (const e of a.history) { const n = Number(e.v); if (e.vl == null && e.v !== '' && isFinite(n)) nums.push(n); }
    const pts = nums.slice(-60);
    const sig = pts.length + ':' + pts[pts.length - 1];
    if (a.enc !== 'n' || pts.length < 2) {
      if (row.sparkSig !== '') { clear(row.spark); row.spark.hidden = true; row.sparkSig = ''; }
      return;
    }
    if (sig === row.sparkSig) return;
    row.sparkSig = sig;
    const min = Math.min(...pts), max = Math.max(...pts), span = max - min || 1;
    const W = 64, H = 16, pad = 1.5;
    const d = pts.map((v, i) => (i * (W / (pts.length - 1))).toFixed(1) + ',' + (H - pad - ((v - min) / span) * (H - 2 * pad)).toFixed(1)).join(' ');
    const svg = svgEl('svg', { viewBox: '0 0 64 16', width: 64, height: 16, role: 'img',
      'aria-label': a.name + ', last ' + pts.length + ' values, min ' + fmtNum(min) + ', max ' + fmtNum(max) });
    svg.append(svgEl('polyline', { points: d, fill: 'none', stroke: 'currentColor', 'stroke-width': 1.5,
      'stroke-linejoin': 'round', 'stroke-linecap': 'round' }));
    clear(row.spark).append(svg);
    row.spark.hidden = false;
  }

  update(obj, silent, opts = {}) {
    const m = app.model;
    const attrs = [...obj.attrs.values()];
    const shown = attrs.slice(0, MAX_ROWS);
    const keep = new Set(shown.map((a) => a.name));
    const live = obj.deletedAt == null;
    for (const [n, row] of this.rows) {
      if (keep.has(n)) continue;
      this.rows.delete(n);
      if (obj.attrs.has(n) || silent || reduceMotion() || !live) row.el.remove();
      else {
        row.el.classList.add('arow-out');
        const done = () => {
          const a = row.el.animate([{ height: row.el.offsetHeight + 'px', opacity: 1 }, { height: '0px', opacity: 0 }],
            { duration: 200, easing: EASE_EXPO });
          a.onfinish = () => row.el.remove();
        };
        setTimeout(done, 600);
      }
    }
    let cursor = this.list.firstElementChild;
    const skip = () => { while (cursor && cursor.classList.contains('arow-out')) cursor = cursor.nextElementSibling; };
    let hasN = false;
    for (const a of shown) {
      let row = this.rows.get(a.name);
      let fresh = false;
      if (!row) {
        row = this.makeRow(a);
        this.rows.set(a.name, row);
        fresh = true;
      }
      skip();
      if (cursor !== row.el) this.list.insertBefore(row.el, cursor); else cursor = cursor.nextElementSibling;
      if (a.enc === 'n') hasN = true;
      if (row.name.textContent !== a.name) row.name.textContent = a.name;
      row.name.classList.toggle('nq', /(^|,)n(,|$)/.test(a.qual || ''));
      if (/(^|,)n(,|$)/.test(a.qual || '')) row.name.dataset.tip = 'Not persistent'; else delete row.name.dataset.tip;
      const text = shownValue(a);
      if (row.text !== text) {
        const had = row.text != null;
        row.text = text;
        row.val.textContent = text;
        row.val.title = text.length > 60 ? text : '';
        if (had) this.flash(row, silent);
        else if (fresh && !silent && !reduceMotion() && this.entered) {
          row.el.animate([{ opacity: 0, translate: '0 4px' }, { opacity: 1, translate: '0 0' }], { duration: 200, easing: EASE_EXPO });
        }
      }
      if (row.enc !== a.enc) {
        row.enc = a.enc;
        const label = ':' + (a.enc.length > 10 ? a.enc.slice(0, 10) + '\u2026' : a.enc) + ':';
        row.badge.textContent = label;
        row.badge.setAttribute('aria-label', encLabel(a.enc));
      }
      const hint = a.cut ? '256 B+' : '';
      if (row.hint !== hint) {
        row.hint = hint;
        row.val.dataset.cut = hint;
      }
      this.drawSpark(row, a);
    }
    this.list.classList.toggle('has-spark', hasN);
    // skeleton rows while the object is known but nothing has been seen yet
    const empty = shown.length === 0;
    const young = performance.now() - this.created < 3000 && !obj.truncatedAt;
    this.list.classList.toggle('is-empty', empty && !young);
    if (empty && young && !this.skel) {
      this.skel = h('div', { class: 'skel-rows', 'aria-hidden': 'true' },
        h('span', { class: 'skel', 'data-w': '40' }), h('span', { class: 'skel', 'data-w': '70' }), h('span', { class: 'skel', 'data-w': '55' }));
      this.list.after(this.skel);
    } else if ((!empty || !young) && this.skel) { this.skel.remove(); this.skel = null; }
    if (empty && !young) this.list.dataset.empty = 'No attributes'; else delete this.list.dataset.empty;
    const more = attrs.length - shown.length;
    this.moreEl.hidden = more <= 0;
    if (more > 0) this.moreEl.textContent = '+ ' + more + ' more';

    // header state
    const pinned = app.pins.has(this.path);
    this.pinGlyph.hidden = !pinned;
    this.pinBtn.textContent = pinned ? 'Unpin' : 'Pin';
    this.pinBtn.setAttribute('aria-pressed', String(pinned));
    this.pinBtn.setAttribute('aria-label', (pinned ? 'Unpin ' : 'Pin ') + this.path);
    this.el.classList.toggle('tile--deleted', obj.deletedAt != null);
    this.el.classList.toggle('tile--awaiting', obj.awaiting);
    this.updateFlag(obj);

    // footer
    const { subs, waiting } = m.counts(this.path);
    const subsText = pluralSubs(subs);
    if (this.subsEl.textContent !== subsText) this.subsEl.textContent = subsText;
    const waitText = waiting + ' waiting';
    if (this.waitEl.textContent !== waitText) this.waitEl.textContent = waitText;
    this.dot.classList.toggle('on', waiting > 0);
    const wps = fmtWps(m.wps(obj));
    if (this.wpsEl.textContent !== wps) this.wpsEl.textContent = wps;
    this.npEl.hidden = !obj.np;
    let maxPulse = 0;
    for (const o of m.ocbsOf(this.path)) if (o.pulse > maxPulse) maxPulse = o.pulse;
    if (maxPulse > this.lastPulse) {
      if (this.lastPulse && !silent) this.ping();
      this.lastPulse = maxPulse;
    }
    this.updateAgo(obj);
    this.entered = true;
  }

  ping() {
    if (reduceMotion()) {
      this.dot.classList.add('solid');
      setTimeout(() => this.dot.classList.remove('solid'), 300);
      return;
    }
    this.ring.animate([{ transform: 'scale(1)', opacity: 1 }, { transform: 'scale(2.4)', opacity: 0 }],
      { duration: 1000, easing: 'cubic-bezier(0,0,.2,1)' });
  }

  updateFlag(obj) {
    let text = '';
    let tone = '';
    if (obj.deletedAt != null) { text = 'Deleted'; tone = 'crit'; }
    else if (obj.truncatedAt && performance.now() - obj.truncatedAt < 3000) {
      text = 'truncated ' + fmtAgo((performance.now() - obj.truncatedAt) / 1000); tone = 'warn';
    } else if (obj.awaiting) { text = 'awaiting resync'; tone = ''; }
    if (this.flagEl.textContent !== text) this.flagEl.textContent = text;
    this.flagEl.hidden = !text;
    this.flagEl.dataset.tone = tone;
  }

  updateAgo(obj) {
    const now = app.model.now();
    const text = obj.lastChange == null ? 'no writes seen' : fmtAgo(Math.max(0, now - obj.lastChange));
    if (this.agoEl.textContent !== text) this.agoEl.textContent = text;
    const stale = obj.lastChange != null && now - obj.lastChange > app.prefs.stale;
    this.el.classList.toggle('tile--stale', stale);
    const hi = app.model.wps(obj) > 0 && recentWrites(obj, now) > 20;
    this.hiEl.hidden = !hi;
  }
}

function recentWrites(o, now) {
  let n = 0;
  for (let i = o.writes.length - 1; i >= 0 && o.writes[i] >= now - 1; i--) n++;
  return n;
}

function fmtNum(n) {
  return Number.isInteger(n) ? String(n) : n.toFixed(2);
}
function shownValue2(a) { return shownValue(a); }

function el_bar(row) {
  const el = row.el;
  el.classList.add('bar');
  clearTimeout(row.bt);
  row.bt = setTimeout(() => el.classList.remove('bar'), 1500);
}

// ---- screen ------------------------------------------------------------------------

export class BoardScreen {
  mount(root) {
    this.root = root;
    this.tiles = new Map();
    this.cascaded = false;
    this.countEl = h('span', { class: 'screen-count num' });
    this.chipsEl = h('div', { class: 'chips', role: 'group', 'aria-label': 'Filters' });
    this.stateEl = h('div', { class: 'state-slot' });
    this.pinnedGrid = h('div', { class: 'grid', 'data-lane': 'pinned' });
    this.mainGrid = h('div', { class: 'grid', 'data-lane': 'main' });
    this.pinnedLane = h('section', { class: 'lane', 'aria-label': 'Pinned', hidden: true },
      h('h2', { class: 'lane-title' }, 'Pinned'), this.pinnedGrid);
    this.mainLane = h('section', { class: 'lane', 'aria-label': 'Objects' }, this.mainGrid);
    root.append(
      h('div', { class: 'screen-head' }, h('h1', { class: 'screen-title' }, 'Board'), this.countEl),
      this.chipsEl, this.stateEl, this.pinnedLane, this.mainLane);
    this.masonries = [new Masonry(this.pinnedGrid), new Masonry(this.mainGrid)];
    this.io = new IntersectionObserver((entries) => this.onIntersect(entries), { rootMargin: '200% 0px' });
    this.onResize = () => { for (const m of this.masonries) m.layoutAll(); };
    window.addEventListener('resize', this.onResize);
    this.chipSig = '';
    this.lastSync = 0;
    this.sync();
  }

  unmount() {
    window.removeEventListener('resize', this.onResize);
    for (const m of this.masonries) m.disconnect();
    this.io.disconnect();
  }

  onIntersect(entries) {
    if (this.tiles.size <= VIRTUALISE_ABOVE) return;
    for (const e of entries) {
      const el = e.target;
      if (e.isIntersecting) {
        if (el.classList.contains('tile--parked')) { el.classList.remove('tile--parked'); el.style.height = ''; }
      } else if (!el.classList.contains('tile--parked')) {
        el.style.height = el.offsetHeight + 'px';
        el.classList.add('tile--parked');
      }
    }
  }

  wants(o, now) {
    const f = app.boardFilter;
    const dir = dirname(o.path);
    if (app.hiddenDirs.has(dir)) return false;
    if (f.dir && dir !== f.dir) return false;
    if (f.changed && (o.lastChange == null || now - o.lastChange >= 10)) return false;
    if (f.nopersist && !o.np) return false;
    if (!app.parsed.empty && !matchObject(app.parsed, o, now)) return false;
    return true;
  }

  masonryOf(el) { return el.parentElement === this.pinnedGrid ? this.masonries[0] : this.masonries[1]; }

  /** Rebuilds the set and the order of tiles, with a FLIP animation. */
  sync(opts = {}) {
    const m = app.model;
    const now = m.now();
    const all = m.sortedObjects();
    const want = all.filter((o) => this.wants(o, now));
    const wantSet = new Set(want.map((o) => o.path));
    const animate = !reduceMotion() && !opts.silent && this.tiles.size <= VIRTUALISE_ABOVE;
    const before = new Map();
    if (animate) for (const [p, t] of this.tiles) before.set(p, t.el.getBoundingClientRect());

    for (const [p, t] of [...this.tiles]) {
      if (wantSet.has(p)) continue;
      this.tiles.delete(p);
      this.io.unobserve(t.el);
      this.masonryOf(t.el).unobserve(t.el);
      const obj = m.objects.get(p);
      if (animate && (!obj || obj.deletedAt != null)) {
        t.el.classList.add('tile--leaving');
        const a = t.el.animate([{ opacity: 1, scale: 1 }, { opacity: 0, scale: 0.95 }], { duration: 200, easing: EASE_EXPO });
        a.onfinish = () => t.el.remove();
      } else t.el.remove();
    }

    const fresh = [];
    const pinned = [], rest = [];
    for (const o of want) {
      let t = this.tiles.get(o.path);
      if (!t) {
        t = new Tile(this, o);
        this.tiles.set(o.path, t);
        t.update(o, true);
        fresh.push(t);
      }
      (app.pins.has(o.path) ? pinned : rest).push(t);
    }
    this.place(this.pinnedGrid, pinned);
    this.place(this.mainGrid, rest);
    this.pinnedLane.hidden = pinned.length === 0;
    for (const t of fresh) {
      t.el.dataset.fresh = '1';
      const mas = this.masonryOf(t.el);
      mas.observe(t.el);
      this.io.observe(t.el);
    }
    for (const m2 of this.masonries) m2.layoutAll();
    for (const [p, t] of this.tiles) t.update(m.objects.get(p), true);

    if (animate) {
      const first = !this.cascaded && fresh.length > 0 && before.size === 0;
      let i = 0;
      for (const [p, t] of this.tiles) {
        const was = before.get(p);
        if (first && fresh.includes(t)) {
          t.el.animate([{ translate: '0 40px', opacity: 0 }, { translate: '0 0', opacity: 1 }],
            { duration: 700, delay: Math.min(i * 60, 300), easing: EASE_EXPO, fill: 'backwards' });
          i++;
        } else if (!was) {
          t.el.animate([{ opacity: 0, filter: 'blur(2px)' }, { opacity: 1, filter: 'blur(0px)' }],
            { duration: 200, easing: 'cubic-bezier(.4,0,.2,1)' });
        } else {
          const r = t.el.getBoundingClientRect();
          const dx = was.left - r.left, dy = was.top - r.top;
          if (Math.abs(dx) > 1 || Math.abs(dy) > 1) {
            t.el.animate([{ transform: 'translate(' + dx + 'px,' + dy + 'px)' }, { transform: 'none' }],
              { duration: 300, easing: EASE_QUINT });
          }
        }
      }
      if (first) this.cascaded = true;
    }
    if (fresh.length) this.cascaded = true;
    this.renderHead(want.length, all);
    this.renderState(want.length, all.length);
    this.lastSync = performance.now();
  }

  place(grid, tiles) {
    let ref = grid.firstElementChild;
    for (const t of tiles) {
      while (ref && ref.classList.contains('tile--leaving')) ref = ref.nextElementSibling;
      if (ref === t.el) ref = ref.nextElementSibling;
      else grid.insertBefore(t.el, ref);
    }
  }

  renderHead(shown, all) {
    const m = app.model;
    const dirs = m.directories();
    const total = all.length;
    const text = (shown === total ? total + (total === 1 ? ' object' : ' objects')
      : shown + ' of ' + total + ' objects') + ' \u00b7 ' + dirs.length + (dirs.length === 1 ? ' directory' : ' directories');
    if (this.countEl.textContent !== text) this.countEl.textContent = text;
    const f = app.boardFilter;
    const sig = JSON.stringify([dirs, f, app.hiddenDirs.size]);
    if (sig === this.chipSig) return;
    const firstTime = this.chipSig === '';
    this.chipSig = sig;
    const old = new Set([...this.chipsEl.querySelectorAll('.chip')].map((c) => c.dataset.chip));
    clear(this.chipsEl);
    const chip = (id, label, on, fn, title) => {
      const b = h('button', { class: 'chip' + (on ? ' selected' : ''), type: 'button', 'data-chip': id,
        'aria-pressed': String(on), onclick: fn }, label);
      if (title) b.title = title;
      if (!firstTime && !old.has(id) && !reduceMotion()) b.classList.add('chip-in');
      this.chipsEl.append(b);
      return b;
    };
    const none = !f.dir && !f.changed && !f.nopersist;
    chip('all', 'All', none, () => { f.dir = null; f.changed = false; f.nopersist = false; this.sync(); });
    for (const d of dirs) chip('dir:' + d, d, f.dir === d, () => { f.dir = f.dir === d ? null : d; this.sync(); });
    chip('changed', 'changed < 10 s', f.changed, () => { f.changed = !f.changed; this.sync(); });
    chip('nopersist', 'nopersist', f.nopersist, () => { f.nopersist = !f.nopersist; this.sync(); });
    if (app.hiddenDirs.size) {
      this.chipsEl.append(h('button', { class: 'chip chip-ghost', type: 'button', 'data-chip': 'unhide',
        onclick: () => { app.hiddenDirs.clear(); this.syncPins(); this.sync(); } },
      app.hiddenDirs.size + ' hidden ', icon('x', 12)));
    }
  }

  syncPins() { import('./state.js').then((s) => s.savePins()); }

  hideDir(dir) {
    app.hiddenDirs.add(dir);
    this.syncPins();
    this.sync();
    toast('Hid ' + dir, 'info', { action: { label: 'Undo', fn: () => { app.hiddenDirs.delete(dir); this.syncPins(); this.sync(); } } });
  }

  renderState(shown, total) {
    const slot = this.stateEl;
    let kind = '';
    if (shown > 0) kind = '';
    else if (total > 0) kind = 'nomatch';
    else if (app.conn.state === 'live' && app.firstBatch) kind = 'empty';
    else if (app.conn.state === 'connecting' || app.conn.state === 'live') {
      kind = app.firstBatch ? 'empty' : (performance.now() < 2500 ? 'loading' : 'notconnected');
    }
    else kind = 'notconnected';
    if (slot.dataset.kind === kind) return;
    slot.dataset.kind = kind;
    clear(slot);
    this.mainLane.hidden = false;
    if (kind === 'loading') {
      slot.append(h('div', { class: 'grid grid-skel', 'aria-label': 'Loading' }, Array.from({ length: 8 }, () => h('div', { class: 'tile tile-skel', 'aria-hidden': 'true' },
        h('span', { class: 'skel', 'data-w': '40' }), h('span', { class: 'skel', 'data-w': '70' }), h('span', { class: 'skel', 'data-w': '55' })))));
    } else if (kind === 'empty') {
      const cmd = 'echo "hello::world" >> /pps/demo/hello';
      slot.append(h('div', { class: 'empty-panel', 'data-state': 'empty' },
        h('div', { class: 'big-zero num' }, '0'), h('p', { class: 'empty-line' }, 'No PPS objects yet'),
        h('div', { class: 'cmd-hint' }, h('code', { class: 'mono' }, cmd),
          h('button', { class: 'icon-btn', type: 'button', 'aria-label': 'Copy command',
            onclick: async () => { await copyText(cmd); toast('Copied', 'success'); } }, icon('copy', 16)))));
    } else if (kind === 'notconnected') {
      const st = app.status;
      const where = st && st.udp ? 'udp://' + st.udp : 'the event source';
      slot.append(h('div', { class: 'empty-panel', 'data-state': 'notconnected' },
        h('div', { class: 'big-zero num' }, '0'), h('p', { class: 'empty-line' }, 'Waiting for events on ' + where),
        h('a', { class: 'btn btn-secondary', href: '#/settings' }, 'Open settings')));
    } else if (kind === 'nomatch') {
      slot.append(h('div', { class: 'empty-panel empty-small', 'data-state': 'nomatch' },
        h('p', { class: 'empty-line' }, 'No objects match the filters'),
        h('button', { class: 'btn btn-secondary', type: 'button', onclick: () => {
          app.boardFilter.dir = null; app.boardFilter.changed = false; app.boardFilter.nopersist = false;
          app.nav.setSearch(''); app.hiddenDirs.clear(); this.sync();
        } }, 'Clear filters')));
    }
  }

  update(info) {
    const m = app.model;
    const touched = info.touched;
    if (!this.tiles) return;
    const now = m.now();
    let structural = !!(info.removed && info.removed.length);
    for (const p of touched) {
      const o = m.objects.get(p);
      const have = this.tiles.has(p);
      const want = o ? this.wants(o, now) : false;
      if (want !== have) structural = true;
    }
    if (info.silent && touched.size) structural = true;
    if (structural) { this.sync({ silent: info.silent }); return; }
    for (const p of touched) {
      const t = this.tiles.get(p);
      if (t) t.update(m.objects.get(p), !!info.silent);
    }
    if (m.ocbTouched || touched.size) this.stateEvent();
    this.stateRefresh();
  }

  stateEvent() {}
  stateRefresh() {
    const total = app.model.objects.size;
    const kind = this.stateEl.dataset.kind;
    if ((kind === 'loading' || kind === 'notconnected' || kind === 'empty') && (total || app.firstBatch)) this.renderState(this.tiles.size, total);
  }

  tick() {
    const m = app.model;
    for (const [p, t] of this.tiles) {
      const o = m.objects.get(p);
      if (!o) continue;
      t.updateAgo(o);
      t.updateFlag(o);
      if (t.skel) t.update(o, true);
    }
    const f = app.boardFilter;
    if ((f.changed || !app.parsed.empty && app.parsed.terms.some((x) => x.type === 'changed')) && performance.now() - this.lastSync > 1000) this.sync();
    this.renderState(this.tiles.size, m.objects.size);
    this.renderHead(this.tiles.size, m.sortedObjects());
  }

  onQuery() { this.sync(); }
  onPins() { this.sync(); }
  onPrefs() { this.sync({ silent: true }); }
  onReset() { clear(this.pinnedGrid); clear(this.mainGrid); this.tiles.clear(); this.sync(); }

  onKey(e) {
    const dir = e.key === 'j' || e.key === 'ArrowDown' || e.key === 'ArrowRight' ? 1
      : e.key === 'k' || e.key === 'ArrowUp' || e.key === 'ArrowLeft' ? -1 : 0;
    if (!dir) return;
    const els = [...this.root.querySelectorAll('.tile[data-path]')];
    if (!els.length) return;
    const i = els.indexOf(document.activeElement);
    const n = i < 0 ? (dir > 0 ? 0 : els.length - 1) : Math.min(els.length - 1, Math.max(0, i + dir));
    els[n].focus();
    e.preventDefault();
  }
}
