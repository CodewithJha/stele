/* SPDX-License-Identifier: Apache-2.0 */
// Replay screen: plays a recording inside the page only. Nothing is sent to
// the target (docs/INSPECTOR-UI.md 7.3).
import { app, reduceMotion } from './state.js';
import { h, clear, icon, fmtInt, fmtClock, fmtDuration, copyText, toast } from './dom.js';
import { Model, basename, dirname } from './model.js';
import { categories } from './evfmt.js';

const SPEEDS = [0.25, 0.5, 1, 2, 4, 8, 16];

/** Parses .stelerec text into {header, events} with t, src, seq set. */
export function parseRecording(textData) {
  const lines = textData.split('\n').filter((l) => l.trim());
  if (!lines.length) throw new Error('The file is empty');
  let header;
  try { header = JSON.parse(lines[0]); } catch (e) { throw new Error('Line 1 is not valid JSON'); }
  if (!header || header.stelerec !== 1 || typeof header.t0 !== 'number') throw new Error('Line 1 is not a .stelerec header');
  const label = typeof header.label === 'string' ? header.label : 'replay';
  const events = [];
  const seqs = new Map();
  for (let i = 1; i < lines.length; i++) {
    let ev;
    try { ev = JSON.parse(lines[i]); } catch (e) { throw new Error('Line ' + (i + 1) + ' is not valid JSON'); }
    if (!ev || typeof ev.dt !== 'number' || typeof ev.k !== 'string') throw new Error('Line ' + (i + 1) + ' needs "dt" and "k"');
    const src = typeof ev.src === 'string' ? ev.src : label;
    const seq = (seqs.get(src) || 0) + 1;
    seqs.set(src, seq);
    const out = Object.assign({ v: 1, src, seq, t: header.t0 + ev.dt }, ev);
    delete out.dt;
    out.src = src; out.seq = seq; out.t = header.t0 + ev.dt; out.ri = i; out.rt = out.t;
    events.push(out);
  }
  return { header, events };
}

export class ReplayScreen {
  mount(root) {
    this.root = root;
    this.rec = null;
    this.name = '';
    this.pos = 0;          // events applied
    this.time = 0;         // playhead, seconds since the first event
    this.playing = false;
    this.speed = 1;
    this.model = null;
    this.raf = 0;
    this.last = 0;
    this.countEl = h('span', { class: 'screen-count num' });
    this.body = h('div', { class: 'replay' });
    root.append(h('div', { class: 'screen-head' }, h('h1', { class: 'screen-title' }, 'Replay'), this.countEl), this.body);
    this.renderStart();
  }
  unmount() { cancelAnimationFrame(this.raf); }

  renderStart() {
    clear(this.body);
    this.countEl.textContent = '';
    const input = h('input', { type: 'file', accept: '.stelerec,.jsonl,.ndjson,text/plain', class: 'sr-only', id: 'replay-file',
      onchange: () => { if (input.files[0]) this.loadFile(input.files[0]); } });
    const frozen = app.events.filter((e) => e.k !== 'gap' && e.k !== 'bad' && typeof e.t === 'number');
    this.dropEl = h('div', { class: 'empty-panel drop', 'data-state': 'start' },
      h('div', { class: 'big-zero num' }, '0'),
      h('p', { class: 'empty-line' }, 'No recording loaded'),
      h('p', { class: 'dim' }, 'Open a .stelerec file, or play back the events this page holds. Playback stays in the browser.'),
      h('div', { class: 'btn-row' },
        h('label', { class: 'btn btn-primary', for: 'replay-file', tabindex: '0', role: 'button',
          onkeydown: (e) => { if (e.key === 'Enter' || e.key === ' ') { e.preventDefault(); input.click(); } } }, icon('upload', 16), 'Open recording'),
        h('button', { class: 'btn btn-secondary', type: 'button', disabled: frozen.length ? null : true, 'data-act': 'freeze',
          onclick: () => this.loadEvents(frozen.map((e) => Object.assign({}, e)), 'live buffer') },
        'Use live buffer (' + fmtInt(frozen.length) + ' events)')),
      input);
    for (const ev of ['dragenter', 'dragover']) this.dropEl.addEventListener(ev, (e) => { e.preventDefault(); this.dropEl.classList.add('over'); });
    for (const ev of ['dragleave', 'drop']) this.dropEl.addEventListener(ev, () => this.dropEl.classList.remove('over'));
    this.dropEl.addEventListener('drop', (e) => { e.preventDefault(); if (e.dataTransfer.files[0]) this.loadFile(e.dataTransfer.files[0]); });
    this.body.append(this.dropEl);
  }

