/* SPDX-License-Identifier: Apache-2.0 */
// Search syntax of the inspector (docs/INSPECTOR-UI.md section 5.3).
// Free text matches path, attribute name and value (case-insensitive
// substring). Prefixes narrow it and combine with spaces (logical AND):
//   path:<text>      path contains text
//   attr:<name>      has an attribute with exactly this name (case-insensitive)
//   enc:<encoding>   has an attribute with exactly this encoding
//   changed:<Ns      changed within N seconds (also ms, m, h)

const UNIT = { ms: 0.001, s: 1, m: 60, h: 3600 };

export function parseQuery(text) {
  const terms = [];
  const errors = [];
  for (const tok of (text || '').trim().split(/\s+/).filter(Boolean)) {
    const m = /^(path|attr|enc|changed):(.*)$/i.exec(tok);
    if (!m) { terms.push({ type: 'free', v: tok.toLowerCase() }); continue; }
    const type = m[1].toLowerCase();
    const v = m[2];
    if (!v) continue;                       // still typing the value
    if (type === 'changed') {
      const c = /^<(\d+(?:\.\d+)?)(ms|s|m|h)?$/i.exec(v);
      if (!c) { errors.push('changed: needs the form changed:<10s'); continue; }
      terms.push({ type, v: parseFloat(c[1]) * UNIT[(c[2] || 's').toLowerCase()] });
    } else if (type === 'enc') {
      terms.push({ type, v: v.replace(/^:|:$/g, '').toLowerCase() });
    } else {
      terms.push({ type, v: v.toLowerCase() });
    }
  }
  return { text: text || '', terms, errors, empty: terms.length === 0 };
}

function hasAttr(names, v) {
  for (const n of names) if (n.toLowerCase() === v) return true;
  return false;
}

/** o: model object, now: target seconds. */
export function matchObject(q, o, now) {
  for (const t of q.terms) {
    switch (t.type) {
      case 'path':
        if (!o.path.toLowerCase().includes(t.v)) return false;
        break;
      case 'attr':
        if (!hasAttr(o.attrs.keys(), t.v)) return false;
        break;
      case 'enc': {
        let ok = false;
        for (const a of o.attrs.values()) if (a.enc.toLowerCase() === t.v) { ok = true; break; }
        if (!ok) return false;
        break;
      }
      case 'changed':
        if (o.lastChange == null || now - o.lastChange >= t.v) return false;
        break;
      default: {
        if (o.path.toLowerCase().includes(t.v)) break;
        let ok = false;
        for (const a of o.attrs.values()) {
          if (a.name.toLowerCase().includes(t.v) || (a.vl == null && a.value.toLowerCase().includes(t.v))) { ok = true; break; }
        }
        if (!ok) return false;
      }
    }
  }
  return true;
}

/** ev: stream event; text: its one-line summary (used by free text for events
 * that carry no path or attributes). */
export function matchEvent(q, ev, now, text) {
  const a = Array.isArray(ev.a) ? ev.a : [];
  const d = Array.isArray(ev.d) ? ev.d : [];
  for (const t of q.terms) {
    switch (t.type) {
      case 'path':
        if (!ev.p || !ev.p.toLowerCase().includes(t.v)) return false;
        break;
      case 'attr':
        if (!hasAttr(a.map((e) => e[0]).concat(d), t.v)) return false;
        break;
      case 'enc':
        if (!a.some((e) => e[1].toLowerCase() === t.v)) return false;
        break;
      case 'changed':
        if (typeof ev.t !== 'number' || now - ev.t >= t.v) return false;
        break;
      default: {
        if (ev.p && ev.p.toLowerCase().includes(t.v)) break;
        if (a.some((e) => e[0].toLowerCase().includes(t.v) || (!ev.vl && e[2].toLowerCase().includes(t.v)))) break;
        if (d.some((n) => n.toLowerCase().includes(t.v))) break;
        if (!ev.p && !a.length) {
          const s = typeof text === 'function' ? text() : text;
          if (s && s.toLowerCase().includes(t.v)) break;
        }
        return false;
      }
    }
  }
  return true;
}

/** Descriptor rows (Subscribers): free text over path, pid, ocb, filter, state;
 * path: narrows the path; the other prefixes do not apply and pass. */
export function matchOcb(q, o, now) {
  for (const t of q.terms) {
    if (t.type === 'path') {
      if (!o.path || !o.path.toLowerCase().includes(t.v)) return false;
    } else if (t.type === 'free') {
      const hay = [o.path || '', String(o.pid ?? ''), String(o.ocb), o.filter || '', o.state, o.kind || '']
        .join(' ').toLowerCase();
      if (!hay.includes(t.v)) return false;
    }
  }
  return true;
}
