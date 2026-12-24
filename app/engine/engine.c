// SPDX-License-Identifier: MPL-2.0
#include "engine.h"
#include "hot.h"
_Static_assert(SC_RIDDIM_NONE == SC_CLASH_NO_RIDDIM, "the clash takes the deck's index as is");

static void src_dry(void *ctx, int16_t *o, uint32_t n) { const int16_t *d = ((sc_engine *)ctx)->dry; for (uint32_t i = 0; i < n; i++) o[i] = d[i]; }
SC_HOT static void bus_insert(void *ctx, int32_t *acc, uint32_t n)   // the bus insert: B4's sweep, the phaser last
{                                                                    // (the isolator is the dry block's, the HPFs the sends')
    sc_engine *e = ctx;
    sc_sweep_process(&e->sweep, acc, n);
    sc_phaser_process(&e->phaser, acc, n);   // Stage C
}
// The FX job: two parallel sends off the block-late dry (fx_in), each through its own stepped HPF (bypassed, the
// dry itself: bit-exact): the Space Echo's return, then the spring's added. (Settings change only between jobs.)
SC_HOT void sc_engine_fx_job(void *ctx)
{
    sc_engine *e = ctx;
    int16_t eh[SC_BLOCK], sh[SC_BLOCK];
    const int16_t *ein = e->fx_in, *sin = e->fx_in;
    if (e->pre.hpf.on) { sc_hpf_run(&e->pre.hpf, e->fx_in, eh, e->fx_n); ein = eh; }
    if (e->spring_hpf.on) { sc_hpf_run(&e->spring_hpf, e->fx_in, sh, e->fx_n); sin = sh; }
    sc_echo_process(&e->echo, ein, e->fx_ret, e->fx_n);
    sc_reverb_process(&e->reverb, sin, e->fx_ret, e->fx_n);
}
// The FX job with the BPM worker's slice after it (CPU2 only: never on CPU0's render; bpm.h). The worker reads the
// onset ring the feed writes after the wait only.
SC_HOT static void fx_bpm_job(void *ctx) { sc_engine *e = ctx; sc_engine_fx_job(ctx); sc_bpm_work(e->bpm); }   // RAM to RAM: direct
static void src_echo(void *ctx, int16_t *o, uint32_t n) { const int16_t *r = ((sc_engine *)ctx)->fx_ret; for (uint32_t i = 0; i < n; i++) o[i] = r[i]; }
static void fx_clear(sc_engine *e) { for (uint32_t i = 0; i < SC_BLOCK; i++) e->fx_in[i] = e->fx_ret[i] = 0; }
static int fx_in_silent(const sc_engine *e) { for (uint32_t i = 0; i < SC_BLOCK; i++) if (e->fx_in[i]) return 0; return 1; }
static void fx_push(sc_engine *e, uint32_t k)   // after the wait: the dry block joins fx_in (the oldest k leave)
{
    uint32_t i = 0;
    for (; i + k < SC_BLOCK; i++) e->fx_in[i] = e->fx_in[i + k];
    for (uint32_t j = 0; i < SC_BLOCK; i++, j++) e->fx_in[i] = e->dry[j];
}
static void vcancel(sc_engine *e, int on) { sc_vcancel_set(&e->usbr.vc, on); if (e->bt) sc_vcancel_set(&e->bt->vc, on); }   // B6: both stereo inputs
static void src_overdub(void *ctx, int16_t *o, uint32_t n) { sc_engine *e = ctx; sc_dub_process(&e->overdub, e->dry, o, n); }

int sc_engine_init(sc_engine *e, uint32_t rate, uint32_t bpm_x100, sc_evq *in, const sc_cpu2 *cpu2,
                   int16_t *dub_buf, uint32_t dub_len)
{
    if (!in || !sc_echo_init(&e->echo, dub_buf, dub_len, SC_DUB_SEND_BYTES)) return 0;
    sc_reverb_init(&e->reverb);   // detached until sc_engine_attach_reverb: adds nothing (nor the echo's spring)
    e->space.ok = e->space.amt = 0;   // SPACE off: the knobs' values taken at its first CC
    sc_clock_init(&e->clock, rate, bpm_x100);
    sc_clocksrc_init(&e->csrc);
    sc_synth_init(&e->synth, rate);
    sc_bus_init(&e->bus);
    sc_bus_add(&e->bus, src_dry, e, SC_Q15_ONE);
    sc_bus_add(&e->bus, src_echo, e, SC_DUB_RETURN_Q15);
    sc_shot_init(&e->shot, rate, 0);
    sc_clash_init(&e->clash, 0);
    sc_riddim_init(&e->riddim, rate);
    sc_groove_init(&e->groove, e->synth.inc_tab, rate);
    sc_section_init(&e->section, rate);
    sc_bus_add(&e->bus, sc_shot_render, &e->shot, SC_SHOT_BUS_Q15);
    sc_preamp_init(&e->pre); sc_hpf_init(&e->spring_hpf);
    sc_bus_set_insert(&e->bus, bus_insert, e);   // the preamp, then the sweep (B4)
    sc_phaser_init(&e->phaser, rate); sc_siren_init(&e->dsiren, e->synth.inc_tab, rate); sc_sfx_init(&e->sfx, rate); sc_sfx_init(&e->cue_sfx, rate); sc_speech_init(&e->speech, rate); sc_ramp_set(&e->co_duck, SC_Q15_ONE); sc_ramp_set(&e->co_dry_duck, SC_Q15_ONE);
    e->slam_lo = 0; e->combo_armed = e->combo_pending = 0; e->slam_lo_at = e->combo_rw_at = e->combos = 0;
    e->co_id = e->co_forced = e->co_last = e->co_pull = e->co_pull_duck = e->co_pull_sfx = e->co_aud = 0; e->co_at = e->co_last_at = e->co_pull_at = e->co_said = e->co_dropped = e->co_repeats = 0;
    e->co_then = 0; e->co_lfsr = 0xACE1u; e->co_sfx = 0; for (uint32_t i = 0; i < SC_CALL_N; i++) e->co_vlast[i] = 0;
    e->next_owed = 0; e->next_owed_by = e->next_late = e->next_lost = 0;
    sc_sweep_init(&e->sweep); sc_usbroute_init(&e->usbr); e->usb_src = 0; e->usb_off = 0;
    sc_ramp_set(&e->master, SC_Q15_ONE);
    sc_ramp_set(&e->ext, SC_Q15_ONE); sc_ramp_set(&e->intl, SC_Q15_ONE);
    sc_ramp_set(&e->tail, 0); e->last = 0;
    e->overdub.line.buf = 0;
    e->in = in; e->cpu2 = cpu2; e->bt = 0; e->bpm = 0; e->bpm_hp[0] = e->bpm_hp[1] = 0; e->bpm_say = 0; sc_clkauto_init(&e->cauto); e->hold = e->fallback_blocks = e->dry_clips = 0;
    fx_clear(e); e->fx_n = 0; e->fx_jobs = e->fx_drops = 0;
    e->crate_seed = 0x5C1A5Bu; e->starts = 0; sc_crate_fill(&e->crate, 0, e->crate_seed);
    e->tune = SC_TUNE_BANK; e->tune_at = 0; e->tune_pending = 0; e->bt_dry = e->bt_live = 0;
    e->tune_falls = e->tune_backs = 0;
    { static const sc_handoff ho0; e->handoff = ho0; } { static const sc_scrub sc0; e->scrub = sc0; e->scrub.sfx_idx = SC_SCRUB_SFX_NONE; e->scrub.sfx_vel = SC_SCRUB_SFX_VEL; } e->usb_live = 0; e->live = 0; e->live_held = 0; e->live_cut = 0; e->live_muted = 0;   // v2: no handoff yet, no USB audio in
    return 1;
}