  async loadFile(file) {
    try {
      const { events, header } = parseRecording(await file.text());
      this.loadEvents(events, file.name, header);
    } catch (e) {
      toast(file.name + ': ' + e.message, 'error');
    }
  }

  loadEvents(events, name) {
    if (!events.length) { toast('The recording has no events', 'error'); return; }
    this.rec = events;
    this.name = name;
    this.t0 = events[0].t;
    this.dur = Math.max(0.001, events[events.length - 1].t - this.t0);
    this.pos = 0; this.time = 0; this.playing = false;
    this.resetModel();
    this.buildPlayer();
    this.advance(0);
  }

  resetModel() {
    this.model = new Model();
    this.pos = 0;
  }

  buildPlayer() {
    clear(this.body);
    this.playBtn = h('button', { class: 'icon-btn icon-btn-lg', type: 'button', 'aria-label': 'Play', 'data-act': 'play', onclick: () => this.toggle() }, icon('play', 20));
    this.scrub = h('input', { type: 'range', class: 'scrub', min: 0, max: 1000, value: 0, step: 1, 'aria-label': 'Playhead',
      'aria-valuetext': '0 s' });
    this.scrub.addEventListener('input', () => { this.pause(); this.seek((this.scrub.value / 1000) * this.dur); });
    this.timeEl = h('span', { class: 'replay-time num' });
    this.canvas = h('canvas', { class: 'film-canvas', 'aria-hidden': 'true' });
    this.film = h('div', { class: 'film' }, this.canvas);
    this.speedEl = h('div', { class: 'chips', role: 'group', 'aria-label': 'Speed' }, SPEEDS.map((s) => h('button', { class: 'chip' + (s === this.speed ? ' selected' : ''),
      type: 'button', 'data-speed': s, 'aria-pressed': String(s === this.speed), onclick: () => { this.speed = s; this.syncSpeed(); } }, s + 'x')));
    this.stage = h('div', { class: 'replay-stage' });
    const cmd = 'stele-replay -s 1 ' + (/^[\w.\-]+$/.test(this.name) ? this.name : 'recording.stelerec');
    this.body.append(
      h('div', { class: 'card replay-bar' },
        h('div', { class: 'replay-src' }, h('span', { class: 'mono' }, this.name), h('span', { class: 'dim num' }, fmtInt(this.rec.length) + ' events \u00b7 ' + fmtDuration(this.dur))),
        h('div', { class: 'transport' },
          h('button', { class: 'icon-btn', type: 'button', 'aria-label': 'Step back one event', 'data-act': 'back', 'data-tip': 'Step back (,)', onclick: () => this.step(-1) }, icon('prev', 16)),
          this.playBtn,
          h('button', { class: 'icon-btn', type: 'button', 'aria-label': 'Step forward one event', 'data-act': 'fwd', 'data-tip': 'Step forward (.)', onclick: () => this.step(1) }, icon('next', 16)),
          this.timeEl),
        this.film, this.scrub, this.speedEl,
        h('div', { class: 'replay-actions' },
          h('button', { class: 'btn btn-secondary btn-sm', type: 'button', 'data-act': 'export', onclick: () => this.exportSel() }, icon('download', 14), 'Export up to playhead'),
          h('button', { class: 'btn btn-ghost btn-sm', type: 'button', onclick: () => { this.pause(); this.rec = null; this.renderStart(); } }, 'Close recording'))),
      h('div', { class: 'card cmd-card' },
        h('div', { class: 'dim' }, 'Re-inject on the target. This page never sends anything.'),
        h('div', { class: 'cmd-hint' }, h('code', { class: 'mono', 'data-k': 'cmd' }, cmd),
          h('button', { class: 'icon-btn', type: 'button', 'aria-label': 'Copy command', onclick: async () => { await copyText(cmd); toast('Copied', 'success'); } }, icon('copy', 16)))),
      this.stage);
    this.drawFilm();
    this.onResize = () => this.drawFilm();
    window.addEventListener('resize', this.onResize);
  }

