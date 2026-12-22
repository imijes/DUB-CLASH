// SPDX-License-Identifier: MPL-2.0
// The dub-plate press (app/web/dubplate/dubplate.js) under Node: an original test file written here (no outside MIDI),
// parsed, its parts given roles by General MIDI, chords heard and completed, the key inferred, a plate made and
// encoded; a chart over bass and drums only; the package. Writes app/build/host/plate_load.txt: the record's SysEx
// for the host simulator (app/tests/plate.txt runs after it), so the FM-1's side checks what the page sends.
import * as D from "../app/web/dubplate/dubplate.js";
import { writeFileSync, mkdirSync } from "node:fs";
let fails = 0;
const check = (what, ok) => { console.log(`${ok ? "ok" : "FAIL"} dubplate: ${what}`); if (!ok) fails++; };

const vlq = (v) => { const o = [v & 0x7F]; while ((v >>= 7)) o.unshift(v & 0x7F | 0x80); return o; };
function smf(tracks, ppq = 96) {   // tracks: [{ name, prog, ch, notes: [[tick, dur, note, vel]] }]
  const chunks = [[...Buffer.from("MThd"), 0, 0, 0, 6, 0, 1, 0, tracks.length + 1, ppq >> 8, ppq & 255]];
  const meta = [0, 0xFF, 0x51, 3, 0x0B, 0x71, 0xB0, 0, 0xFF, 0x58, 4, 4, 2, 24, 8, 0, 0xFF, 0x2F, 0];   // 80 BPM, 4/4
  chunks.push([...Buffer.from("MTrk"), 0, 0, 0, meta.length, ...meta]);
  for (const t of tracks) {
    const ev = [];
    for (const [tk, d, n, v] of t.notes) { ev.push([tk, 0x90 | t.ch, n, v]); ev.push([tk + d, 0x80 | t.ch, n, 0]); }
    ev.sort((a, b) => a[0] - b[0] || (a[1] & 0xF0) - (b[1] & 0xF0));
    const body = [0, 0xFF, 0x03, t.name.length, ...Buffer.from(t.name), 0, 0xC0 | t.ch, t.prog];
    let last = 0;
    for (const [tk, st, n, v] of ev) { body.push(...vlq(tk - last), st, n, v); last = tk; }
    body.push(0, 0xFF, 0x2F, 0);
    chunks.push([...Buffer.from("MTrk"), body.length >>> 24, body.length >> 16 & 255, body.length >> 8 & 255, body.length & 255, ...body]);
  }
  return new Uint8Array(chunks.flat());
}
// an original two-bar-cycle test groove in A minor: Am | G | F | G, one drop, a melodica-like harmonica that must stay out
const S = 24, BAR = 16 * S, roots = [45, 43, 41, 43];
const drums = [], bass = [], piano = [], harm = [];
for (let b = 0; b < 4; b++) {
  const o = b * BAR;
  drums.push([o + 8 * S, S, 36, 110], [o + 8 * S, S, 37, 100]);
  for (let e = 0; e < 8; e++) drums.push([o + e * 2 * S, S, 42, 80]);
  bass.push([o + 2 * S, 2 * S, roots[b] - 12, 100], [o + 6 * S, S, roots[b] - 5, 96], [o + 10 * S, 2 * S, roots[b], 100]);
  const tri = b === 0 ? [57, 60, 64] : b === 2 ? [57, 60, 65] : [55, 59, 62];
  for (const at of [4, 12]) tri.forEach((n) => piano.push([o + at * S, S, n, 90]));
  harm.push([o, 4 * S, 76, 80]);
}
const midi = D.parseMidi(smf([{ name: "drums", prog: 0, ch: 9, notes: drums }, { name: "bass", prog: 33, ch: 1, notes: bass },
                               { name: "piano", prog: 0, ch: 2, notes: piano }, { name: "harmonica", prog: 22, ch: 3, notes: harm }]));