int sc_engine_attach_reverb(sc_engine *e, float *f, int16_t *pre)
{
    if (!f || !sc_reverb_attach(&e->reverb, f + SC_ECHO_SP_FLOATS, pre)) return 0;
    sc_echo_attach_spring(&e->echo, f);
    return 1;
}

int sc_engine_attach_overdub(sc_engine *e, int16_t *buf, uint32_t len)
{
    if (e->overdub.line.buf || !sc_dub_init(&e->overdub, buf, len, SC_OVERDUB_RING_BYTES)) return 0;
    if (sc_bus_add(&e->bus, src_overdub, e, SC_DUB_RETURN_Q15)) return 1;
    e->overdub.line.buf = 0;
    return 0;
}

void sc_engine_overdub(sc_engine *e, int16_t send_q15, int16_t keep_q15)
{
    if (!e->overdub.line.buf) return;
    sc_dub_set_send(&e->overdub, send_q15);
    sc_dub_set_feedback(&e->overdub, keep_q15);
}

static void dub_shut(sc_dub *d) { sc_ramp_set(&d->send, 0); d->fb = 0; }

void sc_engine_panic(sc_engine *e)
{
    e->space.send = e->space.fb = 0;      // SPACE: the panic zeroes the sends' knobs below (its amount waits for them)
    sc_synth_silence(&e->synth);
    sc_shot_silence(&e->shot);
    sc_riddim_silence(&e->riddim);
    sc_groove_silence(&e->groove);
    sc_section_silence(&e->section);
    sc_siren_silence(&e->dsiren); sc_sfx_silence(&e->sfx); sc_sfx_silence(&e->cue_sfx); sc_speech_silence(&e->speech); sc_ramp_set(&e->co_duck, SC_Q15_ONE); sc_ramp_set(&e->co_dry_duck, SC_Q15_ONE); e->co_id = e->co_pull = e->co_then = 0; sc_phaser_panic(&e->phaser); e->combo_armed = e->combo_pending = 0;
    sc_clash_reset(&e->clash);    // a panic ends the clash too: back to IDLE, no cue left over
    sc_preamp_reset(&e->pre, 1); sc_hpf_set(&e->spring_hpf, 0);  // bands open, the HPFs Flat (ramped; snapped at rest when the master reopens)
    e->tune = SC_TUNE_BANK; e->tune_pending = 0;
    if (e->bt) sc_btin_panic(e->bt);   // Bluetooth in: gain ramps to 0, buffered frames dropped; reopens with the master
    while (sc_evq_peek(e->in)) sc_evq_drop(e->in);
    sc_echo_panic(&e->echo);       // PANIC clears the tape: a block at a time while the master is shut
    e->hold = sc_echo_clear_samples(&e->echo);
    sc_reverb_panic(&e->reverb);   // the lines cleared at once, asleep
    fx_clear(e);                   // the block-late dry and the last return too (no job runs: the render's dispatch)
    sc_sweep_panic(&e->sweep);     // B4 off now
    sc_vcancel_panic(&e->usbr.vc); if (e->bt) sc_vcancel_panic(&e->bt->vc);   // B6 off now
    sc_usbroute_panic(&e->usbr);   // B5: the route closes (the platform's playback fades back in)
    if (e->overdub.line.buf) {
        dub_shut(&e->overdub);
        if (e->overdub.line.mask + 1u > e->hold) e->hold = e->overdub.line.mask + 1u;
    }
    e->bus.dc = (sc_lp1){0};      // the DC blocker's tail goes too: the master is shut, no step heard
    sc_ramp_set(&e->master, 0);   // panic: the sound stops at once...
    sc_ramp_set(&e->tail, e->last); sc_ramp_to(&e->tail, 0, SC_RAMP_LEN);   // ...the output glides to 0 (~1.5 ms): no click
}

int sc_engine_quiet(const sc_engine *e) { return !e->hold && sc_synth_quiet(&e->synth) && sc_shot_quiet(&e->shot) && sc_riddim_quiet(&e->riddim)
                                         && sc_groove_quiet(&e->groove) && sc_section_quiet(&e->section) && (!e->bt || sc_btin_quiet(e->bt))
                                         && sc_echo_silent(&e->echo) && sc_reverb_silent(&e->reverb) && fx_in_silent(e) && !e->usbr.route
                                         && sc_speech_quiet(&e->speech) && sc_sfx_quiet(&e->sfx) && sc_sfx_quiet(&e->cue_sfx) && !e->co_then; }   // no tail rings, no callout

// A stamp's slot must be a one-shot: a loop on the stamp player would run on past the round, the clash, its judging
static int one_shot_at(const sc_bank *b, uint8_t idx)
{
    sc_sample x;
    return sc_bank_get(b, idx, &x) && !(x.flags & SC_BANK_LOOP);   // NULL or empty bank, out of range, a loop: 0
}
_Static_assert(SC_SCRUB_SFX_NONE == SC_SECTION_NONE, "no SFX slot is no slot for the section to avoid");

void sc_engine_bank(sc_engine *e, const sc_bank *bank)
{
    sc_shot_silence(&e->shot); e->shot.bank = bank; sc_riddim_bank(&e->riddim, bank); sc_section_bank(&e->section, bank);
    sc_section_avoid(&e->section, e->scrub.sfx_idx);   // the record-rewind SFX is no phrase stab
    for (uint32_t i = 0; bank && !one_shot_at(bank, e->clash.cfg.stamp_idx) && i < bank->count && i < 255u; i++)
        if (one_shot_at(bank, (uint8_t)i)) e->clash.cfg.stamp_idx = (uint8_t)i;   // not a one-shot here: the first one
    e->bus.dc = (sc_lp1){0};                 // a hard stop already: no DC-blocker tail after it
    e->clash.cfg.riddim = e->riddim.idx;     // SC_RIDDIM_NONE == SC_CLASH_NO_RIDDIM: repeats untracked
    sc_crate_fill(&e->crate, bank, e->crate_seed);
}

void sc_engine_crate_seed(sc_engine *e, uint32_t seed) { e->crate_seed = seed; sc_crate_seed(&e->crate, seed); }
int  sc_engine_riddim(sc_engine *e, uint8_t idx)
{
    int ok = sc_riddim_select(&e->riddim, idx);
    e->clash.cfg.riddim = e->riddim.idx;     // the clash tracks repeats of the riddim a round start plays
    return ok;
}

void sc_engine_usb_block(sc_engine *e, const int16_t *mono) { e->usb_src = mono; e->usb_off = 0; }
void sc_engine_attach_btin(sc_engine *e, sc_btin *bt) { e->bt = bt; }
void sc_engine_attach_bpm(sc_engine *e, sc_bpm *b) { if (b) sc_bpm_init(b, e->clock.rate); e->bpm = b; }
// What the BPM tap may hear: the BT / USB stream only (priority: audio > live MIDI > crate), never across a rewind,
// a pull-up (the reload) or the judging; USB only with its route on and frames delivered; the worker needs CPU2.
uint8_t sc_engine_bpm_hold(const sc_engine *e)
{
    if (e->clash.state == SC_CLASH_JUDGE) return SC_BPM_HOLD_JUDGE;
    if (e->clash.state == SC_CLASH_RELOAD) return SC_BPM_HOLD_PULLUP;
    if (e->scrub.duck) return SC_BPM_HOLD_REWIND;
    const uint8_t s = sc_engine_source(e);
    if (s == SC_SRC_USB && (!e->usbr.route || !e->usb_src)) return SC_BPM_HOLD_USB_OFF;
    if (!sc_engine_stream_audible(e)) return e->live ? SC_BPM_HOLD_LIVE : SC_BPM_HOLD_NOSTREAM;
    if (!sc_cpu2_offloaded(e->cpu2 ? e->cpu2 : &(const sc_cpu2){ .state = SC_CPU2_BARRED })) return SC_BPM_HOLD_NO_CPU2;
    return SC_BPM_HOLD_NONE;
}
void sc_engine_mute(sc_engine *e, int mute) { sc_ramp_to(&e->master, mute ? 0 : SC_Q15_ONE, SC_RAMP_LEN); }
void sc_engine_dub_send(sc_engine *e, int16_t q15) { sc_echo_set_send(&e->echo, q15); }

