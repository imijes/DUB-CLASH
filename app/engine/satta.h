// SPDX-License-Identifier: MPL-2.0
// DUB SATTA: the melodica's ear on the streamed music (BT / USB). Three parts, apart:
// - the feed (audio thread, sc_satta_feed): the BT / USB sum taken BEFORE its level, the band kills and the FX
//   (engine.c: the pre-kill tap, so a DROP-OUT / EQ kill never blinds it), low-passed and decimated to ~2.76 kHz
//   into a ring. Integer only, a few ops a sample; nothing at all while off. Frozen (sc_satta.hold_eng: a scrub /
//   REWIND duck, the backspin's shot, a dropped tune, the smoke-out; .hold_app: the BT pause, SEL's pull-up) it
//   writes nothing and the ring counts fresh again from the thaw (no window ever spans a scrub).
// - the ear (main loop, sc_satta_step): a bass follower of its own (YIN over the ring, a 3-point parabolic fit of
//   the dip, a learnt tuning offset), independent of the SPEAKER EQ (BASS+ / FLAT / OFF, headphones or not); its
//   stable notes into a decaying pitch-class histogram; the key: a root and a scale family (MAJOR, MIXOLYDIAN,
//   DORIAN, MINOR; no third heard: R+5, both thirds allowed), scored with the root and the 5th weighted, held with
//   hysteresis (a challenger must lead by a margin for ~1.5 s: a two-chord vamp never flips it mid-phrase).
// - the judge (main loop, sc_satta_note_on / _off): a player's note against the held key: root / 5th (of the key or
//   the bass now) STRONG, a scale tone SCALE, a chromatic one a passing tone (GRACE if let go inside
//   SC_SATTA_PASS_MS, else MISS); a chord of R+5th, R+8ve, R+5th+8ve (a skank) or a triad on a scale tone SKANK.
//   No key yet, or frozen: GRACE, never a miss. It never reads the dub FX (their 3-use cap / halving / refusal).
// - the crew (main loop, sc_satta_compose / _play): an NPC's melodica phrase composed whole at its call's start (1 or
//   2 bars), played on the 16th grid in the held key, inside the keys' octave 1 (F4..G6). A skank: a 1-2 bar groove of
//   R+5th (R+5th+8ve, R+8ve) on the off-beats, short gates, voiced on the chord at play time (the bass's root, if in
//   the key); bar 2's last pushed early or dropped now and then. A solo: a rhythm template (legato slurs, staccato
//   pickups, a held end, a breath after), its pitches an arc over the scale from 1 / 5 / b7 / 2, stepwise with a rare
//   5th / octave leap (a step back after), home on the root or the 5th, tapered. TUBBY-BOT dry and sparse, ARK-201
//   wider (its echo throws the last: the dub's own caps), PROF-SCI tight, 1 bar.
// No heap, logging, locks or store writes anywhere; the feed is the only part on the audio path.
#ifndef SC_SATTA_H
#define SC_SATTA_H
#include <stdint.h>

#define SC_SATTA_DEC      32u      // 44.1 kHz / 32 = 1378 Hz (a bass line is under 250 Hz)
#define SC_SATTA_RING     128u     // 93 ms
#define SC_SATTA_W        48u      // YIN's window (35 ms)
#define SC_SATTA_TMIN     6u       // lags: 230 Hz ..
#define SC_SATTA_TMAX     36u      // .. 38 Hz
#define SC_SATTA_HOP      32u      // a pitch every 23 ms (main loop: ~0.3 ms each, measured 2.6 ms at twice the rate)
#define SC_SATTA_SPAN     (SC_SATTA_W + SC_SATTA_TMAX + 2u)   // ring samples one pitch reads
#define SC_SATTA_PASS_MS  220u     // a passing tone let go inside this: grace
#define SC_SATTA_CHORD_MS 60u      // notes pressed this close: one chord
#define SC_SATTA_LO       65u      // the crew's melodica range: the keys' octave 1 alone, F4 ..
#define SC_SATTA_HI       91u      // .. G6 (user's call, 2026-12-28)
#define SC_SATTA_CONF_MIN 60u      // the crew plays (a skank or a solo) only over a key held above this confidence, %
#define SC_SATTA_SWITCH   16u      // evaluations a challenger must lead (one each 4 hops: ~1.5 s)

