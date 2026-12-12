/* SPDX-License-Identifier: Apache-2.0 */
// Small DOM helpers: element builder, inline SVG icons, number and time
// formatting, toasts, tooltips and the context menu. No dependencies.

const SVGNS = 'http://www.w3.org/2000/svg';

export function h(tag, props, ...kids) {
  const el = document.createElement(tag);
  if (props) {
    for (const [k, v] of Object.entries(props)) {
      if (v == null || v === false) continue;
      if (k === 'class') el.className = v;
      else if (k.startsWith('on') && typeof v === 'function') el.addEventListener(k.slice(2), v);
      else if (v === true) el.setAttribute(k, '');
      else el.setAttribute(k, v);
    }
  }
  append(el, kids);
  return el;
}

export function append(el, kids) {
  for (const k of kids) {
    if (k == null || k === false) continue;
    if (Array.isArray(k)) append(el, k);
    else el.append(k instanceof Node ? k : document.createTextNode(String(k)));
  }
  return el;
}

export function clear(el) {
  while (el.firstChild) el.removeChild(el.firstChild);
  return el;
}

// ---- icons: drawn for Stele, 24 px grid, 1.5 px stroke, round caps ----------

const ICONS = {
  search: '<circle cx="11" cy="11" r="6.5"/><path d="M16 16l4.5 4.5"/>',
  pause: '<path d="M9 6v12M15 6v12"/>',
  play: '<path d="M8 5.5v13l10-6.5z"/>',
  sliders: '<path d="M4 7h8M18 7h2M4 17h2M12 17h8"/><circle cx="15" cy="7" r="2.2"/><circle cx="9" cy="17" r="2.2"/>',
  x: '<path d="M6 6l12 12M18 6L6 18"/>',
  copy: '<rect x="9" y="9" width="11" height="11" rx="2.5"/><path d="M15 9V7.5A2.5 2.5 0 0 0 12.5 5h-5A2.5 2.5 0 0 0 5 7.5v5A2.5 2.5 0 0 0 7.5 15H9"/>',
  pin: '<path d="M12 16.5V21M8.5 4h7l-1 5.5 3 3.5H6.5l3-3.5z"/>',
  chevron: '<path d="M6 9.5l6 6 6-6"/>',
  check: '<path d="M5 12.5l4.5 4.5L19 7.5"/>',
  alert: '<path d="M12 4.5l9 15.5H3z"/><path d="M12 10v4.5M12 17.4h.01"/>',
  info: '<circle cx="12" cy="12" r="8.5"/><path d="M12 11v5M12 8h.01"/>',
  download: '<path d="M12 4v11M7.5 10.5L12 15l4.5-4.5M5 20h14"/>',
  upload: '<path d="M12 15V4M7.5 8.5L12 4l4.5 4.5M5 20h14"/>',
  prev: '<path d="M6.5 5v14M18 5.5v13L9 12z"/>',
  next: '<path d="M17.5 5v14M6 5.5v13L15 12z"/>',
  back: '<path d="M15 6l-6 6 6 6"/>',
  fwd: '<path d="M9 6l6 6-6 6"/>',
  board: '<rect x="4" y="4" width="7" height="9" rx="2"/><rect x="13" y="4" width="7" height="5" rx="2"/><rect x="4" y="15" width="7" height="5" rx="2"/><rect x="13" y="11" width="7" height="9" rx="2"/>',
  stream: '<path d="M4 6h16M4 10h12M4 14h16M4 18h10"/>',
  subs: '<circle cx="9" cy="9" r="3.2"/><path d="M3.5 19c.6-3.4 2.9-5.2 5.5-5.2s4.9 1.8 5.5 5.2M16 6.4a3 3 0 0 1 0 5.2M18 14.2c1.6.7 2.6 2.2 2.9 4.3"/>',
  persist: '<ellipse cx="12" cy="6.5" rx="7" ry="2.8"/><path d="M5 6.5v11c0 1.5 3.1 2.8 7 2.8s7-1.3 7-2.8v-11M5 12c0 1.5 3.1 2.8 7 2.8s7-1.3 7-2.8"/>',
  bridge: '<path d="M3 17c0-5 4-8 9-8s9 3 9 8M3 17h18M7.5 17v-4M12 17V9M16.5 17v-4"/>',
  replay: '<path d="M4.5 12a7.5 7.5 0 1 0 2.4-5.5M4.5 4.5V8H8"/><path d="M10.5 9.5v5l4-2.5z"/>',
  menu: '<path d="M4 7h16M4 12h16M4 17h16"/>',
};