check("the file: 96 ppq, 80 BPM, 4/4, five tracks", midi.ppq === 96 && midi.bpm === 80 && midi.sig[0] === 4 && midi.tracks.length === 5);
const ps = D.parts(midi);
const role = (n) => ps.find((p) => p.name === n).role;
check("GM roles: drums, bass, keys; the harmonica kept for the live melodica", role("drums") === "drums" && role("bass") === "bass"
      && role("piano") === "keys" && role("harmonica") === "ignore");
check("the melodica override hands it to the lead", D.parts(midi, { melodicaOverride: true }).find((p) => p.name === "harmonica").role === "lead");
const pl = D.makePlate({ midi, ps });
const names = pl.chords.map((pr) => pr.map((c) => c.name).join(" ")).join(" | ");
check(`chords heard: ${names}`, names === "Am Am | G G | F F | G G");
check(`key inferred: ${pl.key.name}`, pl.key.tonic === 9 && pl.key.mode === "aeolian");
check("4 bars at 80 BPM, the drums' one drop kept", pl.bars === 4 && pl.bpm === 80 && pl.lanes[0] === 0x0100 && pl.lanes[2] === 0x5555);
check("the bass: notes, ties, octave kept in 24..84", pl.bar[0].bass[2] === 33 && pl.bar[0].bass[3] === D.GB_TIE && pl.bar[1].bass[10] === 43);
check("voicings in their registers: organ 55.., keys 69.., guitar 62.., bubble 43..54",
      pl.bar.every((b) => b.chord.flat().every((n) => n >= 55 && n < 67) && b.keysChord.flat().every((n) => n >= 69 && n < 81)
        && b.gtrChord.flat().every((n) => n >= 62 && n < 74) && b.bubble.filter(Boolean).every((n) => n >= 43 && n <= 54)));
const lineNotes = pl.bar.flatMap((b) => b.line).filter(Boolean);
check(`a backing line, chord tones only (${lineNotes.length} notes)`, lineNotes.length > 0 && pl.bar.every((b, i) =>
      b.line.every((n, s) => !n || D.voice(pl.chords[i][s >= 8 ? 1 : 0], 0).map((x) => x % 12).includes(n % 12))));
check("muted: no line", D.makePlate({ midi, ps, line: { mute: true } }).bar.every((b) => b.line.every((n) => !n)));
const rec = D.encodeRecord(pl);
check("the record: 294 bytes, CRC as zlib's", rec.length === 294 && D.crc32(new TextEncoder().encode("123456789")) === 0xCBF43926);
const fr = D.sysexFrames(rec);
check("SysEx: BEGIN, 2 DATA, END; 7-bit; each under the FM-1's 640", fr.length === 4 && fr.every((f) => f.length <= 640
      && f.slice(1, -1).every((x) => x < 128)));
// bass and drums only, and a chart
const bd = D.parseMidi(smf([{ name: "drums", prog: 0, ch: 9, notes: drums }, { name: "bass", prog: 33, ch: 1, notes: bass }]));
let threw = false;
try { D.makePlate({ midi: bd }); } catch { threw = true; }
const bdp = D.makePlate({ midi: bd, chart: "Am | G | F | G" });
check("bass and drums only: chords come from a chart", bdp.chords[2][0].name === "F" && bdp.bar[2].chord[0].join() === "57,60,65");
check(`bass and drums only: the key from the chart and the bass: ${bdp.key.name}`, bdp.key.tonic === 9 && bdp.key.mode === "aeolian");
const ch = D.makePlate({ chart: "Dm G | C Am" });
check("a chart alone: its bars, a bass on the roots, the default one drop", ch.bars === 2 && ch.bar[0].bass[2] === 38 && ch.bar[0].bass[10] === 43
      && ch.lanes[0] === 0x0100);
const forced = D.makePlate({ chart: "Dm G | C Am", key: { tonic: 2, mode: "dorian", name: "D dorian" } });
check("a key/mode override is kept", forced.key.name === "D dorian");
check("inference ranks C ionian / A aeolian / D dorian first for white-key music",
      ["C ionian", "A aeolian", "D dorian"].includes(D.inferScale([1, 0, 1, 0, 1, 1, 0, 1, 0, 1, 0, 1])[0].name));
