// SPDX-License-Identifier: MPL-2.0
#include "engine.h"
#include "gesture.h"                  // (TUBBY DROP: the long delay's thresholds)
#include "hot.h"
#include "backspin_pcm.h"   // the pull-up's record backspin (CC0), from flash
#include "bong_pcm.h"       // the smoke-out's bong hit (CC BY 3.0), from flash
_Static_assert(SC_BONG_LEN * 1000u / SC_BONG_RATE == SC_SMOKE_BONG_MS, "SC_SMOKE_BONG_MS: the bong hit's length");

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
    sc_clash_init(&e->clash, 0);
    sc_preamp_init(&e->pre); sc_hpf_init(&e->spring_hpf);
    sc_bus_set_insert(&e->bus, bus_insert, e);   // the preamp, then the sweep (B4)
    sc_phaser_init(&e->phaser, rate); sc_siren_init(&e->dsiren, e->synth.inc_tab, rate); sc_sfx_init(&e->sfx, rate); sc_sfx_init(&e->cue_sfx, rate); sc_siren_init(&e->cue_siren, e->synth.inc_tab, rate); e->co_sir_n = 0; e->smk_duck = e->smk_say = 0; e->tubby = (sc_tubby){0}; e->tubby.pre_solo = e->tubby.s_solo = SC_ISO_BANDS; sc_speech_init(&e->speech, rate); sc_ramp_set(&e->co_dry_duck, SC_Q15_ONE);
    e->slam_lo = 0; e->combo_armed = e->combo_pending = 0; e->slam_lo_at = e->combo_rw_at = e->combos = 0;
    e->co_id = e->co_forced = e->co_last = e->co_pull = e->co_pull_duck = e->co_aud = 0; e->co_at = e->co_last_at = e->co_pull_at = e->co_said = e->co_dropped = e->co_repeats = 0;
    e->co_then = 0; e->call_mute = 0; e->call_vol = SC_CALL_VOL_MAX; sc_ramp_set(&e->co_vol, SC_Q15_ONE); e->co_lfsr = 0xACE1u; e->co_sfx = 0; for (uint32_t i = 0; i < SC_CALL_N; i++) e->co_vlast[i] = 0;
    e->next_owed = 0; e->next_owed_by = e->next_late = e->next_lost = 0;
    e->slam_vol = e->slam_unduck = 0; e->slams = e->slam_nexts = 0;
    sc_sweep_init(&e->sweep); sc_usbroute_init(&e->usbr); e->usb_src = 0; e->usb_off = 0;
    sc_ramp_set(&e->master, SC_Q15_ONE);
    sc_ramp_set(&e->ext, SC_Q15_ONE); sc_ramp_set(&e->intl, SC_Q15_ONE);
    sc_ramp_set(&e->tail, 0); e->last = 0;
    e->bass_tap = 0;   // (BASS+: none until the app lends one)
    e->satta = 0;      // (DUB SATTA: none until the app lends one)
    e->in = in; e->cpu2 = cpu2; e->bt = 0; e->bpm = 0; e->bpm_hp[0] = e->bpm_hp[1] = 0; e->bpm_say = 0; sc_clkauto_init(&e->cauto); e->hold = e->fallback_blocks = e->dry_clips = 0;
    fx_clear(e); e->fx_n = 0; e->fx_jobs = e->fx_drops = 0;
    e->starts = 0;
    e->tune = SC_TUNE_NONE; e->tune_at = 0; e->tune_pending = 0; e->bt_dry = e->bt_live = e->st_dry = e->st_live = 0; e->st_usb = 0;
    e->tune_falls = e->tune_backs = 0;
    { static const sc_handoff ho0; e->handoff = ho0; } { static const sc_scrub sc0; e->scrub = sc0; } e->usb_live = 0; e->live = 0; e->live_cut = 0; e->live_muted = 0;   // v2: no handoff yet, no USB audio in
    return 1;
}

int sc_engine_attach_reverb(sc_engine *e, float *f, int16_t *pre)
{
    if (!f || !sc_reverb_attach(&e->reverb, f + SC_ECHO_SP_FLOATS, pre)) return 0;
    sc_echo_attach_spring(&e->echo, f);
    return 1;
}


void sc_engine_panic(sc_engine *e)
{
    e->space.send = e->space.fb = 0;      // SPACE: the panic zeroes the sends' knobs below (its amount waits for them)
    sc_synth_silence(&e->synth);
    sc_siren_silence(&e->dsiren); sc_sfx_silence(&e->sfx); sc_sfx_silence(&e->cue_sfx); sc_siren_silence(&e->cue_siren); e->co_sir_n = 0; sc_speech_silence(&e->speech); sc_ramp_set(&e->co_dry_duck, SC_Q15_ONE); e->co_id = e->co_pull = e->co_then = 0; sc_phaser_panic(&e->phaser); e->combo_armed = e->combo_pending = 0;
    sc_clash_reset(&e->clash);    // a panic ends the clash too: back to IDLE, no cue left over
    e->smk_duck = e->smk_say = 0;        // (the smoke-out's duck gone, its cough's wait)
    e->tubby.on = 0; e->tubby.vol = 0;   // (a TUBBY DROP gone: the bands open below, the echo's PUSH with its panic)
    sc_preamp_reset(&e->pre, 1); sc_hpf_set(&e->spring_hpf, 0);  // bands open, the HPFs Flat (ramped; snapped at rest when the master reopens)
    e->tune = SC_TUNE_NONE; e->tune_pending = 0;
    if (e->bt) sc_btin_panic(e->bt);   // Bluetooth in: gain ramps to 0, buffered frames dropped; reopens with the master
    while (sc_evq_peek(e->in)) sc_evq_drop(e->in);
    sc_echo_panic(&e->echo);       // PANIC clears the tape: a block at a time while the master is shut
    e->hold = sc_echo_clear_samples(&e->echo);
    sc_reverb_panic(&e->reverb);   // the lines cleared at once, asleep
    fx_clear(e);                   // the block-late dry and the last return too (no job runs: the render's dispatch)
    sc_sweep_panic(&e->sweep);     // B4 off now
    sc_vcancel_panic(&e->usbr.vc); if (e->bt) sc_vcancel_panic(&e->bt->vc);   // B6 off now
    sc_usbroute_panic(&e->usbr);   // B5: the route closes (the platform's playback fades back in)
    e->bus.dc = (sc_lp1){0};      // the DC blocker's tail goes too: the master is shut, no step heard
    sc_ramp_set(&e->master, 0);   // panic: the sound stops at once...
    sc_ramp_set(&e->tail, e->last); sc_ramp_to(&e->tail, 0, SC_RAMP_LEN);   // ...the output glides to 0 (~1.5 ms): no click
}