const iconCache = new Map();
export function icon(name, size = 16) {
  let tpl = iconCache.get(name);
  if (!tpl) {
    tpl = document.createElementNS(SVGNS, 'svg');
    tpl.setAttribute('viewBox', '0 0 24 24');
    tpl.setAttribute('fill', 'none');
    tpl.setAttribute('stroke', 'currentColor');
    tpl.setAttribute('stroke-width', '1.5');
    tpl.setAttribute('stroke-linecap', 'round');
    tpl.setAttribute('stroke-linejoin', 'round');
    tpl.setAttribute('aria-hidden', 'true');
    tpl.setAttribute('focusable', 'false');
    tpl.innerHTML = ICONS[name] || '';
    iconCache.set(name, tpl);
  }
  const el = tpl.cloneNode(true);
  el.setAttribute('width', size);
  el.setAttribute('height', size);
  el.classList.add('icon');
  return el;
}

/** A histogram bar. The height is set through the style object because the
 * page's CSP forbids style attributes. */
export function bar(pct, on) {
  const el = document.createElement('i');
  el.className = 'hbar' + (on ? ' on' : '');
  el.style.height = pct + '%';
  return el;
}

export function svgEl(tag, attrs) {
  const el = document.createElementNS(SVGNS, tag);
  for (const [k, v] of Object.entries(attrs || {})) el.setAttribute(k, v);
  return el;
}

// ---- formatting ---------------------------------------------------------------

const THIN = '\u2009';
export function fmtInt(n) {
  if (n == null || !isFinite(n)) return '';
  return Math.round(n).toString().replace(/\B(?=(\d{3})+(?!\d))/g, THIN);
}

export function fmtBytes(n) {
  if (n == null) return '';
  if (n < 1024) return n + ' B';
  const units = ['KiB', 'MiB', 'GiB'];
  let v = n / 1024, i = 0;
  while (v >= 1024 && i < units.length - 1) { v /= 1024; i++; }
  return (v >= 100 ? v.toFixed(0) : v.toFixed(2)) + ' ' + units[i];
}

export function fmtAge(sec) {
  if (sec == null) return '';
  if (sec < 0) sec = 0;
  if (sec < 10) return sec.toFixed(1) + ' s';
  if (sec < 60) return Math.floor(sec) + ' s';
  if (sec < 3600) return Math.floor(sec / 60) + ' m ' + Math.floor(sec % 60) + ' s';
  return Math.floor(sec / 3600) + ' h ' + Math.floor((sec % 3600) / 60) + ' m';
}

export function fmtAgo(sec) {
  return sec == null ? '' : fmtAge(sec) + ' ago';
}

const p2 = (n) => String(n).padStart(2, '0');
export function fmtClock(t, ms = true) {
  if (t == null) return '';
  const d = new Date(t * 1000);
  const base = p2(d.getUTCHours()) + ':' + p2(d.getUTCMinutes()) + ':' + p2(d.getUTCSeconds());
  return ms ? base + '.' + String(d.getUTCMilliseconds()).padStart(3, '0') : base;
}

export function fmtDuration(sec) {
  const s = Math.max(0, Math.round(sec));
  const m = Math.floor(s / 60);
  return m ? m + ' m ' + (s % 60) + ' s' : s + ' s';
}

