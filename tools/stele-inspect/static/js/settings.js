/* SPDX-License-Identifier: Apache-2.0 */
// Settings screen: server status, local preferences (docs/INSPECTOR-UI.md section 6).
import { app, savePrefs, DEFAULT_PREFS } from './state.js';
import { h, clear, icon, fmtInt, toast } from './dom.js';

const token = () => (document.querySelector('meta[name="stele-token"]') || {}).content || '';

async function post(body) {
  const r = await fetch('/api/settings', { method: 'POST', cache: 'no-store',
    headers: { 'Content-Type': 'application/json', 'X-Stele-Token': token() }, body: JSON.stringify(body) });
  let out = {};
  try { out = await r.json(); } catch (e) { /* no body */ }
  if (!r.ok) throw new Error(out.error || 'The server refused the change (' + r.status + ')');
  return out;
}

function field(id, label, control, help, error) {
  return h('div', { class: 'field' + (error ? ' has-error' : ''), 'data-field': id },
    h('label', { for: id, class: 'field-label' }, label), control,
    help ? h('div', { class: 'field-help', id: id + '-help' }, help) : null,
    error ? h('div', { class: 'field-error', id: id + '-err', role: 'alert' }, icon('alert', 14), error) : null);
}

function toggle(id, label, help, checked, onchange) {
  const input = h('input', { type: 'checkbox', id, class: 'switch-input', role: 'switch', checked: checked || null,
    'aria-describedby': id + '-help', onchange: () => onchange(input.checked) });
  return h('div', { class: 'field field-switch' },
    h('div', { class: 'switch-text' }, h('label', { for: id, class: 'field-label' }, label), h('div', { class: 'field-help', id: id + '-help' }, help)),
    h('span', { class: 'switch' }, input, h('span', { class: 'switch-track', 'aria-hidden': 'true' }, h('span', { class: 'switch-knob' }))));
}

function select(id, options, value, onchange) {
  const el = h('select', { id, class: 'input' }, options.map(([v, l]) => h('option', { value: v, selected: String(v) === String(value) ? true : null }, l)));
  el.addEventListener('change', () => onchange(el.value));
  return el;
}

export class SettingsScreen {
  mount(root) {
    this.root = root;
    this.sig = '';
    this.conn = h('section', { class: 'card settings-card', 'aria-labelledby': 'set-conn' });
    this.disp = h('section', { class: 'card settings-card', 'aria-labelledby': 'set-disp' });
    root.append(h('div', { class: 'screen-head' }, h('h1', { class: 'screen-title' }, 'Settings')),
      h('div', { class: 'settings' }, this.conn, this.disp));
    this.buildDisplay();
    this.buildConnection();
    app.nav.pollStatus().then(() => this.buildConnection(true));
  }
  unmount() {}

  buildConnection(refresh) {
    const st = app.status;
    if (!st) { clear(this.conn).append(h('h2', { class: 'card-title', id: 'set-conn' }, 'Connection'), h('p', { class: 'dim' }, 'Waiting for the server status.')); return; }
    const sig = JSON.stringify([st.label, st.udp, st.lost, st.malformed, st.buffer.capacity, st.received > 0, app.model.sources.size]);
    if (!refresh && sig === this.sig) return;
    if (this.sig && this.conn.contains(document.activeElement) && document.activeElement.tagName === 'INPUT') return;
    this.sig = sig;
    clear(this.conn);
    this.conn.append(h('h2', { class: 'card-title', id: 'set-conn' }, 'Connection'));

    const udp = h('input', { id: 'set-udp', class: 'input mono', type: 'text', value: st.udp || '', disabled: st.udp ? null : true, placeholder: st.udp ? null : 'Not listening (replay source)',
      'aria-describedby': 'set-udp-help', autocomplete: 'off', spellcheck: 'false' });
    const label = h('input', { id: 'set-label', class: 'input', type: 'text', value: st.label || '', maxlength: 64, autocomplete: 'off' });
    const serial = h('input', { id: 'set-serial', class: 'input mono', type: 'text', value: '', disabled: true, placeholder: 'Not available in this build' });
    const bufSel = h('input', { id: 'set-sbuf', class: 'input mono num', type: 'number', min: 100, max: 1000000, step: 100, value: st.buffer.capacity });
    const msg = h('div', { class: 'form-msg', role: 'status' });
    const apply = h('button', { class: 'btn btn-primary', type: 'button' }, 'Apply');
    apply.addEventListener('click', async () => {
      const body = {};
      if (st.udp && udp.value.trim() !== st.udp) body.udp = udp.value.trim();
      if (label.value.trim() !== st.label) body.label = label.value.trim();
      if (Number(bufSel.value) !== st.buffer.capacity) body.buffer = Number(bufSel.value);
      if (!Object.keys(body).length) { msg.textContent = 'Nothing changed'; return; }
      apply.setAttribute('aria-busy', 'true');
      try {
        app.status = await post(body);
        app.label = app.status.label;
        toast('Settings applied', 'success');
        msg.textContent = '';
        this.buildConnection(true);
      } catch (e) {
        clear(msg).append(h('span', { class: 'field-error' }, icon('alert', 14), e.message));
      } finally { apply.removeAttribute('aria-busy'); }
    });
    this.conn.append(
      field('set-udp', 'UDP listen address', udp, 'host:port the event stream is received on. Changing it rebinds the socket.'),
      field('set-serial', 'Serial device', serial, 'Serial input is not part of this build. Use UDP or --replay.'),
      field('set-label', 'Label', label, 'Shown in the connection pill and written to exported recordings.'),
      field('set-sbuf', 'Server buffer, events', bufSel, 'Newest events kept by the server. Reconnecting clients can catch up from this buffer.'),
      h('div', { class: 'form-actions' }, apply, msg));

    const srcs = [...app.model.sources.values()];
    const lost = st.lost || {};
    const rows = srcs.map((s) => ({ src: s.src, lost: lost[s.src] || 0, skew: s.skew }));
    for (const k of Object.keys(lost)) if (!rows.some((r) => r.src === k)) rows.push({ src: k, lost: lost[k], skew: null });
    const total = st.lost_total || 0;
    this.conn.append(h('h3', { class: 'card-sub' }, 'Sources'),
      rows.length ? h('div', { class: 'table-wrap' }, h('table', { class: 'tbl', 'data-tbl': 'sources' },
        h('thead', null, h('tr', null, h('th', { scope: 'col' }, 'Source'), h('th', { scope: 'col', class: 'num-col' }, 'Lost datagrams'), h('th', { scope: 'col', class: 'num-col' }, 'Clock skew'))),
        h('tbody', null, rows.map((r) => h('tr', { 'data-src': r.src },
          h('th', { scope: 'row', class: 'mono' }, r.src),
          h('td', { class: 'mono num num-col', 'data-k': 'lost' }, fmtInt(r.lost)),
          h('td', { class: 'mono num num-col', 'data-k': 'skew' }, r.skew == null ? '\u2013' : (r.skew >= 0 ? '+' : '\u2212') + Math.abs(r.skew).toFixed(3) + ' s')))))) :
        h('p', { class: 'dim' }, 'No source has sent events yet.'),
      h('p', { class: 'dim num' }, 'Total lost: ' + fmtInt(total) + ' \u00b7 malformed: ' + fmtInt(st.malformed || 0) + ' \u00b7 received: ' + fmtInt(st.received || 0)),
      h('p', { class: 'dim' }, 'Clock skew is the host receive time minus the target time of the newest event, so it includes network delay.'));
  }

