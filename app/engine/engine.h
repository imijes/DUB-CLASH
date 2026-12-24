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
#include "cpu2.h"
#include "bank.h"
#include "clash.h"
#include "riddim.h"
#include "groove.h"
#include "section.h"
#include "btin.h"
#include "clocksrc.h"
#include "crate.h"
#include "handoff.h"
#include "scrub.h"
#include "bpm.h"
#include "clkauto.h"
#include "preamp.h"
#include "echo.h"
#include "reverb.h"
#include "sweep.h"
#include "phaser.h"
#include "sfx.h"
#include "speech.h"
#include "usbroute.h"
#define SC_DUB_RETURN_Q15 16384   // dub return at -6 dB on the bus: headroom for feedback build-up
// Clash mode's tune (chain on, a clash running): BANK the riddim / groove as v0.2 (no Bluetooth seen); BT the
// Bluetooth stream is the volley's tune (riddim and groove held off); SYNTH the stream paused, dropped or starved
// past SC_TUNE_GRACE: the synth groove takes over on the next beat, the stream held silent until it has run
// SC_TUNE_RECOVER clean, then handed back on the next bar line (the groove fades, the stream fades in)
enum { SC_TUNE_BANK, SC_TUNE_BT, SC_TUNE_SYNTH };
#define SC_TUNE_GRACE(rate)   ((rate) / 4u)   // 250 ms starved: fall back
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
    sc_speech speech;             // LPC callouts (speech.h): added after the FX, over the whole mix ducked (co_duck)
    sc_ramp   co_duck;            // the mix under a callout: SC_CALL_DUCK_Q15 while it talks, unity at rest
    sc_ramp   co_dry_duck;        // the dry music under a cue's sfx (before the FX and the sfx): SC_CALL_DUCK_Q15 while it plays
    // the callout queue (engine.c callout_*): one pending, said on the next beat past the cooldown, held through a
    // pull-up; stale after SC_CALL_STALE_TICKS. forced (combos, knock-outs): no anti-repeat, cuts a callout talking
    uint8_t  co_id, co_forced, co_last, co_pull, co_pull_duck, co_pull_sfx, co_aud;
    uint32_t co_at, co_last_at, co_pull_at, co_said, co_dropped, co_repeats;
    sc_sfx    sfx;                // one-shot trick / combo sfx (CC 42: 1.. fires a preset, 0 stops) in the dry block, as the siren
    sc_sfx    cue_sfx;            // a callout's sfx (engine.c's cues: a variant, or its THEN): in the dry block, through the FX
    uint8_t  co_then, co_vlast[SC_CALL_N];   // a cue's sfx owed after its phrase; each cue's last pick (+1; 0 none)
    uint16_t co_lfsr;
    uint32_t co_sfx;              // cue sfx played (a variant or a THEN)
    sc_phaser phaser;             // Stage C: the phaser insert after the sweep (phaser.h); off by default
    sc_siren dsiren;              // Stage C: the dub siren (CC 18 fire / release, 19 level) in the dry block, so the
                                  // Space Echo and spring sends (CC 26 / 87) carry it
    sc_usbroute usbr;             // Stage B5: the computer's USB audio into dry (usbroute.h); off by default
    const int16_t *usb_src;       // this render's routed frames (mono int16, sc_engine_usb_block), or NULL
    uint32_t usb_off;             // how far into them the render is
    sc_dub   overdub;             // optional (sc_engine_attach_overdub): loop of the dry voice
    sc_clash clash;               // clash rounds / reload / dub-stamp state (SC_EV_CLASH commands)
    sc_shot  shot;                // one-shots from the riddim bank (SC_EV_TRIG or MIDI ch 10, bank.h); empty bank: rejected
    sc_riddim riddim;             // the clash's riddim loop (riddim.h): summed into dry, so the dub send hears it
    sc_groove groove;             // synthesized bass + dub drums (groove.h): into dry too; AUTO: rounds with no riddim
    sc_section section;           // round-section callouts / stabs from the bank (section.h): into dry; empty bank: silent
    sc_clkauto cauto;             // the clock source picked by itself (clkauto.h; off by default) + beat telemetry
    struct { uint8_t ok, amt, decay, tone, level; int16_t send, fb; } space;   // SPACE (reverb.h): its amount over the knobs' values (ok: taken)
    uint8_t  bpm_say;             // CC 41 (clkauto.h): the BPM toast on (main loop reads it)
    int32_t  bpm_hp[2];           // the BPM tap's high-pass states (CPU0's, bpm.h sc_bpm_energy)
    sc_bpm  *bpm;                 // NULL, or the audio BPM detector (bpm.h, sc_engine_attach_bpm): taps the BT / USB sum
    sc_btin *bt;                  // NULL, or the Bluetooth audio in (btin.h, sc_engine_attach_btin): into dry, after the section
    sc_bus   bus;
    sc_preamp pre;                // Stage A preamp (preamp.h): the isolator on the dry block, the echo send's HPF
    sc_ramp  master;              // mute/unmute is ramped
    sc_ramp  intl;                // the internal stream's level (synth, riddim instruments, groove, cues; CC 53): Q15
    sc_ramp  ext;                 // the external sources' level (BT + routed USB, CC 9): Q15, unity by default
    sc_ramp  tail;                // panic declick: the last output sample, ramped to 0 over SC_RAMP_LEN (no step)
    int16_t  last;                // the last output sample rendered (the tail's start)
    int16_t  dry[SC_BLOCK];
    uint32_t hold;                // after a panic: samples the master stays shut while the lines empty
    uint32_t fallback_blocks;     // blocks whose FX job ran on CPU0 (CPU2 not running, refused it, or dropped it)
    // The FX bus (the echo, and the reverb beside it) one block late: each block's job reads fx_in, the dry signal exactly
    // SC_BLOCK samples ago, and writes fx_ret; on CPU2 while CPU0 renders the dry block, else on CPU0. Partitioned:
    // the job touches only fx_in, fx_ret, echo and reverb; CPU0 sets those only before the handoff or after the
    // wait. The output is the same on one core or two.
    int16_t  fx_in[SC_BLOCK], fx_ret[SC_BLOCK];
    uint32_t fx_n;                // the job's length (this block's k)
    uint32_t fx_jobs, fx_drops;   // jobs CPU2 did; jobs it dropped (wait -1), redone on CPU0
    uint32_t dry_clips;           // dry-block samples saturated summing the riddim, the groove and the section cues (before the bus)
    sc_crate crate;               // Clash mode's riddims (crate.h): round-locked, deal slot round / 2 for both sides
    uint32_t crate_seed, starts;  // the crate's seed (sc_engine_crate_seed); clashes started (mixed into it)
    uint8_t  tune;                // SC_TUNE_*
    uint32_t tune_at;             // tick a pending fallback (beat) or hand-back (bar) lands; 0: none pending
    uint8_t  tune_pending;
    uint32_t bt_dry, bt_live;     // samples the stream has been starved / clean in a row (saturating)
    uint32_t tune_falls, tune_backs;   // fallbacks to the synth; hand-backs to the stream
    sc_handoff handoff;           // v2 turn handoff (handoff.h): AVRCP NEXT requests at volley boundaries / re-pulls
    sc_scrub scrub;               // v2 slice 3: BACK / clock-gated REWIND requests (scrub.h), between volleys
    volatile uint8_t usb_live;    // USB audio in present and clean (main loop: sc_engine_usb_in; no UAC path yet)
    uint8_t  live;                // live DAW MIDI in (render context: sc_engine_live, from the router's live hold)
    uint32_t live_held;           // round-locked crate deals held back while live (the riddim playing stays)
    uint8_t  live_cut;            // BT / USB audio the source: live MIDI notes cut (priority: audio > live > crate)
    uint32_t live_muted;          // live MIDI note-ons dropped under BT / USB audio
    // REWIND + fader slam combo: an accepted REWIND arms it; CC 107 slammed (<= SC_SLAM_LO to >= SC_SLAM_HI within
    // SC_SLAM_TICKS) inside SC_COMBO_TICKS of it queues a NEXT through the handoff gate: mid-volley it waits for the
    // boundary (that boundary's NEXT serves it); LIVE MIDI or a reload hold it back (counted, as handoff.h)
    uint8_t  slam_lo, combo_armed, combo_pending;
    uint32_t slam_lo_at, combo_rw_at, combos;
    // A volley boundary's NEXT held back only by a fade (a pull-up's duck ending on it): owed, taken the block the
    // fade is done while the next volley plays, at most SC_NEXT_OWED_TICKS on; else dropped (counted)
    uint8_t  next_owed;
    uint32_t next_owed_by, next_late, next_lost;
} sc_engine;