/** Status pill: tone is ok, wait, pend, warn, crit or idle. The label always
 * says the meaning; the dot only reinforces it. */
export function pill(tone, label, attrs) {
  return h('span', Object.assign({ class: 'pill', 'data-tone': tone }, attrs || {}),
    h('span', { class: 'pill-dot', 'aria-hidden': 'true' }), label);
}

export const OCB_STATE_TONE = { idle: 'ok', pending: 'pend', waiting: 'wait', purged: 'warn', unknown: 'warn' };
export function ocbPill(o) {
  const st = o.unknown ? 'unknown' : o.state;
  const label = o.unknown ? 'unknown (no close seen)' : st[0].toUpperCase() + st.slice(1);
  return pill(OCB_STATE_TONE[st] || 'idle', label, { 'data-state': st });
}

export function ocbMode(o) {
  if (!o.mode) return '';
  return o.mode + (o.opts && o.opts.includes('wait') ? '+wait' : '');
}

// ---- clipboard, toasts ----------------------------------------------------------

export async function copyText(text) {
  try {
    await navigator.clipboard.writeText(text);
    return true;
  } catch (e) {
    const ta = h('textarea', { 'aria-hidden': 'true', class: 'offscreen' });
    ta.value = text;
    document.body.append(ta);
    ta.select();
    let ok = false;
    try { ok = document.execCommand('copy'); } catch (e2) { ok = false; }
    ta.remove();
    return ok;
  }
}

export function toast(message, kind = 'info', opts = {}) {
  const root = document.getElementById('toasts');
  while (root.children.length >= 3) root.firstElementChild.remove();
  const ic = kind === 'error' ? 'alert' : kind === 'success' ? 'check' : kind === 'warning' ? 'alert' : 'info';
  const el = h('div', { class: 'toast toast-' + kind, role: kind === 'error' ? 'alert' : 'status' },
    h('span', { class: 'toast-icon' }, icon(ic, 16)),
    h('span', { class: 'toast-text' }, message),
    opts.action ? h('button', { class: 'btn btn-ghost btn-sm', type: 'button', onclick: opts.action.fn }, opts.action.label) : null,
    h('button', { class: 'icon-btn icon-btn-sm', type: 'button', 'aria-label': 'Dismiss', onclick: () => remove() }, icon('x', 14)));
  const remove = () => {
    if (!el.isConnected) return;
    const a = el.animate ? el.animate([{ opacity: 1 }, { opacity: 0 }], { duration: 150, fill: 'forwards' }) : null;
    if (a) a.onfinish = () => el.remove(); else el.remove();
  };
  root.append(el);
  if (kind !== 'error') setTimeout(remove, opts.ms || 4000);
  return el;
}

// ---- tooltips: inverted, 500 ms in, 0 ms out, also on focus -------------------------

export function initTooltips() {
  const tip = document.getElementById('tooltip');
  let timer = null, target = null;
  const hide = () => {
    clearTimeout(timer);
    timer = null;
    if (target) { target.removeAttribute('aria-describedby'); target = null; }
    tip.hidden = true;
  };
  const show = (el) => {
    const text = el.getAttribute('data-tip');
    if (!text) return;
    target = el;
    tip.textContent = text;
    tip.id = 'tooltip';
    tip.hidden = false;
    el.setAttribute('aria-describedby', 'tooltip');
    const r = el.getBoundingClientRect();
    const tw = tip.offsetWidth, th = tip.offsetHeight;
    let x = Math.min(Math.max(8, r.left + r.width / 2 - tw / 2), innerWidth - tw - 8);
    let y = r.bottom + 8;
    if (y + th > innerHeight - 8) y = r.top - th - 8;
    tip.style.left = x + 'px';
    tip.style.top = y + 'px';
  };
  const arm = (el) => {
    hide();
    timer = setTimeout(() => show(el), 500);
  };
  if (matchMedia('(hover:hover)').matches) {
    document.addEventListener('mouseover', (e) => {
      const el = e.target.closest && e.target.closest('[data-tip]');
      if (el && el !== target) arm(el);
      else if (!el) hide();
    });
    document.addEventListener('mouseout', (e) => {
      if (e.target.closest && e.target.closest('[data-tip]')) hide();
    });
  }
  document.addEventListener('focusin', (e) => {
    const el = e.target.closest && e.target.closest('[data-tip]');
    if (el && el.matches(':focus-visible')) arm(el); else hide();
  });
  document.addEventListener('focusout', hide);
  document.addEventListener('keydown', (e) => { if (e.key === 'Escape') hide(); });
  document.addEventListener('scroll', hide, true);
}

