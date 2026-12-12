/* SPDX-License-Identifier: Apache-2.0 */
// Object detail drawer (docs/DESIGN.md 4.5, 5.2).
import { app, reduceMotion, shownValue, togglePin } from './state.js';
import { h, clear, icon, pill, ocbPill, ocbMode, fmtAgo, fmtBytes, fmtClock, copyText, toast, trapFocus } from './dom.js';
import { dirname, basename, ppsText } from './model.js';
import { summaryNodes, eventMeta } from './evfmt.js';

const THROTTLE_MS = 250;

export class Drawer {
  constructor() {
    this.root = document.getElementById('drawer-root');
    this.path = null;
    this.el = null;
    this.fromRoute = false;
    this.opener = null;
    this.expanded = new Set();
    this.sigs = {};
    this.lastRender = 0;
    this.dirty = false;
    this.frozen = false;
    this.seen = false;
    this.openedAt = 0;
  }

  isOpen() { return !!this.el && !this.closing; }

  open(path, opts = {}) {
    if (this.el && this.closing) { this.el.remove(); this.el = null; this.closing = false; }
    if (this.el && this.path === path) return;
    const had = this.isOpen();
    if (opts.opener) this.opener = opts.opener;
    if (!had) {
      if (!this.opener) this.opener = document.activeElement;
      this.build();
    }
    this.fromRoute = !!opts.fromRoute;
    this.path = path;
    this.frozen = false;
    this.seen = false;
    this.sigs = {};
    this.expanded = new Set();
    this.openedAt = performance.now();
    this.render(true);
    this.root.querySelector('.drawer').scrollTop = 0;
    const body = this.root.querySelector('.drawer-body');
    if (body) body.scrollTop = 0;
  }

  build() {
    const scrim = h('div', { class: 'scrim', onclick: () => app.nav.closeDrawer() });
    this.titleDir = h('div', { class: 'drawer-dir mono' });
    this.titleName = h('h2', { class: 'drawer-name', id: 'drawer-title' });
    this.flags = h('div', { class: 'drawer-flags' });
    this.ppsPre = h('pre', { class: 'pps mono', tabindex: '0', 'aria-label': 'Object as PPS text' });
    this.attrsBody = h('tbody');
    this.ocbBody = h('div', { class: 'ocb-list' });
    this.logEl = h('ol', { class: 'evlog' });
    const closeBtn = h('button', { class: 'icon-btn', type: 'button', 'aria-label': 'Close details', onclick: () => app.nav.closeDrawer() }, icon('x', 16));
    this.pinBtn = h('button', { class: 'icon-btn', type: 'button', 'aria-label': 'Pin', 'data-tip': 'Pin', onclick: () => { togglePin(this.path); this.refreshPin(); } }, icon('pin', 16));
    const aside = h('aside', { class: 'drawer', role: 'dialog', 'aria-modal': 'true', 'aria-labelledby': 'drawer-title', tabindex: '-1' },
      h('header', { class: 'drawer-head' },
        h('div', { class: 'drawer-titles' }, this.titleDir, this.titleName),
        h('div', { class: 'drawer-actions' },
          h('button', { class: 'icon-btn', type: 'button', 'aria-label': 'Copy path', 'data-tip': 'Copy path',
            onclick: async () => { await copyText(this.path); toast('Copied', 'success'); } }, icon('copy', 16)),
          this.pinBtn, closeBtn)),
      h('div', { class: 'drawer-body' },
        this.flags,
        h('div', { class: 'drawer-cta' }, h('button', { class: 'btn btn-secondary', type: 'button', 'data-act': 'copy-pps',
          onclick: async () => { const o = app.model.objects.get(this.path); if (o) { await copyText(ppsText(o, shownValue)); toast('Copied', 'success'); } } }, 'Copy as PPS text')),
        h('section', { class: 'dsec' }, h('h3', { class: 'dsec-title' }, 'PPS text'), this.ppsPre),
        h('section', { class: 'dsec' }, h('h3', { class: 'dsec-title' }, 'Attributes'),
          h('div', { class: 'table-wrap' }, h('table', { class: 'tbl attrs-tbl' },
            h('thead', null, h('tr', null, ['Name', 'Value', 'Encoding', 'Changed', 'Writes'].map((c, i) => h('th', { scope: 'col', class: i > 2 ? 'num-col' : '' }, c)))),
            this.attrsBody))),
        h('section', { class: 'dsec' }, h('h3', { class: 'dsec-title' }, 'Open descriptors'), this.ocbBody),
        h('section', { class: 'dsec' }, h('h3', { class: 'dsec-title' }, 'Events'), this.logEl)));
    this.el = h('div', { class: 'drawer-layer' }, scrim, aside);
    this.root.append(this.el);
    this.aside = aside;
    this.release = trapFocus(aside);
    document.getElementById('shell').inert = true;
    document.body.classList.add('drawer-open');
    requestAnimationFrame(() => { this.el.classList.add('open'); closeBtn.focus({ preventScroll: true }); });
    this.closing = false;
  }