int sc_engine_quiet(const sc_engine *e) { return !e->hold && sc_synth_quiet(&e->synth) && (!e->bt || sc_btin_quiet(e->bt))
                                         && sc_echo_silent(&e->echo) && sc_reverb_silent(&e->reverb) && fx_in_silent(e) && !e->usbr.route
                                         && sc_speech_quiet(&e->speech) && sc_sfx_quiet(&e->sfx) && sc_sfx_quiet(&e->cue_sfx) && sc_siren_quiet(&e->cue_siren) && !e->co_then; }   // no tail rings, no callout

void sc_engine_usb_block(sc_engine *e, const int16_t *mono) { e->usb_src = mono; e->usb_off = 0; }
void sc_engine_attach_btin(sc_engine *e, sc_btin *bt) { e->bt = bt; }
void sc_engine_attach_bpm(sc_engine *e, sc_bpm *b) { if (b) sc_bpm_init(b, e->clock.rate); e->bpm = b; }
// What the BPM tap may hear: the BT / USB stream only (priority: audio > live MIDI), never across a rewind,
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

static int clash_live(const sc_clash *c);
uint8_t sc_engine_source(const sc_engine *e)
{
    const int tuned = e->clash.cfg.chain && clash_live(&e->clash);   // (a chained clash: the stream counts only as its tune)
    const int bt = e->bt && (tuned ? e->tune == SC_TUNE_BT && !e->st_usb : e->bt_live >= SC_TUNE_RECOVER(e->clock.rate));
    return sc_src_pick(e->usb_live && (!tuned || e->tune == SC_TUNE_BT), bt);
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
// rewound and ducked. No BT hold (no stream, or it fading): the pull-up still counts (the player's, its hype), unless
// refused for a reload or live MIDI. (Its backspin sound: TODO, the stream's own audio spun back.)
static int scrub(sc_engine *e, uint8_t kind, uint8_t beats)
{
    const uint8_t g = gate(e, kind == SC_SCRUB_REWIND);
    const int ok = sc_scrub_try(&e->scrub, g, kind, beats);
    const int alone = kind == SC_SCRUB_REWIND && !ok && (g == SC_HO_NOT_BT || g == SC_HO_FADE);   // no BT hold: the pull-up alone
    if (kind == SC_SCRUB_REWIND && (ok || alone)) {
        e->combo_armed = 1; e->combo_rw_at = e->clock.tick;   // the combo: a fader slam may follow
        if (alone) e->scrub.pulls++;         // (counted as a REWIND's would be: the stage's hype)
    }
    return ok || alone;                  // (alone: not refused)
}

// Callout cues: a callout id's variants are its baked phrases (speech.h, none in the committed app/) and the sfx below
// (sfx.h, always there), one picked at random and never the last one again; THEN, an sfx after whichever was picked
// (a phrase, an sfx, or none of them: THEN alone). A phrase and a cue's sfx take the trick sfx's path: the dry block
// after the band kills (never cut by them), so the sends carry them through the FX; the dry music ducked under them
// (not the FX returns, nor the callout itself), and back after.
// A variant SC_CUE_SIR(i): the dub siren's preset i (the panel's PRESET list, app.c SIR_PRE, the same order and
// settings) on the cue's own siren voice, its trigger held ms then let go (a lickshot's LFO repeats its shot meanwhile)
typedef struct { uint8_t fx[SC_CALL_VARIANTS], then; } sc_cue;
#define SC_CUE_SIR(i) (0x40u + (i))
enum { CS_CLASSIC, CS_WAIL, CS_RAW, CS_TEST, CS_HILO, CS_LASER, CS_PEW, CS_MGUN, CS_HORN, CS_RICO, CS_N };
static const struct { uint8_t tune, mode, rate; int8_t fine; uint16_t ms; } CUE_SIR[CS_N] = {
    [CS_CLASSIC] = {SC_SIREN_HIGH, SC_SIREN_CLASSIC, SC_SIREN_FAST, 0, 1000},    // A5 falling to A4
    [CS_WAIL]    = {SC_SIREN_MID, SC_SIREN_SINE1, SC_SIREN_MEDIUM, 0, 1500},
    [CS_RAW]     = {SC_SIREN_MID, SC_SIREN_SINE2, SC_SIREN_FAST, 0, 1200},
    [CS_TEST]    = {SC_SIREN_HIGH, SC_SIREN_TEST, SC_SIREN_FAST, 0, 800},     // (the panel's on the 1/16s; free here)
    [CS_HILO]    = {SC_SIREN_MID, SC_SIREN_SQUARE, SC_SIREN_SLOW, 0, 1700},   // one high-low
    [CS_LASER]   = {SC_SIREN_HIGH, SC_SIREN_LASER, SC_SIREN_FAST, 0, 600},    // a few zaps
    [CS_PEW]     = {SC_SIREN_MID, SC_SIREN_LASER, SC_SIREN_MEDIUM, 0, 1000},  // two
    [CS_MGUN]    = {SC_SIREN_LOW, SC_SIREN_GUN, SC_SIREN_MEDIUM, 0, 1000},    // two bursts
    [CS_HORN]    = {SC_SIREN_LOW, SC_SIREN_HORN, SC_SIREN_MANUAL, -18, 900},  // one blast, held
    [CS_RICO]    = {SC_SIREN_LOW, SC_SIREN_RICO, SC_SIREN_MANUAL, 17, 1800},  // one shot
};
static const sc_cue CUES[SC_CALL_N] = {
    [SC_CALL_WHEEL] = { { SC_SFX_AIRHORN, SC_CUE_SIR(CS_CLASSIC), SC_CUE_SIR(CS_HORN) }, 0 },   // its line, a horn, the siren
    [SC_CALL_BIG_TUNE] = { { SC_SFX_AIRHORN, SC_CUE_SIR(CS_WAIL), SC_CUE_SIR(CS_RAW), SC_CUE_SIR(CS_MGUN) }, 0 },   // combos
    [SC_CALL_BOOM] = { { SC_SFX_RICOCHET, SC_CUE_SIR(CS_RICO), SC_CUE_SIR(CS_LASER), SC_CUE_SIR(CS_PEW) }, 0 },   // SLAM BACK
    [SC_CALL_READY] = { { 0 }, SC_SFX_AIRHORN },       // the clash page: READY PLAYER ONE, then the horn
    [SC_CALL_SIREN_CHOP] = { { SC_CUE_SIR(CS_TEST), SC_CUE_SIR(CS_HILO) }, 0 },   // its line, or a siren
};
static void cue_play(sc_engine *e, uint8_t v)   // one sfx, or a siren preset, on the cue's voices
{
    e->co_sfx++;
    if (v < SC_CUE_SIR(0)) { sc_sfx_fire(&e->cue_sfx, v); return; }
    const uint32_t i = v - SC_CUE_SIR(0);
    if (i >= CS_N) return;
    sc_siren *s = &e->cue_siren;
    sc_siren_set_tune(s, CUE_SIR[i].tune); sc_siren_set_mode(s, CUE_SIR[i].mode);
    sc_siren_set_rate(s, CUE_SIR[i].rate); sc_siren_set_fine(s, CUE_SIR[i].fine);
    sc_siren_fire(s, 127);
    e->co_sir_n = (uint32_t)CUE_SIR[i].ms * 65536u / s->ms_q16;   // ms as samples (ms_q16: 65536000 / rate)
}
static int cue_sound_quiet(const sc_engine *e) { return sc_sfx_quiet(&e->cue_sfx) && sc_siren_quiet(&e->cue_siren); }
static uint32_t cue_fx(uint8_t id) { uint32_t n = 0; while (n < SC_CALL_VARIANTS && CUES[id].fx[n]) n++; return n; }
static uint32_t cue_ns(const sc_engine *e, uint8_t id)   // its robot phrases, its sfx variants, its THEN: as not muted
{ return e->call_mute & SC_CALL_MUTE_ROBOT ? 0u : sc_speech_phrases(id); }
static uint32_t cue_nf(const sc_engine *e, uint8_t id) { return e->call_mute & SC_CALL_MUTE_SFX ? 0u : cue_fx(id); }
static uint8_t cue_then(const sc_engine *e, uint8_t id) { return e->call_mute & SC_CALL_MUTE_SFX ? 0u : CUES[id].then; }
static int cue_playable(const sc_engine *e, uint8_t id)
{
    return id && id < SC_CALL_N && e->call_vol && ((sc_speech_baked(id) && cue_ns(e, id)) || cue_nf(e, id) || cue_then(e, id));
}
static int cue_quiet(const sc_engine *e) { return sc_speech_quiet(&e->speech) && cue_sound_quiet(e) && !e->co_then; }
static void cue_stop(sc_engine *e) { sc_speech_stop(&e->speech); sc_sfx_stop(&e->cue_sfx); sc_siren_stop(&e->cue_siren); e->co_sir_n = 0; e->co_then = 0; }
static int cue_fire(sc_engine *e, uint8_t id)   // one of id's variants now (and its THEN owed): 0 if it has none
{
    const uint32_t ns = cue_ns(e, id), n = ns + cue_nf(e, id);
    if (n) {
        e->co_lfsr = (uint16_t)((e->co_lfsr >> 1) ^ ((e->co_lfsr & 1u) ? 0xB400u : 0u));
        uint32_t v = (uint32_t)(e->co_lfsr >> 3) % n;
        if (n > 1u && v + 1u == e->co_vlast[id]) v = (v + 1u) % n;
        e->co_vlast[id] = (uint8_t)(v + 1u);
        if (v < ns) sc_speech_say_phrase(&e->speech, id, v);
        else cue_play(e, CUES[id].fx[v - ns]);
        e->co_then = cue_then(e, id);
        return 1;
    }
    if (!cue_then(e, id)) return 0;
    cue_play(e, cue_then(e, id)); e->co_then = 0;   // THEN alone: now (no gap to duck through)
    return 1;
}
static void cue_step(sc_engine *e)       // each block: a THEN once its phrase or sfx has ended
{
    if (e->co_then && sc_speech_quiet(&e->speech) && cue_sound_quiet(e)) {
        cue_play(e, e->co_then); e->co_then = 0;
    }
}
// Callouts: queued (one pending; a forced one replaces it), said on the beat after, past the cooldown (the clash's
// call_cooldown between two), never over a pull-up. An id with nothing to play (or 0 / out of range) is a no-op.
static void callout_queue(sc_engine *e, uint8_t id, uint8_t forced)
{
    if (!cue_playable(e, id)) return;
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
    if (e->co_pull) {                    // a pull-up's callout: after the duck's rest (no backspin sound yet), or, with no
        if (e->scrub.duck) e->co_pull_duck = 1;   // duck window (not BT), SC_CALL_PULL_TICKS on
        if ((!e->scrub.duck && (e->co_pull_duck || t - e->co_pull_at >= SC_CALL_PULL_TICKS))) {
            e->co_pull = 0; callout_queue(e, SC_CALL_PULL_UP, 1);
            if (e->co_id == SC_CALL_PULL_UP) e->co_at = t;   // now, off the grid (the backspin is not on it)
        }
    }
    if (e->smk_say && sc_speech_quiet(&e->speech)) e->smk_say = 0;
    if (e->smk_say) { if (e->co_id) e->co_at = (t / SC_PPQN + 1u) * SC_PPQN; return; }   // the smoke's cough said out
                                         // first (the line after it on the next beat, not stale)
    if (!e->co_id || (int32_t)(t - e->co_at) < 0) return;
    if (e->combo_pending || e->next_owed) { e->co_at = (t / SC_PPQN + 1u) * SC_PPQN; return; }   // a NEXT on its way: the
                                         // line waits for the new tune (its BT duck would read as a fade and hold the NEXT)
    if (t - e->co_at > SC_CALL_STALE_TICKS) { e->co_id = 0; e->co_dropped++; return; }
    if ((e->scrub.duck && e->co_id != SC_CALL_PULL_UP) || e->co_pull) return;      // held through a pull-up (but its own)
    if (e->co_last_at && t - e->co_last_at < e->clash.cfg.call_cooldown) return;     // the cooldown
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

/* SEL's NEXT trick, the DUBPLATE SLAM (clash.h SC_CLASH_SLAM). Between volleys it is the re-pull (a NEXT, gated as
 * ever), its slam with it. In side A's volley (the player's) it is a hard cut: the slam's sfx, and a NEXT now, past the
 * mid-volley and fade gates (once a volley; never in a reload or under live MIDI). The new song plays on through side
 * B's volley; the round's end still asks its own NEXT. On the cut a pull-up's hold ends and its duck is let go (the cut
 * plays unducked), and no queued combo or owed NEXT is left to skip twice. No Bluetooth source: the slam alone */
static int slam(sc_engine *e)
{
    const sc_clash *c = &e->clash;
    if (c->state != SC_CLASH_PLAYING || c->side != 0u) {   // between volleys (or side B's: refused there, mid-volley)
        if (!handoff(e, 0)) return 0;
        sc_sfx_fire(&e->sfx, SC_SFX_SLAM); e->slams++; e->slam_nexts++;
        return 1;
    }
    const uint8_t vol = (uint8_t)(c->round + 1u);
    if (e->live || (c->cues & SC_CUE_RELOAD) || e->slam_vol == vol) return 0;
    e->slam_vol = vol;
    if (e->scrub.duck) e->slam_unduck = 1;
    sc_scrub_cancel(&e->scrub);              // (a held REWIND released by the main loop, once)
    e->combo_armed = e->combo_pending = 0;
    if (e->next_owed) e->next_owed = 0;      // (this NEXT serves it)
    sc_sfx_fire(&e->sfx, SC_SFX_SLAM); e->slams++;
    if (sc_engine_source(e) == SC_SRC_BT) {
        sc_handoff_try(&e->handoff, SC_HO_OK, 1);
        if (e->bpm) sc_bpm_restart(e->bpm);
        if (e->bt) sc_ramp_set(&e->bt->duck, SC_Q15_ONE);   // (unducked now)
        e->slam_nexts++;
    }
    return 1;
}
// TUBBY DROP (tubby.h): the echo long and intense now (the gesture's thresholds: CHOP THROW's, gesture.h)
static int tubby_echo_long(const sc_engine *e)
{
    const sc_echo *x = &e->echo;
    const float k = x->heads & 4u ? SC_ECHO_HEAD3 : x->heads & 2u ? SC_ECHO_HEAD2 : x->heads & 1u ? 1.0f : 0.0f;
    const int32_t fb = x->push && x->fb_set < SC_ECHO_FB_PUSH ? SC_ECHO_FB_PUSH : x->fb_set;
    return (uint32_t)(sc_echo_target(x) * k * (1000.0f / SC_ECHO_FS)) >= SC_GEST_CHOP_MS && (uint32_t)fb >= SC_GEST_CHOP_FB;
}
static void tubby_end(sc_engine *e, uint8_t why)   // put back (why: SC_TUBBY_END_*); OPENED keeps the player's kills
{
    sc_tubby *t = &e->tubby;
    if (!t->on) return;
    t->on = 0; t->ends[why]++;
    if (why != SC_TUBBY_END_OPENED) sc_preamp_restore(&e->pre, t->s_held, t->s_latch, t->s_solo, t->s_lvl);
    sc_echo_push(&e->echo, t->s_push);
    if (!t->vol) t->cool = SC_TUBBY_COOL_MS * (e->clock.rate / 1000u);
}
static int tubby(sc_engine *e)           // SC_CLASH_TUBBY: 0 refused (the kills left as they are)
{
    sc_tubby *t = &e->tubby;
    const sc_clash *c = &e->clash;
    const int in_clash = c->state != SC_CLASH_IDLE && c->state != SC_CLASH_DONE;
    const uint8_t vol = in_clash ? (uint8_t)(c->round + 1u) : 0u;
    uint8_t why = 0;
    if (t->on) why = SC_TUBBY_ON;
    else if (e->pre.kill != 15u) why = SC_TUBBY_NO_KILLS;
    else if (!tubby_echo_long(e)) why = SC_TUBBY_NO_ECHO;
    else if (e->live || (in_clash && (c->state != SC_CLASH_PLAYING || c->side != 0u || (c->cues & SC_CUE_RELOAD)))) why = SC_TUBBY_GATE;
    else if (in_clash ? t->vol == vol : t->cool != 0u) why = SC_TUBBY_TAKEN;
    if (why) { t->why = why; t->refused++; return 0; }
    sc_tubby_snap(t, &e->pre, e->echo.push);
    t->on = 1; t->vol = vol; t->t0 = e->clock.tick; t->fires++;
    sc_echo_push(&e->echo, 1);               // the tape's feedback past 1: the tail rings on through the strip
    return 1;
}
static void tubby_step(sc_engine *e, uint32_t k)   // each block
{
    sc_tubby *t = &e->tubby;
    const sc_clash *c = &e->clash;
    if (!t->on) { t->cool = t->cool > k ? t->cool - k : 0u; return; }
    if (t->vol && (c->state != SC_CLASH_PLAYING || (uint8_t)(c->round + 1u) != t->vol)) tubby_end(e, SC_TUBBY_END_CANCEL);
    else if (e->pre.kill != 15u) tubby_end(e, SC_TUBBY_END_OPENED);
    else if (e->clock.tick - t->t0 >= SC_TUBBY_TICKS) tubby_end(e, SC_TUBBY_END_TAIL);
}
static void next_boundary(sc_engine *e);
static void clash_cmd(sc_engine *e, uint8_t cmd, uint8_t arg)
{
    if (cmd == SC_CLASH_REPULL) { if (!handoff(e, 0)) sc_clash_refuse(&e->clash); return; }
    if (cmd == SC_CLASH_TUBBY) { if (!tubby(e)) sc_clash_refuse(&e->clash); return; }
    if (cmd == SC_CLASH_CALL_MUTE) {         // GLO GLOBAL CALLOUTS: what is muted now (one already sounding: let go too)
        e->call_mute = (uint8_t)(arg & (SC_CALL_MUTE_ROBOT | SC_CALL_MUTE_SFX));
        if ((e->call_mute & SC_CALL_MUTE_ROBOT) && !sc_speech_quiet(&e->speech)) sc_speech_stop(&e->speech);
        if (e->call_mute & SC_CALL_MUTE_SFX) { sc_sfx_stop(&e->cue_sfx); sc_siren_stop(&e->cue_siren); e->co_sir_n = 0; e->co_then = 0; }
        if (e->co_id && !cue_playable(e, e->co_id)) e->co_id = 0;   // (a pending one with nothing left: gone)
        return;
    }
    if (cmd == SC_CLASH_STAMP) { sc_sfx_fire(&e->sfx, SC_SFX_STAMP); return; }   // the title's version stamp
    if (cmd == SC_CLASH_CALL_VOL) {          // GLO GLOBAL CALLOUT VOLUME: squared, unity at the top
        e->call_vol = (uint8_t)(arg > SC_CALL_VOL_MAX ? SC_CALL_VOL_MAX : arg);
        const int16_t g = (int16_t)((uint32_t)SC_Q15_ONE * e->call_vol * e->call_vol / (SC_CALL_VOL_MAX * SC_CALL_VOL_MAX));
        if (cue_quiet(e)) sc_ramp_set(&e->co_vol, g); else sc_ramp_to(&e->co_vol, g, SC_RAMP_LEN);   // (sounding: ramped)
        if (!e->call_vol) { cue_stop(e); e->co_id = 0; }   // (none: one sounding let go, a pending one gone)
        return;
    }
    if (cmd == SC_CLASH_SMOKE) {             // the smoke-out: its duck and bong, its end
        if (arg == 1u) { e->smk_duck = 1; sc_sfx_sample_adpcm(&e->sfx, SC_BONG_ADPCM, SC_BONG_LEN, SC_BONG_RATE); }
        else if (!arg) e->smk_duck = 0;
        else if (arg == 2u && cue_playable(e, SC_CALL_COUGH)) {   // the bong over: the robot's cough now (off the grid)
            cue_stop(e);
            if (cue_fire(e, SC_CALL_COUGH)) { e->smk_say = 1; e->co_said++; }
        }
        return;
    }
    if (cmd == SC_CLASH_SLAM) { tubby_end(e, SC_TUBBY_END_CANCEL); if (!slam(e)) sc_clash_refuse(&e->clash); return; }
    if (cmd == SC_CLASH_NEXT_NOW) { if (!e->next_held) { sc_clash_refuse(&e->clash); return; } e->next_held = 0; next_boundary(e); return; }
    if (cmd == SC_CLASH_BACK || cmd == SC_CLASH_REWIND) {
        if (!scrub(e, cmd == SC_CLASH_BACK ? SC_SCRUB_BACK : SC_SCRUB_REWIND, arg)) sc_clash_refuse(&e->clash);
        else if (cmd == SC_CLASH_REWIND) {   // a pull-up: a callout talking fades, its own is said after the rest;
            tubby_end(e, SC_TUBBY_END_CANCEL);   // (a TUBBY DROP let go first: the kills, EQ and PUSH put back)
            cue_stop(e); e->co_id = 0;       // the record's backspin now (backspin_pcm.h, from flash)
            sc_sfx_sample_adpcm(&e->sfx, SC_BACKSPIN_ADPCM, SC_BACKSPIN_LEN, SC_BACKSPIN_RATE);
            e->co_pull = 1; e->co_pull_duck = 0; e->co_pull_at = e->clock.tick;
        }
        return;
    }
    if (cmd == SC_CLASH_START && e->clash.state == SC_CLASH_CONT) cmd = SC_CLASH_CONTINUE;   // (PLAY at CONTINUE?: on)
    if (!sc_clash_cmd(&e->clash, cmd, arg, e->clock.tick)) return;
    if (cmd == SC_CLASH_VERDICT && e->next_held && e->clash.state == SC_CLASH_ARMED)
        e->clash.lead += SC_CLASH_BAR;       // the NPC swap's time: a bar more before side A (still on a bar line)
    if (cmd == SC_CLASH_VERDICT && e->next_held && e->clash.state != SC_CLASH_ARMED) { e->next_held = 0; next_boundary(e); }   // over: as ever
    if (cmd == SC_CLASH_ABORT || cmd == SC_CLASH_START) e->next_held = 0;
    if (cmd == SC_CLASH_VERDICT && arg == 0u)   // side A wins the round: an NPC knocked out (all: the clash is A's)
        callout_queue(e, e->clash.state == SC_CLASH_DONE ? SC_CALL_MURDER : SC_CALL_KNOCKOUT, 1);
    if (cmd == SC_CLASH_ABORT || cmd == SC_CLASH_START) { sc_scrub_cancel(&e->scrub); e->slam_vol = 0; }   // a held REWIND releases now
    if (cmd == SC_CLASH_ABORT || cmd == SC_CLASH_START) { tubby_end(e, SC_TUBBY_END_CANCEL); e->tubby.vol = 0; }
    if (cmd == SC_CLASH_ABORT) { sc_siren_stop(&e->dsiren); sc_sfx_stop(&e->sfx); cue_stop(e); callout_cancel(e); sc_phaser_set_depth(&e->phaser, 0); e->combo_armed = e->combo_pending = 0; sc_preamp_reset(&e->pre, 0); sc_sweep_set_mode(&e->sweep, SC_SWEEP_OFF); vcancel(e, 0); sc_echo_release(&e->echo); sc_reverb_release(&e->reverb); }   // no cue: faded here
    if (cmd == SC_CLASH_START) {             // GO: the stream, if it runs clean, is the tune
        e->starts++;
        e->count_on = 1, e->count_left = 0;  // the match's countdown: its last three beats before round 1 (count_step)
        e->tune = e->clash.cfg.chain && e->st_live >= SC_TUNE_RECOVER(e->clock.rate) ? SC_TUNE_BT : SC_TUNE_NONE;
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
    if (cc >= SC_CC_ISO_SUB && cc <= SC_CC_ISO_TOPS) sc_tubby_pre(&e->tubby, &e->pre);   // (a strip's "before")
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
    if (cc == SC_CC_DSIREN_LEVEL) { sc_siren_set_level(&e->dsiren, sc_cc_q15(v)); return; }
    if (cc >= SC_CC_SIREN_TUNE && cc <= SC_CC_SIREN_UP) {   // CC 108-112: the siren's panel (siren.h)
        if (cc == SC_CC_SIREN_TUNE) {            // 42 values a TUNE: FINE + 21 within it
            const uint32_t t = v / 42u < SC_SIREN_TUNES ? v / 42u : SC_SIREN_TUNES - 1u;
            sc_siren_set_tune(&e->dsiren, t); sc_siren_set_fine(&e->dsiren, (int32_t)(v - t * 42u) - 21);
        } else if (cc == SC_CC_SIREN_MODE) sc_siren_set_mode(&e->dsiren, v / 14u < SC_SIREN_MODES ? v / 14u : SC_SIREN_MODES - 1u);
        else if (cc == SC_CC_SIREN_RATE) { sc_siren_set_sync(&e->dsiren, v >> 4 & 1u); sc_siren_set_rate(&e->dsiren, v >> 5); }   // (each quarter's high half: TEMPO SYNC)
        else sc_siren_manual(&e->dsiren, cc == SC_CC_SIREN_UP ? SC_SIREN_MAN_UP : SC_SIREN_MAN_DOWN, v >= 64u);
        return;
    }
    if (cc == SC_CC_SLAM) {                      // the fader slammed open after a REWIND: the combo
        const uint32_t t = e->clock.tick;
        if (v <= SC_SLAM_LO) { e->slam_lo = 1; e->slam_lo_at = t; }
        else if (v >= SC_SLAM_HI && e->slam_lo && t - e->slam_lo_at <= SC_SLAM_TICKS && e->combo_armed
                 && t - e->combo_rw_at <= SC_COMBO_TICKS) { e->combo_pending = 1; e->combo_armed = 0; e->combos++; callout_queue(e, SC_CALL_WHEEL, 1); }
        if (v > SC_SLAM_LO) e->slam_lo = 0;
        return;
    }
    if (cc == SC_CC_BPM_SAY) { e->bpm_say = v >= 64u; return; }
    if (cc == SC_CC_FX_OLD) { e->fx_old = v >= 64u; return; }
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
    static const uint8_t cmd[] = { SC_CLASH_START, SC_CLASH_CMD_RELOAD, SC_CLASH_END, 0, SC_CLASH_ABORT };   // CC 104 END
                                             // (CONTINUE?'s no: START is its yes; was STAMP, retired)
    clash_cmd(e, cmd[cc - SC_CC_CLASH_START], 0);
}

// The router/engine boundary: global channel-mode CCs here, everything else by its track.
static void dispatch(sc_engine *e, const sc_event *ev)
{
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
        else if (ev->d1 == SC_CC_ALL_NOTES_OFF) { sc_siren_stop(&e->dsiren); sc_sfx_stop(&e->sfx); sc_synth_release_all(&e->synth); }   // ramped
        break;
    case SC_TRACK_CLASH:                   // the clash CCs (clash.h) on this track's channel; its notes: nothing now
        if (ev->type == SC_EV_CC) clash_cc(e, ev->d1, ev->d2);
        break;
    case SC_TRACK_SYNTH: sc_synth_event(&e->synth, ev); break;
    case SC_TRACK_FX: if (ev->type == SC_EV_CC && sc_cc_fx(ev->d1)) clash_cc(e, ev->d1, ev->d2); break;   // FX CCs only
    default: break;
    }
}

// Clash cues -> sound: a reload pulls the tune up (the BT stream rewound and ducked: scrub.h; the synth's voices
// released), a round start says FORWARD, the judging opens the bands and lets the echo's tails ring.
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
// The match's countdown, arcade style: on round 1's last three beats (ARMED: a bar at least) 3, 2, 1 blips, then GO
// as the round starts, all on the clock (count_left: what the screen shows). Anything else (an abort): no count
static void count_step(sc_engine *e)
{
    const sc_clash *c = &e->clash;
    if (!e->count_on) return;
    if (c->state == SC_CLASH_ARMED) {
        const uint32_t end = c->t0 + c->cfg.arm_ticks + c->lead, t = e->clock.tick;
        const uint32_t left = (int32_t)(end - t) > 0 ? (end - t + SC_PPQN - 1u) / SC_PPQN : 0u;
        if (left <= 3u && left && left != e->count_left) { e->count_left = (uint8_t)left; sc_sfx_fire(&e->sfx, SC_SFX_BLIP); }
        return;
    }
    if (c->state == SC_CLASH_PLAYING && e->count_left) sc_sfx_fire(&e->sfx, SC_SFX_GO);
    e->count_on = 0, e->count_left = 0;
}
static void clash_cues(sc_engine *e)
{
    const int due = e->clash.cfg.chain && sc_clash_volley_due(&e->clash, e->clock.tick);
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
        if (e->clash.cfg.chain && e->clash.cfg.next_each && was == SC_CLASH_PLAYING && side == 0u && e->clash.side == 1u)
            next_boundary(e);                // MILITANT: side B's volley on its own song (the stream's next, as side A's)
        if (e->clash.cfg.chain && b_end && e->swap_hold && e->clash.cfg.crew > 1u)
            e->next_held = 1;                // 2 V 1, 3 V 1: held for the stage's NPC swap (SC_CLASH_NEXT_NOW; side A's start at the latest)
        else if (e->clash.cfg.chain && b_end)
            next_boundary(e);                // the round over: the next song (the stream as it plays, before the judge)
        if (e->next_held && e->clash.state == SC_CLASH_PLAYING) { e->next_held = 0; next_boundary(e); }   // (never sent: now)
        if (e->next_held && (e->clash.state == SC_CLASH_IDLE || e->clash.state == SC_CLASH_DONE)) e->next_held = 0;
        if (b_end) callout_queue(e, SC_CALL_TIME, 0);
    }
    uint8_t q = sc_clash_take_cues(&e->clash);
    if (q & SC_CUE_RELOAD) sc_synth_release_all(&e->synth);
    if ((q & SC_CUE_ROUND_END) && e->clash.state == SC_CLASH_JUDGE) { sc_siren_stop(&e->dsiren); sc_phaser_set_depth(&e->phaser, 0); sc_preamp_reset(&e->pre, 0); sc_sweep_set_mode(&e->sweep, SC_SWEEP_OFF); vcancel(e, 0); sc_echo_release(&e->echo); sc_reverb_release(&e->reverb); }   // judging: bands open, the echo's tails ring
    if (q & SC_CUE_ROUND_START) callout_queue(e, SC_CALL_FORWARD, 0);
}

static uint32_t sat_add(uint32_t a, uint32_t b) { return a + b < a ? 0xFFFFFFFFu : a + b; }
static int reached(uint32_t tick, uint32_t at) { return (int32_t)(tick - at) >= 0; }

// Clash mode's tune, once a block after the streams have mixed (their starved flags this block's): the source's
// stream's (USB's while live: starved with no frames or no route this block; else Bluetooth's), the same rules for
// both: dropped past the grace (held silent, the round runs on), faded back in at a bar line once it runs clean
static void tune_block(sc_engine *e, uint32_t k)
{
    if (e->bt) {
        const int d = e->bt->starved;
        e->bt_dry = d ? sat_add(e->bt_dry, k) : 0; e->bt_live = d ? 0 : sat_add(e->bt_live, k);
    }
    const uint8_t usb = e->usb_live;
    if (!usb && !e->bt) return;
    if (usb != e->st_usb) { e->st_usb = usb; e->st_dry = e->st_live = 0; }   // (the other stream: counted afresh)
    const int dry = usb ? !e->usb_src || !e->usbr.route : e->bt->starved;
    e->st_dry = dry ? sat_add(e->st_dry, k) : 0; e->st_live = dry ? 0 : sat_add(e->st_live, k);
    if (!e->clash.cfg.chain || !clash_live(&e->clash)) { e->tune = SC_TUNE_NONE; e->tune_pending = 0; return; }
    const uint32_t t = e->clock.tick;
    const int clean = e->st_live >= SC_TUNE_RECOVER(e->clock.rate);
    if (e->tune == SC_TUNE_BT) {
        if (e->st_dry >= SC_TUNE_GRACE(e->clock.rate)) { e->tune = SC_TUNE_DROP; e->tune_falls++; e->tune_pending = 0; }
        return;
    }
    if (e->tune == SC_TUNE_NONE) { if (clean) e->tune = SC_TUNE_BT; return; }   // running clean (from GO, or first heard): the tune
    if (e->tune_pending != 2u && clean) { e->tune_pending = 2; e->tune_at = (t / SC_CLASH_BAR + 1u) * SC_CLASH_BAR; }
    else if (e->tune_pending == 2u && dry) e->tune_pending = 0;           // it dropped again before the bar: still held
    else if (e->tune_pending == 2u && reached(t, e->tune_at)) {           // the bar line: the stream fades back in
        if (e->tune == SC_TUNE_DROP) {
            e->tune_backs++;
            if (usb && e->usbr.in.target) { sc_ramp_set(&e->usbr.in, 0); sc_ramp_to(&e->usbr.in, SC_USBR_LEVEL, SC_BTIN_HOLD_LEN); }   // (USB: faded in as BT's)
        }
        e->tune = SC_TUNE_BT; e->tune_pending = 0;
    }
}

void sc_engine_render(sc_engine *e, int16_t *out, uint32_t n)
{
    int16_t *tap = e->bass_tap;           // (BASS+'s source: the dry music and synth after the kills, before the FX)
    while (n) {
        uint32_t k = n < SC_BLOCK ? n : SC_BLOCK;
        sc_clocksrc_block(&e->csrc, &e->clock, k);   // INT: the sample clock; external: its ticks come as events
        if (e->live) {                    // BT / USB audio takes over (before this block's events): live notes cut out (ramped)
            const uint8_t cut = (uint8_t)sc_engine_stream_audible(e);
            if (cut && !e->live_cut) sc_synth_release_all(&e->synth);
            e->live_cut = cut;
        } else e->live_cut = 0;
        const sc_event *ev;
        while ((ev = sc_evq_peek(e->in)) && (int32_t)(ev->tick - e->clock.tick) <= 0) {   // due events only
            sc_event x = *ev;
            sc_evq_drop(e->in);           // dropped first: a panic below may flush the queue
            dispatch(e, &x);
        }
        clash_cues(e);
        count_step(e);
        callout_step(e);
        // the echo's TEMPO SYNC follows the engine's tempo: the internal clock's (set by SC_EV_TEMPO: the seam for a later
        // BPM from the BT / USB audio, clocksrc.h), or, on an external MIDI clock, the tempo measured from it
        {   // TEMPO SYNC off: kept current, unused (the RATE knob sets the delay); on: moves only at a bar line, past the hysteresis
            const uint32_t et = e->csrc.src != SC_CLK_INT && e->csrc.bpm_x100 ? e->csrc.bpm_x100 : e->clock.bpm_x100, eb = e->echo.bpm_x100;
            if (e->echo.sync == SC_ECHO_FREE || !eb || (e->cauto.edge && (et > eb ? et - eb : eb - et) >= SC_BPM_HYST_X100)) e->echo.bpm_x100 = et;
        }
        sc_siren_sync(&e->dsiren, &e->clock);   // the siren's TEMPO SYNC: its LFO on the clock's grid
        e->fx_n = k;   // the job's settings: all set before the handoff
        const uint8_t bpm_hold = e->bpm ? sc_engine_bpm_hold(e) : 0;   // read before the handoff (the usb_src the mix below spends)
        int on2 = e->bpm && !bpm_hold && sc_bpm_wants_work(e->bpm) ? sc_cpu2_run(e->cpu2, SC_FAR(fx_bpm_job), e)
                                                                    : sc_cpu2_run(e->cpu2, SC_FAR(sc_engine_fx_job), e);   // the FX bus on CPU2, beside the dry block
        uint32_t bpm_e = 0;           // the BPM tap: the BT / USB sum, dry and pre-FX (before its level, the kills, the HPF sends)
        int16_t mel[SC_BLOCK];        // the synth (the melodica): apart, so the PREAMP's band kills never cut it
        sc_synth_voice(&e->synth);   // XIP: a changed control worked out (beside CPU2's job), then the RAM render
        SC_FAR(sc_synth_render)(&e->synth, mel, k);
        if (!sc_ramp_done(&e->intl) || e->intl.target != SC_Q15_ONE)   // the internal stream's level (MIXER K4); unity: untouched
            for (uint32_t i = 0; i < k; i++) mel[i] = sc_mul_q15(mel[i], sc_ramp_next(&e->intl));
        for (uint32_t i = 0; i < k; i++) e->dry[i] = 0;
        {   // the external sources, summed apart and joined through their level (CC 9: the MIXER page's SELECT)
            int16_t xb[SC_BLOCK];
            for (uint32_t i = 0; i < k; i++) xb[i] = 0;
            if (e->bt) {             // the Bluetooth input: -6 dB nominal
                if (!e->scrub.duck) e->slam_unduck = 0;   // (a slam's cut: the pull-up's window it let go, closed)
                sc_btin_duck(e->bt, e->tune == SC_TUNE_DROP ? SC_BTIN_HOLD                  // dropped: held silent
                                  : e->scrub.duck && !e->usb_live && !e->slam_unduck ? SC_BTIN_SCRUB : 0);   // scrubbed: -18 dB (a callout ducks the dry music: co_dry_duck)
                sc_btin_mix(e->bt, xb, k, &e->dry_clips);
            }
            SC_FAR(sc_usbroute_mix)(&e->usbr, e->usb_src && !(e->st_usb && e->tune == SC_TUNE_DROP) ? e->usb_src + e->usb_off : 0,
                                    xb, k, &e->dry_clips);   // B5: -6 dB (dropped: held silent, as BT's)
            tune_block(e, k);
            if (e->satta && e->satta->on) {   // DUB SATTA's pre-kill tap: frozen through a scrub / REWIND, the backspin, a drop
                e->satta->hold_eng = (uint8_t)((e->scrub.duck ? SC_SATTA_H_SCRUB : 0u) | (e->sfx.smp ? SC_SATTA_H_SPIN : 0u)
                                     | (e->tune == SC_TUNE_DROP || (e->bt && !e->usb_live && e->bt->starved) ? SC_SATTA_H_DROP : 0u)
                                     | (e->smk_duck ? SC_SATTA_H_SMOKE : 0u));
                sc_satta_feed(e->satta, xb, k);
            }
            if (e->bpm && !bpm_hold) bpm_e = sc_bpm_energy(e->bpm_hp, xb, k);
            if (sc_ramp_done(&e->ext) && e->ext.target == SC_Q15_ONE)   // at unity: as it was, bit for bit
                for (uint32_t i = 0; i < k; i++) sc_add_sat(&e->dry[i], xb[i], &e->dry_clips);
            else
                for (uint32_t i = 0; i < k; i++) sc_add_sat(&e->dry[i], sc_mul_q15(xb[i], sc_ramp_next(&e->ext)), &e->dry_clips);
        }
        e->usb_off += k;
        SC_FAR(sc_preamp_iso_dry)(&e->pre, e->dry, k, &e->dry_clips);   // the band kills: the music only, before the FX chain
        for (uint32_t i = 0; i < k; i++) sc_add_sat(&e->dry[i], mel[i], &e->dry_clips);   // the melodica joins past them
        const int talk = !sc_speech_quiet(&e->speech) || (e->co_then && cue_sound_quiet(e)) || e->smk_duck;   // (a THEN's
                                      // gap: still down; the smoke-out's duck, its whole length)
        tubby_step(e, k);             // TUBBY DROP: its bar, or its end (tubby.h)
        if (e->co_sir_n) {            // a cue's siren preset: its trigger let go once its time is up
            if (e->co_sir_n > k) e->co_sir_n -= k;
            else { e->co_sir_n = 0; sc_siren_release(&e->cue_siren); }
        }
        {   // a callout (its phrase or its sfx): the dry music ducked under it (before the FX: its own echo and reverb full)
            // (the smoke-out: faded out whole, SC_SMOKE_FADE_DOWN, and back in slowly from there, SC_SMOKE_FADE_UP)
            const int16_t g = e->smk_duck ? 0 : cue_sound_quiet(e) && !talk ? SC_Q15_ONE : SC_CALL_DUCK_Q15;
            if (e->co_dry_duck.target != g)
                sc_ramp_to(&e->co_dry_duck, g, !g ? SC_SMOKE_FADE_DOWN : !e->co_dry_duck.target ? SC_SMOKE_FADE_UP
                                             : g == SC_Q15_ONE ? SC_CALL_DUCK_OUT : SC_CALL_DUCK_IN);
            if (g != SC_Q15_ONE || !sc_ramp_done(&e->co_dry_duck)) sc_ramp_apply(&e->co_dry_duck, e->dry, k);
        }
        if (tap) {                    // BASS+'s copy: before the siren, sfx and callouts join (no bass to follow in them)
            for (uint32_t i = 0; i < k; i++) tap[i] = e->dry[i];
            tap += k;
        }
        if (!sc_siren_quiet(&e->dsiren) || !sc_sfx_quiet(&e->sfx) || !cue_sound_quiet(e) || !sc_speech_quiet(&e->speech)) {
                                             // the dub siren (Stage C), the one-shot sfx, a cue's and a callout's phrase: after
                                             // the band kills (they never cut them), in the dry block, so the sends carry them
            int32_t sa[SC_BLOCK];
            for (uint32_t i = 0; i < k; i++) sa[i] = 0;
            SC_FAR(sc_siren_render)(&e->dsiren, sa, k);
            SC_FAR(sc_sfx_render)(&e->sfx, sa, k);
            if (!cue_sound_quiet(e) || !sc_speech_quiet(&e->speech)) {   // the callouts' voices: at their volume
                int32_t sb[SC_BLOCK];
                for (uint32_t i = 0; i < k; i++) sb[i] = 0;
                SC_FAR(sc_sfx_render)(&e->cue_sfx, sb, k);
                if (!sc_siren_quiet(&e->cue_siren)) SC_FAR(sc_siren_render)(&e->cue_siren, sb, k);
                SC_FAR(sc_speech_render)(&e->speech, sb, k);
                for (uint32_t i = 0; i < k; i++) sa[i] += (int32_t)(((int64_t)sb[i] * sc_ramp_next(&e->co_vol)) >> 15);
            }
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
// the engine's own voices (the synth). The Home scene sits only while it does.
int sc_engine_audible(const sc_engine *e)
{
    return sc_engine_stream_audible(e) || !sc_synth_quiet(&e->synth);
}