// ---- context menu ----------------------------------------------------------------

let menuEl = null, menuReturn = null;
export function closeMenu() {
  if (!menuEl) return;
  menuEl.remove();
  menuEl = null;
  document.removeEventListener('pointerdown', onOutside, true);
  if (menuReturn && menuReturn.isConnected) menuReturn.focus({ preventScroll: true });
  menuReturn = null;
}
function onOutside(e) {
  if (menuEl && !menuEl.contains(e.target)) closeMenu();
}

/** items: [{label, fn, disabled}]. Anchored at (x, y) viewport pixels. */
export function openMenu(x, y, items, returnTo) {
  closeMenu();
  menuReturn = returnTo || document.activeElement;
  const el = h('div', { class: 'menu', role: 'menu' });
  items.forEach((it) => {
    const b = h('button', { class: 'menu-item', role: 'menuitem', type: 'button', disabled: it.disabled,
      onclick: () => { closeMenu(); it.fn(); } }, it.label);
    el.append(b);
  });
  el.addEventListener('keydown', (e) => {
    const bs = [...el.querySelectorAll('.menu-item:not([disabled])')];
    const i = bs.indexOf(document.activeElement);
    if (e.key === 'ArrowDown') { bs[(i + 1) % bs.length].focus(); e.preventDefault(); }
    else if (e.key === 'ArrowUp') { bs[(i - 1 + bs.length) % bs.length].focus(); e.preventDefault(); }
    else if (e.key === 'Escape') { closeMenu(); e.preventDefault(); e.stopPropagation(); }
    else if (e.key === 'Tab') { closeMenu(); }
    else if (e.key.length === 1) {
      const n = bs.find((b, j) => j > i && b.textContent.toLowerCase().startsWith(e.key.toLowerCase())) ||
                bs.find((b) => b.textContent.toLowerCase().startsWith(e.key.toLowerCase()));
      if (n) n.focus();
    }
  });
  document.getElementById('popover-root').append(el);
  const w = el.offsetWidth, hh = el.offsetHeight;
  el.style.left = Math.max(8, Math.min(x, innerWidth - w - 8)) + 'px';
  el.style.top = Math.max(8, Math.min(y, innerHeight - hh - 8)) + 'px';
  el.querySelector('.menu-item:not([disabled])')?.focus();
  document.addEventListener('pointerdown', onOutside, true);
  return el;
}

export function isMenuOpen() {
  return !!menuEl;
}

/** Tab key stays inside root while it is open. */
export function trapFocus(root) {
  const sel = 'a[href],button:not([disabled]),input:not([disabled]),select,textarea,[tabindex]:not([tabindex="-1"])';
  const handler = (e) => {
    if (e.key !== 'Tab') return;
    const f = [...root.querySelectorAll(sel)].filter((el) => el.offsetParent !== null);
    if (!f.length) { e.preventDefault(); return; }
    const first = f[0], last = f[f.length - 1];
    if (e.shiftKey && (document.activeElement === first || !root.contains(document.activeElement))) {
      last.focus(); e.preventDefault();
    } else if (!e.shiftKey && (document.activeElement === last || !root.contains(document.activeElement))) {
      first.focus(); e.preventDefault();
    }
  };
  root.addEventListener('keydown', handler);
  return () => root.removeEventListener('keydown', handler);
}
