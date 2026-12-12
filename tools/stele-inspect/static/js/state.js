/* SPDX-License-Identifier: Apache-2.0 */
// Shared state of the inspector page. One mutable singleton: the live model,
// the event buffer, preferences and the filters each screen keeps.
import { Model } from './model.js';
import { parseQuery } from './query.js';

export const DEFAULT_PREFS = {
  theme: 'dark',        // dark | light | system
  motion: 'follow',     // follow | always | never
  stale: 600,           // seconds without a change before a tile is shown as stale
  redact: false,
  buffer: 50000,
  keys: true,           // single-letter shortcuts (WCAG 2.1.4)
  announce: false,      // announce pinned changes to screen readers
};

function load(key, fallback) {
  try {
    const v = JSON.parse(localStorage.getItem(key));
    return v == null ? fallback : v;
  } catch (e) {
    return fallback;
  }
}

function decodeLabel(raw) {
  try { return decodeURIComponent(raw || '') || 'target'; } catch (e) { return raw || 'target'; }
}

export const app = {
  model: new Model(),
  events: [],           // committed event records (newest last), trimmed to prefs.buffer
  pending: [],          // records received while paused
  paused: false,
  lastRi: 0,
  firstBatch: false,    // at least one event has arrived
  query: '',
  parsed: parseQuery(''),
  prefs: Object.assign({}, DEFAULT_PREFS, load('stele.prefs', {})),
  pins: new Set(load('stele.pins', [])),
  hiddenDirs: new Set(load('stele.hiddenDirs', [])),
  status: null,         // last GET /api/status
  conn: { state: 'connecting', lastEventHost: null, retryIn: 0 },
  arrivals: [],         // [host ms, count] of recent batches, for the event rate
  perf: { last: 0, max: 0, frames: 0, total: 0 },
  boardFilter: { dir: null, changed: false, nopersist: false },
  streamFilter: { cat: 'all', only: null, win: null, follow: true },
  subsFilter: { chip: 'all' },
  route: { screen: 'board', obj: null },
  nav: {},              // functions installed by app.js: go, openObject, closeDrawer, ...
  screen: null,
  drawer: null,
  label: decodeLabel((document.querySelector('meta[name="stele-label"]') || {}).content),
};

export function savePrefs() {
  try { localStorage.setItem('stele.prefs', JSON.stringify(app.prefs)); } catch (e) { /* private mode */ }
}
export function savePins() {
  try { localStorage.setItem('stele.pins', JSON.stringify([...app.pins])); } catch (e) { /* private mode */ }
  try { localStorage.setItem('stele.hiddenDirs', JSON.stringify([...app.hiddenDirs])); } catch (e) { /* private mode */ }
}

export function reduceMotion() {
  const m = app.prefs.motion;
  if (m === 'always') return true;
  if (m === 'never') return false;
  return matchMedia('(prefers-reduced-motion: reduce)').matches;
}

/** The value text of an attribute as the UI may show it (redaction, cut). */
export function shownValue(a) {
  if (a.vl) return '(' + a.vl + ' B)';
  if (app.prefs.redact) return '(' + new TextEncoder().encode(a.value).length + ' B)';
  return a.value;
}

export function togglePin(path) {
  if (app.pins.has(path)) app.pins.delete(path); else app.pins.add(path);
  savePins();
  if (app.screen && app.screen.onPins) app.screen.onPins(path);
}

export function setQuery(text) {
  app.query = text;
  app.parsed = parseQuery(text);
  if (app.screen && app.screen.onQuery) app.screen.onQuery();
}

export const ENC_NAMES = { '': 'text', n: 'numeric', b: 'boolean', json: 'JSON', c: 'character', b64: 'base64' };
export function encLabel(enc) {
  return 'encoding ' + (enc || 'none') + (ENC_NAMES[enc] ? ', ' + ENC_NAMES[enc] : '');
}