static int stamp_slot_ok(const sc_engine *e) { return one_shot_at(e->shot.bank, e->clash.cfg.stamp_idx); }

int sc_engine_clash_stamp_slot(sc_engine *e, uint8_t idx, uint8_t vel)
{
    if (!one_shot_at(e->shot.bank, idx)) return 0;   // a loop is refused like a slot out of the bank (NO SLOT)
    e->clash.cfg.stamp_idx = idx; e->clash.cfg.stamp_vel = vel < 1u ? 1u : vel > 127u ? 127u : vel;
    return 1;
}

static int clash_live(const sc_clash *c);
uint8_t sc_engine_source(const sc_engine *e)
{
    const int bt = e->bt && (e->clash.cfg.chain && clash_live(&e->clash) ? e->tune == SC_TUNE_BT : e->bt_live >= SC_TUNE_RECOVER(e->clock.rate));
    return sc_src_pick(e->usb_live, bt);
}
// Source priority for live MIDI notes: USB audio or the BT stream while audible (2 s of silence: a paused
// phone still sends clean, silent frames, and live notes play again). USB only with the route on: off, the
// platform plays it after the render and no frames are folded, so the silence gate could never open
int sc_engine_stream_audible(const sc_engine *e)
{
    const uint8_t s = sc_engine_source(e);
    return (s == SC_SRC_USB && e->usbr.route && e->usbr.hush < 2u * e->clock.rate) || (s == SC_SRC_BT && e->bt->hush < 2u * e->clock.rate);
}
// v2 turn handoff (handoff.h): boundary 1, a chained volley boundary (Clash mode, PLAYING); 0, an explicit re-pull,
// which counts as a boundary only between volleys. Reads the clash and the stream's ramps; changes neither (the
// v1 fallback timing and the main page's PLAY / PAUSE turn are untouched).
static uint8_t gate(const sc_engine *e, int boundary)
{
    const uint8_t st = e->clash.state;
    const int between = st != SC_CLASH_PLAYING && st != SC_CLASH_RELOAD;
    const int fading = e->tune_pending || (e->bt && (!sc_ramp_done(&e->bt->fade) || !sc_ramp_done(&e->bt->duck) || !sc_ramp_done(&e->bt->gain)));
    const int reload = st == SC_CLASH_RELOAD || (e->clash.cues & SC_CUE_RELOAD);
    return e->live && !reload ? SC_HO_LIVE : sc_handoff_gate(reload, fading, boundary || between, sc_engine_source(e));
}
static int handoff(sc_engine *e, int boundary)   // a skip taken (not one held back): the BPM starts the new track afresh
{
    if (!sc_handoff_try(&e->handoff, gate(e, boundary), !boundary)) return 0;
    if (e->bpm) sc_bpm_restart(e->bpm);
    return 1;
}
// v2 slice 3 (scrub.h): BACK between volleys only (no boundary of its own), on its own counters. REWIND is the
// pull-up: mid-volley too (a boundary of its own; still never in a reload, a fade or under live MIDI), the BT tune
// rewound and ducked; its record-rewind SFX (a bank one-shot on the voice bus, not ducked) plays whatever the tune
// (no BT, or the stream fading: the scratch alone), unless refused for a reload or live MIDI
static int scrub(sc_engine *e, uint8_t kind, uint8_t beats)
{
    const uint8_t g = gate(e, kind == SC_SCRUB_REWIND);
    const int ok = sc_scrub_try(&e->scrub, g, kind, beats);
    const int alone = kind == SC_SCRUB_REWIND && !ok && (g == SC_HO_NOT_BT || g == SC_HO_FADE);   // no BT hold: the scratch alone
    if (kind == SC_SCRUB_REWIND && (ok || alone)) {
        sc_sample x;
        e->combo_armed = 1; e->combo_rw_at = e->clock.tick;   // the combo: a fader slam may follow
        if (alone) e->scrub.sfx++;           // (counted as a REWIND's would be)
        if (e->scrub.sfx_idx != SC_SCRUB_SFX_NONE && sc_bank_get(e->shot.bank, e->scrub.sfx_idx, &x))
            sc_shot_trigger(&e->shot, e->scrub.sfx_idx, e->scrub.sfx_vel);
        else
            e->scrub.sfx_miss++;
    }
    return ok || alone;                  // (the scratch alone: not refused)
}
int sc_engine_scrub_sfx_slot(sc_engine *e, uint8_t idx, uint8_t vel)
{
    sc_sample x;
    if (idx != SC_SCRUB_SFX_NONE && !sc_bank_get(e->shot.bank, idx, &x)) return 0;
    e->scrub.sfx_idx = idx; e->scrub.sfx_vel = vel < 1u ? 1u : vel > 127u ? 127u : vel;
    sc_section_avoid(&e->section, idx);      // its slot is no phrase stab (NONE: the section's own slots again)
    return 1;
}