  buildDisplay() {
    const p = app.prefs;
    const set = (k, v) => { p[k] = v; app.nav.applyPrefs(); };
    const stale = h('input', { id: 'set-stale', class: 'input mono num', type: 'number', min: 1, max: 86400, value: p.stale, 'aria-describedby': 'set-stale-help' });
    stale.addEventListener('change', () => {
      const v = Number(stale.value);
      if (!(v >= 1 && v <= 86400)) { stale.setAttribute('aria-invalid', 'true'); return; }
      stale.removeAttribute('aria-invalid'); set('stale', Math.round(v));
    });
    const buf = h('input', { id: 'set-buf', class: 'input mono num', type: 'number', min: 100, max: 200000, step: 1000, value: p.buffer, 'aria-describedby': 'set-buf-help' });
    buf.addEventListener('change', () => {
      const v = Number(buf.value);
      if (!(v >= 100 && v <= 200000)) { buf.setAttribute('aria-invalid', 'true'); return; }
      buf.removeAttribute('aria-invalid'); set('buffer', Math.round(v));
    });
    clear(this.disp).append(h('h2', { class: 'card-title', id: 'set-disp' }, 'Display'),
      field('set-theme', 'Theme', select('set-theme', [['dark', 'Dark'], ['light', 'Light'], ['system', 'Follow system']], p.theme, (v) => set('theme', v)), 'The dark theme is the default.'),
      field('set-motion', 'Reduced motion', select('set-motion', [['follow', 'Follow system'], ['always', 'Always reduce'], ['never', 'Never reduce']], p.motion, (v) => set('motion', v)), 'Reduced motion replaces movement with instant changes.'),
      field('set-stale', 'Stale after, seconds', stale, 'A tile with no change for this long is dimmed.'),
      field('set-buf', 'Browser buffer, events', buf, 'Events this page keeps for Stream and Replay. The newest are kept.'),
      toggle('set-redact', 'Redact values', 'Shows each value as its byte length in the page. Exports from the Stream screen use the same setting.', p.redact, (v) => { set('redact', v); this.refreshExport(); }),
      toggle('set-keys', 'Single-key shortcuts', 'Turn off if letter keys clash with assistive technology.', p.keys, (v) => set('keys', v)),
      toggle('set-announce', 'Announce pinned changes', 'A screen reader hears a summary every 10 seconds.', p.announce, (v) => set('announce', v)),
      h('div', { class: 'form-actions' }, h('button', { class: 'btn btn-secondary', type: 'button', onclick: () => {
        Object.assign(app.prefs, DEFAULT_PREFS); app.nav.applyPrefs(); this.buildDisplay(); toast('Display settings reset', 'info');
      } }, 'Reset display settings')));
  }

  refreshExport() {
    const a = document.querySelector('a[href^="/api/export"]');
    if (a) a.setAttribute('href', '/api/export' + (app.prefs.redact ? '?redact=1' : ''));
  }

  update() {}
  tick() { this.buildConnection(false); }
}
