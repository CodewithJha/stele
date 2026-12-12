/* SPDX-License-Identifier: Apache-2.0 */
// stele-inspect front end: connection, routing, header, keyboard.
import { app, savePrefs, reduceMotion, setQuery } from './state.js';
import { h, clear, icon, fmtInt, toast, initTooltips, openMenu, closeMenu, isMenuOpen, copyText } from './dom.js';
import { Model } from './model.js';
import { categories } from './evfmt.js';
import { BoardScreen } from './board.js';
import { StreamScreen } from './stream.js';
import { SubscribersScreen } from './subscribers.js';
import { PersistenceScreen } from './persistence.js';
import { BridgesScreen } from './bridges.js';
import { ReplayScreen } from './replay.js';
import { SettingsScreen } from './settings.js';
import { Drawer } from './drawer.js';

const TABS = [
  { id: 'board', label: 'Board', icon: 'board', Screen: BoardScreen },
  { id: 'stream', label: 'Stream', icon: 'stream', Screen: StreamScreen },
  { id: 'subscribers', label: 'Subscribers', icon: 'subs', Screen: SubscribersScreen },
  { id: 'persistence', label: 'Persistence', icon: 'persist', Screen: PersistenceScreen },
  { id: 'bridges', label: 'Bridges', icon: 'bridge', Screen: BridgesScreen },
  { id: 'replay', label: 'Replay', icon: 'replay', Screen: ReplayScreen },
];
const SCREENS = Object.fromEntries(TABS.map((t) => [t.id, t.Screen]));
SCREENS.settings = SettingsScreen;
const $ = (id) => document.getElementById(id);
const RETRY_S = 4;

// ---- preferences -----------------------------------------------------------------

function applyPrefs() {
  const root = document.documentElement;
  let theme = app.prefs.theme;
  if (theme === 'system') theme = matchMedia('(prefers-color-scheme: light)').matches ? 'light' : 'dark';
  root.dataset.theme = theme;
  root.dataset.motion = reduceMotion() ? 'reduce' : 'full';
  const meta = document.querySelector('meta[name="theme-color"]');
  if (meta) meta.content = theme === 'light' ? '#f7f5f3' : '#141414';
  if (app.events.length > app.prefs.buffer) app.events.splice(0, app.events.length - app.prefs.buffer);
}
app.nav.applyPrefs = () => { applyPrefs(); savePrefs(); if (app.screen && app.screen.onPrefs) app.screen.onPrefs(); };
matchMedia('(prefers-reduced-motion: reduce)').addEventListener('change', applyPrefs);
matchMedia('(prefers-color-scheme: light)').addEventListener('change', applyPrefs);

// ---- event intake ----------------------------------------------------------------

const incoming = [];
let framePending = false;
let source = null;
let retryTimer = null;

function schedule() {
  if (!framePending) { framePending = true; requestAnimationFrame(frame); }
}

function frame() {
  framePending = false;
  const t0 = performance.now();
  const batch = incoming.splice(0, 2500);
  ingest(batch);
  const dt = performance.now() - t0;
  app.perf.last = dt;
  app.perf.max = Math.max(app.perf.max, dt);
  app.perf.frames++;
  app.perf.total += dt;
  if (incoming.length) schedule();
}

function commit(rec) {
  rec._c = categories(rec);
  app.events.push(rec);
  app.model.apply(rec);
}

function ingest(batch) {
  if (!batch.length) return;
  const committed = [];
  for (const rec of batch) {
    app.lastRi = rec.ri;
    if (app.paused) app.pending.push(rec);
    else { commit(rec); committed.push(rec); }
  }
  app.firstBatch = true;
  app.conn.lastEventHost = performance.now();
  app.arrivals.push([performance.now(), batch.length]);
  const cap = app.prefs.buffer;
  if (app.events.length > cap + 2000) app.events.splice(0, app.events.length - cap);
  notify(committed, false);
  updatePauseBanner();
}

function notify(committed, silent) {
  const touched = app.model.take();
  app.model.ocbTouched = false;
  if (app.screen) app.screen.update({ batch: committed, touched, silent });
  if (app.drawer) app.drawer.update({ batch: committed, touched, silent });
  updateBanners();
}

function setPaused(p) {
  if (app.paused === p) return;
  app.paused = p;
  const b = $('pause-btn');
  b.setAttribute('aria-pressed', String(p));
  clear(b).append(icon(p ? 'play' : 'pause', 16));
  b.setAttribute('aria-label', p ? 'Resume live updates' : 'Pause live updates');
  b.dataset.tip = p ? 'Resume live updates (p)' : 'Pause live updates (p)';
  if (!p) {
    const recs = app.pending;
    app.pending = [];
    for (const rec of recs) { rec._c = categories(rec); app.events.push(rec); app.model.apply(rec); }
    notify(recs, true);
  }
  updatePauseBanner();
  if (app.screen && app.screen.onPause) app.screen.onPause(p);
}
app.nav.setPaused = setPaused;