  close(opts = {}) {
    if (!this.el || this.closing) return;
    this.closing = true;
    const el = this.el;
    el.classList.remove('open');
    this.release && this.release();
    document.getElementById('shell').inert = false;
    document.body.classList.remove('drawer-open');
    const opener = this.opener;
    this.opener = null;
    const done = () => {
      el.remove();
      if (this.el === el) { this.el = null; this.closing = false; this.path = null; }
    };
    setTimeout(done, reduceMotion() ? 150 : 250);
    if (opener && opener.isConnected) opener.focus({ preventScroll: true });
    else document.getElementById('main').focus({ preventScroll: true });
  }

  refreshPin() {
    const pinned = app.pins.has(this.path);
    this.pinBtn.setAttribute('aria-pressed', String(pinned));
    this.pinBtn.setAttribute('aria-label', pinned ? 'Unpin' : 'Pin');
    this.pinBtn.dataset.tip = pinned ? 'Unpin' : 'Pin';
    this.pinBtn.classList.toggle('on', pinned);
  }

  update(info) {
    if (!this.isOpen() || this.frozen) return;
    const m = app.model;
    const relevant = info.touched.has(this.path) || (info.batch && info.batch.some((e) => e.p === this.path)) ||
      (!this.seen && m.objects.has(this.path)) || m.ocbTouched;
    if (!relevant) return;
    this.dirty = true;
    if (performance.now() - this.lastRender >= THROTTLE_MS) this.render();
  }

  tick() {
    if (!this.isOpen()) return;
    if (this.dirty && !this.frozen) this.render();
    this.updateAgo();
  }

  updateAgo() {
    const o = app.model.objects.get(this.path);
    if (!o || this.frozen) return;
    const now = app.model.now();
    for (const td of this.attrsBody.querySelectorAll('td[data-last]')) {
      td.textContent = fmtAgo(Math.max(0, now - parseFloat(td.dataset.last)));
    }
    if (o.deletedAt != null) this.flagsRender(o);
  }

  flagsRender(o) {
    const sig = [o.deletedAt != null, o.partial, o.awaiting, o.np].join();
    const dsig = o.deletedAt != null ? Math.floor((performance.now() - o.deletedHost) / 1000) : '';
    if (this.sigs.flags === sig + dsig) return;
    this.sigs.flags = sig + dsig;
    clear(this.flags);
    if (o.deletedAt != null) {
      this.flags.append(pill('crit', 'Deleted ' + fmtAgo(Math.max(0, (performance.now() - o.deletedHost) / 1000))));
    }
    if (o.partial) this.flags.append(pill('warn', 'partial', { title: 'Seen through write events only; the full object arrives with its next resync' }));
    if (o.awaiting) this.flags.append(pill('idle', 'awaiting resync'));
    if (o.np) this.flags.append(pill('idle', 'not persistent [n]'));
    this.flags.hidden = !this.flags.children.length;
  }

  render(initial) {
    this.dirty = false;
    this.lastRender = performance.now();
    const path = this.path;
    const m = app.model;
    const o = m.objects.get(path);
    this.titleDir.textContent = dirname(path) + '/';
    this.titleName.textContent = basename(path);
    this.refreshPin();
    if (!o) {
      if (!this.seen) this.renderLoading();
      return;
    }
    this.seen = true;
    this.root.querySelector('.drawer-body').classList.remove('loading');
    this.flagsRender(o);
    const text = ppsText(o, shownValue);
    if (this.ppsPre.textContent !== text) this.ppsPre.textContent = text;
    this.renderAttrs(o);
    this.renderOcbs(o);
    this.renderLog();
    if (o.deletedAt != null) this.frozen = true;
  }

  renderLoading() {
    const body = this.root.querySelector('.drawer-body');
    body.classList.add('loading');
    this.ppsPre.textContent = '';
    if (!this.sigs.skel) {
      this.sigs.skel = 1;
      clear(this.attrsBody);
      for (let i = 0; i < 3; i++) this.attrsBody.append(h('tr', { class: 'skel-row', 'aria-hidden': 'true' }, h('td', { colspan: 5 }, h('span', { class: 'skel', 'data-w': String(40 + i * 15) }))));
      clear(this.flags);
      this.flags.hidden = false;
      this.flags.append(h('span', { class: 'drawer-note' }, app.firstBatch ? 'This object has not been seen in the event stream yet.' : 'Waiting for events.'));
    }
  }

