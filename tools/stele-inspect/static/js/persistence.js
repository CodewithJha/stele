/* SPDX-License-Identifier: Apache-2.0 */
// Persistence screen: journal state from j, cp, rc and journal_error events.
import { app } from './state.js';
import { h, bar, clear, icon, fmtInt, fmtBytes, fmtAgo, fmtClock, pill } from './dom.js';

function bigStat(id, label, value, unit, note) {
  return h('div', { class: 'stat', 'data-stat': id },
    h('div', { class: 'stat-label' }, label),
    h('div', { class: 'stat-value num' }, h('span', { class: 'stat-num' }, value), unit ? h('span', { class: 'stat-unit' }, unit) : null),
    note ? h('div', { class: 'stat-note' }, note) : null);
}

function byteParts(n) {
  const s = fmtBytes(n);
  const i = s.lastIndexOf(' ');
  return [s.slice(0, i), s.slice(i + 1)];
}

export class PersistenceScreen {
  mount(root) {
    this.root = root;
    this.sig = '';
    this.body = h('div', { class: 'persist' });
    root.append(h('div', { class: 'screen-head' }, h('h1', { class: 'screen-title' }, 'Persistence')), this.body);
    this.render();
  }
  unmount() {}

  render() {
    const m = app.model;
    const now = m.now();
    const entries = [...m.journal.values()];
    const sig = JSON.stringify([entries.map((e) => [e.src, e.nj, e.compactions, e.rcs.length, e.errors.length]), [...m.sources.values()].map((s) => [s.src, s.sync, s.dir]),
      Math.floor(now)]);
    if (sig === this.sig) return;
    this.sig = sig;
    clear(this.body);
    const withHello = [...m.sources.values()].filter((s) => s.sync != null);
    if (!entries.length) {
      const syncNote = withHello.length ? withHello.map((s) => 'sync ' + s.sync + (s.dir ? ', directory ' + s.dir : '')).join('; ') : null;
      this.body.append(h('div', { class: 'empty-panel', 'data-state': 'empty' },
        h('div', { class: 'big-zero num' }, '0'), h('p', { class: 'empty-line' }, 'No journal events yet'),
        syncNote ? h('p', { class: 'dim' }, syncNote) : null,
        h('p', { class: 'dim' }, 'The journal reports after the first persistent write, when steled runs with a journal directory.')));
      return;
    }
    for (const e of entries) this.body.append(this.card(e, now));
  }