  syncSpeed() {
    for (const b of this.speedEl.children) {
      const on = Number(b.dataset.speed) === this.speed;
      b.classList.toggle('selected', on);
      b.setAttribute('aria-pressed', String(on));
    }
  }

  toggle() { if (this.playing) this.pause(); else this.play(); }
  play() {
    if (!this.rec) return;
    if (this.time >= this.dur) this.seek(0);
    this.playing = true; this.last = performance.now();
    this.syncPlay();
    const loop = (now) => {
      if (!this.playing) return;
      const dt = (now - this.last) / 1000;
      this.last = now;
      this.advance(this.time + dt * this.speed);
      if (this.time >= this.dur) { this.pause(); return; }
      this.raf = requestAnimationFrame(loop);
    };
    this.raf = requestAnimationFrame(loop);
  }
  pause() { this.playing = false; cancelAnimationFrame(this.raf); this.syncPlay(); }
  syncPlay() {
    if (!this.playBtn) return;
    clear(this.playBtn).append(icon(this.playing ? 'pause' : 'play', 20));
    this.playBtn.setAttribute('aria-label', this.playing ? 'Pause' : 'Play');
  }

  seek(t) {
    t = Math.min(this.dur, Math.max(0, t));
    if (t < this.time) this.resetModel();
    this.advance(t);
  }

  step(dir) {
    if (!this.rec) return;
    this.pause();
    if (dir > 0) {
      if (this.pos >= this.rec.length) return;
      this.advance(this.rec[this.pos].t - this.t0, true);
    } else {
      const target = Math.max(0, this.pos - 1);
      this.resetModel();
      this.time = 0;
      while (this.pos < target) this.model.apply(this.cooked(this.rec[this.pos++]));
      this.finish(this.pos ? this.rec[this.pos - 1].t - this.t0 : 0);
    }
  }

  cooked(ev) {
    if (!ev._c) ev._c = categories(ev);
    return ev;
  }

  advance(t, inclusive) {
    t = Math.min(this.dur, Math.max(0, t));
    const abs = this.t0 + t;
    while (this.pos < this.rec.length && this.rec[this.pos].t <= abs + (inclusive ? 1e-9 : 0)) this.model.apply(this.cooked(this.rec[this.pos++]));
    this.finish(t);
  }

  finish(t) {
    this.time = t;
    this.model.fixedNow = this.t0 + t;
    this.model.lastT = this.t0 + t;
    this.scrub.value = String(Math.round((t / this.dur) * 1000));
    this.scrub.setAttribute('aria-valuetext', t.toFixed(1) + ' s of ' + this.dur.toFixed(1) + ' s');
    this.timeEl.textContent = t.toFixed(2) + ' s / ' + this.dur.toFixed(2) + ' s \u00b7 event ' + fmtInt(this.pos) + ' of ' + fmtInt(this.rec.length);
    this.countEl.textContent = fmtClock(this.t0 + t);
    this.drawFilm();
    this.renderStage();
  }

  drawFilm() {
    if (!this.film || !this.film.isConnected) return;
    const cv = this.canvas, w = this.film.clientWidth, hgt = this.film.clientHeight;
    if (!w) return;
    const dpr = window.devicePixelRatio || 1;
    cv.width = Math.round(w * dpr); cv.height = Math.round(hgt * dpr);
    const ctx = cv.getContext('2d');
    ctx.setTransform(dpr, 0, 0, dpr, 0, 0);
    const cs = getComputedStyle(document.documentElement);
    const dim = cs.getPropertyValue('--text-tertiary').trim(), on = cs.getPropertyValue('--change').trim();
    const pad = 8, usable = w - pad * 2;
    const B = Math.max(10, Math.floor(usable / 4));
    const bins = new Array(B).fill(0);
    for (const e of this.rec) bins[Math.min(B - 1, Math.floor(((e.t - this.t0) / this.dur) * B))]++;
    const max = Math.max(1, ...bins);
    const headX = pad + (this.time / this.dur) * usable;
    bins.forEach((c, i) => {
      if (!c) return;
      const x = pad + (i / B) * usable;
      const bh = Math.max(3, (c / max) * (hgt - 8));
      ctx.fillStyle = x <= headX ? on : dim;
      ctx.globalAlpha = x <= headX ? 0.9 : 0.5;
      ctx.fillRect(x, hgt - 4 - bh, Math.max(1, usable / B - 1), bh);
    });
    ctx.globalAlpha = 1;
    ctx.fillStyle = cs.getPropertyValue('--text-primary').trim();
    ctx.fillRect(Math.round(headX), 0, 2, hgt);
  }