function resetData() {
  app.model = new Model();
  app.events = [];
  app.pending = [];
  app.lastRi = 0;
  app.firstBatch = false;
  incoming.length = 0;
  if (app.screen && app.screen.onReset) app.screen.onReset();
}

async function connect() {
  clearTimeout(retryTimer);
  if (source) { source.close(); source = null; }
  try {
    // a restarted server counts indices from 1 again: start over then
    const st = await (await fetch('/api/status', { cache: 'no-store' })).json();
    app.status = st;
    if (st.buffer.last < app.lastRi) resetData();
  } catch (e) {
    return lost();
  }
  source = new EventSource('/api/events?since=' + app.lastRi);
  source.onopen = () => { app.conn.state = 'live'; updateBanners(); };
  source.onmessage = (m) => {
    let rec;
    try { rec = JSON.parse(m.data); } catch (e) { return; }
    incoming.push(rec);
    schedule();
  };
  source.onerror = () => { if (source) { source.close(); source = null; } lost(); };
}

function lost() {
  app.conn.state = 'lost';
  app.conn.retryIn = RETRY_S;
  updateBanners();
  clearTimeout(retryTimer);
  retryTimer = setTimeout(connect, RETRY_S * 1000);
}
app.nav.reconnect = connect;

async function pollStatus() {
  try {
    app.status = await (await fetch('/api/status', { cache: 'no-store' })).json();
  } catch (e) { /* the SSE state handles the banner */ }
}
app.nav.pollStatus = pollStatus;

// ---- banners ---------------------------------------------------------------------

let bannerSig = '';
function updateBanners() {
  const wrap = $('banners');
  const sim = app.model.isSim();
  const sig = [sim, app.conn.state, Math.ceil(app.conn.retryIn)].join('|');
  if (sig === bannerSig) return;
  bannerSig = sig;
  for (const el of [...wrap.querySelectorAll('[data-banner]:not([data-banner="pause"])')]) el.remove();
  if (app.conn.state === 'lost') {
    wrap.prepend(h('div', { class: 'banner banner-error', 'data-banner': 'lost', role: 'alert' },
      h('span', { class: 'banner-icon crit' }, icon('alert', 16)),
      h('span', null, 'Lost connection to stele-inspect server. Retrying in ' + Math.max(1, Math.ceil(app.conn.retryIn)) + ' s.'),
      h('button', { class: 'btn btn-secondary btn-sm', type: 'button', onclick: connect }, 'Retry now')));
  }
  if (sim) {
    wrap.append(h('div', { class: 'banner banner-sim', 'data-banner': 'sim' },
      h('span', { class: 'banner-icon' }, icon('info', 16)),
      h('span', null, h('strong', null, 'Simulated source. '),
        'These events come from stele-sim on this host (hello.mode is "sim"), not from a QNX target.')));
  }
  document.body.classList.toggle('has-banner', wrap.children.length > 0);
}

function updatePauseBanner() {
  const wrap = $('banners');
  let el = wrap.querySelector('[data-banner="pause"]');
  if (!app.paused) { if (el) el.remove(); document.body.classList.toggle('has-banner', wrap.children.length > 0); return; }
  const text = 'Paused \u00b7 ' + fmtInt(app.pending.length) + ' events buffered';
  if (!el) {
    el = h('div', { class: 'banner banner-pause', 'data-banner': 'pause', role: 'status' },
      h('span', { class: 'banner-icon' }, icon('pause', 16)), h('span', { class: 'pause-text num' }, text),
      h('button', { class: 'btn btn-secondary btn-sm', type: 'button', onclick: () => setPaused(false) }, 'Resume'));
    wrap.append(el);
    document.body.classList.add('has-banner');
  } else el.querySelector('.pause-text').textContent = text;
}

// ---- header ------------------------------------------------------------------------