// Callout cues: a callout id's variants are its baked phrases (speech.h, none in the committed app/) and the sfx below
// (sfx.h, always there), one picked at random and never the last one again; THEN, an sfx after whichever was picked
// (a phrase, an sfx, or none of them: THEN alone). A phrase is dry, on top of the whole mix ducked (the FX tails too);
// a cue's sfx goes through the FX as the trick sfx do (the dry block), the dry music ducked under it, and back after.
typedef struct { uint8_t fx[SC_CALL_VARIANTS], then; } sc_cue;
static const sc_cue CUES[SC_CALL_N] = {
    [SC_CALL_WHEEL] = { { SC_SFX_AIRHORN }, 0 },       // the WHEEL: its line, or the horn
    [SC_CALL_BIG_TUNE] = { { SC_SFX_AIRHORN }, 0 },    // the other combos: BIG TUNE, or the horn
    [SC_CALL_BOOM] = { { SC_SFX_RICOCHET }, 0 },       // the signature singles (SLAM BACK): BOOM, or the gunshot
    [SC_CALL_READY] = { { 0 }, SC_SFX_AIRHORN },       // the clash page: READY PLAYER ONE, then the horn
};
static uint32_t cue_fx(uint8_t id) { uint32_t n = 0; while (n < SC_CALL_VARIANTS && CUES[id].fx[n]) n++; return n; }
static int cue_playable(uint8_t id) { return id && id < SC_CALL_N && (sc_speech_baked(id) || cue_fx(id) || CUES[id].then); }
static int cue_quiet(const sc_engine *e) { return sc_speech_quiet(&e->speech) && sc_sfx_quiet(&e->cue_sfx) && !e->co_then; }
static void cue_stop(sc_engine *e) { sc_speech_stop(&e->speech); sc_sfx_stop(&e->cue_sfx); e->co_then = 0; }
static int cue_fire(sc_engine *e, uint8_t id)   // one of id's variants now (and its THEN owed): 0 if it has none
{
    const uint32_t ns = sc_speech_phrases(id), n = ns + cue_fx(id);
    if (n) {
        e->co_lfsr = (uint16_t)((e->co_lfsr >> 1) ^ ((e->co_lfsr & 1u) ? 0xB400u : 0u));
        uint32_t v = (uint32_t)(e->co_lfsr >> 3) % n;
        if (n > 1u && v + 1u == e->co_vlast[id]) v = (v + 1u) % n;
        e->co_vlast[id] = (uint8_t)(v + 1u);
        if (v < ns) sc_speech_say_phrase(&e->speech, id, v);
        else { sc_sfx_fire(&e->cue_sfx, CUES[id].fx[v - ns]); e->co_sfx++; }
        e->co_then = CUES[id].then;
        return 1;
    }
    if (!CUES[id].then) return 0;
    sc_sfx_fire(&e->cue_sfx, CUES[id].then); e->co_sfx++; e->co_then = 0;   // THEN alone: now (no gap to duck through)
    return 1;
}
static void cue_step(sc_engine *e)       // each block: a THEN once its phrase or sfx has ended
{
    if (e->co_then && sc_speech_quiet(&e->speech) && sc_sfx_quiet(&e->cue_sfx)) {
        sc_sfx_fire(&e->cue_sfx, e->co_then); e->co_sfx++; e->co_then = 0;
    }
}
// Callouts: queued (one pending; a forced one replaces it), said on the beat after, past the cooldown (the clash's
// stamp_cooldown between two), never over a pull-up. An id with nothing to play (or 0 / out of range) is a no-op.
static void callout_queue(sc_engine *e, uint8_t id, uint8_t forced)
{
    if (!cue_playable(id)) return;
    if (!forced && id == e->co_last) { e->co_repeats++; return; }   // not the same line back to back
    if (e->co_id && (e->co_forced || !forced)) { e->co_dropped++; return; }   // one pending: a forced one wins
    if (e->co_id) e->co_dropped++;
    e->co_id = id; e->co_forced = forced ? 1u : 0u;
    e->co_at = (e->clock.tick / SC_PPQN + 1u) * SC_PPQN;
}
static void callout_cancel(sc_engine *e) { e->co_id = 0; e->co_pull = 0; e->co_then = 0; }
static void callout_step(sc_engine *e)   // each block, after the clash's cues
{
    const uint32_t t = e->clock.tick;
    cue_step(e);
    if (e->co_pull) {                    // a pull-up's callout: straight after its backspin (hw 2026-12-23: the duck's rest
        if (e->scrub.duck) e->co_pull_duck = 1;   // and the beat after it left too much space); no backspin: after the rest
        const int spun = e->co_pull_sfx && sc_shot_quiet(&e->shot);
        if (spun || (!e->scrub.duck && (e->co_pull_duck || t - e->co_pull_at >= SC_CALL_PULL_TICKS))) {
            e->co_pull = 0; callout_queue(e, SC_CALL_PULL_UP, 1);
            if (e->co_id == SC_CALL_PULL_UP) e->co_at = t;   // now, off the grid (the backspin is not on it)
        }
    }
    if (!e->co_id || (int32_t)(t - e->co_at) < 0) return;
    if (e->combo_pending || e->next_owed) { e->co_at = (t / SC_PPQN + 1u) * SC_PPQN; return; }   // a NEXT on its way: the
                                         // line waits for the new tune (its BT duck would read as a fade and hold the NEXT)
    if (t - e->co_at > SC_CALL_STALE_TICKS) { e->co_id = 0; e->co_dropped++; return; }
    if ((e->scrub.duck && e->co_id != SC_CALL_PULL_UP) || e->co_pull) return;      // held through a pull-up (but its own)
    if (e->co_last_at && t - e->co_last_at < e->clash.cfg.stamp_cooldown) return;    // the cooldown
    if (!e->co_forced && !cue_quiet(e)) return;                                      // a callout talking: waits
    if (cue_fire(e, e->co_id)) { e->co_last = e->co_id; e->co_last_at = t ? t : 1u; e->co_said++; }
    e->co_id = 0;
}
#if SC_SPEECH_AUDITION
static void callout_audition(sc_engine *e, uint8_t v)   // CC SC_CC_CALLOUT (QA): now, past the queue and cooldown
{
    if (!v) { sc_speech_stop(&e->speech); return; }
    if (v < SC_CALL_N) { if (sc_speech_fire(&e->speech, v)) e->co_aud = v; return; }
    for (uint8_t i = 1; i < SC_CALL_N; i++) {            // above: the next baked one
        uint8_t id = (uint8_t)((e->co_aud + i - 1u) % (SC_CALL_N - 1u) + 1u);
        if (sc_speech_fire(&e->speech, id)) { e->co_aud = id; return; }
    }
}
#endif

static void clash_cmd(sc_engine *e, uint8_t cmd, uint8_t arg)
{
    if (cmd == SC_CLASH_SEL_RIDDIM) { if (!sc_clash_can_select(&e->clash) || !sc_engine_riddim(e, arg)) sc_clash_refuse(&e->clash); return; }
    if (cmd == SC_CLASH_SEL_SLOT) {          // not in the bank: refused as NO SLOT, the old slot kept
        if (!sc_engine_clash_stamp_slot(e, arg, e->clash.cfg.stamp_vel)) { e->clash.no_slot++; sc_clash_refuse(&e->clash); }
        return;
    }
    if (cmd == SC_CLASH_STAMP) { sc_clash_stamp(&e->clash, stamp_slot_ok(e), e->clock.tick); return; }
    if (cmd == SC_CLASH_REPULL) { if (!handoff(e, 0)) sc_clash_refuse(&e->clash); return; }
    if (cmd == SC_CLASH_BACK || cmd == SC_CLASH_REWIND) {
        if (!scrub(e, cmd == SC_CLASH_BACK ? SC_SCRUB_BACK : SC_SCRUB_REWIND, arg)) sc_clash_refuse(&e->clash);
        else if (cmd == SC_CLASH_REWIND) {   // a pull-up: a callout talking fades, its own is said after the rest
            cue_stop(e); e->co_id = 0;
            e->co_pull = 1; e->co_pull_duck = 0; e->co_pull_at = e->clock.tick;
            e->co_pull_sfx = e->scrub.sfx_idx != SC_SCRUB_SFX_NONE;   // its backspin playing (the shot): said as it ends
        }
        return;
    }
    if (!sc_clash_cmd(&e->clash, cmd, arg, e->clock.tick)) return;
    if (cmd == SC_CLASH_VERDICT && arg == 0u)   // side A wins the round: an NPC knocked out (all: the clash is A's)
        callout_queue(e, e->clash.state == SC_CLASH_DONE ? SC_CALL_MURDER : SC_CALL_KNOCKOUT, 1);
    if (cmd == SC_CLASH_ABORT || cmd == SC_CLASH_START) sc_scrub_cancel(&e->scrub);   // a held REWIND releases now
    if (cmd == SC_CLASH_ABORT) { sc_siren_stop(&e->dsiren); sc_sfx_stop(&e->sfx); cue_stop(e); callout_cancel(e); sc_phaser_set_depth(&e->phaser, 0); e->combo_armed = e->combo_pending = 0; sc_preamp_reset(&e->pre, 0); sc_sweep_set_mode(&e->sweep, SC_SWEEP_OFF); vcancel(e, 0); sc_echo_release(&e->echo); sc_reverb_release(&e->reverb); sc_riddim_stop(&e->riddim); sc_groove_stop(&e->groove); sc_section_stop(&e->section); sc_shot_stop(&e->shot); }   // no cue: faded here (a stamp or ch-10 loop too)
    if (cmd == SC_CLASH_START) {             // GO: a fresh deal from the crate; the stream, if it runs clean, is the tune
        e->starts++;
        if (e->crate.n) sc_crate_seed(&e->crate, e->crate_seed + e->starts * 0x9E3779B9u);
        e->tune = e->clash.cfg.chain && e->bt && e->bt_live >= SC_TUNE_RECOVER(e->clock.rate) ? SC_TUNE_BT : SC_TUNE_BANK;
        e->tune_pending = 0;
    }
}

/* CC 86 SPACE (reverb.h): more reverb send, DECAY and echo INTENSITY on top of their knobs (87, 89, 28), the echo's
 * TREBLE (78) darker, the reverb's LEVEL (84) eased; the knobs' own values kept here, so either order lands the same */