// the package: terms required, the record round trips
let noTerms = false;
try { D.makePackage(pl, { title: "x" }); } catch { noTerms = true; }
const pkg = D.makePackage(pl, { title: "Test plate", source: "generated by tests/dubplate_test.mjs", license: "my own work", made: "2026-12-21T00:00:00Z" });
const back = D.readPackage(JSON.parse(JSON.stringify(pkg)));
check("the package: terms required; manifest kept beside the record; record intact", noTerms && back.manifest.license === "my own work"
      && back.manifest.chords === "Am Am | G G | F F | G G" && Buffer.compare(Buffer.from(back.record), Buffer.from(rec)) === 0);
check("replies parsed", D.parseReply([0xF0, 0x7D, 0x53, 0x43, 0x50, 0x10, 3, 0, 0xF7]).said === "ok");
// the host simulator's script: load the plate, then the FM-1's own checks (app/tests/plate.txt)
const hex = (f) => f.map((x) => x.toString(16).padStart(2, "0").toUpperCase()).join(" ");
const load = (frames) => frames.map((f) => `sysex ${hex(f)}\nwait 20\n`).join("");
mkdirSync("app/build/host", { recursive: true });
writeFileSync("app/build/host/plate.txt", `# made by tests/dubplate_test.mjs: the page's own frames into the FM-1 (app.c app_sysex)
wait 600
usb plug
expect sc_patrec_bars 0
expect sc_groove_pat 0
${load(fr)}expect sc_patrec_err 0
expect sc_patrec_loads 1
expect sc_patrec_bars 4
expect sc_groove_pat 2
# a clash: with no bank riddim the groove plays the plate
midi B9 66 7F
wait 4000
expect sc_groove_on 1
expect sc_groove_pat 2
# a damaged record: refused by its CRC, the plate kept
${load(D.sysexFrames(rec.map((x, i) => (i === 40 ? x ^ 1 : x))))}expect sc_patrec_err 3
expect sc_patrec_loads 1
expect sc_patrec_bars 4
# a chunk out of order: refused
sysex ${hex(D.frame(D.CMD.BEGIN, 38, 2, 0))}
wait 20
sysex ${hex(D.frame(D.CMD.DATA, 100, 0, 0, 0, 1, 2))}
wait 20
expect sc_patrec_err 6
# the pattern CC picks a built-in; SELECT brings the plate back
midi B9 6E 00
wait 300
expect sc_groove_pat 0
sysex ${hex(D.frame(D.CMD.SELECT))}
wait 20
expect sc_patrec_err 0
expect sc_groove_pat 2
# a second plate while the groove plays: taken at the next bar line
${load(D.sysexFrames(D.encodeRecord(D.makePlate({ chart: "Dm G | C Am" }))))}wait 2000
expect sc_patrec_loads 2
expect sc_patrec_bars 2
expect sc_crate_used 3
expect sc_crate_kept 1
# the crate: recall the first plate (slot 0) at the next bar line, then clear it
sysex ${hex(D.frame(D.CMD.RECALL, 0))}
wait 2000
expect sc_patrec_err 0
expect sc_crate_recalls 1
expect sc_patrec_bars 4
sysex ${hex(D.frame(D.CMD.CLEAR, 0))}
wait 20
expect sc_crate_used 2
expect sc_patrec_bars 4
sysex ${hex(D.frame(D.CMD.RECALL, 0))}
wait 20
expect sc_patrec_err 7
sysex ${hex(D.frame(D.CMD.RECALL, 9))}
wait 20
expect sc_patrec_err 4
midi B9 6A 7F
wait 300
expect sc_drops 0
expect sc_dry_clips 0
`);
console.log(`dubplate: ${fails ? fails + " FAILED" : "all ok"}`);
process.exit(fails ? 1 : 0);