function buildHeader() {
  $('search-icon').append(icon('search', 20));
  $('search-toggle').append(icon('search', 16));
  $('pause-btn').append(icon('pause', 16));
  $('settings-btn').append(icon('sliders', 16));
  const tabs = $('tabs');
  const ind = h('span', { class: 'tab-ind', 'aria-hidden': 'true' });
  tabs.append(ind);
  TABS.forEach((t, i) => {
    tabs.append(h('a', { class: 'tab', role: 'tab', id: 'tab-' + t.id, href: '#/' + t.id, 'data-tab': t.id,
      'aria-selected': 'false', tabindex: '-1' }, t.label));
  });
  tabs.addEventListener('keydown', (e) => {
    const els = [...tabs.querySelectorAll('.tab')];
    const i = els.indexOf(document.activeElement);
    if (i < 0) return;
    let n = -1;
    if (e.key === 'ArrowRight') n = (i + 1) % els.length;
    else if (e.key === 'ArrowLeft') n = (i - 1 + els.length) % els.length;
    else if (e.key === 'Home') n = 0;
    else if (e.key === 'End') n = els.length - 1;
    if (n >= 0) { e.preventDefault(); els[n].focus(); location.hash = '#/' + els[n].dataset.tab; }
  });
  const menu = $('tabs-menu');
  menu.addEventListener('click', () => {
    if (isMenuOpen()) return closeMenu();
    const r = menu.getBoundingClientRect();
    menu.setAttribute('aria-expanded', 'true');
    const el = openMenu(r.left, r.bottom + 8, TABS.map((t) => ({ label: t.label, fn: () => { location.hash = '#/' + t.id; } })), menu);
    new MutationObserver((_, o) => { if (!el.isConnected) { menu.setAttribute('aria-expanded', 'false'); o.disconnect(); } })
      .observe(document.getElementById('popover-root'), { childList: true });
  });
  const bar = $('bottom-bar');
  TABS.forEach((t) => bar.append(h('a', { class: 'bb-item', href: '#/' + t.id, 'data-tab': t.id }, icon(t.icon, 20), h('span', null, t.label))));

  const input = $('search');
  let timer = null;
  input.addEventListener('input', () => {
    clearTimeout(timer);
    timer = setTimeout(() => { setQuery(input.value); syncSearchState(); }, 60);
  });
  input.addEventListener('keydown', (e) => {
    if (e.key === 'Escape') {
      if (input.value) { input.value = ''; setQuery(''); syncSearchState(); } else input.blur();
      e.stopPropagation();
    } else if (e.key === 'Enter') { input.blur(); }
  });
  $('search-toggle').addEventListener('click', () => {
    document.body.classList.add('search-open');
    input.focus();
  });
  input.addEventListener('blur', () => { if (!input.value) document.body.classList.remove('search-open'); });
  $('pause-btn').addEventListener('click', () => setPaused(!app.paused));
}

function syncSearchState() {
  const input = $('search');
  const bad = app.parsed.errors.length > 0;
  input.setAttribute('aria-invalid', String(bad));
  $('search-wrap').classList.toggle('invalid', bad);
  if (bad) input.title = app.parsed.errors[0]; else input.removeAttribute('title');
}

function updateTabs(animate) {
  const id = app.route.screen;
  for (const el of document.querySelectorAll('.tab')) {
    const on = el.dataset.tab === id;
    el.setAttribute('aria-selected', String(on));
    el.tabIndex = on ? 0 : -1;
    el.classList.toggle('active', on);
  }
  for (const el of document.querySelectorAll('.bb-item')) el.classList.toggle('active', el.dataset.tab === id);
  const tab = TABS.find((t) => t.id === id);
  $('tabs-menu').replaceChildren(tab ? tab.label : 'Settings', icon('chevron', 16));
  $('settings-btn').classList.toggle('active', id === 'settings');
  if (id === 'settings') $('settings-btn').setAttribute('aria-current', 'page'); else $('settings-btn').removeAttribute('aria-current');
  placeIndicator(animate);
}

function placeIndicator(animate = true) {
  const ind = document.querySelector('.tab-ind');
  const el = document.querySelector('.tab.active');
  if (!ind) return;
  if (!el) { ind.style.opacity = '0'; return; }
  if (!el.offsetWidth) return;
  ind.style.opacity = '1';
  if (!animate || reduceMotion()) ind.style.transition = 'none';
  else ind.style.transition = '';
  ind.style.width = el.offsetWidth + 'px';
  ind.style.transform = 'translateX(' + el.offsetLeft + 'px)';
}

