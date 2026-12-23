// SPDX-License-Identifier: MPL-2.0
// The dub-plate press: a MIDI file (or a bass-and-drums part and a chord chart) made into a DUB CLASH dub plate, the
// pattern record of app/engine/plate.h, sent to an FM-1 over SysEx or saved as a .dubplate.json package. All the work
// is here in the browser: the FM-1 only checks the record and plays it with its own groove voices.
// Pure functions (no DOM): tests/dubplate_test.mjs runs them under Node.
//
// Nothing of a source file is kept but the notes made from it. A file's terms are the user's to give; they travel
// in the package's manifest, never into the record (or the firmware).

export const STEPS = 16, MAX_BARS = 8, HEAD = 26, BAR_BYTES = 66, VERSION = 1;
export const GB_REST = 0, GB_TIE = 1, GB_SLIDE = 0x80;
export const LANES = ["kick", "snare", "hat", "shaker", "block", "timbale"];
export const WAVE = { sine: 0, saw: 1 };
export const SYSEX_ID = [0x7D, 0x53, 0x43, 0x50];          // 7D (non-commercial) 'S' 'C' 'P'
export const CMD = { BEGIN: 1, DATA: 2, END: 3, SELECT: 4, RECALL: 5, CLEAR: 6, REPLY: 0x10 };
export const STATUS = ["ok", "wrong size", "not a plate", "damaged (CRC)", "a value out of range", "busy: try again",
                       "out of order", "no plate in"];
export const NAMES = ["C", "C#", "D", "Eb", "E", "F", "F#", "G", "Ab", "A", "Bb", "B"];

// ------------------------------------------------------------------------------------------------ Standard MIDI files
export function parseMidi(bytes) {
  const b = bytes instanceof Uint8Array ? bytes : new Uint8Array(bytes);
  let p = 0;
  const u32 = () => (b[p++] << 24 | b[p++] << 16 | b[p++] << 8 | b[p++]) >>> 0, u16 = () => b[p++] << 8 | b[p++];
  const tag = () => String.fromCharCode(b[p++], b[p++], b[p++], b[p++]);
  if (tag() !== "MThd") throw new Error("not a MIDI file");
  const hl = u32(), format = u16(), ntr = u16(), div = u16();
  p = 8 + hl;
  if (div & 0x8000) throw new Error("SMPTE time is not supported");
  const tracks = [];
  let tempo = 500000, sig = [4, 4];
  for (let t = 0; t < ntr && p < b.length; t++) {
    if (tag() !== "MTrk") throw new Error("a damaged track");
    const len = u32(), end = p + len, tr = { name: "", channels: new Set(), program: {}, notes: [] };
    const open = new Map();
    let tick = 0, run = 0;
    const vlq = () => { let v = 0, c; do { c = b[p++]; v = v << 7 | c & 0x7F; } while (c & 0x80 && p < end); return v; };
    while (p < end) {
      tick += vlq();
      let st = b[p];
      if (st & 0x80) p++; else st = run;
      if (st === 0xFF) {
        const ty = b[p++], l = vlq(), d = b.subarray(p, p + l); p += l;
        if (ty === 0x03 && !tr.name) tr.name = new TextDecoder().decode(d);
        else if (ty === 0x51 && l === 3 && tempo === 500000) tempo = d[0] << 16 | d[1] << 8 | d[2];
        else if (ty === 0x58 && l >= 2) sig = [d[0], 1 << d[1]];
        continue;
      }
      if (st === 0xF0 || st === 0xF7) { p += vlq(); continue; }
      run = st;
      const ch = st & 15, hi = st & 0xF0;
      const a = b[p++], c = hi === 0xC0 || hi === 0xD0 ? 0 : b[p++];
      if (hi === 0xC0) { tr.program[ch] = a; continue; }
      if (hi !== 0x90 && hi !== 0x80) continue;
      const key = ch << 8 | a;
      if (hi === 0x90 && c > 0) {
        if (open.has(key)) close(key);
        open.set(key, { t: tick, note: a, vel: c, ch });
        tr.channels.add(ch);
      } else if (open.has(key)) close(key);
      function close(k) { const n = open.get(k); open.delete(k); tr.notes.push({ ...n, dur: Math.max(1, tick - n.t) }); }
    }
    for (const k of [...open.keys()]) { const n = open.get(k); tr.notes.push({ ...n, dur: Math.max(1, tick - n.t) }); }
    p = end;
    tr.notes.sort((x, y) => x.t - y.t || x.note - y.note);
    tracks.push(tr);
  }
  return { format, ppq: div, tempo, bpm: Math.round(60e6 / tempo), sig, tracks };
}