enum { SC_SATTA_H_SCRUB = 1u, SC_SATTA_H_SPIN = 2u, SC_SATTA_H_DROP = 4u, SC_SATTA_H_SMOKE = 8u,   // the engine's
       SC_SATTA_H_PAUSE = 16u, SC_SATTA_H_PULL = 32u };                                          // the app's
enum { SC_SATTA_R5, SC_SATTA_MAJOR, SC_SATTA_MIXO, SC_SATTA_DORIAN, SC_SATTA_MINOR, SC_SATTA_NFAM };
enum { SC_SATTA_MISS, SC_SATTA_GRACE, SC_SATTA_SCALE, SC_SATTA_STRONG, SC_SATTA_SKANK, SC_SATTA_PEND };
enum { SC_SATTA_TUBBY, SC_SATTA_ARK, SC_SATTA_PROF, SC_SATTA_NSTYLE };
#define SC_SATTA_F_ACCENT 1u       // an NPC hit: accented (the spring's / the skank's)
#define SC_SATTA_F_THROW  2u       // ...a phrase's last, long note (for the echo to throw)
#define SC_SATTA_F_LEGATO 4u       // ...slurred into the next (its off a tick after the next's on)
#define SC_SATTA_F_STACC  8u       // ...crisp: half a 16th
#define SC_SATTA_F_REL    16u      // (a skank's event: its notes intervals over the chord's root at play time)
enum { SC_SATTA_PH_SKANK, SC_SATTA_PH_SOLO };
#define SC_SATTA_PH_MAX   36u      // events a phrase (PROF-SCI's 8 a bar over 4 bars, a pickup, spare)
#define SC_SATTA_BARS_MIN 1u       // a phrase's bars, each its own: 1 .. 4 (6 was too long: the player's ear, 2026-12-28)
#define SC_SATTA_BARS_MAX 4u

typedef struct { uint8_t n, note[3], vel, len16, flags; } sc_satta_hit;
typedef struct { uint8_t at, len16, vel, n, note[3], flags; } sc_satta_ev;   // a phrase's event: its 16th from the start
typedef struct { sc_satta_ev ev[SC_SATTA_PH_MAX]; uint8_t n, i, bars, kind; } sc_satta_phrase;

typedef struct {
    // the feed's (audio thread writes; the main loop reads)
    volatile uint8_t on;           // the main loop's: DUB VERSION / DUB SATTA with BT / USB the source (0: no work)
    volatile uint8_t hold_eng;     // the render's freeze bits (SC_SATTA_H_*), each block
    volatile uint8_t hold_app;     // the main loop's (the BT pause, SEL's pull-up)
    volatile uint32_t wr, fresh;   // ring samples written; of those, since the last thaw (saturating)
    int16_t  ring[SC_SATTA_RING];
    int32_t  lp[3], acc;           // the anti-alias low-passes (x16); the decimator's sum
    uint32_t ph, fed;              // its phase; blocks fed (the host checks)
    // the ear's (main loop)
    uint32_t rd;                   // wr at the last pitch
    float    tune;                 // the learnt offset from concert pitch (semitones, +-0.5)
    int8_t   cand, bass;           // the note a run is building; the stable bass note (-1: none)
    uint8_t  run, evals;
    float    h[12], total;         // the pitch classes heard (decaying)
    uint8_t  locked, root, fam, fam3, conf;   // the held key: root pc, family (R5: no third), the guess under R5
    uint8_t  chal_root, chal_fam, chal_n;
    uint8_t  frozen;               // the last step's: either hold set
    uint32_t pitches, notes, switches;
    // the judge's
    uint8_t  held[4];              // notes held now (0: none), their press times
    uint32_t held_at[4];
    uint8_t  pend[4];              // passing tones awaiting their let-go
    uint32_t pend_at[4];
    uint32_t pts, hits, misses, graces, skanks;
} sc_satta;