function tickHeader() {
  const pill = $('conn-pill');
  const now = performance.now();
  app.arrivals = app.arrivals.filter((a) => now - a[0] <= 2000);
  const n = app.arrivals.reduce((s, a) => s + a[1], 0);
  const rate = n / 2;
  let state, label;
  const name = (app.status && app.status.label) || app.label;
  if (app.conn.state === 'lost') { state = 'crit'; label = 'server lost'; }
  else if (app.conn.state === 'connecting') { state = 'idle'; label = 'connecting'; }
  else if (app.conn.lastEventHost == null) { state = 'wait'; label = 'no events yet'; }
  else {
    const age = (now - app.conn.lastEventHost) / 1000;
    if (age >= 30) { state = 'crit'; label = 'no events ' + Math.floor(age) + ' s'; }
    else if (age >= 5) { state = 'warn'; label = 'quiet ' + Math.floor(age) + ' s'; }
    else { state = 'ok'; label = name + ' \u00b7 ' + (app.status && app.status.source === 'replay' ? 'replay' : 'live'); }
  }
  const rateText = (app.conn.lastEventHost != null && state !== 'crit' && state !== 'warn') ? fmtInt(rate) + ' ev/s' : '';
  const sig = state + label + rateText;
  if (pill.dataset.sig !== sig) {
    pill.dataset.sig = sig;
    pill.dataset.state = state;
    clear(pill);
    pill.append(h('span', { class: 'dot dot-' + state, 'aria-hidden': 'true' }), h('span', { class: 'conn-label' }, label));
    if (rateText) pill.append(h('span', { class: 'conn-rate num' }, rateText));
  }
  if (app.conn.state === 'lost' && app.conn.retryIn > 0) app.conn.retryIn = Math.max(0, app.conn.retryIn - 0.5);
  const search = $('search');
  const none = app.conn.state !== 'live' && !app.firstBatch;
  search.disabled = none;
  search.placeholder = none ? 'No data yet' : 'Filter objects, attributes, values';
}

// ---- routing -----------------------------------------------------------------------

let routeToken = 0;
function parseRoute() {
  const m = /^#\/([a-z]+)(?:\/obj\/(.+))?$/.exec(location.hash);
  if (!m || !SCREENS[m[1]]) return { screen: 'board', obj: null };
  let obj = null;
  if (m[2]) { try { obj = decodeURIComponent(m[2]); } catch (e) { obj = null; } }
  return { screen: obj ? 'board' : m[1], obj };
}

async function route() {
  const r = parseRoute();
  const changed = r.screen !== app.route.screen || !app.screen;
  app.route = r;
  updateTabs(true);
  const token = ++routeToken;
  if (changed) {
    const root = $('screen');
    if (app.screen) {
      if (!reduceMotion()) {
        await root.animate([{ opacity: 1 }, { opacity: 0 }], { duration: 120, easing: 'cubic-bezier(.16,1,.3,1)', fill: 'forwards' }).finished.catch(() => {});
        if (token !== routeToken) return;
      }
      app.screen.unmount();
      for (const a of root.getAnimations()) a.cancel();
    }
    clear(root);
    app.screen = new SCREENS[r.screen]();
    app.screen.mount(root);
    document.title = (TABS.find((t) => t.id === r.screen)?.label || 'Settings') + ' \u00b7 stele inspector';
    if (!reduceMotion()) root.animate([{ opacity: 0, translate: '0 8px' }, { opacity: 1, translate: '0 0' }],
      { duration: 200, easing: 'cubic-bezier(.16,1,.3,1)' });
    window.scrollTo(0, 0);
  }
  if (r.obj) app.drawer.open(r.obj, { fromRoute: true });
  else if (app.drawer.isOpen() && app.drawer.fromRoute) app.drawer.close({ fromRoute: true });
}

app.nav.setSearch = (text) => {
  $('search').value = text;
  setQuery(text);
  syncSearchState();
};
app.nav.go = (screen) => { location.hash = '#/' + screen; };
app.nav.openObject = (path, opener) => {
  if (app.route.screen === 'board') {
    app.drawer.opener = opener || document.activeElement;
    location.hash = '#/board/obj/' + encodeURIComponent(path);
  } else app.drawer.open(path, { opener: opener || document.activeElement });
};
app.nav.closeDrawer = () => {
  if (app.route.obj) location.hash = '#/board';
  else app.drawer.close({});
};

// ---- keyboard ----------------------------------------------------------------------

