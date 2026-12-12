/* SPDX-License-Identifier: Apache-2.0 */
// Subscribers screen: one row per open descriptor (docs/INSPECTOR-UI.md section 6).
import { app } from './state.js';
import { h, bar, clear, icon, svgEl, pill, ocbPill, ocbMode, fmtInt, fmtBytes, fmtAgo } from './dom.js';
import { matchOcb } from './query.js';

const STATES = ['all', 'idle', 'pending', 'waiting', 'purged'];
const HIST_S = 60;
const COLS = [
  { id: 'path', label: 'Object', get: (o) => o.path || '' },
  { id: 'pid', label: 'Client', get: (o) => o.pid ?? -1, num: true },
  { id: 'prio', label: 'Prio', get: (o) => o.prio ?? -1, num: true },
  { id: 'mode', label: 'Mode', get: (o) => ocbMode(o) },
  { id: 'state', label: 'State', get: (o) => (o.unknown ? 'unknown' : o.state) },
  { id: 'backlog', label: 'Backlog', get: (o) => o.backlog || 0, num: true },
  { id: 'wakes', label: 'Wakes, last 60 s', get: (o, now) => wakesIn(o, now, HIST_S), num: true },
  { id: 'last', label: 'Last wake', get: (o) => (o.wakes.length ? o.wakes[o.wakes.length - 1] : -1), num: true },
];

function wakesIn(o, now, s) {
  let n = 0;
  for (let i = o.wakes.length - 1; i >= 0 && o.wakes[i] >= now - s; i--) n++;
  return n;
}

function wakeSpark(o, now) {
  const B = 12, W = 72, H = 16, step = HIST_S / B;
  const counts = new Array(B).fill(0);
  for (let i = o.wakes.length - 1; i >= 0; i--) {
    const age = now - o.wakes[i];
    if (age >= HIST_S) break;
    if (age >= 0) counts[B - 1 - Math.floor(age / step)]++;
  }
  const max = Math.max(1, ...counts);
  const svg = svgEl('svg', { viewBox: '0 0 ' + W + ' ' + H, width: W, height: H, role: 'img',
    'aria-label': counts.reduce((a, b) => a + b, 0) + ' wakes in the last 60 seconds' });
  counts.forEach((c, i) => {
    const bh = c ? Math.max(2, (c / max) * (H - 2)) : 1;
    svg.append(svgEl('rect', { x: i * (W / B) + 1, y: H - bh, width: W / B - 2, height: bh, rx: 1, fill: 'currentColor',
      opacity: c ? 0.8 : 0.25 }));
  });
  return svg;
}

export class SubscribersScreen {
  mount(root) {
    this.root = root;
    this.sort = { id: 'path', dir: 1 };
    this.sig = '';
    this.countEl = h('span', { class: 'screen-count num' });
    this.chipsEl = h('div', { class: 'chips', role: 'group', 'aria-label': 'Descriptor state' });
    this.head = h('tr');
    this.body = h('tbody');
    this.histEl = h('div', { class: 'hist-bars', role: 'img' });
    this.histNote = h('div', { class: 'hist-note num' });
    this.emptyEl = h('div', { class: 'empty-panel', hidden: true },
      h('div', { class: 'big-zero num' }, '0'), h('p', { class: 'empty-line' }, 'No open descriptors reported'),
      h('p', { class: 'dim' }, 'Descriptors appear when a client opens an object with steled running.'));
    this.table = h('table', { class: 'tbl subs-tbl' }, h('thead', null, this.head), this.body);
    this.histCard = h('section', { class: 'card hist-card', 'aria-label': 'Wake histogram, last 60 seconds' },
      h('div', { class: 'card-head' }, h('h2', { class: 'card-title' }, 'Wakes per second'), h('span', { class: 'dim' }, 'last 60 s')),
      this.histEl, h('div', { class: 'hist-axis num' }, h('span', null, '-60 s'), h('span', null, '-30 s'), h('span', null, 'now')), this.histNote);
    root.append(h('div', { class: 'screen-head' }, h('h1', { class: 'screen-title' }, 'Subscribers'), this.countEl),
      this.chipsEl, this.histCard, h('div', { class: 'table-wrap card-flush' }, this.table), this.emptyEl);
    this.buildHead();
    this.render(true);
  }
  unmount() {}

  buildHead() {
    clear(this.head);
    for (const c of COLS) {
      const on = this.sort.id === c.id;
      this.head.append(h('th', { scope: 'col', class: c.num ? 'num-col' : '', 'aria-sort': on ? (this.sort.dir > 0 ? 'ascending' : 'descending') : 'none' },
        h('button', { class: 'th-btn', type: 'button', onclick: () => {
          this.sort = { id: c.id, dir: this.sort.id === c.id ? -this.sort.dir : 1 };
          this.buildHead(); this.render(true);
        } }, c.label, on ? h('span', { class: 'sort-mark', 'aria-hidden': 'true' }, this.sort.dir > 0 ? '\u2191' : '\u2193') : null)));
    }
  }

  list(now) {
    const all = app.model.ocbList().filter((o) => !o.stub || o.path === null || true);
    return all.filter((o) => matchOcb(app.parsed, o, now));
  }

  stateOf(o) { return o.unknown ? 'unknown' : o.state; }