static void space_apply(sc_engine *e)
{
    const uint8_t s = e->space.amt;
    sc_reverb_set_send(&e->reverb, (int16_t)sc_space_up(e->space.send, SC_Q15_ONE, s));
    sc_reverb_set(&e->reverb, 0, (uint8_t)sc_space_up(e->space.decay, 127, s));
    sc_reverb_cc(&e->reverb, SC_CC_REVERB_LEVEL, sc_space_level(e->space.level, s));
    sc_echo_set_fb(&e->echo, (int16_t)sc_space_up(e->space.fb, SC_ECHO_FB_SPACE, s));
    sc_echo_set_tone(&e->echo, sc_space_tone(e->space.tone, s));
}
static void space_cc(sc_engine *e, uint8_t cc, uint8_t v)
{
    if (!e->space.ok) {                          // the knobs as they stand (the first time)
        e->space.ok = 1;
        e->space.send = e->reverb.send_set; e->space.decay = e->reverb.par[0]; e->space.level = e->reverb.level;
        e->space.fb = e->echo.fb_set; e->space.tone = e->echo.tone;
    }
    v &= 127u;
    if (cc == SC_CC_SPACE) e->space.amt = v;
    else if (cc == SC_CC_REVERB_SEND) e->space.send = (int16_t)(v * 258);
    else if (cc == SC_CC_REVERB_DECAY) e->space.decay = v;
    else if (cc == SC_CC_REVERB_LEVEL) e->space.level = v;
    else if (cc == SC_CC_ECHO_FB) e->space.fb = (int16_t)(v * SC_ECHO_FB_MAX / 127);
    else e->space.tone = v;
    space_apply(e);
}
static void clash_cc(sc_engine *e, uint8_t cc, uint8_t v)
{
    if (cc == SC_CC_SPACE || cc == SC_CC_REVERB_SEND || cc == SC_CC_REVERB_DECAY || cc == SC_CC_REVERB_LEVEL
        || cc == SC_CC_ECHO_FB || cc == SC_CC_ECHO_TREBLE) { space_cc(e, cc, v); return; }   // CC 86 SPACE and the knobs under it
    if (sc_preamp_cc(&e->pre, cc, v)) return;   // CC 20-25: isolator keys, key mode, the echo send's HPF (preamp.h)
    if (cc == SC_CC_SPRING_HPF) { sc_hpf_set(&e->spring_hpf, sc_hpf_step_of(v)); return; }   // CC 91: the spring send's
    if (sc_echo_cc(&e->echo, cc, v)) return;    // CC 26-31, 85: the Space Echo (echo.h)
    if (sc_reverb_cc(&e->reverb, cc, v)) return;   // CC 87, 89, 90, 81, 82: the reverb (reverb.h)
    if (sc_sweep_cc(&e->sweep, cc, v)) return;     // CC 14-16: the sweep filter (sweep.h)
    if (cc == SC_CC_VCANCEL) { vcancel(e, v >= 64u); return; }   // CC 17: B6 vocal cancel on both stereo inputs (vcancel.h)
    if (cc == SC_CC_USB_ROUTE) { sc_usbroute_want(&e->usbr, v >= 64u); return; }   // CC 3: USB audio routed in (usbroute.h)
    if (cc == SC_CC_CLASH_VERDICT) { clash_cmd(e, SC_CLASH_VERDICT, v); return; }
    if (sc_phaser_cc(&e->phaser, cc, v)) return;   // CC 93-95: the phaser (phaser.h)
    if (cc == SC_CC_DSIREN) { if (v >= 64u) sc_siren_fire(&e->dsiren, v); else sc_siren_release(&e->dsiren); return; }
    if (cc == SC_CC_REWIND) { if (v >= 64u) clash_cmd(e, SC_CLASH_REWIND, 0); return; }   // CC 92: REWIND (a press; FX-gated)
    if (cc == SC_CC_INT_LEVEL) { sc_ramp_to(&e->intl, v >= 127u ? SC_Q15_ONE : (int16_t)(v * 258), SC_RAMP_LEN); return; }   // CC 53
    if (cc == SC_CC_EXT_LEVEL) { sc_ramp_to(&e->ext, v >= 127u ? SC_Q15_ONE : (int16_t)(v * 258), SC_RAMP_LEN); return; }   // CC 9: BT + USB
#if SC_SPEECH_AUDITION
    if (cc == SC_CC_CALLOUT) { callout_audition(e, v); return; }   // CC 43: QA builds only
#endif
    if (cc == SC_CC_SFX) { if (v) sc_sfx_fire(&e->sfx, v); else sc_sfx_stop(&e->sfx); return; }   // CC 42: a trick / combo sfx
    if (cc == SC_CC_DSIREN_LEVEL) { sc_siren_set_level(&e->dsiren, sc_riddim_cc_q15(v)); return; }
    if (cc == SC_CC_RIDDIM_PRE) {                // the riddim's fader; slammed open after a REWIND: the combo
        const uint32_t t = e->clock.tick;
        if (v <= SC_SLAM_LO) { e->slam_lo = 1; e->slam_lo_at = t; }
        else if (v >= SC_SLAM_HI && e->slam_lo && t - e->slam_lo_at <= SC_SLAM_TICKS && e->combo_armed
                 && t - e->combo_rw_at <= SC_COMBO_TICKS) { e->combo_pending = 1; e->combo_armed = 0; e->combos++; callout_queue(e, SC_CALL_WHEEL, 1); }
        if (v > SC_SLAM_LO) e->slam_lo = 0;
        sc_riddim_set_pre(&e->riddim, sc_riddim_cc_q15(v)); return;
    }
    if (cc == SC_CC_RIDDIM_CUT) { sc_riddim_set_cut(&e->riddim, sc_riddim_cc_q15(v)); return; }
    if (cc == SC_CC_GROOVE_LEVEL) { sc_groove_set_level(&e->groove, sc_riddim_cc_q15(v)); return; }
    if (cc == SC_CC_GROOVE_PAT) { sc_groove_set_pat(&e->groove, (uint8_t)(v >> 6)); return; }
    if (cc == SC_CC_GROOVE_ORGAN) { sc_skank_set_level(&e->groove.organ, sc_riddim_cc_q15(v)); return; }
    if (cc == SC_CC_GROOVE_KEYS) { sc_skank_set_keys(&e->groove.organ, sc_riddim_cc_q15(v)); return; }
    if (cc == SC_CC_GROOVE_SIREN) { sc_siren_set_level(&e->groove.siren, sc_riddim_cc_q15(v)); return; }
    if (cc == SC_CC_GROOVE_GUITAR) { sc_guitar_set_level(&e->groove.guitar, sc_riddim_cc_q15(v)); return; }
    if (cc == SC_CC_SECTION_LEVEL) { sc_section_set_level(&e->section, sc_riddim_cc_q15(v)); return; }
    if (cc == SC_CC_GROOVE_MODE) { e->groove.mode = v >= 64u ? SC_GROOVE_ON : SC_GROOVE_AUTO; return; }
    if (cc == SC_CC_BPM_SAY) { e->bpm_say = v >= 64u; return; }
    if (cc == SC_CC_BPM_SYNC) {           // CC 40 (clkauto.h): the audio BPM's say over the clock
        const uint8_t z = (uint8_t)(v >> 5);
        sc_clkauto_set(&e->cauto, &e->csrc, &e->clock, z == 3u);
        if (e->bpm) sc_bpm_cmd(e->bpm, SC_BPM_CMD_MODE, z == 1u ? SC_BPM_ARM : z == 2u ? SC_BPM_FOLLOW : SC_BPM_DISPLAY);
        return;
    }
    if (cc == SC_CC_CLOCK_SRC) { sc_clkauto_set(&e->cauto, &e->csrc, &e->clock, 0); sc_clocksrc_set(&e->csrc, sc_clocksrc_cc(v)); return; }   // a hand pick: AUTO off
    if (cc == SC_CC_CLASH_MODE) {            // Clash mode on / off: between clashes only
        if (e->clash.state == SC_CLASH_IDLE || e->clash.state == SC_CLASH_DONE) e->clash.cfg.chain = v >= 64u;
        else sc_clash_refuse(&e->clash);
        return;
    }
    if (cc == SC_CC_CLASH_REPULL) { if (v >= 64u) clash_cmd(e, SC_CLASH_REPULL, 0); return; }   // a release: nothing
    if (cc < SC_CC_CLASH_START || cc > SC_CC_CLASH_ABORT || v < 64u) return;   // releases and other CCs: nothing
    static const uint8_t cmd[] = { SC_CLASH_START, SC_CLASH_CMD_RELOAD, SC_CLASH_STAMP, 0, SC_CLASH_ABORT };
    clash_cmd(e, cmd[cc - SC_CC_CLASH_START], 0);
}