  renderAttrs(o) {
    const attrs = [...o.attrs.values()];
    const sig = attrs.map((a) => [a.name, a.enc, a.value, a.vl, a.qual, a.last, a.writes].join('\u0001')).join('\u0002') +
      [...this.expanded].join() + app.prefs.redact;
    if (this.sigs.attrs === sig) return;
    this.sigs.attrs = sig;
    const now = app.model.now();
    clear(this.attrsBody);
    if (!attrs.length) {
      this.attrsBody.append(h('tr', null, h('td', { colspan: 5, class: 'tbl-empty' },
        h('div', null, 'No attributes'), h('code', { class: 'mono hint' }, 'echo "attr::value" >> ' + o.path))));
      return;
    }
    for (const a of attrs) {
      const open = this.expanded.has(a.name);
      const btn = h('button', { class: 'row-toggle', type: 'button', 'aria-expanded': String(open),
        'aria-label': 'History of ' + a.name,
        onclick: () => { if (open) this.expanded.delete(a.name); else this.expanded.add(a.name); this.sigs.attrs = ''; this.render(); } },
      icon('chevron', 14), h('span', { class: 'mono' }, a.name));
      this.attrsBody.append(h('tr', { 'data-attr': a.name },
        h('th', { scope: 'row', class: 'mono' }, btn),
        h('td', { class: 'mono val-cell' }, shownValue(a), a.cut ? h('span', { class: 'cut-hint' }, ' 256 B+ of ' + a.cut + ' B') : null),
        h('td', { class: 'mono' }, ':' + a.enc + ':' + (a.qual ? ' [' + a.qual + ']' : '')),
        h('td', { class: 'num-col num', 'data-last': a.last }, fmtAgo(Math.max(0, now - a.last))),
        h('td', { class: 'num-col num' }, String(a.writes))));
      if (open) {
        this.attrsBody.append(h('tr', { class: 'hist-row' }, h('td', { colspan: 5 },
          h('ol', { class: 'hist' }, a.history.slice().reverse().map((e) => h('li', null,
            h('span', { class: 'mono hist-t num' }, fmtClock(e.t)),
            h('span', { class: 'mono' }, e.vl ? '(' + e.vl + ' B)' : (app.prefs.redact ? '(' + new TextEncoder().encode(e.v).length + ' B)' : e.v))))),
          a.history.length >= 60 ? h('div', { class: 'hint-small' }, 'Showing the last 60 values') : null)));
      }
    }
  }

  renderOcbs(o) {
    const list = app.model.ocbsOf(o.path).sort((a, b) => a.ocb - b.ocb);
    const sig = list.map((x) => [x.key, x.state, x.backlog, x.unknown, x.mode, x.filter].join()).join('|');
    if (this.sigs.ocbs === sig) return;
    this.sigs.ocbs = sig;
    clear(this.ocbBody);
    if (!list.length) { this.ocbBody.append(h('p', { class: 'dim' }, 'No open descriptors reported')); return; }
    for (const x of list) {
      this.ocbBody.append(h('div', { class: 'ocb-row', 'data-ocb': x.ocb },
        h('span', { class: 'mono' }, (new Set(list.map((y) => y.src)).size > 1 ? x.src + ' ' : '') + 'pid ' + (x.pid ?? '?')),
        h('span', { class: 'mono dim' }, 'prio ' + (x.prio ?? '?')),
        h('span', { class: 'mono' }, ocbMode(x) + (x.kind === 'all' ? ' (.all)' : '')),
        h('span', { class: 'mono dim' }, x.filter ? 'f=' + x.filter : ''),
        h('span', { class: 'mono dim num' }, fmtBytes(x.backlog)),
        ocbPill(x)));
    }
  }

  renderLog() {
    const evs = app.model.objEvents.get(this.path) || [];
    const sig = evs.length + ':' + (evs.length ? evs[evs.length - 1].ri : 0) + app.prefs.redact;
    if (this.sigs.log === sig) return;
    this.sigs.log = sig;
    clear(this.logEl);
    if (!evs.length) { this.logEl.append(h('li', { class: 'dim' }, 'No events for this object yet')); return; }
    for (let i = evs.length - 1; i >= 0; i--) {
      const e = evs[i];
      this.logEl.append(h('li', { class: 'evrow' },
        h('span', { class: 'mono ev-t num' }, fmtClock(e.t)),
        h('span', { class: 'mono ev-k' }, e.k),
        h('span', { class: 'mono ev-sum' }, summaryNodes(e, app.prefs.redact)),
        h('span', { class: 'mono dim ev-meta' }, eventMeta(e))));
    }
  }

  step(dir) {
    let paths = [...document.querySelectorAll('.tile[data-path]')].map((t) => t.dataset.path);
    if (!paths.length) paths = app.model.sortedObjects().map((o) => o.path);
    const i = paths.indexOf(this.path);
    if (i < 0 || !paths.length) return;
    const n = paths[Math.min(paths.length - 1, Math.max(0, i + dir))];
    if (n === this.path) return;
    if (app.route.obj) {
      history.replaceState(null, '', '#/board/obj/' + encodeURIComponent(n));
      app.route.obj = n;
    }
    this.open(n, { fromRoute: this.fromRoute });
  }
}