let seq = null;
function onKey(e) {
  if (e.ctrlKey || e.metaKey || e.altKey) return;
  const t = e.target;
  const typing = t && (t.tagName === 'INPUT' || t.tagName === 'TEXTAREA' || t.tagName === 'SELECT' || t.isContentEditable);
  if (e.key === 'Escape') {
    if (document.getElementById('sheet')) { closeSheet(); e.preventDefault(); return; }
    if (isMenuOpen()) return;
    if (app.drawer.isOpen()) { app.nav.closeDrawer(); e.preventDefault(); }
    return;
  }
  if (e.key === 'F10' && e.shiftKey) return;
  if (typing || !app.prefs.keys) { return; }
  if (e.key === '/') { e.preventDefault(); $('search').focus(); return; }
  if (seq === ',' && e.key === 's') { seq = null; app.nav.go('settings'); e.preventDefault(); return; }
  seq = null;
  if (e.key === ',') {
    seq = ',';
    setTimeout(() => { seq = null; }, 1000);
    if (app.route.screen === 'replay' && app.screen.step) { app.screen.step(-1); }
    return;
  }
  if (/^[1-6]$/.test(e.key) && !app.drawer.isOpen()) { app.nav.go(TABS[+e.key - 1].id); return; }
  if (e.key === 'p') { setPaused(!app.paused); return; }
  if (e.key === 't') { cycleTheme(); return; }
  if (e.key === '?') { openSheet(); return; }
  if (app.drawer.isOpen() && (e.key === '[' || e.key === ']')) { app.drawer.step(e.key === ']' ? 1 : -1); e.preventDefault(); return; }
  if (app.screen && app.screen.onKey) app.screen.onKey(e);
}

function cycleTheme() {
  const order = ['system', 'dark', 'light'];
  app.prefs.theme = order[(order.indexOf(app.prefs.theme) + 1) % order.length];
  app.nav.applyPrefs();
  toast('Theme: ' + app.prefs.theme, 'info', { ms: 1500 });
}

const SHORTCUTS = [
  ['1 to 6', 'Board, Stream, Subscribers, Persistence, Bridges, Replay'],
  [', then s', 'Settings'],
  ['/', 'Focus search'],
  ['Esc', 'Close drawer or menu, clear search'],
  ['j / k or arrows', 'Next or previous tile or row'],
  ['Enter', 'Open details'],
  ['[ / ]', 'Previous or next object in the drawer'],
  ['p', 'Pause or resume live updates'],
  ['space, comma, period', 'Replay: play or pause, step back, step forward'],
  ['Shift+F10', 'Context menu on a tile or row'],
  ['t', 'Cycle theme'],
  ['?', 'This sheet'],
];
let sheetReturn = null;
function openSheet() {
  if (document.getElementById('sheet')) return;
  sheetReturn = document.activeElement;
  const el = h('div', { class: 'sheet-scrim', id: 'sheet', onclick: (e) => { if (e.target === el) closeSheet(); } },
    h('div', { class: 'sheet', role: 'dialog', 'aria-modal': 'true', 'aria-labelledby': 'sheet-title' },
      h('div', { class: 'sheet-head' }, h('h2', { id: 'sheet-title', class: 'type-2xl' }, 'Keyboard shortcuts'),
        h('button', { class: 'icon-btn', type: 'button', 'aria-label': 'Close', onclick: closeSheet }, icon('x', 16))),
      h('dl', { class: 'sheet-list' }, SHORTCUTS.map(([k, d]) => [h('dt', null, h('kbd', { class: 'keycap' }, k)), h('dd', null, d)]))));
  document.body.append(el);
  el.querySelector('button').focus();
}
function closeSheet() {
  const el = document.getElementById('sheet');
  if (el) el.remove();
  if (sheetReturn && sheetReturn.isConnected) sheetReturn.focus();
}

// ---- boot --------------------------------------------------------------------------

function boot() {
  applyPrefs();
  initTooltips();
  buildHeader();
  app.drawer = new Drawer();
  document.addEventListener('keydown', onKey);
  window.addEventListener('hashchange', route);
  window.addEventListener('resize', () => placeIndicator(false));
  document.fonts && document.fonts.ready.then(() => placeIndicator(false));
  setInterval(() => {
    tickHeader();
    const gone = app.model.sweep();
    if (gone.length && app.screen) app.screen.update({ batch: [], touched: new Set(gone), silent: false, removed: gone });
    if (app.screen && app.screen.tick) app.screen.tick();
    if (app.drawer) app.drawer.tick();
  }, 500);
  setInterval(pollStatus, 2000);
  setInterval(() => {
    if (!app.prefs.announce) return;
    const now = app.model.now();
    let n = 0;
    for (const p of app.pins) { const o = app.model.objects.get(p); if (o && o.lastChange != null && now - o.lastChange < 10) n++; }
    if (n) $('announcer').textContent = n + ' pinned object' + (n === 1 ? '' : 's') + ' changed in the last 10 seconds';
  }, 10000);
  tickHeader();
  route();
  connect();
  // handles for tests and for people looking at the page in the console
  window.__stele = { app, settled: () => incoming.length === 0 && !framePending };
}

boot();