// ------------------------------------------------------------------- General MIDI: a track's role in the groove
// drums: channel 10; bass: programs 32-39; keys (the piano skank): 0-7; organ (skank + bubble): 16-20; lead (the
// guitar voice's line): guitars 24-31, brass 56-63, reeds 64-71, pipes 72-79, synth leads 80-87. Melodica-like
// programs (21 accordion, 22 harmonica, 23 tango accordion) are kept for the FM-1's live melodica: never assigned,
// unless overridden (then the lead line takes them).
export const ROLES = ["drums", "bass", "keys", "organ", "lead", "ignore"];
export function gmRole(prog, ch, melodicaOverride = false) {
  if (ch === 9) return "drums";
  if (prog >= 32 && prog <= 39) return "bass";
  if (prog <= 7) return "keys";
  if (prog >= 16 && prog <= 20) return "organ";
  if (prog >= 21 && prog <= 23) return melodicaOverride ? "lead" : "ignore";
  if ((prog >= 24 && prog <= 31) || (prog >= 56 && prog <= 87)) return "lead";
  return "ignore";
}
// the parts: each track split by channel, its role by GM (overrides: {"track:channel": role})
export function parts(midi, { overrides = {}, melodicaOverride = false } = {}) {
  const out = [];
  midi.tracks.forEach((tr, ti) => {
    for (const ch of tr.channels) {
      const notes = tr.notes.filter((n) => n.ch === ch), prog = tr.program[ch] ?? 0, id = `${ti}:${ch}`;
      out.push({ id, name: tr.name || `track ${ti + 1}`, ch, prog, notes, role: overrides[id] || gmRole(prog, ch, melodicaOverride) });
    }
  });
  return out;
}
const pick = (ps, role) => ps.filter((p) => p.role === role).sort((a, b) => b.notes.length - a.notes.length)[0];

// --------------------------------------------------------------------------------------------- scales and chords
export const MODES = { ionian: [0, 2, 4, 5, 7, 9, 11], dorian: [0, 2, 3, 5, 7, 9, 10], phrygian: [0, 1, 3, 5, 7, 8, 10],
  lydian: [0, 2, 4, 6, 7, 9, 11], mixolydian: [0, 2, 4, 5, 7, 9, 10], aeolian: [0, 2, 3, 5, 7, 8, 10], locrian: [0, 1, 3, 5, 6, 8, 10] };