// dub_buf/dub_len: pool buffer for the dub send (<= SC_DUB_SEND_BYTES). 0 on bad buffer.
int  sc_engine_init(sc_engine *e, uint32_t rate, uint32_t bpm_x100, sc_evq *in, const sc_cpu2 *cpu2,
                    int16_t *dub_buf, uint32_t dub_len);
void sc_engine_render(sc_engine *e, int16_t *out, uint32_t n);   // any n; split into SC_BLOCK chunks
// overdub ring in the pool (<= SC_OVERDUB_RING_BYTES); 0 on bad buffer or a full bus
int  sc_engine_attach_overdub(sc_engine *e, int16_t *buf, uint32_t len);
// B5: the routed USB frames for the render that follows (mono int16, n frames; NULL: none). The render's caller
// (app_render) steps e->usbr (sc_usbroute_block) first and passes its route / play level to the platform.
void sc_engine_usb_block(sc_engine *e, const int16_t *mono);
#define SC_FX_FLOATS (SC_ECHO_SP_FLOATS + SC_RV_BUF)   // the float pool: the echo's spring, then the reverb's lines
int  sc_engine_attach_reverb(sc_engine *e, float *f, int16_t *pre);   // SC_FX_FLOATS, SC_RV_PRE_N (SC_REVERB_BYTES); 0: twice
void sc_engine_overdub(sc_engine *e, int16_t send_q15, int16_t keep_q15);   // record level (ramped), loop keep
// audio thread only: hard silence (voices, queue, sends, feedback), master shut until the lines are clear
void sc_engine_panic(sc_engine *e);
int  sc_engine_quiet(const sc_engine *e);   // a safe boundary: nothing sounding, no panic hold (read-only)
// bank: validated by sc_bank_load, or NULL (fallback: triggers rejected). Before start or audio thread.
void sc_engine_bank(sc_engine *e, const sc_bank *bank);
// The clash stamp's bank slot and velocity (vel clamped 1..127): 0, nothing changed, if the slot is not in the
// bank loaded now. Stamps check the slot again when they fire (the bank may change), refusing silently.
int  sc_engine_clash_stamp_slot(sc_engine *e, uint8_t idx, uint8_t vel);
// v2 slice 4: the record-rewind SFX's bank slot (SC_SCRUB_SFX_NONE: off); 0, unchanged, if not in the bank. As above.
int  sc_engine_scrub_sfx_slot(sc_engine *e, uint8_t idx, uint8_t vel);
// the riddim: a bank index (0, nothing changed, if not in the bank loaded now). Before start or audio thread.
int  sc_engine_riddim(sc_engine *e, uint8_t idx);
// Bluetooth audio in (A2DP sink): a ring set up by sc_btin_init, or NULL to detach. Before start or audio thread.
void sc_engine_attach_btin(sc_engine *e, sc_btin *bt);
void sc_engine_attach_bpm(sc_engine *e, sc_bpm *b);   // before the audio starts
uint8_t sc_engine_bpm_hold(const sc_engine *e);       // render: SC_BPM_HOLD_* for this block
void sc_engine_crate_seed(sc_engine *e, uint32_t seed);   // before the audio starts (boot): reshuffles
// v2: the active source (handoff.h SC_SRC_*): USB audio in over the Bluetooth stream over the local synth / bank
uint8_t sc_engine_source(const sc_engine *e);
int  sc_engine_stream_audible(const sc_engine *e);   // the BT / USB stream over live MIDI: audible (2 s silence gate)
int  sc_engine_audible(const sc_engine *e);          // that, or the engine's own sound (main loop, read-only)
static inline void sc_engine_usb_in(sc_engine *e, int live) { e->usb_live = (uint8_t)(live != 0); }   // main loop
// render context, before sc_engine_render: live MIDI passthrough holds the crate deal and the BT NEXT transitions
static inline void sc_engine_live(sc_engine *e, int live) { e->live = (uint8_t)(live != 0); }
#define SC_SLAM_LO 8u
#define SC_SLAM_HI 120u
#define SC_SLAM_TICKS 6u     // a sixteenth (24 PPQN)
#define SC_COMBO_TICKS 96u   // a bar after the REWIND
#define SC_NEXT_OWED_TICKS 192u   // a boundary NEXT owed through a fade: at most 2 bars late
#define SC_CC_DSIREN 18u      // >= 64 fires the dub siren, < 64 releases it
#define SC_CC_DSIREN_LEVEL 19u
#define SC_CALL_DUCK_Q15  8192          // -12 dB: the whole mix (dry, the FX returns: the dub tails too) under a callout
#define SC_CALL_DUCK_IN   512u          // ~12 ms down
#define SC_CALL_DUCK_OUT  6615u         // ~150 ms back up
#define SC_CALL_STALE_TICKS (2u * SC_PPQN)   // a queued callout not said within two beats of its beat: dropped
#define SC_CALL_PULL_TICKS (8u * SC_PPQN)    // a pull-up with no duck window (not BT): its callout after two bars
#define SC_CC_SFX 42u         // 1..SC_SFX_COUNT-1 fires that one-shot sfx (sfx.h), 0 stops it (FX-gated)
#define SC_CC_INT_LEVEL 53u    // the internal stream's level (the synth and the MIDI riddim's instruments), as CC 9
#define SC_CC_EXT_LEVEL 9u     // the external sources' level (Bluetooth + routed USB audio), v * 258, 127 unity (FX-gated)
#define SC_CC_SPRING_HPF 91u  // the reverb send's HPF position (v * 11 / 128, 0 Flat), as CC 25 the echo's (FX-gated)
#define SC_CC_REWIND 92u      // >= 64: SC_CLASH_REWIND (as the SysEx / page command; arms the CC 107 slam combo)
void sc_engine_mute(sc_engine *e, int mute);
void sc_engine_dub_send(sc_engine *e, int16_t q15);
void sc_engine_fx_job(void *engine);   // the FX bus's block (CPU2's job, or CPU0's when it is not taken)
#endif