  renderStage() {
    const m = this.model;
    const objs = m.sortedObjects().filter((o) => o.deletedAt == null);
    const sig = objs.map((o) => o.path + o.attrs.size + [...o.attrs.values()].map((a) => a.value).join('\u0001')).join('|') + m.ocbs.size + app.prefs.redact;
    if (sig === this.stageSig) return;
    this.stageSig = sig;
    clear(this.stage);
    if (!objs.length) { this.stage.append(h('p', { class: 'dim stage-empty' }, 'No objects at this point of the recording')); return; }
    const grid = h('div', { class: 'grid replay-grid' });
    for (const o of objs) {
      const { subs, waiting } = m.counts(o.path);
      grid.append(h('article', { class: 'tile tile-static', 'data-path': o.path },
        h('header', { class: 'tile-head' }, h('div', { class: 'tile-dirrow' }, h('span', { class: 'tile-dir mono' }, dirname(o.path) + '/')),
          h('div', { class: 'tile-namerow' }, h('h3', { class: 'tile-name' }, basename(o.path)))),
        h('dl', { class: 'attrs' }, [...o.attrs.values()].slice(0, 12).map((a) => h('div', { class: 'arow', 'data-attr': a.name },
          h('dt', { class: 'aname mono' }, a.name),
          h('dd', { class: 'aval' }, h('span', { class: 'val mono' }, a.vl ? '(' + a.vl + ' B)' : app.prefs.redact ? '(' + new TextEncoder().encode(a.value).length + ' B)' : a.value),
            h('span', { class: 'enc-badge mono' }, ':' + a.enc + ':'))))),
        h('footer', { class: 'tile-foot' }, h('span', { class: 'subs num' }, subs + (subs === 1 ? ' sub' : ' subs')),
          h('span', { class: 'sep', 'aria-hidden': 'true' }, '\u00b7'), h('span', { class: 'waiting num' }, waiting + ' waiting'))));
    }
    this.stage.append(grid);
  }

  exportSel() {
    const t0 = this.t0;
    const evs = this.rec.slice(0, this.pos);
    const src = (evs[0] && evs[0].src) || 'replay';
    const lines = [JSON.stringify({ stelerec: 1, label: src.split('/')[0], created: new Date(t0 * 1000).toISOString().replace(/\.\d+Z$/, 'Z'), source: 'stele-inspect', t0 })];
    for (const e of evs) {
      const o = { dt: Math.max(0, Math.round((e.t - t0) * 1000) / 1000), k: e.k };
      for (const [k, v] of Object.entries(e)) if (!['v', 'src', 'seq', 't', 'k', 'ri', 'rt', '_c'].includes(k)) o[k] = v;
      lines.push(JSON.stringify(o));
    }
    const a = h('a', { href: URL.createObjectURL(new Blob([lines.join('\n') + '\n'], { type: 'text/plain' })), download: 'selection.stelerec' });
    document.body.append(a); a.click(); a.remove();
    toast('Exported ' + fmtInt(evs.length) + ' events', 'success');
  }

  onKey(e) {
    if (!this.rec) return;
    if (e.key === ' ') { e.preventDefault(); this.toggle(); }
    else if (e.key === '.') this.step(1);
  }
  step_(d) { this.step(d); }
  onPrefs() { this.stageSig = ''; if (this.rec) this.renderStage(); }
  update() {}
}
