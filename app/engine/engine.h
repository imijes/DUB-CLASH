// SPDX-License-Identifier: MPL-2.0
// The vertical slice: deterministic clock -> event queue -> synth -> shared voice bus (dry + dub
// return) -> ramped master. One render call per audio block; no heap, logging, flash or waits.
#ifndef SC_ENGINE_H
#define SC_ENGINE_H
#include <stdint.h>
#include "clock.h"
#include "evq.h"
#include "voice_bus.h"
#include "delay.h"
#include "synth.h"
#include "siren.h"
#include "cpu2.h"
#include "clash.h"
#include "btin.h"
#include "clocksrc.h"
#include "handoff.h"
#include "scrub.h"
#include "bpm.h"
#include "satta.h"
#include "clkauto.h"
#include "preamp.h"
#include "echo.h"
#include "reverb.h"
#include "sweep.h"
#include "phaser.h"
#include "sfx.h"
#include "speech.h"
#include "usbroute.h"
#include "tubby.h"
#define SC_DUB_RETURN_Q15 16384   // dub return at -6 dB on the bus: headroom for feedback build-up
// Clash mode's tune (chain on, a clash running), the source's stream's (USB's while it is live, else Bluetooth's: the
// same rules for both): NONE no stream seen (the round runs on the clock, the player's own sound only); BT the stream
// is the volley's tune; DROP the stream dropped or starved past SC_TUNE_GRACE: held silent (the round runs on) until
// it has run SC_TUNE_RECOVER clean, then faded back in on the next bar line
enum { SC_TUNE_NONE, SC_TUNE_BT, SC_TUNE_DROP };
#define SC_TUNE_GRACE(rate)   ((rate) / 4u)   // 250 ms starved: dropped
#define SC_TUNE_RECOVER(rate) ((rate) / 2u)   // 500 ms clean: hand back