// The router/engine boundary: global channel-mode CCs here, everything else by its track.
static void dispatch(sc_engine *e, const sc_event *ev)
{
    if (ev->type == SC_EV_TRIG) { sc_shot_trigger(&e->shot, ev->d1, ev->d2); return; }
    if (ev->type == SC_EV_CLASH) { clash_cmd(e, ev->d1, ev->d2); return; }
    if (ev->type == SC_EV_CALLOUT) { callout_queue(e, ev->d1 < SC_CALL_N ? ev->d1 : 0u, ev->d2 & 1u); return; }
    if (ev->type >= SC_EV_CLOCK && ev->type <= SC_EV_STOP) {
        if (ev->type == SC_EV_CLOCK && ev->port != SC_PORT_LOCAL) sc_clkauto_clock_seen(&e->cauto, ev->port);   // any port: the AUTO pick's
        const uint8_t run = e->csrc.running;
        sc_clocksrc_rt(&e->csrc, &e->clock, ev->type, ev->port);
        if (ev->type == SC_EV_STOP && run && !e->csrc.running) sc_scrub_cancel(&e->scrub);   // MIDI Stop: a hold releases
        return;
    }
    if (ev->type == SC_EV_BPM) {
        if (ev->d1 == SC_BPM_CMD_AUTO) sc_clkauto_set(&e->cauto, &e->csrc, &e->clock, ev->d2);
        else if (e->bpm) sc_bpm_cmd(e->bpm, ev->d1, ev->d2);
        return;
    }
    if (ev->type == SC_EV_NOTE_ON && ev->port != SC_PORT_LOCAL && ev->d2) sc_clkauto_note_seen(&e->cauto);   // heard, muted or not
    if (ev->type == SC_EV_TEMPO) { sc_clocksrc_tempo(&e->csrc, &e->clock, (uint32_t)ev->d1 << 8 | ev->d2); return; }
    if (ev->type == SC_EV_NOTE_ON && ev->port != SC_PORT_LOCAL && ev->track < SC_TRACK_FX && sc_engine_stream_audible(e))
        { e->live_muted++; return; }      // source priority: BT / USB audio over live MIDI notes (offs still pass)
    switch (ev->track) {
    case SC_TRACK_GLOBAL:
        if (ev->type != SC_EV_CC) break;
        if (ev->d1 == SC_CC_ALL_SOUND_OFF) sc_engine_panic(e);
        else if (ev->d1 == SC_CC_ALL_NOTES_OFF) { sc_siren_stop(&e->dsiren); sc_sfx_stop(&e->sfx); sc_synth_release_all(&e->synth); sc_shot_stop(&e->shot); sc_riddim_stop(&e->riddim); sc_groove_stop(&e->groove); sc_section_stop(&e->section); }   // ramped
        break;
    case SC_TRACK_SHOT: {                 // clash CCs (clash.h); below SC_SHOT_NOTE0 rejected
        if (ev->type == SC_EV_CC) { clash_cc(e, ev->d1, ev->d2); break; }
        uint8_t idx = (uint8_t)(ev->d1 >= SC_SHOT_NOTE0 ? ev->d1 - SC_SHOT_NOTE0 : 0xFFu);
        if (ev->type == SC_EV_NOTE_ON && ev->d2) sc_shot_trigger(&e->shot, idx, ev->d2);
        else if (ev->type == SC_EV_NOTE_OFF) sc_shot_release(&e->shot, idx);   // stops loops only
        break;
    }
    case SC_TRACK_SYNTH: sc_synth_event(&e->synth, ev); break;
    case SC_TRACK_BASS:                   // the groove's bass, played live (the groove's steps may still play it)
        if (ev->type == SC_EV_NOTE_ON && ev->d2) sc_groove_live_bass(&e->groove, ev->d1, ev->d2);
        else if (ev->type == SC_EV_NOTE_OFF && ev->d1 == e->groove.bass.note) sc_bass_off(&e->groove.bass);
        break;
    case SC_TRACK_FX: if (ev->type == SC_EV_CC && sc_cc_fx(ev->d1)) clash_cc(e, ev->d1, ev->d2); break;   // FX CCs only
    default: break;
    }
}

// Clash cues -> sound: a reload pulls the tune up (ramped release of voices and one-shots), a stamp fires the
// configured bank sample (empty bank: rejected and counted, silent). The riddim follows: a round start plays it
// from the top (also after a pull-up), a reload pulls it (fade, filter closes), a round end fades it out. The
// groove follows the same cues, from step 0 on the round start's tick (AUTO: only with no riddim in the bank); so
// do the section cues (section.h): a callout on the round start, a stab each phrase, stopped by a reload.
static int clash_live(const sc_clash *c)
{
    return c->state == SC_CLASH_ARMED || c->state == SC_CLASH_PLAYING || c->state == SC_CLASH_RELOAD;
}