  render(force) {
    const now = app.model.now();
    const base = this.list(now);
    const counts = { all: base.length };
    for (const o of base) { const s = this.stateOf(o); counts[s] = (counts[s] || 0) + 1; }
    const f = app.subsFilter;
    const shown = base.filter((o) => f.chip === 'all' || this.stateOf(o) === f.chip);
    const col = COLS.find((c) => c.id === this.sort.id);
    shown.sort((a, b) => {
      const x = col.get(a, now), y = col.get(b, now);
      const r = x < y ? -1 : x > y ? 1 : 0;
      return (r || a.ocb - b.ocb) * this.sort.dir;
    });
    const sig = JSON.stringify([shown.map((o) => [o.key, o.state, o.unknown, o.backlog, o.wakes.length, o.path, o.mode, o.pid]), counts, f.chip, this.sort,
      Math.floor(now)]);
    if (!force && sig === this.sig) return;
    this.sig = sig;
    this.countEl.textContent = fmtInt(base.length) + (base.length === 1 ? ' descriptor' : ' descriptors') +
      ' \u00b7 ' + fmtInt(counts.waiting || 0) + ' waiting';
    this.renderChips(counts);
    clear(this.body);
    const multi = app.model.sources.size > 1 && new Set(base.map((o) => o.src)).size > 1;
    for (const o of shown) {
      const path = o.path || 'unknown object';
      const nowS = now;
      const last = o.wakes.length ? o.wakes[o.wakes.length - 1] : null;
      const tr = h('tr', { 'data-ocb': o.ocb, 'data-state': this.stateOf(o), 'data-src': o.src, class: o.stub ? 'row-stub' : '' },
        h('th', { scope: 'row', class: 'mono cell-path' }, o.path
          ? [h('button', { class: 'link mono', type: 'button', onclick: (e) => app.nav.openObject(o.path, e.currentTarget) }, o.path + (o.kind === 'all' ? '/.all' : '')),
            multi ? h('span', { class: 'dim src-tag mono' }, ' ' + o.src + ' #' + o.ocb) : null]
          : h('span', { class: 'dim', title: 'Reported by sync, but its open event was not seen' }, path + ' (ocb ' + o.ocb + ')')),
        h('td', { class: 'mono num-col' }, o.pid == null ? '\u2013' : String(o.pid)),
        h('td', { class: 'mono num-col' }, o.prio == null ? '\u2013' : String(o.prio)),
        h('td', { class: 'mono' }, ocbMode(o) || '\u2013', o.filter ? h('span', { class: 'dim' }, ' f=' + o.filter) : null),
        h('td', null, ocbPill(o)),
        h('td', { class: 'mono num-col num' }, fmtBytes(o.backlog || 0)),
        h('td', { class: 'num-col' }, h('span', { class: 'spark-cell' }, h('span', { class: 'num wake-count' }, String(wakesIn(o, nowS, HIST_S))), wakeSpark(o, nowS))),
        h('td', { class: 'num-col num' }, last == null ? '\u2013' : fmtAgo(Math.max(0, nowS - last))));
      this.body.append(tr);
    }
    this.table.hidden = shown.length === 0;
    this.emptyEl.hidden = shown.length !== 0 || base.length !== 0 ? true : false;
    if (shown.length === 0 && base.length > 0) {
      this.table.hidden = true;
      this.emptyEl.hidden = false;
      clear(this.emptyEl).append(h('p', { class: 'empty-line' }, 'No descriptors match the filters'));
      this.emptyEl.dataset.k = 'nomatch';
    } else if (shown.length === 0) {
      if (this.emptyEl.dataset.k === 'nomatch') {
        clear(this.emptyEl).append(h('div', { class: 'big-zero num' }, '0'), h('p', { class: 'empty-line' }, 'No open descriptors reported'),
          h('p', { class: 'dim' }, 'Descriptors appear when a client opens an object with steled running.'));
        delete this.emptyEl.dataset.k;
      }
    }
    this.renderHist(now);
  }

  renderChips(counts) {
    const f = app.subsFilter;
    clear(this.chipsEl);
    for (const s of STATES) {
      const on = f.chip === s;
      this.chipsEl.append(h('button', { class: 'chip' + (on ? ' selected' : ''), type: 'button', 'data-chip': s, 'aria-pressed': String(on),
        onclick: () => { f.chip = s; this.render(true); } },
      s === 'all' ? 'All' : s[0].toUpperCase() + s.slice(1), h('span', { class: 'chip-count num' }, fmtInt(counts[s] || 0))));
    }
  }

  renderHist(now) {
    const bins = new Array(HIST_S).fill(0);
    let total = 0;
    const w = app.model.wakes;
    for (let i = w.length - 1; i >= 0; i--) {
      const age = now - w[i];
      if (age >= HIST_S) break;
      if (age >= 0) { bins[HIST_S - 1 - Math.floor(age)]++; total++; }
    }
    const max = Math.max(1, ...bins);
    clear(this.histEl);
    bins.forEach((c, i) => this.histEl.append(bar(c ? Math.max(4, (c / max) * 100) : 2, c)));
    this.histEl.setAttribute('aria-label', total + ' wakes in the last 60 seconds, peak ' + max + ' per second');
    this.histNote.textContent = total ? fmtInt(total) + ' wakes \u00b7 peak ' + fmtInt(max) + ' per second' : 'No wakes in the last 60 s';
  }

  update() { if (this.dirtyAt === undefined || performance.now() - this.dirtyAt > 200) { this.dirtyAt = performance.now(); this.render(false); } }
  tick() { this.render(false); }
  onQuery() { this.render(true); }
  onReset() { this.render(true); }
}