typedef struct {
    sc_clock clock;
    sc_clocksrc csrc;             // the clock's source: INT, or MIDI clock from one port (CC 117)
    sc_evq  *in;                  // events from midi/ (consumer side)
    const sc_cpu2 *cpu2;          // NULL or not RUNNING: render on CPU0 (deterministic fallback)
    sc_synth synth;
    sc_echo  echo;                // the dub send: the Space Echo (echo.h, Stage B1), on the pool line
    sc_reverb reverb;             // beside it (reverb.h, Stage B2): its own send, parallel to the echo; optional (attach_reverb)
    sc_hpf   spring_hpf;          // the reverb send's stepped HPF (CC 91; the echo's is pre.hpf, CC 25)
    sc_sweep sweep;               // Stage B4: band-pass / notch after the preamp (sweep.h); off by default
    sc_speech speech;             // LPC callouts (speech.h): in the dry block as the sfx (through the FX), the dry music
                                  // ducked under it (co_dry_duck)
    sc_ramp   co_dry_duck;        // the dry music under a cue's sfx (before the FX and the sfx): SC_CALL_DUCK_Q15 while it plays
    // the callout queue (engine.c callout_*): one pending, said on the next beat past the cooldown, held through a
    // pull-up; stale after SC_CALL_STALE_TICKS. forced (combos, knock-outs): no anti-repeat, cuts a callout talking
    uint8_t  co_id, co_forced, co_last, co_pull, co_pull_duck, co_aud;
    uint32_t co_at, co_last_at, co_pull_at, co_said, co_dropped, co_repeats;
    sc_sfx    sfx;                // one-shot trick / combo sfx (CC 42: 1.. fires a preset, 0 stops) in the dry block, as the siren
    sc_sfx    cue_sfx;            // a callout's sfx (engine.c's cues: a variant, or its THEN): in the dry block, through the FX
    uint8_t  co_then, co_vlast[SC_CALL_N];   // a cue's sfx owed after its phrase; each cue's last pick (+1; 0 none)
    uint16_t co_lfsr;
    uint32_t co_sfx;              // cue sfx played (a variant or a THEN; a siren preset's too)
    sc_siren cue_siren;           // a cue's dub siren preset (engine.c SC_CUE_SIR): its own voice (the player's untouched)
    uint32_t co_sir_n;            // ...samples left before its trigger is let go (0: let go)
#define SC_SMOKE_BONG_MS 4260u   // the smoke-out's bong hit (bong_pcm.h), ms: the app's smoke-in lasts it
    uint8_t  call_mute;           // the callouts muted (SC_CALL_MUTE_* bits: GLO GLOBAL CALLOUTS)
    uint8_t  call_vol;            // ...their volume, 0..SC_CALL_VOL_MAX (GLO GLOBAL CALLOUT VOLUME)
    sc_ramp  co_vol;              // ...as a gain, ramped (no click as it turns)
    uint8_t  smk_duck;            // the smoke-out (SC_CLASH_SMOKE): the dry music faded out
    uint8_t  smk_say;             // ...its cough said (arg 2, the bong over): the next callout waits for its end
    sc_tubby tubby;               // TUBBY DROP (tubby.h): SC_CLASH_TUBBY's gate, its hold and the snapshot put back
    sc_phaser phaser;             // Stage C: the phaser insert after the sweep (phaser.h); off by default
    sc_siren dsiren;              // Stage C: the dub siren (CC 18 fire / release, 19 level) in the dry block, so the
                                  // Space Echo and spring sends (CC 26 / 87) carry it
    sc_usbroute usbr;             // Stage B5: the computer's USB audio into dry (usbroute.h); off by default
    const int16_t *usb_src;       // this render's routed frames (mono int16, sc_engine_usb_block), or NULL
    uint32_t usb_off;             // how far into them the render is
    sc_clash clash;               // clash rounds / reload state (SC_EV_CLASH commands)
    sc_clkauto cauto;             // the clock source picked by itself (clkauto.h; off by default) + beat telemetry
    struct { uint8_t ok, amt, decay, tone, level; int16_t send, fb; } space;   // SPACE (reverb.h): its amount over the knobs' values (ok: taken)
    uint8_t  bpm_say;             // CC 41 (clkauto.h): the BPM toast on (main loop reads it)
    uint8_t  fx_old;              // CC 46 (SC_CC_FX_OLD) >= 64: the attacks' old code-drawn effects, not ENERGY FX (an A / B)
    int32_t  bpm_hp[2];           // the BPM tap's high-pass states (CPU0's, bpm.h sc_bpm_energy)
    sc_bpm  *bpm;                 // NULL, or the audio BPM detector (bpm.h, sc_engine_attach_bpm): taps the BT / USB sum
    sc_btin *bt;                  // NULL, or the Bluetooth audio in (btin.h, sc_engine_attach_btin): into dry, after the section
    sc_bus   bus;
    sc_preamp pre;                // Stage A preamp (preamp.h): the isolator on the dry block, the echo send's HPF
    sc_ramp  master;              // mute/unmute is ramped
    sc_ramp  intl;                // the internal stream's level (synth, siren, sfx, cues; CC 53): Q15
    sc_ramp  ext;                 // the external sources' level (BT + routed USB, CC 9): Q15, unity by default
    sc_ramp  tail;                // panic declick: the last output sample, ramped to 0 over SC_RAMP_LEN (no step)
    int16_t  last;                // the last output sample rendered (the tail's start)
    int16_t  dry[SC_BLOCK];
    sc_satta *satta;              // NULL, or DUB SATTA's ear (satta.h): fed the BT / USB sum before the band kills, while on
    int16_t *bass_tap;           // the app's (SPEAKER EQ BASS+): each render's dry block after the band kills, n frames (0: none)
    uint32_t hold;                // after a panic: samples the master stays shut while the lines empty
    uint32_t fallback_blocks;     // blocks whose FX job ran on CPU0 (CPU2 not running, refused it, or dropped it)
    // The FX bus (the echo, and the reverb beside it) one block late: each block's job reads fx_in, the dry signal exactly
    // SC_BLOCK samples ago, and writes fx_ret; on CPU2 while CPU0 renders the dry block, else on CPU0. Partitioned:
    // the job touches only fx_in, fx_ret, echo and reverb; CPU0 sets those only before the handoff or after the
    // wait. The output is the same on one core or two.
    int16_t  fx_in[SC_BLOCK], fx_ret[SC_BLOCK];
    uint32_t fx_n;                // the job's length (this block's k)
    uint32_t fx_jobs, fx_drops;   // jobs CPU2 did; jobs it dropped (wait -1), redone on CPU0
    uint32_t dry_clips;           // dry-block samples saturated summing the sources and the FX voices (before the bus)
    uint32_t starts;              // clashes started
    uint8_t  tune;                // SC_TUNE_*
    uint32_t tune_at;             // tick a pending fade back in (a bar line) lands
    uint8_t  tune_pending;        // 2: a fade back in pending at tune_at; 0: none
    uint32_t bt_dry, bt_live;     // samples the Bluetooth stream has been starved / clean in a row (saturating)
    uint32_t st_dry, st_live;     // ...the tune's stream (USB's while live, else Bluetooth's)
    uint8_t  st_usb;              // the tune's stream is USB's
    uint32_t tune_falls, tune_backs;   // drops of the stream; fades back in
    sc_handoff handoff;           // v2 turn handoff (handoff.h): AVRCP NEXT requests at volley boundaries / re-pulls
    sc_scrub scrub;               // v2 slice 3: BACK / clock-gated REWIND requests (scrub.h), between volleys
    volatile uint8_t usb_live;    // USB audio in present and clean (main loop: sc_engine_usb_in; no UAC path yet)
    uint8_t  live;                // live DAW MIDI in (render context: sc_engine_live, from the router's live hold)
    uint8_t  live_cut;            // BT / USB audio the source: live MIDI notes cut (priority: audio > live MIDI)
    uint32_t live_muted;          // live MIDI note-ons dropped under BT / USB audio
    // REWIND + fader slam combo: an accepted REWIND arms it; CC 107 slammed (<= SC_SLAM_LO to >= SC_SLAM_HI within
    // SC_SLAM_TICKS) inside SC_COMBO_TICKS of it queues a NEXT through the handoff gate: mid-volley it waits for the
    // boundary (that boundary's NEXT serves it); LIVE MIDI or a reload hold it back (counted, as handoff.h)
    uint8_t  slam_lo, combo_armed, combo_pending;
    uint32_t slam_lo_at, combo_rw_at, combos;
    // A volley boundary's NEXT held back only by a fade (a pull-up's duck ending on it): owed, taken the block the
    // fade is done while the next volley plays, at most SC_NEXT_OWED_TICKS on; else dropped (counted)
    uint8_t  swap_hold;                  // the app's: hold side B's round-end NEXT (2 V 1, 3 V 1) for its NPC swap (off: sent at once)
    uint8_t  next_owed, next_held;       // ...next_held: side B's round-end NEXT held for the stage's NPC swap (SC_CLASH_NEXT_NOW)
    uint8_t  count_on, count_left;       // the match's countdown (a START from the setup): on; the beats to round 1 (3, 2, 1; 0 none)
    uint8_t  slam_vol, slam_unduck;      // the DUBPLATE SLAM: the volley it was taken in (round + 1; 0 none); a pull-up's
                                         // duck window ignored till it closes (the cut unducked)
    uint32_t slams, slam_nexts;          // slams taken; of those, NEXTs sent
    uint32_t next_owed_by, next_late, next_lost;
} sc_engine;