void sc_satta_init(sc_satta *s);
void sc_satta_feed(sc_satta *s, const int16_t *x, uint32_t n);   // audio thread: the pre-kill sum, n frames
void sc_satta_step(sc_satta *s);                                  // main loop: a pitch per hop, if fresh
void sc_satta_hop(sc_satta *s, int note);   // one hop's stable bass note (-1 none): the key (the tests feed it)
float sc_satta_pitch(sc_satta *s, const float *x, float *aper);   // YIN over SC_SATTA_SPAN samples: MIDI note (0: none)
uint32_t sc_satta_mask(const sc_satta *s);  // the held key's pitch classes (bit pc); R+5: both thirds
const char *sc_satta_fam_name(uint8_t fam);
const char *sc_satta_pc_name(uint8_t pc);
uint8_t sc_satta_note_on(sc_satta *s, uint8_t note, uint32_t now_ms);   // SC_SATTA_* (PEND: graded at its let-go)
uint8_t sc_satta_note_off(sc_satta *s, uint8_t note, uint32_t now_ms);  // a pending one's grade, else SC_SATTA_PEND
int  sc_satta_npc_call(uint8_t style, uint32_t step16);   // 1: the NPC's call (bars), 0: the player's answer
uint32_t sc_satta_call_bars(uint32_t *rng);    // a phrase's bars: SC_SATTA_BARS_MIN .. _MAX, at random
int  sc_satta_compose(const sc_satta *s, uint8_t style, uint8_t kind, uint32_t *rng, sc_satta_phrase *p);   // 1: composed (none frozen / no key / conf <= SC_SATTA_CONF_MIN)
int  sc_satta_play(const sc_satta *s, sc_satta_phrase *p, uint32_t rel16, sc_satta_hit *h);   // the next event due at rel16 (call till 0)
// - the key guide (main loop, sc_satta_guide_step): the held key's pitch classes to light on the keys, shown once the
//   key and its scale family are held at SC_SATTA_GUIDE_ON % or more, kept till under SC_SATTA_GUIDE_OFF % (the
//   hysteresis), and any change (on, off, a new key) only after it has held SC_SATTA_GUIDE_MS (the debounce): no strobe
//   on a confidence that wobbles round the line, nor on a key flip mid-bar
#define SC_SATTA_GUIDE_ON  50u     // %: lit from here
#define SC_SATTA_GUIDE_OFF 45u     // %: ...till under this
#define SC_SATTA_GUIDE_MS  400u    // a change waits this long, steady
typedef struct { uint16_t shown, cand; uint32_t cand_at; } sc_satta_guide;
uint32_t sc_satta_guide_step(sc_satta_guide *g, const sc_satta *s, uint32_t now_ms);   // the pitch classes lit (0: none)
// - the grind (CLASH with MELODICA on, side A): each judged note of the player's builds a chain that the next trick or
//   combo cashes in (sc_satta_grind_pts, then 0): a skank +3, a root / 5th +2, a scale tone +1, a grace nothing, a miss
//   halves it (the dub FX's own rule); at most SC_SATTA_GRIND_MAX, x2 on the points there. It multiplies the points
//   the rules already gave (the 3-use cap and its halving first): it never lifts a refused move
#define SC_SATTA_GRIND_MAX 16u
uint8_t  sc_satta_grind(uint8_t g, uint8_t grade);          // the chain after a judged note (PEND: as it was)
uint32_t sc_satta_grind_pts(uint32_t pts, uint8_t g);       // a hit's points with the chain cashed in: pts x (16 + g) / 16
// a judged note's own points as it grinds (THPS's grind: points as it builds, at the chain's multiplier): a scale tone
// SC_SATTA_GRIND_SCALE, a root / 5th twice that, a skank four times, x (16 + g) / 16 at the chain after it; a grace or a
// miss nothing
#define SC_SATTA_GRIND_SCALE 5u
uint32_t sc_satta_grind_note_pts(uint8_t grade, uint8_t g);
#endif