static void next_boundary(sc_engine *e)   // a boundary's NEXT; held back by a fade only (a pull-up's duck on it): owed
{
    if (e->next_owed) e->next_lost++;    // (the last one's owed NEXT is this one)
    e->next_owed = 0;
    e->combo_pending = 0;                // a queued combo: this boundary's NEXT is its NEXT (never a double skip)
    if (!handoff(e, 1) && gate(e, 1) == SC_HO_FADE) {
        e->next_owed = 1;                // sent once the fade is done, at most SC_NEXT_OWED_TICKS on (the old song plays on
        e->next_owed_by = e->clock.tick + SC_NEXT_OWED_TICKS;   // otherwise)
    }
}
static void clash_cues(sc_engine *e)
{
    const int due = e->clash.cfg.chain && sc_clash_volley_due(&e->clash, e->clock.tick);
    // Clash mode round lock: a pair's A volley (its arm ending) takes deal slot round / 2 (wrapping), before its
    // start; side B's volley answers on the same riddim. An empty crate keeps the riddim selected.
    if (due && e->crate.n && e->clash.state == SC_CLASH_ARMED) {   // live MIDI in: the deal is held (counted)
        if (e->live) e->live_held++;
        else sc_engine_riddim(e, sc_crate_slot(&e->crate, e->clash.round / 2u));
    }
    // the song changes when a round ends (side B's volley over, into its judge): sides A and B of a round play the same
    // song (A to B: no NEXT, unless a REWIND + slam combo asked one: that boundary serves it)
    if (due && e->clash.state == SC_CLASH_PLAYING && e->combo_pending) {
        next_boundary(e);
    } else if (e->next_owed) {
        const uint8_t g = gate(e, 1), st = e->clash.state;
        if (st == SC_CLASH_IDLE || st == SC_CLASH_DONE || (int32_t)(e->clock.tick - e->next_owed_by) > 0
            || (g != SC_HO_OK && g != SC_HO_FADE)) { e->next_owed = 0; e->next_lost++; }   // too late, or no longer BT's
        else if (g == SC_HO_OK) {
            e->next_owed = 0;
            if (handoff(e, 1)) e->next_late++;
        }
    }
    if (e->combo_pending) {                          // REWIND + fader slam: NEXT now between volleys, else at the boundary
        const uint8_t g = gate(e, 0);
        if (g != SC_HO_MIDVOLLEY) { sc_handoff_try(&e->handoff, g, 1); e->combo_pending = 0; }   // LIVE / RELOAD: held, counted
    }
    {
        const uint8_t was = e->clash.state, side = e->clash.side;
        sc_clash_step(&e->clash, e->clock.tick);
        const int b_end = was == SC_CLASH_PLAYING && side == 1u && e->clash.state == SC_CLASH_JUDGE;
        if (e->clash.cfg.chain && b_end)
            next_boundary(e);                // the round over: the next song (the stream as it plays, before the judge)
        if (b_end) callout_queue(e, SC_CALL_TIME, 0);
    }
    uint8_t q = sc_clash_take_cues(&e->clash);
    if (q & SC_CUE_RELOAD) {
        sc_synth_release_all(&e->synth); sc_shot_stop(&e->shot); sc_riddim_pull(&e->riddim); sc_groove_stop(&e->groove); sc_section_stop(&e->section);
    }
    if (q & SC_CUE_ROUND_END) { sc_riddim_stop(&e->riddim); sc_groove_stop(&e->groove); sc_section_end(&e->section); }
    if ((q & SC_CUE_ROUND_END) && e->clash.state == SC_CLASH_JUDGE) { sc_shot_stop(&e->shot); sc_siren_stop(&e->dsiren); sc_phaser_set_depth(&e->phaser, 0); sc_preamp_reset(&e->pre, 0); sc_sweep_set_mode(&e->sweep, SC_SWEEP_OFF); vcancel(e, 0); sc_echo_release(&e->echo); sc_reverb_release(&e->reverb); }   // judging: bands open, the echo's tails ring
    if (q & SC_CUE_ROUND_START) {
        if (e->tune == SC_TUNE_BANK) {       // v0.2: the riddim, the groove with none (or ON)
            sc_riddim_start(&e->riddim);
            if (e->groove.mode == SC_GROOVE_ON || e->riddim.idx == SC_RIDDIM_NONE) sc_groove_start(&e->groove, e->clock.tick);
        } else if (e->tune == SC_TUNE_SYNTH) {   // fallen back: the synth plays the volley (a pending beat start is moot)
            sc_groove_start(&e->groove, e->clock.tick);
            if (e->tune_pending == 1u) e->tune_pending = 0;
        }                                    // BT: the stream is the tune
        sc_section_start(&e->section, e->clock.tick);
        callout_queue(e, SC_CALL_FORWARD, 0);
    }
    if (q & SC_CUE_STAMP) sc_shot_trigger(&e->shot, e->clash.cfg.stamp_idx, e->clash.cfg.stamp_vel);
}

static uint32_t sat_add(uint32_t a, uint32_t b) { return a + b < a ? 0xFFFFFFFFu : a + b; }
static int reached(uint32_t tick, uint32_t at) { return (int32_t)(tick - at) >= 0; }

// Clash mode's tune, once a block after the stream has mixed (its starved flag is this block's): fall back to the
// synth past the grace, hand back at a bar line once the stream runs clean. Counters and ramps only.
static void tune_block(sc_engine *e, uint32_t k)
{
    if (!e->bt) return;
    const int dry = e->bt->starved;
    e->bt_dry = dry ? sat_add(e->bt_dry, k) : 0; e->bt_live = dry ? 0 : sat_add(e->bt_live, k);
    if (!e->clash.cfg.chain || !clash_live(&e->clash)) { e->tune = SC_TUNE_BANK; e->tune_pending = 0; return; }
    const uint32_t t = e->clock.tick, rate = e->clock.rate;
    const int clean = e->bt_live >= SC_TUNE_RECOVER(rate), playing = e->clash.state == SC_CLASH_PLAYING;
    switch (e->tune) {
    case SC_TUNE_BT:
        if (e->bt_dry < SC_TUNE_GRACE(rate)) break;
        e->tune = SC_TUNE_SYNTH; e->tune_falls++;
        e->tune_pending = 1; e->tune_at = (t / SC_PPQN + 1u) * SC_PPQN;   // the synth comes in on the next beat
        break;
    case SC_TUNE_BANK: case SC_TUNE_SYNTH:
        if (e->tune_pending == 1u && reached(t, e->tune_at)) {
            if (playing) sc_groove_start(&e->groove, e->tune_at);
            e->tune_pending = 0;
        }
        if (e->tune_pending != 2u && clean) { e->tune_pending = 2; e->tune_at = (t / SC_CLASH_BAR + 1u) * SC_CLASH_BAR; }
        else if (e->tune_pending == 2u && dry) {   // it dropped again before the bar: the synth carries on
            e->tune_pending = 0;
            if (e->tune == SC_TUNE_SYNTH && playing && !e->groove.playing) sc_groove_start(&e->groove, t);
        } else if (e->tune_pending == 2u && reached(t, e->tune_at)) {   // the bar line: the stream takes the tune
            if (e->tune == SC_TUNE_SYNTH) e->tune_backs++;
            sc_riddim_stop(&e->riddim); sc_groove_stop(&e->groove);
            e->tune = SC_TUNE_BT; e->tune_pending = 0;
        }
        break;
    default: break;
    }
}

