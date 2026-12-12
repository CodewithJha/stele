/* SPDX-License-Identifier: Apache-2.0 */
// Bridges screen: MQTT and QPP links and the topic map (br and map events).
import { app } from './state.js';
import { h, clear, fmtInt, fmtAgo, pill } from './dom.js';

const STATE_TONE = { connected: 'ok', connecting: 'pend', backoff: 'warn', auth_failed: 'crit', pps_lost: 'crit', off: 'idle' };
const LINKS = [
  { id: 'mqtt', title: 'MQTT' },
  { id: 'qpp', title: 'QPP' },
];

export class BridgesScreen {
  mount(root) {
    this.root = root;
    this.sig = '';
    this.cards = h('div', { class: 'bridge-cards' });
    this.mapEl = h('section', { class: 'card card-wide', 'data-card': 'topics' });
    root.append(h('div', { class: 'screen-head' }, h('h1', { class: 'screen-title' }, 'Bridges')), this.cards, this.mapEl);
    this.render();
  }
  unmount() {}

  render() {
    const m = app.model;
    const now = m.now();
    const brs = [...m.bridges.values()];
    const maps = [...m.maps.values()].sort((a, b) => (a.topic < b.topic ? -1 : a.topic > b.topic ? 1 : 0));
    const sig = JSON.stringify([brs, maps.length, Math.floor(now)]);
    if (sig === this.sig) return;
    this.sig = sig;
    clear(this.cards);
    for (const l of LINKS) {
      const ev = brs.filter((b) => b.link === l.id).sort((a, b) => b.t - a.t)[0];
      this.cards.append(this.card(l, ev, now));
    }
    clear(this.mapEl).append(h('h2', { class: 'card-title' }, 'Topic map'));
    if (!maps.length) {
      this.mapEl.append(h('p', { class: 'dim' }, 'No topic map reported' + (brs.length ? '' : ', the bridge is not running or sends no events') + '.'));
    } else {
      this.mapEl.append(h('div', { class: 'table-wrap' }, h('table', { class: 'tbl topic-tbl' },
        h('thead', null, h('tr', null, ['Object', 'Attribute', 'Topic', 'QoS', 'Retain', 'QPP type'].map((c, i) => h('th', { scope: 'col', class: i === 3 ? 'num-col' : '' }, c)))),
        h('tbody', null, maps.map((x) => h('tr', null,
          h('td', { class: 'mono' }, h('button', { class: 'link mono', type: 'button', onclick: (e) => app.nav.openObject(x.p, e.currentTarget) }, x.p)),
          h('td', { class: 'mono' }, x.attr), h('td', { class: 'mono' }, x.topic),
          h('td', { class: 'mono num num-col' }, String(x.qos)), h('td', null, x.retain ? 'yes' : 'no'),
          h('td', { class: 'mono dim' }, x.qpp_type || '\u2013')))))));
    }
  }

  card(l, ev, now) {
    const card = h('section', { class: 'card bridge-card', 'data-link': l.id, 'aria-label': l.title + ' link' });
    const head = h('div', { class: 'card-head' }, h('h2', { class: 'card-title' }, l.title));
    card.append(head);
    if (!ev) {
      head.append(pill('idle', l.id === 'qpp' ? 'stretch \u00b7 off' : 'no events'));
      card.append(h('p', { class: 'dim' }, l.id === 'qpp'
        ? 'The QPP mirror is a stretch goal and is off. No qpp link events have been received.'
        : 'No mqtt link events have been received. Start stele-bridge to see the broker connection here.'));
      return card;
    }
    const off = ev.state === 'off';
    head.append(pill(STATE_TONE[ev.state] || 'idle', l.id === 'qpp' && off ? 'stretch \u00b7 off' : ev.state.replace(/_/g, ' ')));
    card.append(h('div', { class: 'mono dim bridge-sub' }, [ev.broker, ev.client_id, ev.root].filter(Boolean).join(' \u00b7 ') || '\u00a0'));
    const counters = [['Published', ev.published], ['Acked', ev.acked], ['In flight', ev.inflight], ['Inbound', ev.inbound],
      ['Rejected', ev.rejected], ['Reconnects', ev.reconnects], ['Purges', ev.purges], ['Type conflicts', ev.type_conflicts], ['Stale', ev.stale]];
    card.append(h('dl', { class: 'counters' }, counters.filter((c) => c[1] != null).map(([k, v]) =>
      h('div', { class: 'counter', 'data-k': k.toLowerCase().replace(/ /g, '_') }, h('dt', null, k), h('dd', { class: 'num' }, fmtInt(v))))));
    if (ev.last_error) card.append(h('p', { class: 'bridge-error' }, h('strong', null, 'Last error: '), ev.last_error));
    if (ev.backoff_s) card.append(h('p', { class: 'dim' }, 'Next attempt in ' + ev.backoff_s + ' s'));
    card.append(h('p', { class: 'dim bridge-age num' }, 'Reported ' + fmtAgo(Math.max(0, now - ev.t))));
    return card;
  }

  update() { this.render(); }
  tick() { this.render(); }
  onReset() { this.sig = ''; this.render(); }
}
