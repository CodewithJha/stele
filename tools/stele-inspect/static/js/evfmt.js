/* SPDX-License-Identifier: Apache-2.0 */
// How events are classified (Stream chips) and summarised (Stream rows, the
// drawer's event log). Shared by several screens.
import { h, fmtBytes, fmtInt } from './dom.js';

export const CATS = [
  { id: 'all', label: 'All kinds' },
  { id: 'writes', label: 'writes' },
  { id: 'deletes', label: 'deletes' },
  { id: 'create', label: 'create/delete' },
  { id: 'truncate', label: 'truncate' },
  { id: 'waitwake', label: 'wait/wake' },
  { id: 'journal', label: 'journal' },
  { id: 'bridge', label: 'bridge' },
  { id: 'limits', label: 'limits' },
];

/** Chip categories an event belongs to. "Deletes" are w events with a
 * non-empty d list (docs/INSPECTOR-UI.md section 6). */
export function categories(ev) {
  switch (ev.k) {
    case 'w': {
      const out = [];
      const hasD = Array.isArray(ev.d) && ev.d.length > 0;
      if (hasD) out.push('deletes');
      if (!hasD || (Array.isArray(ev.a) && ev.a.length > 0)) out.push('writes');
      return out;
    }
    case 'cr': case 'rm': return ['create'];
    case 'tr': return ['truncate'];
    case 'wt': case 'wk': case 'pg': return ['waitwake'];
    case 'j': case 'cp': case 'rc': case 'journal_error': return ['journal'];
    case 'br': case 'map': return ['bridge'];
    case 'lim': return ['limits'];
    default: return [];
  }
}

/** Rows that always show, whatever the chips say: lost events and malformed
 * datagrams are never hidden. */
export function alwaysVisible(ev) {
  return ev.k === 'gap' || ev.k === 'bad';
}

const val = (e, ev, i, redact) => {
  if (ev.vl && ev.vl[i]) return '(' + ev.vl[i] + ' B)';
  if (redact) return '(' + new TextEncoder().encode(e[2]).length + ' B)';
  if (ev.vt && ev.vt[i]) return e[2] + '\u2026 (' + fmtInt(ev.vt[i]) + ' B)';
  return e[2];
};

/** Plain-text summary: used for search and screen readers. */
export function summaryText(ev, redact = false) {
  switch (ev.k) {
    case 'w': {
      const a = (ev.a || []).map((e, i) => e[0] + ':' + e[1] + ':' + val(e, ev, i, redact));
      const d = (ev.d || []).map((n) => '-' + n);
      return a.concat(d).join('  ');
    }
    case 'obj': return 'resync v' + ev.ver + ', ' + (ev.a || []).length + ' attributes' + (ev.np ? ' [n]' : '');
    case 'cr': return 'created ' + (ev.type === 'dir' ? 'directory' : 'object');
    case 'rm': return 'deleted ' + (ev.type === 'dir' ? 'directory' : 'object');
    case 'tr': return 'truncated';
    case 'open': return 'ocb ' + ev.ocb + ' opened by pid ' + ev.pid + ', ' + ev.kind + ', ' + ev.mode +
      (ev.opts && ev.opts.includes('wait') ? '+wait' : '');
    case 'close': return 'ocb ' + ev.ocb + ' closed';
    case 'wt': return 'ocb ' + ev.ocb + ' waiting';
    case 'wk': return 'woke ' + ev.n + (ev.ocbs && ev.ocbs.length ? ' (ocb ' + ev.ocbs.join(', ') + ')' : '');
    case 'pg': return 'ocb ' + ev.ocb + ' purged, ' + fmtBytes(ev.dropped) + ' dropped';
    case 'sync': return (ev.ocbs || []).length + ' descriptors';
    case 'lim': return 'limit ' + ev.key + ' hit (' + ev.err + ')';
    case 'hello': return 'hello pid ' + ev.pid + ' mount ' + ev.mount + ' sync ' + ev.sync + (ev.mode === 'sim' ? ' (simulated)' : '');
    case 'j': return 'fsync ' + ev.rec + ' rec ' + fmtBytes(ev.bytes) + ', journal ' + fmtBytes(ev.size) + ', ' + fmtInt(ev.records) + ' records, gen ' + ev.gen;
    case 'cp': return 'compaction gen ' + ev.gen + ', snapshot ' + fmtBytes(ev.snap) + ', ' + ev.objects + ' objects, ' + ev.ms + ' ms';
    case 'rc': return 'recovery boot ' + ev.boot + ', replayed ' + fmtInt(ev.replayed) + ', torn ' + fmtBytes(ev.torn) + ', ' + ev.result +
      (ev.clean ? '' : ', previous stop not clean');
    case 'journal_error': return ev.op + ' failed: ' + ev.text + ' (errno ' + ev.errno + ')';
    case 'br': return ev.link + ' ' + ev.state + (ev.broker ? ' ' + ev.broker : '') + ', published ' + fmtInt(ev.published) + ', acked ' + fmtInt(ev.acked);
    case 'map': return ev.p + ' ' + ev.attr + ' -> ' + ev.topic;
    case 'gap': return fmtInt(ev.to - ev.from + 1) + (ev.to === ev.from ? ' event' : ' events') + ' lost (seq ' + ev.from + '-' + ev.to + ')';
    case 'bad': return 'malformed event: ' + ev.raw;
    default: return ev.k;
  }
}

/** Rich summary for rows: attribute names dim, values bright. */
export function summaryNodes(ev, redact = false) {
  if (ev.k === 'w') {
    const out = [];
    (ev.a || []).forEach((e, i) => {
      out.push(h('span', { class: 'sum-attr' },
        h('span', { class: 'sum-name' }, e[0]), h('span', { class: 'sum-enc' }, ':' + e[1] + ':'),
        h('span', { class: 'sum-val' }, val(e, ev, i, redact))));
    });
    for (const n of ev.d || []) out.push(h('span', { class: 'sum-attr sum-del' }, h('span', { class: 'sum-name' }, '-' + n)));
    return out;
  }
  return [summaryText(ev, redact)];
}

export function eventMeta(ev) {
  const bits = [];
  if (ev.k === 'w') {
    if (ev.ocb) bits.push('ocb ' + ev.ocb);
    if (ev.pid) bits.push('pid ' + ev.pid);
    if (ev.prio != null) bits.push('prio ' + ev.prio);
    if (ev.np) bits.push('[n]');
  } else if (ev.k === 'open' || ev.k === 'close' || ev.k === 'wt' || ev.k === 'pg') {
    bits.push('ocb ' + ev.ocb);
  }
  return bits.join('  ');
}