void sc_engine_render(sc_engine *e, int16_t *out, uint32_t n)
{
    while (n) {
        uint32_t k = n < SC_BLOCK ? n : SC_BLOCK;
        sc_clocksrc_block(&e->csrc, &e->clock, k);   // INT: the sample clock; external: its ticks come as events
        if (e->live) {                    // BT / USB audio takes over (before this block's events): live notes cut out, as the riddims do (ramped)
            const uint8_t cut = (uint8_t)sc_engine_stream_audible(e);
            if (cut && !e->live_cut) { sc_synth_release_all(&e->synth); sc_bass_off(&e->groove.bass); sc_shot_stop(&e->shot); }
            e->live_cut = cut;
        } else e->live_cut = 0;
        const sc_event *ev;
        while ((ev = sc_evq_peek(e->in)) && (int32_t)(ev->tick - e->clock.tick) <= 0) {   // due events only
            sc_event x = *ev;
            sc_evq_drop(e->in);           // dropped first: a panic below may flush the queue
            dispatch(e, &x);
        }
        clash_cues(e);
        callout_step(e);
        // the echo's TEMPO SYNC follows the engine's tempo: the internal clock's (set by SC_EV_TEMPO: the seam for a later
        // BPM from the BT / USB audio, clocksrc.h), or, on an external MIDI clock, the tempo measured from it
        {   // TEMPO SYNC off: kept current, unused (the RATE knob sets the delay); on: moves only at a bar line, past the hysteresis
            const uint32_t et = e->csrc.src != SC_CLK_INT && e->csrc.bpm_x100 ? e->csrc.bpm_x100 : e->clock.bpm_x100, eb = e->echo.bpm_x100;
            if (e->echo.sync == SC_ECHO_FREE || !eb || (e->cauto.edge && (et > eb ? et - eb : eb - et) >= SC_BPM_HYST_X100)) e->echo.bpm_x100 = et;
        }
        e->fx_n = k;   // the job's settings: all set before the handoff
        const uint8_t bpm_hold = e->bpm ? sc_engine_bpm_hold(e) : 0;   // read before the handoff (the usb_src the mix below spends)
        int on2 = e->bpm && !bpm_hold && sc_bpm_wants_work(e->bpm) ? sc_cpu2_run(e->cpu2, SC_FAR(fx_bpm_job), e)
                                                                    : sc_cpu2_run(e->cpu2, SC_FAR(sc_engine_fx_job), e);   // the FX bus on CPU2, beside the dry block
        uint32_t bpm_e = 0;           // the BPM tap: the BT / USB sum, dry and pre-FX (before its level, the kills, the HPF sends)
        SC_FAR(sc_synth_render)(&e->synth, e->dry, k);
        sc_groove_tick(&e->groove, e->clock.tick);
        sc_section_tick(&e->section, e->clock.tick);
        sc_riddim_duck(&e->riddim, e->groove.playing);          // groove over the riddim: cap its preamp (headroom)
        sc_riddim_mix(&e->riddim, e->dry, k, &e->dry_clips);   // the riddim joins the dry block: the dub send hears it
        sc_groove_mix(&e->groove, e->dry, k, &e->dry_clips);   // and the groove
        sc_section_mix(&e->section, e->riddim.buf, e->dry, k, &e->dry_clips);   // and the section cues (the deck's block: mixed)
        if (!sc_ramp_done(&e->intl) || e->intl.target != SC_Q15_ONE)   // the internal stream's level (MIXER K4); unity: untouched
            for (uint32_t i = 0; i < k; i++) e->dry[i] = sc_mul_q15(e->dry[i], sc_ramp_next(&e->intl));
        {   // the external sources, summed apart and joined through their level (CC 9: the MIXER page's SELECT)
            int16_t xb[SC_BLOCK];
            for (uint32_t i = 0; i < k; i++) xb[i] = 0;
            if (e->bt) {             // the Bluetooth input: -6 dB nominal, under the same groove duck as the riddim
                sc_btin_duck(e->bt, e->tune == SC_TUNE_SYNTH ? SC_BTIN_HOLD                // fallen back: held silent
                                  : e->scrub.duck && !e->usb_live ? SC_BTIN_SCRUB : e->groove.playing);   // scrubbed: -18 dB (a callout ducks the whole mix: co_duck)
                sc_btin_mix(e->bt, xb, k, &e->dry_clips);
                tune_block(e, k);
            }
            SC_FAR(sc_usbroute_mix)(&e->usbr, e->usb_src ? e->usb_src + e->usb_off : 0, xb, k, &e->dry_clips);   // B5: -6 dB
            if (e->bpm && !bpm_hold) bpm_e = sc_bpm_energy(e->bpm_hp, xb, k);
            if (sc_ramp_done(&e->ext) && e->ext.target == SC_Q15_ONE)   // at unity: as it was, bit for bit
                for (uint32_t i = 0; i < k; i++) sc_add_sat(&e->dry[i], xb[i], &e->dry_clips);
            else
                for (uint32_t i = 0; i < k; i++) sc_add_sat(&e->dry[i], sc_mul_q15(xb[i], sc_ramp_next(&e->ext)), &e->dry_clips);
        }
        e->usb_off += k;
        SC_FAR(sc_preamp_iso_dry)(&e->pre, e->dry, k, &e->dry_clips);   // the band kills: every source, before the FX chain
        {   // a cue's sfx: the dry music ducked under it (before the FX: the sfx's own echo and reverb stay full)
            const int16_t g = sc_sfx_quiet(&e->cue_sfx) ? SC_Q15_ONE : SC_CALL_DUCK_Q15;
            if (e->co_dry_duck.target != g) sc_ramp_to(&e->co_dry_duck, g, g == SC_Q15_ONE ? SC_CALL_DUCK_OUT : SC_CALL_DUCK_IN);
            if (g != SC_Q15_ONE || !sc_ramp_done(&e->co_dry_duck)) sc_ramp_apply(&e->co_dry_duck, e->dry, k);
        }
        if (!sc_siren_quiet(&e->dsiren) || !sc_sfx_quiet(&e->sfx) || !sc_sfx_quiet(&e->cue_sfx)) {   // the dub siren (Stage C),
                                             // the one-shot sfx and a cue's: after the band kills (they never cut them), in the
                                             // dry block, so the sends carry them
            int32_t sa[SC_BLOCK];
            for (uint32_t i = 0; i < k; i++) sa[i] = 0;
            SC_FAR(sc_siren_render)(&e->dsiren, sa, k);
            SC_FAR(sc_sfx_render)(&e->sfx, sa, k);
            SC_FAR(sc_sfx_render)(&e->cue_sfx, sa, k);
            for (uint32_t i = 0; i < k; i++) sc_add_sat(&e->dry[i], sa[i], &e->dry_clips);
        }
        if (on2 && sc_cpu2_wait(e->cpu2) != 0) { on2 = 0; e->fx_drops++; }   // dropped (given up): redo it here
        if (on2) e->fx_jobs++;
        else { SC_FAR(sc_engine_fx_job)(e); e->fallback_blocks++; }
        fx_push(e, k);                // the job is back: fx_in is CPU0's again
        if (e->bpm) {                 // the ring is CPU0's again too: feed it; a tempo due lands only on a bar line (INT)
            if (sc_bpm_feed(e->bpm, bpm_e, k, bpm_hold)) sc_clkauto_onset(&e->cauto, e->clock.tick);
        }
        sc_clkauto_block(&e->cauto, &e->csrc, &e->clock, e->bpm, k);   // the AUTO pick (off: telemetry only)
        if (e->bpm) {
            const uint32_t t = sc_bpm_bar_ex(e->bpm, e->clock.tick, SC_CLK_BAR_TICKS, e->clock.bpm_x100, sc_clkauto_follow(&e->cauto));
            if (t && e->csrc.src == SC_CLK_INT) sc_clocksrc_tempo(&e->csrc, &e->clock, t);
        }
        sc_bus_render(&e->bus, out, k);
        {   // a callout: the whole mix (the FX returns too: a dub's tails) ducked under it, then it on top, dry (no sends)
            const int talk = !sc_speech_quiet(&e->speech) || (e->co_then && sc_sfx_quiet(&e->cue_sfx));   // (a THEN's gap: still down)
            const int16_t g = talk ? SC_CALL_DUCK_Q15 : SC_Q15_ONE;
            if (e->co_duck.target != g) sc_ramp_to(&e->co_duck, g, g == SC_Q15_ONE ? SC_CALL_DUCK_OUT : SC_CALL_DUCK_IN);
            if (talk || !sc_ramp_done(&e->co_duck)) {
                sc_ramp_apply(&e->co_duck, out, k);
                int32_t sa[SC_BLOCK];
                for (uint32_t i = 0; i < k; i++) sa[i] = 0;
                SC_FAR(sc_speech_render)(&e->speech, sa, k);
                for (uint32_t i = 0; i < k; i++) sc_add_sat(&out[i], sa[i], &e->bus.post_clips);
            }
        }
        sc_ramp_apply(&e->master, out, k);
        for (uint32_t i = 0; i < k && !sc_ramp_done(&e->tail); i++) sc_add_sat(&out[i], sc_ramp_next(&e->tail), &e->bus.post_clips);
        sc_bus_meter_out(&e->bus, out, k);
        e->last = out[k - 1];
        if (e->hold) {               // lines emptying (send and feedback 0): reopen only after the last old tap
            e->hold = e->hold > k ? e->hold - k : 0;
            if (!e->hold) {          // lines empty: no tail
                e->bus.dc = (sc_lp1){0}; sc_preamp_clear(&e->pre); sc_hpf_clear(&e->spring_hpf); sc_ramp_to(&e->master, SC_Q15_ONE, SC_RAMP_LEN);
                if (e->bt) sc_btin_open(e->bt);
            }
        }
        out += k; n -= k;
    }
}

// Main loop (read-only): something plays: the BT / USB stream while audible (its silence gate, as live MIDI's), or
// the engine's own voices, riddim, groove, section or one-shots. The Home scene's idle steps only while it does.
int sc_engine_audible(const sc_engine *e)
{
    return sc_engine_stream_audible(e) || !sc_synth_quiet(&e->synth) || !sc_shot_quiet(&e->shot) || !sc_riddim_quiet(&e->riddim)
           || !sc_groove_quiet(&e->groove) || !sc_section_quiet(&e->section);
}