// dub_buf/dub_len: pool buffer for the dub send (<= SC_DUB_SEND_BYTES). 0 on bad buffer.
int  sc_engine_init(sc_engine *e, uint32_t rate, uint32_t bpm_x100, sc_evq *in, const sc_cpu2 *cpu2,
                    int16_t *dub_buf, uint32_t dub_len);
void sc_engine_render(sc_engine *e, int16_t *out, uint32_t n);   // any n; split into SC_BLOCK chunks
// B5: the routed USB frames for the render that follows (mono int16, n frames; NULL: none). The render's caller
// (app_render) steps e->usbr (sc_usbroute_block) first and passes its route / play level to the platform.
void sc_engine_usb_block(sc_engine *e, const int16_t *mono);
#define SC_FX_FLOATS (SC_ECHO_SP_FLOATS + SC_RV_BUF)   // the float pool: the echo's spring, then the reverb's lines
int  sc_engine_attach_reverb(sc_engine *e, float *f, int16_t *pre);   // SC_FX_FLOATS, SC_RV_PRE_N (SC_REVERB_BYTES); 0: twice
// audio thread only: hard silence (voices, queue, sends, feedback), master shut until the lines are clear
void sc_engine_panic(sc_engine *e);
int  sc_engine_quiet(const sc_engine *e);   // a safe boundary: nothing sounding, no panic hold (read-only)
// Bluetooth audio in (A2DP sink): a ring set up by sc_btin_init, or NULL to detach. Before start or audio thread.
void sc_engine_attach_btin(sc_engine *e, sc_btin *bt);
void sc_engine_attach_bpm(sc_engine *e, sc_bpm *b);   // before the audio starts
uint8_t sc_engine_bpm_hold(const sc_engine *e);       // render: SC_BPM_HOLD_* for this block
// v2: the active source (handoff.h SC_SRC_*): USB audio in over the Bluetooth stream over the local synth
uint8_t sc_engine_source(const sc_engine *e);
int  sc_engine_stream_audible(const sc_engine *e);   // the BT / USB stream over live MIDI: audible (2 s silence gate)
int  sc_engine_audible(const sc_engine *e);          // that, or the engine's own sound (main loop, read-only)
static inline void sc_engine_usb_in(sc_engine *e, int live) { e->usb_live = (uint8_t)(live != 0); }   // main loop
// render context, before sc_engine_render: live MIDI passthrough holds the BT NEXT transitions
static inline void sc_engine_live(sc_engine *e, int live) { e->live = (uint8_t)(live != 0); }
#define SC_SLAM_LO 8u
#define SC_SLAM_HI 120u
#define SC_SLAM_TICKS 6u     // a sixteenth (24 PPQN)
#define SC_COMBO_TICKS 96u   // a bar after the REWIND
#define SC_NEXT_OWED_TICKS 192u   // a boundary NEXT owed through a fade: at most 2 bars late
#define SC_CC_DSIREN 18u      // >= 64 fires the dub siren, < 64 releases it
#define SC_CC_DSIREN_LEVEL 19u
// the dub siren's panel (siren.h), on the FX channel (undefined CCs): TUNE 0-41 LOW, 42-83 MID, 84-127 HIGH, each with
// FINE (ALGO) as v - 21 within its 42 (quarter semitones); MODE v / 14 (A SINE 1, B SINE 2, C TEST, D SQUARE, E LASER,
// F GUN, G HORN, H RICOCHET, I CLASSIC); LFO RATE v >> 5 (SLOW, MEDIUM, FAST, MANUAL); the MANUAL MODULATION
// switches (OCT- DOWN, OCT+ UP) >= 64 held, < 64 let go (a trigger's release lets them go too)
#define SC_CC_SIREN_TUNE 108u
#define SC_CC_SIREN_MODE 109u
#define SC_CC_SIREN_RATE 110u
#define SC_CC_SIREN_DOWN 111u
#define SC_CC_SIREN_UP   112u
#define SC_CALL_DUCK_Q15  8192          // -12 dB: the whole mix (dry, the FX returns: the dub tails too) under a callout
#define SC_CALL_DUCK_IN   512u          // ~12 ms down
#define SC_CALL_DUCK_OUT  6615u         // ~150 ms back up
#define SC_SMOKE_FADE_DOWN 22050u       // the smoke-out: the music faded out whole, ~500 ms
#define SC_SMOKE_FADE_UP   39690u       // ...and back in once the smoke has cleared, ~900 ms
#define SC_CALL_STALE_TICKS (2u * SC_PPQN)   // a queued callout not said within two beats of its beat: dropped
#define SC_CALL_PULL_TICKS (8u * SC_PPQN)    // a pull-up with no duck window (not BT): its callout after two bars
#define SC_CC_FX_OLD 46u      // >= 64: the attacks drawn as before (fx_draw.h), not as ENERGY FX (app.c en_*); < 64 back
#define SC_CC_SFX 42u         // 1..SC_SFX_COUNT-1 fires that one-shot sfx (sfx.h), 0 stops it (FX-gated)
#define SC_CC_INT_LEVEL 53u    // the internal stream's level (the synth), as CC 9
#define SC_CC_SLAM 107u        // the fader the REWIND + slam combo reads (<= SC_SLAM_LO, then >= SC_SLAM_HI); no level of its own
#define SC_CC_Q15(v) ((v) >= 127u ? 32767 : (int16_t)((v) << 8))   // a CC value as a Q15 level; 127 = unity
static inline int16_t sc_cc_q15(uint8_t v) { return SC_CC_Q15(v); }
#define SC_CC_EXT_LEVEL 9u     // the external sources' level (Bluetooth + routed USB audio), v * 258, 127 unity (FX-gated)
#define SC_CC_SPRING_HPF 91u  // the reverb send's HPF position (v * 11 / 128, 0 Flat), as CC 25 the echo's (FX-gated)
#define SC_CC_REWIND 92u      // >= 64: SC_CLASH_REWIND (as the SysEx / page command; arms the CC 107 slam combo)
void sc_engine_mute(sc_engine *e, int mute);
void sc_engine_dub_send(sc_engine *e, int16_t q15);
void sc_engine_fx_job(void *engine);   // the FX bus's block (CPU2's job, or CPU0's when it is not taken)
#endif