const PREF = { aeolian: 0.03, dorian: 0.025, ionian: 0.02, mixolydian: 0.015, phrygian: 0, lydian: 0, locrian: -0.05 };
const fifths = (a, b) => { const d = ((a - b) * 7 % 12 + 12) % 12; return Math.min(d, 12 - d); };   // steps round the circle
// candidate keys/modes for a pitch-class weight histogram, best first: diatonic fit (in minus out), then the tonic's
// circle-of-fifths distance from the anchor (the bass's first note), then reggae's usual modes
export function inferScale(hist, anchor = null) {
  const total = hist.reduce((s, v) => s + v, 0) || 1, out = [];
  for (let tonic = 0; tonic < 12; tonic++)
    for (const [mode, iv] of Object.entries(MODES)) {
      const set = new Set(iv.map((i) => (tonic + i) % 12));
      let fit = 0;
      hist.forEach((w, pc) => { fit += set.has(pc) ? w : -w; });
      const near = anchor == null ? 0 : (6 - fifths(tonic, anchor)) / 6 * 0.04 + (tonic === anchor ? 0.06 : 0);
      out.push({ tonic, mode, name: `${NAMES[tonic]} ${mode}`, score: fit / total + near + PREF[mode] });
    }
  return out.sort((a, b) => b.score - a.score);
}
export const QUALITIES = { "": [0, 4, 7], m: [0, 3, 7], dim: [0, 3, 6], sus4: [0, 5, 7], sus2: [0, 2, 7] };
export function parseChord(s) {
  const m = /^\s*([A-Ga-g])([#b]?)(m(?!aj)|min|dim|sus4|sus2|maj)?/.exec(s || "");
  if (!m) throw new Error(`"${s}": not a chord (try Am, G, F#m, Bbsus4)`);
  const root = (NAMES.indexOf(m[1].toUpperCase()) + (m[2] === "#" ? 1 : m[2] === "b" ? 11 : 0)) % 12;
  const q = m[3] === "min" ? "m" : m[3] === "maj" || !m[3] ? "" : m[3];
  return { root, q, name: NAMES[root] + q };
}
// a chord chart: "Am G | F G" (bars by |, else one chord a bar; two in a bar: a half each) -> [[c, c], ...]
export function parseChart(text) {
  const bars = text.includes("|") ? text.split("|") : text.trim().split(/\s+/);
  const out = bars.map((b) => b.trim()).filter(Boolean).map((b) => {
    const cs = b.split(/\s+/).map(parseChord);
    if (cs.length > 2) throw new Error(`"${b}": at most two chords a bar`);
    return cs.length === 1 ? [cs[0], cs[0]] : cs;
  });
  if (!out.length || out.length > MAX_BARS) throw new Error(`1 to ${MAX_BARS} bars of chords`);
  return out;
}
// the chord heard in a half bar (pitch-class weights), completed to a triad: the best-matching root and quality, the
// key's own chords first (a partial chord, two notes or one, is filled out from the key); null: nothing to go on
export function guessChord(w, key, bassPc = null) {
  const scale = key ? new Set(MODES[key.mode].map((i) => (key.tonic + i) % 12)) : null;
  let best = null;
  for (let root = 0; root < 12; root++)
    for (const [q, iv] of Object.entries(QUALITIES)) {
      if (q.startsWith("sus")) continue;      // only when charted
      const pcs = iv.map((i) => (root + i) % 12);
      let s = pcs.reduce((a, pc, k) => a + w[pc] * (k === 0 ? 1.2 : 1), 0) - w.reduce((a, v, pc) => a + (pcs.includes(pc) ? 0 : v * 0.6), 0);
      if (scale) s += pcs.every((pc) => scale.has(pc)) ? 0.5 : -0.5;
      if (bassPc != null && root === bassPc) s += 0.8;
      if (!best || s > best.s) best = { s, root, q };
    }
  if (!best || w.every((v) => !v) && bassPc == null) return null;
  return { root: best.root, q: best.q, name: NAMES[best.root] + best.q };
}

// ------------------------------------------------------------------------------------------------------ voicings
const pcsOf = (c) => QUALITIES[c.q].map((i) => (c.root + i) % 12);
// the chord's notes in [lo, lo + 12): the closest stack (an inversion) at or over lo
export function voice(c, lo) {
  return pcsOf(c).map((pc) => lo + ((pc - lo) % 12 + 12) % 12).sort((a, b) => a - b);
}
const ORGAN_LO = 55, KEYS_LO = 69, GTR_LO = 62, BUBBLE_LO = 43;   // the built-in grooves' registers (groove.c)

// --------------------------------------------------------------------------------- the plate from parts or a chart
const grid = (midi) => ({ step: midi.ppq / 4, bar: midi.ppq * 4 * midi.sig[0] / midi.sig[1] });
const DRUM_LANE = (n) => n === 35 || n === 36 ? 0 : n === 37 || n === 38 || n === 40 || n === 39 ? 1 : n === 42 || n === 44 || n === 46 ? 2
  : n === 69 || n === 70 || n === 82 ? 3 : n === 76 || n === 77 || n === 75 ? 4 : n === 65 || n === 66 ? 5 : -1;
function drumLanes(drums, g, bars) {   // the bar each lane plays most often (a plate's drums are one bar, repeated)
  const lanes = [0, 0, 0, 0, 0, 0];
  if (!drums) return lanes;
  for (let l = 0; l < 6; l++) {
    const per = new Array(bars).fill(0);
    for (const n of drums.notes) {
      const s = Math.round(n.t / g.step), bar = Math.floor(s / STEPS);
      if (DRUM_LANE(n.note) === l && bar < bars) per[bar] |= 1 << (s % STEPS);
    }
    const count = new Map();
    per.forEach((m) => count.set(m, (count.get(m) || 0) + 1));
    lanes[l] = [...count.entries()].sort((a, b) => b[1] - a[1] || b[0] - a[0])[0][0];
  }
  return lanes;
}
const clampOct = (n, lo, hi) => { while (n < lo) n += 12; while (n > hi) n -= 12; return n; };
function bassBars(bass, g, bars) {
  const out = Array.from({ length: bars }, () => new Array(STEPS).fill(GB_REST));
  if (!bass) return out;
  const mono = [];                          // the lowest note at each onset
  for (const n of bass.notes) { const s = Math.round(n.t / g.step); if (!mono[s] || n.note < mono[s].note) mono[s] = n; }
  let prevEnd = -1;
  mono.forEach((n, s) => {
    if (!n) return;
    const bar = Math.floor(s / STEPS);
    if (bar >= bars) return;
    const len = Math.max(1, Math.round(n.dur / g.step)), note = clampOct(n.note, 24, 84);
    out[bar][s % STEPS] = (prevEnd > s ? GB_SLIDE : 0) | note;
    for (let k = 1; k < len && s + k < bars * STEPS; k++) {
      const b2 = Math.floor((s + k) / STEPS), st = (s + k) % STEPS;
      if (out[b2][st] === GB_REST) out[b2][st] = GB_TIE;
    }
    prevEnd = s + len;
  });
  return out;
}
const histOf = (notes, w = (n) => n.dur) => { const h = new Array(12).fill(0); notes.forEach((n) => { h[n.note % 12] += w(n); }); return h; };
function anchorOf(bass) {   // the tonic's likeliest: the bass's first note (a riddim's "one"), not its most-held
  if (!bass || !bass.notes.length) return null;
  return bass.notes.reduce((a, n) => n.t < a.t || n.t === a.t && n.note < a.note ? n : a).note % 12;
}
// the chords, a half bar each, from the harmony parts (keys, organ, lead), the bass under them
function heardChords(ps, g, bars, key, bass) {
  const harm = ps.filter((p) => p.role === "keys" || p.role === "organ" || (p.role === "lead"));
  const out = [];
  for (let b = 0; b < bars; b++) {
    const pair = [];
    for (let h = 0; h < 2; h++) {
      const t0 = (b * STEPS + h * 8) * g.step, t1 = t0 + 8 * g.step, w = new Array(12).fill(0);
      for (const p of harm) for (const n of p.notes) {
        const o = Math.min(n.t + n.dur, t1) - Math.max(n.t, t0);
        if (o > 0) w[n.note % 12] += o / g.step;
      }
      let bpc = null;
      if (bass) { const bn = bass.notes.find((n) => n.t >= t0 && n.t < t1); if (bn) bpc = bn.note % 12; }
      pair.push(guessChord(w, key, bpc));
    }
    out.push(pair);
  }
  for (let b = 0; b < bars; b++) for (let h = 0; h < 2; h++) {   // a half with nothing: the one before (or after)
    if (!out[b][h]) out[b][h] = h ? out[b][0] : b ? out[b - 1][1] : null;
  }
  const first = out.flat().find(Boolean) || (key ? { root: key.tonic, q: /ionian|lydian|mixolydian/.test(key.mode) ? "" : "m", name: "" } : null);
  return out.map((pr) => pr.map((c) => c || first));
}

// a deterministic backing line (the guitar voice's stuck line): chord tones on offbeats, stepwise where it can,
// density 0..1 (0 or muted: none)
export function backingLine(chords, { density = 0.4, seed = 1, lo = 60, hi = 79 } = {}) {
  let x = seed >>> 0 || 1;
  const rnd = () => { x ^= x << 13; x >>>= 0; x ^= x >> 17; x ^= x << 5; x >>>= 0; return x / 4294967296; };
  const slots = [3, 7, 11, 15, 1, 5, 9, 13];          // the "a"s first, then the "e"s
  let last = null;
  return chords.map((pair) => {
    const line = new Array(STEPS).fill(0), want = Math.round(density * slots.length);
    slots.slice(0, want).forEach((s) => {
      if (rnd() > 0.85) return;
      const c = pair[s >= 8 ? 1 : 0], tones = [];
      for (let n = lo; n <= hi; n++) if (pcsOf(c).includes(n % 12)) tones.push(n);
      tones.sort((a, b) => last == null ? 0 : Math.abs(a - last) - Math.abs(b - last));
      last = tones[Math.min(tones.length - 1, rnd() < 0.7 ? 0 : 1)];
      line[s] = last;
    });
    return line;
  });
}

const ONE_DROP = { lanes: [0x0100, 0x0100, 0x5555, 0xAAAA, 0x8080, 0], skank: 0x1010, keys: 0x4444, gtr: 0x2020, keysVel: 92 };
// the plate: { bars, bpm, wave, keysVel, lanes[6], skank, keys, gtr, bar: [{ bass[16], chord[2][3], keysChord, gtrChord,
// bubble[16], line[16] }], chords: [[{root, q, name}, ..]], key, candidates }
// from a MIDI file (midi + its parts), or a chart (chart: text) over the file's bass and drums (or none at all)
export function makePlate({ midi = null, ps = null, chart = "", key = null, wave = "sine", line = { density: 0.4, mute: false, seed: 1 },
                            bars: wantBars = null } = {}) {
  ps = ps || (midi ? parts(midi) : []);
  const g = midi ? grid(midi) : { step: 1, bar: 16 };
  const drums = pick(ps, "drums"), bass = pick(ps, "bass");
  const lastTick = Math.max(0, ...ps.flatMap((p) => p.notes.map((n) => n.t + n.dur)));
  let bars = wantBars || Math.min(MAX_BARS, Math.max(1, Math.ceil(lastTick / g.bar)));
  let charted = null;
  if (chart.trim()) { charted = parseChart(chart); if (!wantBars) bars = Math.min(MAX_BARS, midi ? bars : charted.length); }
  const hist = histOf(ps.filter((p) => p.role !== "drums" && p.role !== "ignore").flatMap((p) => p.notes));
  if (charted) charted.flat().forEach((c) => pcsOf(c).forEach((pc) => { hist[pc] += 4; }));
  const anchor = anchorOf(bass) ?? (charted ? charted[0][0].root : null);
  const candidates = inferScale(hist, anchor), k = key || candidates[0];
  let chords = charted ? Array.from({ length: bars }, (_, b) => charted[b % charted.length]) : heardChords(ps, g, bars, k, bass);
  if (!chords[0][0]) throw new Error("no chords: give a chart (e.g. Am G | F G)");
  const bb = bassBars(bass, g, bars);
  if (!bass) chords.forEach((pr, b) => {    // no bass part: the chart's roots on the one-drop's places
    const r = (c) => clampOct(36 + c.root, 28, 45);
    bb[b][2] = r(pr[0]), bb[b][3] = GB_TIE, bb[b][6] = r(pr[0]) + 7 <= 84 ? r(pr[0]) + 7 : r(pr[0]);
    bb[b][10] = r(pr[1]), bb[b][11] = GB_TIE, bb[b][12] = r(pr[1]) + 7 <= 84 ? r(pr[1]) + 7 : r(pr[1]);
  });
  const lines = line.mute || !line.density ? chords.map(() => new Array(STEPS).fill(0)) : backingLine(chords, line);
  const plate = {
    bars, bpm: Math.max(40, Math.min(240, midi ? midi.bpm : 76)), wave, keysVel: ONE_DROP.keysVel,
    lanes: drums ? drumLanes(drums, g, bars) : ONE_DROP.lanes, skank: ONE_DROP.skank, keys: ONE_DROP.keys, gtr: ONE_DROP.gtr,
    chords, key: k, candidates: candidates.slice(0, 6),
    bar: chords.map((pr, b) => {
      const bubble = new Array(STEPS).fill(0);
      [3, 7, 11, 15].forEach((s, i) => { const c = pr[s >= 8 ? 1 : 0]; bubble[s] = clampOct(36 + (c.root + (i % 2 ? 7 : 0)) % 12, BUBBLE_LO, BUBBLE_LO + 11); });   // root, fifth
      return { bass: bb[b], chord: pr.map((c) => voice(c, ORGAN_LO)), keysChord: pr.map((c) => voice(c, KEYS_LO)),
               gtrChord: pr.map((c) => voice(c, GTR_LO)), bubble, line: lines[b] };
    }),
  };
  return plate;
}

// ------------------------------------------------------------------------------------------- the record and SysEx
const CRC_T = (() => { const t = new Uint32Array(256); for (let i = 0; i < 256; i++) { let c = i; for (let k = 0; k < 8; k++) c = c & 1 ? c >>> 1 ^ 0xEDB88320 : c >>> 1; t[i] = c >>> 0; } return t; })();
export function crc32(b) { let c = 0xFFFFFFFF; for (const x of b) c = CRC_T[(c ^ x) & 255] ^ c >>> 8; return (c ^ 0xFFFFFFFF) >>> 0; }
export const recordSize = (bars) => HEAD + bars * BAR_BYTES + 4;
export function encodeRecord(pl) {
  const n = recordSize(pl.bars), r = new Uint8Array(n);
  const w16 = (o, v) => { r[o] = v & 255; r[o + 1] = v >> 8 & 255; };
  r.set([0x44, 0x50, VERSION, pl.bars, pl.bpm, WAVE[pl.wave] ?? 0, pl.keysVel, 0]);
  pl.lanes.forEach((v, l) => w16(8 + 2 * l, v));
  w16(20, pl.skank); w16(22, pl.keys); w16(24, pl.gtr);
  pl.bar.forEach((b, i) => {
    const o = HEAD + i * BAR_BYTES;
    r.set(b.bass, o); r.set(b.chord.flat(), o + 16); r.set(b.keysChord.flat(), o + 22); r.set(b.gtrChord.flat(), o + 28);
    r.set(b.bubble, o + 34); r.set(b.line, o + 50);
  });
  const c = crc32(r.subarray(0, n - 4));
  r.set([c & 255, c >>> 8 & 255, c >>> 16 & 255, c >>> 24 & 255], n - 4);
  return r;
}
export function pack7(b) {
  const out = [];
  for (let i = 0; i < b.length; i += 7) {
    const k = Math.min(7, b.length - i);
    let hi = 0;
    for (let j = 0; j < k; j++) hi |= (b[i + j] >> 7) << j;
    out.push(hi);
    for (let j = 0; j < k; j++) out.push(b[i + j] & 0x7F);
  }
  return out;
}
const v21 = (v) => [v & 0x7F, v >> 7 & 0x7F, v >> 14 & 0x7F];
export const frame = (cmd, ...body) => [0xF0, ...SYSEX_ID, cmd, ...body, 0xF7];
// the frames that load a record: BEGIN, DATA (CHUNK bytes each, packed: well inside the FM-1's 640), END
export function sysexFrames(rec, chunk = 196) {
  const out = [frame(CMD.BEGIN, ...v21(rec.length))];
  for (let at = 0; at < rec.length; at += chunk) out.push(frame(CMD.DATA, ...v21(at), ...pack7(rec.subarray(at, at + chunk))));
  out.push(frame(CMD.END));
  return out;
}
export function parseReply(d) {   // F0 7D 53 43 50 10 cmd status F7 -> { cmd, status, said } | null
  const a = [...d];
  if (a.length < 9 || a[0] !== 0xF0 || SYSEX_ID.some((v, i) => a[1 + i] !== v) || a[5] !== CMD.REPLY) return null;
  return { cmd: a[6], status: a[7], said: STATUS[a[7]] || `status ${a[7]}` };
}

// ------------------------------------------------------------------------------------------------- the package
// { format, version, manifest: { title, source, license, author, notes, made, key, chords, bars, bpm }, record }
// (record: base64). The terms are the user's statement about the source; DUB CLASH's own MPL-2.0 is not theirs.
export const LICENSES = ["my own work", "CC0 1.0", "CC BY 4.0", "CC BY-SA 4.0", "CC BY-NC 4.0", "CC BY-NC-SA 4.0",
                         "used with permission", "personal use only (terms unknown)"];
const b64 = (u8) => typeof btoa === "function" ? btoa(String.fromCharCode(...u8)) : Buffer.from(u8).toString("base64");
const unb64 = (s) => typeof atob === "function" ? Uint8Array.from(atob(s), (c) => c.charCodeAt(0)) : new Uint8Array(Buffer.from(s, "base64"));
export function makePackage(pl, manifest) {
  if (!manifest || !LICENSES.includes(manifest.license)) throw new Error("say the source's terms first");
  return { format: "dubclash-dubplate", version: VERSION,
           manifest: { title: manifest.title || "untitled", source: manifest.source || "", license: manifest.license,
                       author: manifest.author || "", notes: manifest.notes || "", made: manifest.made || new Date().toISOString(),
                       key: pl.key ? pl.key.name : "", chords: pl.chords.map((pr) => pr.map((c) => c.name).join(" ")).join(" | "),
                       bars: pl.bars, bpm: pl.bpm, tool: "DUB CLASH dub-plate press" },
           record: b64(encodeRecord(pl)) };
}
export function readPackage(obj) {
  if (!obj || (obj.format !== "dubclash-dubplate" && obj.format !== "soundclash-dubplate") || obj.version !== VERSION) throw new Error("not a DUB CLASH dub plate");
  const rec = unb64(obj.record);
  if (rec.length !== recordSize(rec[3]) || crc32(rec.subarray(0, rec.length - 4)) !==
      ((rec[rec.length - 4] | rec[rec.length - 3] << 8 | rec[rec.length - 2] << 16 | rec[rec.length - 1] << 24) >>> 0))
    throw new Error("the plate's record is damaged");
  return { manifest: obj.manifest, record: rec };
}