  card(e, now) {
    const m = app.model;
    const src = m.sources.get(e.src) || {};
    const j = e.j, cp = e.cp, rc = e.rc;
    const wrap = h('section', { class: 'persist-src', 'data-src': e.src, 'aria-label': 'Journal of ' + e.src });
    wrap.append(h('div', { class: 'persist-head' },
      h('h2', { class: 'card-title' }, e.src),
      h('span', { class: 'mono dim' }, 'sync ' + (src.sync ?? '?')),
      src.dir ? h('span', { class: 'mono dim' }, src.dir) : null));
    if (e.error) {
      const er = e.error;
      wrap.append(h('div', { class: 'banner banner-error inline', role: 'alert', 'data-banner': 'journal-error' },
        h('span', { class: 'banner-icon crit' }, icon('alert', 16)),
        h('span', null, h('strong', null, 'Journal error: '), er.op + ' failed, ' + er.text + ' (errno ' + er.errno + '). ' +
          (e.errors.length > 1 ? e.errors.length + ' errors so far.' : ''))));
    }
    const stats = h('div', { class: 'stats' });
    if (j) {
      const [sz, su] = byteParts(j.size);
      stats.append(bigStat('size', 'Journal size', sz, su),
        bigStat('records', 'Records', fmtInt(j.records)),
        bigStat('gen', 'Generation', String(j.gen)),
        bigStat('fsync', 'Last fsync', fmtAgo(Math.max(0, now - (e.fsyncs[e.fsyncs.length - 1] ?? now))), null,
          'rec ' + j.rec + ', ' + fmtBytes(j.bytes)));
    } else {
      stats.append(bigStat('size', 'Journal size', '\u2013'), bigStat('records', 'Records', '\u2013'), bigStat('gen', 'Generation', cp ? String(cp.gen) : '\u2013'), bigStat('fsync', 'Last fsync', 'none yet'));
    }
    stats.append(bigStat('compactions', 'Compactions', String(e.compactions)),
      bigStat('torn', 'Torn bytes at last start', rc ? fmtInt(rc.torn) : '\u2013', rc ? 'B' : null, rc ? (rc.torn ? 'cut off at recovery' : 'none') : 'no recovery seen'));
    wrap.append(stats);

    const snap = h('section', { class: 'card', 'data-card': 'snapshot' }, h('h3', { class: 'card-title' }, 'Snapshot'));
    if (cp) {
      snap.append(h('dl', { class: 'kv' },
        h('dt', null, 'Generation'), h('dd', { class: 'mono num', 'data-k': 'gen' }, String(cp.gen)),
        h('dt', null, 'Snapshot size'), h('dd', { class: 'mono num', 'data-k': 'snap' }, fmtBytes(cp.snap)),
        h('dt', null, 'Objects'), h('dd', { class: 'mono num', 'data-k': 'objects' }, fmtInt(cp.objects)),
        h('dt', null, 'Duration'), h('dd', { class: 'mono num', 'data-k': 'ms' }, cp.ms + ' ms'),
        h('dt', null, 'Taken'), h('dd', { class: 'mono num' }, fmtClock(cp.t))));
    } else snap.append(h('p', { class: 'dim' }, 'No compaction yet'));

    const cad = h('section', { class: 'card', 'data-card': 'fsync' }, h('h3', { class: 'card-title' }, 'fsync cadence'));
    cad.append(this.cadence(e, now));

    const hist = h('section', { class: 'card card-wide', 'data-card': 'recovery' }, h('h3', { class: 'card-title' }, 'Recovery history'));
    if (e.rcs.length) {
      hist.append(h('div', { class: 'table-wrap' }, h('table', { class: 'tbl' },
        h('thead', null, h('tr', null, ['Boot', 'Generation', 'Replayed', 'Torn', 'Result', 'Previous stop'].map((c, i) => h('th', { scope: 'col', class: i === 1 || i === 2 || i === 3 ? 'num-col' : '' }, c)))),
        h('tbody', null, e.rcs.slice().reverse().map((r) => h('tr', { 'data-boot': r.boot },
          h('td', { class: 'mono num' }, String(r.boot)), h('td', { class: 'mono num num-col' }, String(r.gen)),
          h('td', { class: 'mono num num-col' }, fmtInt(r.replayed)), h('td', { class: 'mono num num-col' }, fmtBytes(r.torn)),
          h('td', null, pill(r.result === 'ok' || r.result === 'clean' ? 'ok' : 'warn', r.result)),
          h('td', null, pill(r.clean ? 'ok' : 'warn', r.clean ? 'clean' : 'not clean'))))))));
    } else hist.append(h('p', { class: 'dim' }, 'No recovery seen in this session'));
    wrap.append(h('div', { class: 'persist-grid' }, snap, cad, hist));
    return wrap;
  }

  cadence(e, now) {
    const S = 60, B = 30, bin = S / B;
    const counts = new Array(B).fill(0);
    for (let i = e.fsyncs.length - 1; i >= 0; i--) {
      const age = now - e.fsyncs[i];
      if (age >= S) break;
      if (age >= 0) counts[B - 1 - Math.floor(age / bin)]++;
    }
    const max = Math.max(1, ...counts);
    const total = counts.reduce((a, b) => a + b, 0);
    const bars = h('div', { class: 'hist-bars small', role: 'img', 'aria-label': total + ' fsyncs in the last 60 seconds' });
    counts.forEach((c) => bars.append(bar(c ? Math.max(6, (c / max) * 100) : 2, c)));
    return h('div', null, bars, h('div', { class: 'hist-axis num' }, h('span', null, '-60 s'), h('span', null, 'now')),
      h('div', { class: 'hist-note num' }, total ? fmtInt(total) + ' fsyncs in the last 60 s' : 'No fsync in the last 60 s'));
  }

  update() { this.render(); }
  tick() { this.render(); }
  onReset() { this.sig = ''; this.render(); }
}
