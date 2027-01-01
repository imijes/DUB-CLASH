/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Charles Vestal */
/* The template app: every control on the screen as it arrives, by the name the app knows it by (plat.h B_*, EN_*,
 * the keys), and a few of them doing something: the keys play a voice and go out over USB-MIDI (MIDI in plays it
 * too), OCT- / OCT+ set the octave (on GLO SYNTH), MASTER the volume, SAVE stores the settings; the keys are
 * played with velocity and pressure (lib/touch.h), shown on them. One of each thing the platform offers, kept short. Part of the unity build (device/unity.c, host/plat_host.c), after the platform:
 * gfx.c and announce.c are in scope. */
#include "fastmath.h"
#include <stddef.h>

#define SET_MAGIC 0x38534353u            /* "SCS8": the settings record, version 8 (the high score); another magic loads defaults */
#define SET_MAGIC_SCS7 0x37534353u       /* "SCS7": version 7's 88 bytes (BASS+'s knobs), migrated (every field kept, no high score) */
#define SET_SCS7_BYTES 88
#define SET_MAGIC_SCS6 0x36534353u       /* "SCS6": version 6's 88 bytes (a dev build's), migrated (every field kept, BASS+ as made) */
#define SET_SCS6_BYTES 88
#define SET_MAGIC_SCS5 0x35534353u       /* "SCS5": version 5's 84 bytes (SPEAKER EQ alone), migrated (every field kept, BASS+ as made) */
#define SET_SCS5_BYTES 84
#define SET_MAGIC_SCS4 0x34534353u       /* "SCS4": version 4's 80 bytes (no SPEAKER EQ), migrated (every field kept, FLAT) */
#define SET_SCS4_BYTES 80
#define SET_MAGIC_SCS3 0x33534353u       /* "SCS3": version 3's 48 bytes (fewer knobs), migrated (the knobs defaulted) */
#define SET_SCS3_BYTES 48
#define SET_MAGIC_SCS2 0x32534353u       /* "SCS2": version 2's 16 bytes (four tracks), migrated (the knobs defaulted) */
#define SET_SCS2_BYTES 16
#define SET_MAGIC_SCS1 0x31534353u       /* "SCS1": version 1's 12 bytes (two tracks), migrated (bass / FX channels OFF) */
#define SET_SCS1_BYTES 12
#define SET_MAGIC_TPL1 0x54504C31u       /* "TPL1": the template's 8-byte record, migrated (channels defaulted) */
#define SET_TPL1_BYTES 8
#define GLO_PAGES 4u                     /* GLO's subpages: SYNTH, SPEAKER, MIDI, GLOBAL */

#define GLO_SYN 1u                       /* ...SYNTH: K1..K3 the melodica's FILTER FREQ, Q, BREATH, SELECT its LEVEL, PRESET its presets (kept
                                          * with the FX knobs: set.fx.mel), K4 the keys' VELOCITY (the settings: set.vel1);
                                          * OCT- / OCT+ the octave (here alone) */
#define GLO_SPK 2u                       /* ...SPEAKER: SELECT its EQ, FLAT / BASS+ / OFF (settings_t.spk; speaker.h); K1..K4
                                          * BASS+ LEVEL 1..30, DRIVE 1..30, TUNE 120..400 Hz, KICK 0..10 (settings_t.bassp) */
#define GLO_MIDI 3u                      /* ...MIDI: K1..K3 a live track's channel each (GLO_TRACK), K4 GROUP's */
#define GLO_GLOBAL 4u                    /* ...GLOBAL: K1 BOOT TIPS ON / OFF (settings_t.tips_off), K2 USB AUDIO IN ON / OFF
                                          * (settings_t.usb_off), K3 CALLOUTS ON / ROBOT OFF / SFX OFF / BOTH OFF
                                          * (settings_t.call_mute), K4 CALLOUT VOLUME 0..10 (settings_t.call_vol10) */
#define GLO_CHANS 3u                     /* (MIDI's track channels: the bass track is gone, v2-slim) */
#define FX_PAGES 4u                      /* FX's subpages: ECHO, ECHO VOICE, REVERB, PHASER (the siren is LFO's; the HPFs PREAMP's) */
enum { FX_ECHO = 1, FX_VOICE, FX_REVERB, FX_PHASER };
#define FX_CTLS 16u                      /* ...their controls, K1..K4 each at most */
#define PB_SLOTS 32u                     /* the Dub Preamp preset bank (OBJ_PRESETS): its slots, the player's and the NPCs' */
#define PB_NPCS 3u                       /* ...the last three the NPCs' (read-only: TUBBY-BOT, ARK-201, PROF-SCI) */
#define PB_USER (PB_SLOTS - PB_NPCS)     /* ...slots 0..28 the player's */
#define PB_NAME_N 10u                    /* a slot's name: ASCII, fixed width (its unused end 0s) */
#define DECK_TRICKS 2u                   /* SEL's deck tricks: REWIND (the pull-up: BT rewind + the scratch), NEXT */
typedef struct {
    uint32_t magic;
    int8_t octave;                       /* -2 .. +2 */
    uint8_t call_mute;                   /* GLO GLOBAL K3 CALLOUTS (CALL_*: the callouts' robot voice, their SFX muted; the
                                          * byte that was WAVE's, a spare 0 in an older record: ON) */
    uint8_t ble_off;                     /* Bluetooth switched off (REC held); 0, the default: on */
    uint8_t chan[4];                     /* MIDI channel per track (SC_TRACK_*): 0..15, SC_CHAN_OFF, SC_CHAN_OMNI */
    uint8_t follow_chan, follow_track;   /* the follow channel (0..15 or SC_CHAN_OFF) and the track it plays */
    uint8_t sync3;                       /* the BPM SYNC (REC held 2 s; CC 40's v >> 5: 0 OFF, 2 FOLLOW, 3 AUTO), XOR 3:
                                          * a spare 0 (a fresh install, an older record) reads as AUTO */
    uint8_t npc_unlock;                  /* the NPCs' presets unlocked (beaten in a clash), a bit each: a copy of the
                                          * bank's (pbank_t.unlock), only ever added to (a spare 0 in an older record) */
    uint8_t tips_off;                    /* the boot popup (GLO BOOT TIPS) off: 1; 0, the default (a spare 0 in an older record): ON */
    struct {                             /* SCS3: every mapped FX / mixer knob, CC scale (0..127), as SAVE found them */
        uint8_t fxv[16];                 /* ECHO, ECHO VOICE, REVERB, PHASER: K1-K4 each (FX_CTL's order) */
        uint8_t se_mode, rv_type;        /* ECHO MODE (0..11), REVERB TYPE (0..SC_RV_NTYPE - 1) */
        uint8_t bp[2][2];                /* the send band-passes: [echo, reverb][Q, centre] */
        uint8_t se_send, rv_send;        /* MIXER SENDS */
        uint8_t mx_ext, mx_echo, rv_lvl, siren_lvl, mx_int;   /* MIXER LEVELS: SELECT, K1-K4 */
        uint8_t hpf[2], eq[4];           /* PREAMP: the send HPFs, the bands' EQ levels */
        uint8_t sw_mode, sw_q, sw_f;     /* PHASER's encoders: the sweep filter */
        uint8_t mute_mode, vc;           /* PREAMP: the mutes' mode, the vocal cancel */
        uint8_t se_in, se_sp, se_wow, se_sync, space;   /* MIXER: the echo's drive, spring, WOW, TEMPO SYNC; SPACE */
        uint8_t tilt64;                  /* ECHO VOICE: the tape's TILT, XOR 64 (a record's spare 0 reads as 64, flat) */
        uint8_t wowa64, flut64;          /* MIXER SENDS PRESET / ALGO: WOW, FLUTTER, XOR 64 (a spare 0 reads as 64, x 1) */
        uint8_t live;                    /* the latched states: bit b the band b killed (ENV PREAMP K1-K4), bit 4 echo HOLD */
        uint8_t g_have;                  /* 1: the panel's globals below are the record's (0, an older or NPC record: none) */
        uint8_t g_oct, sir;              /* ...OCTAVE + 2 (0..4); the dub siren (not a global, loaded from any record):
                                          * TUNE | MODE << 2 | LFO RATE << 4 | TEMPO SYNC << 6, XOR SIR_DEF (a spare 0, the byte that was
                                          * WAVE's, reads as MID, A SINE 1, MEDIUM); MODE's bits 2-3 in live's 5-6,
                                          * its FINE in g_have's 1-6 (rec_sr_mode, rec_sr_fine) */
        uint8_t g_chan[4], g_fchan, g_ftrack;   /* ...GLO: each track's channel, GROUP's, its track (pb_chan_enc: < 128) */
        uint8_t g_sync;                  /* ...the BPM SYNC (settings_t.sync3's value) */
        uint8_t mel[4];                  /* GLO SYNTH: the melodica's FILTER FREQ, Q, BREATH, LEVEL (synth.h SC_MELO_*),
                                          * each XOR its default (MEL_DEF: a spare 0 reads as voiced); with the globals:
                                          * loaded only from a record that has them (g_have) */
    } fx;
    uint8_t spk;                         /* GLO SPEAKER EQ (speaker.h SPK_*): 0 FLAT, the default; 1 BASS+; 2 OFF (SCS5) */
    uint8_t bassp[4];                    /* GLO SPEAKER K1..K4: BASS+ LEVEL, DRIVE, TUNE, KICK, each XOR its default
                                          * (SPK_K_DEF: a spare 0 reads as made) (SCS7) */
    uint8_t vel1;                        /* GLO SYNTH K4 VELOCITY (VC_*), XOR VC_NORMAL (a spare 0 reads as NORMAL) */
    uint8_t usb_off;                     /* GLO GLOBAL K2 USB AUDIO IN off: 1 (the computer's audio ignored, Bluetooth the
                                          * source); 0, the default (a spare 0 in an older record): ON, through the preamp + FX */
    uint8_t clash_bg;                    /* CLASH's backdrop between clashes: the last NPC beaten's (SC_ART_SPEAKER..MC; 0, the
                                          * default and a spare 0: NPC1's, the install's) (stage_bg_sync) */
    uint8_t call_vol10;                  /* GLO GLOBAL K4 CALLOUT VOLUME (0..SC_CALL_VOL_MAX) XOR SC_CALL_VOL_MAX (the pad
                                          * byte before hiscore: a spare 0 reads as 10, the level as tuned) */
    uint32_t hiscore;                    /* the high score: Player1's best clash total (the VS bar's, as a clash ended);
                                          * only ever raised (hi_score in RAM: a reset or a computer's record keeps it) (SCS8) */
} settings_t;
#define G_HAVE(f) ((f)->g_have & 1u)     /* fx.g_have's bit 0: the record has its globals (bits 1-6: the siren's FINE) */
typedef struct { uint32_t magic; int8_t octave; uint8_t wave, ble_off, chan[2], follow_chan, follow_track, rsv; } settings1_t;
static settings_t set;
static uint32_t save_refused, knob_locked;   /* side B: SAVE presses refused, knob turns spent (locked) */
static uint8_t set_dirty;                /* changed since the last save: SAVE is lit */
static uint8_t set_reset;                /* the last load found a record it could not use: defaults instead */
static uint8_t set_reset_say;            /* ...said once, by the next frame (SETTINGS RESET) */
static uint32_t hi_score;                /* the high score (settings_t.hiscore), only ever raised */

/* the controls by their names in plat.h, in its order */
static const char *const BTN_NAME[NB] = {"FX", "SEL", "ENV", "LFO", "EDIT", "GLO", "HOME", "SAVE", "ARP", "SEQ",
                                         "PLAY", "REC", "OCT-", "OCT+"};
static const char *const ENC_NAME[NE] = {"SELECT", "ALGO", "PRESET", "K1", "K2", "K3", "K4"};

/* ----------------------------------------------------------------- engine --- */
/* DUB CLASH's engine (engine/, midi/: MPL-2.0, no heap, logging, flash or waits in the render). MIDI in goes
 * through the router (port and channel filters) in the audio interrupt, which also consumes it; the keys post to
 * their own queue from the main loop, moved over at the top of each render (one producer per queue). The big
 * delay lines live in the pool (docs/BUDGETS.md). voice_note is only what the screen and the checks show. */
#include "engine/engine.h"
#include "engine/btin_feed.h"
#include "engine/vcancel.h"
#include "engine/gesture.h"
#include "engine/smk_px.h"
#include "engine/hot.h"
#include "midi/midi_route.h"
#include "midi/chord.h"
#include "ui/status.h"
#include "ui/meter.h"
#define SC_HOME_FLIP 0           /* 1: Player1 mirrored on HOME (art.h sc_art_mirror_x) */
#if defined(APP_MON) && !defined(PLAT_HOST)
#include "fm1_time.h"
static uint32_t art_prof[6], art_cnt[3];
static struct { uint32_t ns[6]; uint8_t done, left; } fx_bench;
static struct { uint32_t apply; } smk_prof;  /* (a smoke frame's overlay time, us: art slots 0-2 its frame's overlay, whole, header) */   /* (the boot bench: an effect kind's ns a px) */    /* (the load monitor: sc_art_draw's parts, the window's worst, us; counts) */
#define SC_ART_COUNT(slot) (art_cnt[slot]++)

#define SC_ART_PROF(slot, call) do { __asm__ volatile ("" ::: "memory"); const uint32_t ap0_ = fm1_ticks(); \
    __asm__ volatile ("" ::: "memory"); call; __asm__ volatile ("" ::: "memory"); \
    const uint32_t apd_ = (fm1_ticks() - ap0_) / 24u; if ((slot) >= 3u && apd_ > art_prof[slot]) art_prof[slot] = apd_; } while (0)   /* (the
                                             * barriers: the inlined drawing kept inside its own window, not moved across the
                                             * reads; without them slot 5 read past the whole band's time) */
#endif
#include "ui/art.h"
#include "ui/dubvis.h"
#include "ui/energy.h"
#include "ui/map_art.h"
static const char *const NPC_NAME[SC_ART_CHARS] = {"TUBBY-BOT", "ARK-201", "PROF-SCI", "DUB-1"};   /* the Speaker, Selector, MC; the player (DUB-1) */
/* The HOME <-> CLASH smoke-out, drawn by code (no bitmap), a long bong hit: the music faded out and the bong played
 * (engine SC_CLASH_SMOKE, bong_pcm.h), the room fills with smoke over the bong's length (SMK_IN_MS's timeline stretched
 * to the sample's), then, the room full as the bong ends, the page swapped under the smoke (the CLASH venue picked
 * then, unseen), the smoke clearing over SMK_OUT_MS, and the music faded back in once the new scene is drawn whole and
 * clean. The smoke is a field, not a stamp: three octaves of value noise (64, 32 and 16 px cells), each drifting up and
 * sideways at its own speed, the finer two warped by the coarsest (curling), seeded afresh each time (never the same
 * smoke twice). A cover (0..256, eased) sets how much of the field shows: wisps first, thin and see-through, then
 * billows, then the room solid at the swap; the bottom fills first, and the bottom clears first (the smoke rising off).
 * Its density is worked out on a 4 px grid per strip and blended between (no per-pixel noise), its alpha the density
 * (the thin parts clear, the thick ones solid), its shade lighter where it is thicker. Laid over every strip the screen
 * gets (smk_blit, every view's cv_blit): the scene under it keeps drawing, whole each frame (SMK_FRAME_MS after the last
 * one ended: the main loop's own time between, for the BT feed). No pool, no buffer */
#define SMK_IN_MS    800u
#define SMK_HOLD_MS  150u
#define SMK_OUT_MS   800u
#define SMK_FRAME_MS 33u
#define SMK_SPEED    2u                   /* the smoke's churn: twice the PixelLab puff's (the timeline's length kept) */
static struct { uint8_t on, ph, to, kind, paint, unduck; uint32_t t0, last, t, ph_t, seed, fms; } smk;   /* fms: the frame's
                                              * churn time, one for all its strips (each strip's own: seams, a stutter) */
enum { SMK_PH_IN, SMK_PH_OUT };
#define SMK_BONG_MS SC_SMOKE_BONG_MS       /* the smoke-in: the bong hit's length (engine.h) */
#ifdef PLAT_HOST
static uint8_t smk_host;                  /* the host's scripts: off (a page at once), on by "smoke 1" (smoke.txt) */
static uint8_t judge_host;                /* ...the judge's verdict set (0: by the scores, 1 Player1's, 2 the NPC's, 3 a draw) */
static uint8_t bg_host;                   /* ...and the venue picked at random: off (NPC1's), on by "bgrand 1" (clashbg.txt) */
static uint8_t map_host;                  /* ...and HOME's SEQ to the Redwoods map (its camps, the setup's locks): off (SEQ
                                           * straight to CLASH, as before it), on by "map 1" (map.txt) */
#else
static const uint8_t smk_host = 1, bg_host = 1, map_host = 1;
#endif
static uint8_t npc_mel_force;             /* (host scripts: npc_mel_next, the NPC's next bar line starts a phrase) */
#define UNL_PRESET 1u                     /* the unlocks a defeat brought (note_unlock: its popup on the map) */
#define UNL_CAMP 2u
#define UNL_2V1 4u
#define UNL_3V1 8u
#define UNL_MILITANT 16u
#define UNL_FOREST 32u
static uint8_t unl_owed, unl_npc;         /* the unlocks owed their popup (map_host only), the NPC beaten for them */
static uint32_t unl_t;                    /* the match they came in over (its card up): to the map NOTE_TRIP_MS after */
static uint8_t militant_told;             /* MILITANT's rules shown (once a boot) */
#define NOTE_LN 6
static struct { uint8_t up, kind; char title[24], ln[NOTE_LN][28]; } note;   /* a popup over the scene: the unlocks
                                          * (kind 1), MILITANT's rules (kind 2); PLAY or HOME closes it */
static void note_band(const sc_art_rect *band);
static void note_paint(void);
static int note_button(uint32_t k);
static void note_militant(void);
static sc_btin_feed sc_bt_feed;           /* (defined below: the BT feed, polled between the smoke's strips) */
/* ms from t0 to now, 0 while t0 is ahead of it: a stamp taken later in the pass than the caller's now (plat_ms() in
 * an input handler, the loop's now read before it; the first pass after BOOT is a long one) never reads as ~49 days */
static uint32_t ms_since(uint32_t now, uint32_t t0) { return (int32_t)(now - t0) > 0 ? now - t0 : 0u; }
static int32_t smk_e(uint32_t t, uint32_t t0, uint32_t len)   /* eased 0..256 over [t0, t0 + len] */
{
    return t <= t0 ? 0 : t >= t0 + len ? 256 : sc_art_ease((int32_t)((t - t0) * 256u / len));
}
static uint32_t smk_fog(uint32_t t)       /* the smoke's cover now, 0..256 */
{
    if (t < SMK_IN_MS) { const uint32_t u = t * 256u / SMK_IN_MS; return u * (512u - u) >> 8; }   /* (eased out: wisps at the hit) */
    if (t < SMK_IN_MS + SMK_HOLD_MS) return 256u;
    return 256u - (uint32_t)smk_e(t, SMK_IN_MS + SMK_HOLD_MS, SMK_OUT_MS);
}
/* the cover full (256): its tilt 0, every grid point's density 255 (n + 384 - 205 >= 179, x 2), alpha 256: each px the
 * smoke's shade alone, whatever was under it (smk_px.c) */
static int smk_solid(void) { return smk.on && smk_fog(smk.t) >= 256u; }
static uint32_t smk_solid_frames;         /* (the host checks: smoke frames drawn or skipped as the smoke alone) */
static uint16_t smk_mix(uint16_t c, uint16_t f, uint32_t a)   /* RGB565 c toward f by a / 256 */
{
    const int32_t r = (int32_t)(c >> 11), g = (int32_t)(c >> 5 & 63u), b = (int32_t)(c & 31u);
    const int32_t R = (int32_t)(f >> 11), G = (int32_t)(f >> 5 & 63u), B = (int32_t)(f & 31u);
    return (uint16_t)((r + ((R - r) * (int32_t)a >> 8)) << 11 | (g + ((G - g) * (int32_t)a >> 8)) << 5 | (b + ((B - b) * (int32_t)a >> 8)));
}
/* The smoke's header and footer bands (rows 0..SMK_HDR_Y1, SMK_FOOT_Y..240): kept out of the smoke, faded to black as
 * it rises and held black till it clears; once black, a trick or a combo to learn on them (smk_tip_paint), never
 * blitted over by a view's strip till the smoke is gone */
#define SMK_HDR_Y1 40
#define SMK_FOOT_Y 200
static uint8_t smk_tip, smk_tip_up;       /* the tip shown (TIPS_P2's), drawn this smoke */
#define SMK_BAND_T (SMK_IN_MS * 3u / 10u)   /* the bands black this far into the smoke-in's timeline (~1.3 s of the bong):
                                              * the tip up ~4 s, till the smoke clears */
static uint32_t smk_band_fade(void)       /* the bands' fade to black now, 0..256 (out: held black) */
{
    return !smk.on ? 0u : smk.ph == SMK_PH_OUT || smk.t >= SMK_BAND_T ? 256u : smk.t * 256u / SMK_BAND_T;
}
static void smk_apply(uint16_t *px, uint32_t h, uint32_t x0, uint32_t y0)   /* the smoke over canvas rows about to go out at (x0, y0) */
{
    const uint32_t t = smk.t, cov = smk_fog(t);
    if (!cov || !cv_w || !h) return;
    const uint32_t amax = 140u + (cov * cov * 116u >> 16);   /* see-through but at its thickest (the swap's cover: solid) */
    const int32_t g = (int32_t)(cov * (256u - cov) >> 6);   /* the tilt: none at either end, most mid-way */
    const int32_t tilt = (t < SMK_IN_MS + SMK_HOLD_MS ? g : -g) * 2 / 5;
#if defined(APP_MON) && !defined(PLAT_HOST)
    const uint32_t sa0 = fm1_ticks();
#endif
    PLAT_FAR(sc_smk_apply)(px, cv_w, h, x0, y0, smk.seed, smk.fms, cov, tilt, amax);   /* (RAM code: engine/smk_px.c) */
#if defined(APP_MON) && !defined(PLAT_HOST)
    smk_prof.apply += (fm1_ticks() - sa0) / 24u;
#endif
}
#if defined(APP_MON) && !defined(PLAT_HOST)
/* the load monitor (dev images: tools/rx_build.sh RX_MON=1): each 500 ms, MON_N values as 14-bit CC pairs (CC 16 + i MSB,
 * CC 48 + i LSB) on channel 16 to USB, a few a pass (room kept): CPU0/CPU1 %, dropouts, the BT ring's under/overruns,
 * the clip counters, the worst gap between BT-ring feeds (0.1 ms), the YIN step's and draw's worst (us), the freeze bits
 * seen, the readout's header redraws, pitches */
#include "fm1_time.h"
#define MON_N 32u
static struct { uint32_t gap, sat, drw, hdr, t_feed, at, hold, redraws, worst, worst_id, fill_min, ld, art, blit, pass_max, out_max, v[MON_N]; uint8_t i, busy; } mon;
#ifdef APP_BT_RECEIVER
void plat_bt_receiver_lost_parts(uint32_t v[3]);   /* platform/receiver/bt_receiver_device.c (dev) */
#endif
static void mon_sec(uint32_t id, uint32_t t0) { const uint32_t d = (fm1_ticks() - t0) / 24u; if (d > mon.worst) mon.worst = d, mon.worst_id = id; }
#define MON_SEC(id, call) do { const uint32_t mon_s0 = fm1_ticks(); call; mon_sec(id, mon_s0); } while (0)
static void mon_max(uint32_t *m, uint32_t t0) { const uint32_t d = (fm1_ticks() - t0) / 24u; if (d > *m) *m = d; }
static void mon_feed(void) { const uint32_t t = fm1_ticks(); if (mon.t_feed) { const uint32_t d = (t - mon.t_feed) / 2400u; if (d > mon.gap) mon.gap = d; } mon.t_feed = t; }
#define MON_T0() const uint32_t mon_t0 = fm1_ticks()
#define MON_MAX(m) mon_max(&mon.m, mon_t0)
#define MON_FEED() mon_feed()
#else
#define MON_T0() do {} while (0)
#define MON_MAX(m) do {} while (0)
#define MON_FEED() do {} while (0)
#define MON_SEC(id, call) do { call; } while (0)
#endif
#define DRAW_YIELD_MS 5u                  /* a long pass: Bluetooth's turn (its audio's packets) at most this far apart */
static void smk_blit(uint32_t x, uint32_t y)
{
#ifndef PLAT_HOST
#ifdef APP_BT_RECEIVER
    {   /* the A2DP stream's packets, decoded into the ring, mid-pass: the receiver runs in the main loop, so a 60-130 ms
         * pass (a smoke frame's whole screen, the stage's) ran it dry, hw */
        static uint32_t yld;
        const uint32_t t = plat_ms();
        if (t - yld >= DRAW_YIELD_MS) { yld = t; plat_yield(); }   /* (its whole ble_poll: the media-only pump,
                                              * plat_bt_receiver_service, stops at the first other packet in the FIFO, BLE
                                              * MIDI's beside it: 11 underruns, hw, 0 with this. Its signalling and saves
                                              * mid-draw: the draw reads none of their state) */
    }
#endif
#endif
    sc_btin_feed_poll(&sc_bt_feed, SC_BTIN_CPU0);   /* (the BT ring kept fed mid-frame: every strip, a long repaint never starves it) */
    MON_FEED();
    if (!smk.on) { cv_blit(x, y); return; }
    {                                        /* the strip in up to three parts: header band, the smoke's, footer band */
        const int32_t y0 = (int32_t)y, y1 = y0 + (int32_t)cv_h;
        const int32_t lo[3] = {y0, y0 > SMK_HDR_Y1 ? y0 : SMK_HDR_Y1, y0 > SMK_FOOT_Y ? y0 : SMK_FOOT_Y};
        const int32_t hi[3] = {y1 < SMK_HDR_Y1 ? y1 : SMK_HDR_Y1, y1 < SMK_FOOT_Y ? y1 : SMK_FOOT_Y, y1};
        const uint32_t f = smk_band_fade();
        for (uint32_t k = 0; k < 3u; k++) {
            const int32_t s0 = lo[k], s1 = hi[k];
            uint16_t *px = cv_px + (uint32_t)(s0 - y0) * cv_w;
            const uint32_t h = s1 > s0 ? (uint32_t)(s1 - s0) : 0u, n = h * cv_w;
            if (!h) continue;
            if (k == 1u) smk_apply(px, h, x, (uint32_t)s0);   /* (the middle: the smoke) */
            else {                           /* a band: toward black; black: left as the tip has it */
                if (f >= 256u) continue;
                for (uint32_t i = 0; i < n; i++) px[i] = swap16(smk_mix(swap16(px[i]), 0, f));
            }
            lcd_blit(x, (uint32_t)s0, cv_w, h, px);
        }
    }
    CV_GAP();
}
#define cv_blit smk_blit                  /* (every view's strips: the smoke over them while it runs) */
_Static_assert(sizeof(settings_t) == SET_SCS7_BYTES + 4 && SET_SCS7_BYTES == SET_SCS6_BYTES && SET_SCS6_BYTES == SET_SCS5_BYTES + 4 && SET_SCS5_BYTES == SET_SCS4_BYTES + 4
               && SC_TRACK_COUNT == 4, "settings record SCS8: SCS2's 16 bytes, the knobs' 64, SPEAKER EQ's 8, the high score's 4");
_Static_assert(sizeof(settings1_t) == SET_SCS1_BYTES, "settings record SCS1: 12 bytes (companion.txt)");
#define SC_DUB_LEN 32768u                /* samples: SC_DUB_SEND_BYTES, the Space Echo's tape (44.1 kHz, 743 ms) */
_Static_assert(SC_DUB_LEN * 2u <= SC_DUB_SEND_BYTES, "pool caps");
#define SC_BTIN_FRAMES 8192u             /* stereo frames: SC_BTIN_RING_BYTES (power of two) */
_Static_assert(SC_BTIN_FRAMES * 4u == SC_BTIN_RING_BYTES, "btin ring fills its cap");
_Static_assert(SC_FX_FLOATS * 4u + SC_RV_PRE_N * 2u <= SC_REVERB_BYTES, "the float FX pool fits its cap");
_Static_assert((SC_DUB_LEN + SC_RV_PRE_N) * 2u + SC_BTIN_FRAMES * 4u + SC_FX_FLOATS * 4u == SC_POOL_IN_USE, "keep SC_POOL_IN_USE in step");
/* The Home scene's art unpacked (ui/art.h sc_home_mem: the backdrop, the clip Player1 is in): ~61 KB of the pool,
 * the UI's (not the engine's SC_POOL_IN_USE). The splash borrows its backdrop buffer for the boot screen first */
static sc_home_mem home_mem PLAT_POOL;

/* The boot screen (APP_SPLASH: before app_init, from main_fm1.c): black, the opening scene's backdrop (the forest lit
 * from the left, home_art.h SC_BOOT_PACK, made with PixelLab) unpacked into home_mem's backdrop buffer: it fades in from
 * black once the engine is up, Player1 walking in after (app.c intro) */
void app_splash(void)
{
    const int ok = sc_art_unpack(home_mem.img, sizeof home_mem.img, &SC_BOOT_PACK);
    lcd_fill(0, 0, 240, 240, C_BLACK);
    home_mem.img_ok = ok ? 2u : 0u;      /* (BOOT's: HOME's backdrop unpacks over it when HOME first draws) */
    home_mem.clip_at = 0;
    home_mem.bad = (uint16_t)!ok;
}
static int16_t sc_dub_buf[SC_DUB_LEN] PLAT_POOL;
static int16_t sc_btin_buf[2u * SC_BTIN_FRAMES] PLAT_POOL;
static float sc_fx_buf[SC_FX_FLOATS] PLAT_POOL;          /* the echo's spring and the reverb's lines */
static int16_t sc_rv_pre[SC_RV_PRE_N] PLAT_POOL;         /* the reverb's pre-delay */
/* Bluetooth audio in (A2DP sink seam): the ring (btin.h; the render reads it) and its one writer (btin_feed.h),
 * polled in app_frame on CPU0 after sc_cpu2_poll, or by CPU2 when it runs. No source is bound on the device yet
 * (the SBC lift: docs/BT_SBC_LIFT.md); the host simulator binds a paced tone (app_host_cmd "btin"). */
static sc_btin sc_bt;
static sc_satta sat;   /* DUB SATTA's ear (satta.h): .bss; fed only in ARP's dub (DUB VERSION / DUB SATTA) on BT / USB */
static sc_bpm sc_bpm_st;   /* the audio BPM detector (bpm.h): .bss, SC_BPM_RAM_BYTES */
static sc_btin_feed sc_bt_feed;
#ifdef APP_BT_RECEIVER
/* the A2DP sink's decoder output (plat.h, platform/0001): the Bluetooth foreground on CPU0 is then the ring's one
 * writer, so the feeder stays detached (sc_bt_feed.pull 0) while the receiver is on */
uint32_t app_bt_pcm(const int16_t *lr, uint32_t frames) { return sc_btin_write(&sc_bt, lr, frames); }
void app_bt_rate(uint32_t rate) { sc_btin_rate(&sc_bt, rate); }   /* (the receiver's: 48 kHz, a TV's, read down to 44.1) */
#endif
static sc_midi_router sc_router;         /* in: the engine's queue */
static sc_evq sc_keys_q;                 /* keys -> engine */
static sc_gest sc_gest_st;               /* HOME's gestures (main loop only) */
static sc_gest npc_gest;                 /* CLASH: side B's NPC's, its own tricks read the same way */
static void npc_turn(uint32_t now);
static int npc_on(void);
static sc_cpu2 sc_cpu2_st;               /* the FX bus's worker (engine.h fx_in): fm1-base's second core, below */
/* fm1-base's second core (fm1.toml cpu2 = true, cpu2_fallback = true; base/docs/SECOND-CORE.md), as Bass Something 2
 * hands it its block: started once in app_init; the engine's adapter sees it on while plat_cpu2_on and not barred.
 * After a failure (a misread, late or faulted job) plat_cpu2_wait reports the job dropped, the engine redoes it on
 * CPU0, and the adapter falls back, then bars it (sc_cpu2_poll): one core until power-off, the sound the same */
static void (*sc_c2_job)(void *);
static void *sc_c2_arg;
static volatile uint32_t sc_c2_ticks;    /* plat_ticks24 spent in jobs, running total (the core doing them writes it) */
static uint32_t sc_c2_q12;               /* CPU1's load, 1/4096 of a render, smoothed over ~16 (app_render) */
static void sc_c2_tramp(uint32_t a)
{
    uint32_t t0 = plat_ticks24();
    (void)a;
    sc_c2_job(sc_c2_arg);
    sc_c2_ticks += plat_ticks24() - t0;
}
static int sc_c2_up(void *x) { (void)x; return plat_cpu2_on() && !plat_cpu2_barred(); }
static int sc_c2_run(void (*job)(void *), void *arg, void *x)
{
    (void)x;
    sc_c2_job = job; sc_c2_arg = arg;
    plat_cpu2_sync();                    /* the job and its argument written before CPU2 reads them */
    return plat_cpu2_run(sc_c2_tramp, 0);
}
static int sc_c2_wait(void *x) { (void)x; return plat_cpu2_wait(); }
static const sc_cpu2_ops sc_c2_ops = { sc_c2_up, sc_c2_up, 0, sc_c2_run, sc_c2_wait };
static sc_engine sc_eng;
static sc_clipmon sc_mon;
static uint32_t sc_mon_sig = 0xFFFFFFFFu;
#define MTR_X 10
#define MTR_W 204u
static const uint16_t MTR_C[4] = {RGB(80, 220, 120), RGB(232, 136, 30), RGB(232, 76, 60), RGB(60, 180, 235)};
static sc_clip_counts mtr_counts(void)
{
    return (sc_clip_counts){sc_eng.bus.clips, sc_eng.bus.post_clips, sc_eng.dry_clips, sc_eng.pre.clamps};
}
static sc_ramp sc_master;                /* MASTER, glided across each block */
static sc_ramp sc_master_b;              /* ...the same on BASS+'s dry source (spk_src) */
static int16_t spk_src[APP_BLOCK] PLAT_POOL;   /* BASS+'s source: the engine's dry block after the band kills */
static int16_t sc_out[APP_BLOCK];
static volatile uint8_t sc_panic_req;    /* app_panic -> the render (the engine belongs to the audio interrupt) */
static uint8_t sc_ok;                    /* the engine started */
static void engine_init(void)
{
    sc_midi_init(&sc_router, 0x07u, 0u, 0xFFFFu);   /* every port, every channel, no thru (as the template) */
    sc_evq_init(&sc_keys_q);
    sc_gest_init(&sc_gest_st);
    sc_cpu2_init(&sc_cpu2_st, plat_cpu2_set(1) == 0 ? &sc_c2_ops : 0);   /* at power-on only: else one core (barred) */
    sc_ok = (uint8_t)(sc_engine_init(&sc_eng, 44100u, 12000u, &sc_router.in, &sc_cpu2_st, sc_dub_buf, SC_DUB_LEN) &&
                      sc_engine_attach_reverb(&sc_eng, sc_fx_buf, sc_rv_pre));
    sc_eng.swap_hold = 1;                    /* the stage's NPC swap: side B's round-end NEXT held for it (2 V 1, 3 V 1) */
    sc_eng.usbr.mute = 1;                    /* the computer's audio never dry after the render: routed in, or not heard */
    sc_satta_init(&sat);
    sc_eng.satta = &sat;                     /* (the render feeds it only while sat.on: satta_turn) */
    sc_engine_attach_bpm(&sc_eng, &sc_bpm_st);   /* DISPLAY: detects, never moves the clock until ARM / FOLLOW / tap */
    { sc_clip_counts cc = mtr_counts(); sc_clipmon_init(&sc_mon, &cc, sc_eng.bus.soft); }
    if (sc_btin_init(&sc_bt, sc_btin_buf, SC_BTIN_FRAMES))   /* before the audio starts: the render may read it */
        sc_engine_attach_btin(&sc_eng, &sc_bt);
    sc_btin_feed_init(&sc_bt_feed, &sc_bt, 0, 0, 0);   /* CPU0's always: CPU2 runs the FX bus only */
    sc_eng.clash.cfg.chain = 1;              /* Clash mode: 16-bar volleys back to back, judged at the end (CC 118 off) */
    sc_ramp_set(&sc_master, 0);
}

static volatile int32_t voice_note = -1;     /* MIDI note, -1 = released (the last note wins) */

static void key_post(uint8_t type, int32_t note, uint32_t vel)   /* main loop only */
{
    sc_event e = {0, type, 0, SC_PORT_LOCAL, (uint8_t)note, (uint8_t)vel, SC_TRACK_SYNTH};
    sc_evq_push(&sc_keys_q, &e);             /* full: dropped and counted (sc_keys_q.h.dropped) */
}
/* Main loop: the router follows the saved channel settings (set.chan, set.follow_*), applied in the render (the
 * router's one writer, sc_midi_merge); a change fades held notes out, an unchanged one posts nothing. */
static uint8_t call_vol(void)            /* GLO GLOBAL K4 CALLOUT VOLUME as kept (0..SC_CALL_VOL_MAX; out of range: the top) */
{
    const uint32_t v = set.call_vol10 ^ SC_CALL_VOL_MAX;
    return (uint8_t)(v > SC_CALL_VOL_MAX ? SC_CALL_VOL_MAX : v);
}
static void route_post(void)
{
    uint8_t t;
    for (t = 0; t < SC_TRACK_COUNT; t++) {   /* (the bass track's slot kept in the settings, always OFF: no voice plays it) */
        sc_event e = sc_midi_route_cmd(t, t == SC_TRACK_BASS ? SC_CHAN_OFF : set.chan[t]);
        sc_evq_push(&sc_keys_q, &e);
    }
    sc_event f = sc_midi_follow_cmd(set.follow_chan, set.follow_track == SC_TRACK_BASS ? SC_TRACK_SYNTH : set.follow_track);
    sc_evq_push(&sc_keys_q, &f);
    sc_event m = {0, SC_EV_CLASH, 0, SC_PORT_LOCAL, SC_CLASH_CALL_MUTE, (uint8_t)(set.call_mute & 3u), SC_TRACK_GLOBAL};
    sc_evq_push(&sc_keys_q, &m);             /* (GLO GLOBAL CALLOUTS: the engine told with the routes, as the settings load) */
    sc_event v = {0, SC_EV_CLASH, 0, SC_PORT_LOCAL, SC_CLASH_CALL_VOL, call_vol(), SC_TRACK_GLOBAL};
    sc_evq_push(&sc_keys_q, &v);             /* (...and K4 CALLOUT VOLUME) */
}
static void note_on(int32_t note, uint32_t vel)
{
    voice_note = note;
    key_post(SC_EV_NOTE_ON, note, vel);
}
/* GLO SYNTH's VELOCITY (Bass Something 2's GLO VELOCITY, as it is there): the keys' velocity, softer (more for less),
 * NORMAL, harder, or OFF (every press at 100); as played and as sent (MIDI in, and the keys' pressure, as they come) */
enum { VC_SOFT, VC_NORMAL, VC_HARD, VC_OFF, NVC };
static const char *const VC_NAME[NVC] = {"SOFT", "NORMAL", "HARD", "OFF"};
static uint32_t vcurve(void) { return (uint32_t)(set.vel1 ^ VC_NORMAL); }
static uint32_t vel_curve(uint32_t v)    /* a key's velocity 1..127 */
{
    const uint32_t c = vcurve();
    if (c == VC_OFF)
        return 100u;
    if (c == VC_SOFT)
        return (uint32_t)(fm_sqrtf((float)v * 127.0f) + 0.5f);
    if (c == VC_HARD)
        return v * v / 127u ? v * v / 127u : 1u;
    return v;
}
static void note_off(int32_t note)
{
    if (voice_note == note)
        voice_note = -1;
    key_post(SC_EV_NOTE_OFF, note, 0);
}

static uint8_t sc_port(int port) { return port == PORT_BLE ? SC_PORT_BLE : port == PORT_TRS ? SC_PORT_UART : SC_PORT_USB; }

static volatile uint32_t midi_last, midi_last_port, midi_count;   /* the last message in (shown), and how many */
/* HOME's gestures (engine/gesture.h): the MIDI-in FX CCs handed to the main loop, each with the clock's tick in the
 * beat when it came. Single producer (this render), single consumer (gest_turn); full: dropped and counted */
#define GEST_RING 16u
static volatile uint32_t gest_ring[GEST_RING];
static volatile uint8_t gest_w, gest_r;
static uint32_t gest_drop;
static void gest_put(uint8_t ch, uint8_t cc, uint8_t v)
{
    const uint8_t t = sc_midi_track_of(&sc_router, ch);
    if (t != SC_TRACK_CLASH && t != SC_TRACK_FX) return;
    if ((uint8_t)(gest_w - gest_r) >= GEST_RING) { gest_drop++; return; }
    gest_ring[gest_w % GEST_RING] = (uint32_t)cc | (uint32_t)v << 8 | (uint32_t)sc_eng.cauto.tick_in_beat << 16
                                  | (uint32_t)(sc_eng.cauto.beat & 3u) << 24;   /* the bar's beat: the catalog's phase */
    gest_w++;
}
static void midi_in(void)                    /* audio interrupt: the packets that came in */
{
    uint32_t pkt;
    int port;
    while (plat_midi_in(&pkt, &port)) {
        uint32_t st = (pkt >> 8) & 0xFFu, d1 = (pkt >> 16) & 0x7Fu, d2 = (pkt >> 24) & 0x7Fu, hi = st & 0xF0u;
        if (st != 0xF8u && st != 0xFEu) {    /* (clock and active sensing would flood the screen) */
            midi_last = pkt;
            midi_last_port = (uint32_t)port;
            midi_count++;
        }
        if (hi != 0x80u && hi != 0x90u && hi != 0xB0u && (st < 0xF8u || st > 0xFCu || st == 0xF9u))
            continue;                        /* only what the engine reads (clock, Start / Continue / Stop: clocksrc.h) */
        if (hi == 0xB0u)
            gest_put((uint8_t)(st & 0x0Fu), (uint8_t)d1, (uint8_t)d2);   /* HOME's gestures: read on the main loop */
        if (st >= 0xF8u)
            ;                                /* realtime: nothing on the screen */
        else if (hi != 0xB0u && sc_midi_track_of(&sc_router, (uint8_t)(st & 0x0Fu)) != SC_TRACK_SYNTH)
            ;                                /* not the saw voices' notes: nothing on the screen */
        else if (hi == 0x90u && d2)
            voice_note = (int32_t)d1;
        else if ((hi == 0x80u || hi == 0x90u) && voice_note == (int32_t)d1)
            voice_note = -1;
        sc_midi_ingress(&sc_router, sc_port(port), sc_eng.clock.tick, (uint8_t)st, (uint8_t)d1, (uint8_t)d2);
    }
}

#include "speaker.h"                     /* GLO SPEAKER EQ: FLAT, BASS+, OFF for the speaker (Bass Something 2's) */
static volatile uint8_t spk_jack;        /* headphones in (plat_headphones 1), set by the main loop: the speaker cut */
#define SPK_NK 4u                        /* BASS+'s knobs (GLO SPEAKER K1..K4): LEVEL, DRIVE, TUNE, KICK */
static const uint8_t SPK_K_DEF[SPK_NK] = {SPK_LVL_DEF, SPK_DRV_DEF, SPK_TUNE_DEF, SPK_KICK_DEF};
static const uint8_t SPK_K_LO[SPK_NK] = {1, 1, 0, 0}, SPK_K_HI[SPK_NK] = {30, 30, SPK_NTUNE - 1u, 10};
static uint32_t spk_k(uint32_t i)        /* a knob's value (settings_t.bassp[i] XOR its default: 0 reads as made) */
{
    const uint32_t v = (uint32_t)(set.bassp[i] ^ SPK_K_DEF[i]);
    return v >= SPK_K_LO[i] && v <= SPK_K_HI[i] ? v : SPK_K_DEF[i];
}
static int32_t spk_dry[2u * APP_BLOCK] PLAT_POOL;   /* the last render before MASTER and SPEAKER EQ (the USB recording's:
                                                     * at unity, MASTER the speaker's / headphones' alone) */
#ifdef PLAT_HOST
static int32_t cap_pk, out_pk;           /* (the host checks: the USB recording's and the output's peaks) */
#endif
static uint32_t spk_n;                   /* ...its frames */
void app_render(int32_t *lr, uint32_t n, uint32_t master_q12)
{
    uint32_t i, c2_t0 = sc_c2_ticks;
    sc_event e;
    if (n > APP_BLOCK)
        n = APP_BLOCK;
    if (!sc_ok || !n) {
        for (i = 0; i < 2 * n; i++)
            lr[i] = 0;
        return;
    }
    if (sc_panic_req) {
        sc_panic_req = 0;
        sc_engine_panic(&sc_eng);
        while (sc_evq_pop(&sc_keys_q, &e))   /* notes go; channel settings still apply */
            sc_midi_apply(&sc_router, &e);
    }
    midi_in();
    sc_midi_merge(&sc_router, &sc_keys_q, sc_eng.clock.tick);   /* keys after MIDI: both due now */
    sc_midi_live_age(&sc_router, n);         /* live DAW MIDI: the BT NEXT held while it plays */
    sc_engine_live(&sc_eng, sc_midi_live(&sc_router));
    {   /* B5: the route's hand-over a render at a time (usbroute.h): the platform's switch and playback level, and
         * this render's routed frames (24-bit stereo -> int16 mono) for the engine's dry block */
        static int16_t usb_mono[APP_BLOCK];
        const int32_t *u = plat_usb_audio_in();
        sc_usbroute_block(&sc_eng.usbr, n);
        plat_usb_audio_route(sc_eng.usbr.route);
        plat_usb_play_gain(sc_eng.usbr.play_q12);
        if (u)
            sc_usbroute_fold(&sc_eng.usbr, u, usb_mono, n);   /* B6's vocal cancel in the fold (off: as before) */
        sc_engine_usb_block(&sc_eng, u ? usb_mono : 0);
    }
    sc_eng.bass_tap = spk_src;               /* BASS+ follows the dry bass (no echo or reverb in it), MASTER on it too */
    sc_engine_render(&sc_eng, sc_out, n);    /* (every job is back: sc_c2_ticks is still) */
    sc_c2_q12 = (sc_c2_q12 * 15u + (sc_c2_ticks - c2_t0) * 4096u / (n * 544u) + 8u) / 16u;   /* 24 MHz / 44.1 kHz: 544 ticks a frame */
    for (i = 0; i < n; i++)                  /* the USB recording: the render at unity, before MASTER (set to record) */
        spk_dry[2 * i] = spk_dry[2 * i + 1] = (int32_t)sc_out[i] * 256;
    spk_n = n;
    sc_ramp_master(&sc_master, sc_out, n, master_q12);
    sc_ramp_master(&sc_master_b, spk_src, n, master_q12);
    for (i = 0; i < n; i++)                  /* int16 -> the platform's 24 bits */
        lr[2 * i] = lr[2 * i + 1] = (int32_t)sc_out[i] * 256;
    {                                        /* GLO SPEAKER EQ: the speaker alone (headphones as they are; the USB
                                              * recording takes the render before it: app_usb_capture) */
        static spk_t spk PLAT_POOL;
#ifdef PLAT_HOST
        for (i = 0; i < n; i++) {
            const int32_t a = spk_dry[2 * i] < 0 ? -spk_dry[2 * i] : spk_dry[2 * i], b = lr[2 * i] < 0 ? -lr[2 * i] : lr[2 * i];
            if (a > cap_pk) cap_pk = a;
            if (b > out_pk) out_pk = b;
        }
#endif
        spk.lvl = (float)spk_k(0) * 0.1f;
        spk.drive = (float)spk_k(1) * 0.1f;
        spk.tune = spk_k(2);
        spk.hit = (float)spk_k(3) * 0.1f;
        spk_process(&spk, lr, n, set.spk, spk_jack, spk_src);
#ifdef APP_SPK_USB_TEST
        {                                    /* dev builds (tools/rx_build.sh RX_SPK_USB=1): the USB recording gets
                                              * SPEAKER EQ as the speaker would on its left channel, headphones in or
                                              * not, the dry mix on its right, to record and compare (a second state:
                                              * its own filters, the speaker's untouched) */
            static spk_t spk_usb PLAT_POOL;
            static int32_t wet[2u * APP_BLOCK] PLAT_POOL;
            uint32_t k;
            memcpy(wet, spk_dry, 2u * n * sizeof wet[0]);
            spk_usb.lvl = spk.lvl;
            spk_usb.drive = spk.drive;
            spk_usb.tune = spk.tune;
            spk_usb.hit = spk.hit;
            spk_process(&spk_usb, wet, n, set.spk, 0, spk_src);
            for (k = 0; k < n; k++)          /* left: SPEAKER EQ's, right: the dry mix, the same moment */
                spk_dry[2u * k] = wet[2u * k];
        }
#endif
    }
}
const int32_t *app_usb_capture(const int32_t *lr, uint32_t n)   /* the USB recording: the render at unity (before MASTER and SPEAKER EQ) */
{
    return n == spk_n ? spk_dry : lr;    /* (another block's size: the output as it is) */
}

void app_panic(void)
{
    voice_note = -1;
    sc_panic_req = 1;                        /* the next render silences the engine */
}

/* --------------------------------------------------------------- settings --- */
static void fx_defaults(void);
static int fx_ok(void);
static uint8_t pb_unlock;                /* the NPCs' presets unlocked, a bit each: both copies OR'd, only ever added to */
static void pb_load(void);
static int pb_button(uint32_t k);
static int pb_turn(uint32_t k, int32_t e);
static void pb_close(void);
static void pb_draw(void);
static void pb_frame(void);
static int tips_button(uint32_t k);
static void tips_close(void);
#define TIPS_H (240 - (int32_t)SC_ART_HUD_Y)   /* the footer: 42 rows, slid up to 198..239 (the clash page's HUD band) */
static void tips_frame(uint32_t now);
static void save_hold(int locked);
static void save_tap(int locked);
static void pb_npc_beaten(uint32_t n);
static int pb_relock(void);
static void glob_snap_to(__typeof__(set.fx) *f);
static void fx_snap(void);
static int fx_unsaved(void);
static void settings_defaults(void)
{
    set.magic = SET_MAGIC;
    set.octave = 0;
    set.ble_off = 0;
    set.chan[SC_TRACK_SYNTH] = SC_CHAN_OMNI;
    set.chan[SC_TRACK_CLASH] = SC_CLASH_CHAN_DEFAULT;
    set.chan[SC_TRACK_BASS] = set.chan[SC_TRACK_FX] = SC_CHAN_OFF;   /* FX CCs follow the one-shots, as SCS1 did */
    set.follow_chan = SC_CHAN_OFF;
    set.follow_track = SC_TRACK_SYNTH;
    set.sync3 = 0; set.npc_unlock = set.tips_off = 0;   /* (sync3 0: AUTO; the unlocks kept in RAM: pb_unlock) */
    set.spk = 0;                         /* (SPEAKER EQ FLAT, BASS+ as made) */
    set.vel1 = 0;                        /* (VELOCITY NORMAL) */
    memset(set.bassp, 0, sizeof set.bassp);
    set.usb_off = set.clash_bg = 0;
    set.hiscore = 0;                     /* (kept in RAM: hi_score) */
    fx_defaults();
}

static void settings_load(void)          /* the saved settings, or the defaults when there are none or they are wrong */
{
    int n = plat_store_load(OBJ_SETTINGS, &set, sizeof set), reset = 0, bad = 0, t;
    if (n == SET_SCS7_BYTES && set.magic == SET_MAGIC_SCS7) {   /* version 7: every field kept, no high score yet */
        set.magic = SET_MAGIC;
        set.hiscore = 0;
    } else if ((n == SET_SCS6_BYTES && set.magic == SET_MAGIC_SCS6) || (n == SET_SCS5_BYTES && set.magic == SET_MAGIC_SCS5)) {
        set.magic = SET_MAGIC;               /* versions 5, 6: every field kept, BASS+'s knobs as made */
        memset(set.bassp, 0, sizeof set.bassp);
        set.usb_off = set.clash_bg = 0;
        set.hiscore = 0;
    } else if (n == SET_SCS4_BYTES && set.magic == SET_MAGIC_SCS4) {   /* version 4: every field kept, SPEAKER EQ FLAT */
        set.magic = SET_MAGIC;
        set.spk = 0;
        memset(set.bassp, 0, sizeof set.bassp);
        set.usb_off = set.clash_bg = 0;
        set.hiscore = 0;
    } else if (n == SET_SCS1_BYTES && set.magic == SET_MAGIC_SCS1) {   /* version 1: its fields kept, bass / FX OFF */
        settings1_t o;
        memcpy(&o, &set, sizeof o);
        settings_defaults();
        set.octave = o.octave; set.ble_off = o.ble_off;
        set.chan[SC_TRACK_SYNTH] = o.chan[0]; set.chan[SC_TRACK_CLASH] = o.chan[1];
        set.follow_chan = o.follow_chan; set.follow_track = o.follow_track;
    } else if ((n == SET_SCS2_BYTES && set.magic == SET_MAGIC_SCS2) || (n == SET_SCS3_BYTES && set.magic == SET_MAGIC_SCS3)) {   /* version 2: its fields kept, the knobs defaulted */
        fx_defaults();
        set.magic = SET_MAGIC;
    } else if (n == SET_TPL1_BYTES && set.magic == SET_MAGIC_TPL1) {   /* the old record: keep its fields, channels default */
        settings_t old = set;
        settings_defaults();
        set.octave = old.octave; set.ble_off = old.ble_off;
    } else if (n != (int)sizeof set || set.magic != SET_MAGIC) {
        reset = n > 0;                       /* nothing saved yet is no warning; a record we cannot read is */
        settings_defaults();
    }
    for (t = 0; t < SC_TRACK_COUNT; t++)
        bad |= !sc_midi_chan_ok(set.chan[t], 1);
    if (bad || set.octave < -2 || set.octave > 2 || set.ble_off > 1u || set.sync3 > 3u || set.sync3 == 2u || set.tips_off > 1u || set.usb_off > 1u || set.vel1 > 3u || set.spk >= NSPK
        || !sc_midi_chan_ok(set.follow_chan, 0) || set.follow_track >= SC_TRACK_COUNT || !fx_ok())
    {
        reset = 1;
        settings_defaults();                 /* any field out of range: all defaults (saw omni, shots ch 10, no follow) */
    }
    set_reset = (uint8_t)reset;
    set_reset_say |= (uint8_t)reset;
    pb_unlock |= set.npc_unlock;             /* (an unlock never lost: a reset or a computer's record keeps them) */
    set.npc_unlock = pb_unlock;
    if (set.hiscore > hi_score) hi_score = set.hiscore;   /* (nor the high score) */
    set.hiscore = hi_score;
    if (!G_HAVE(&set.fx)) glob_snap_to(&set.fx);   /* (an older record: its globals are the settings', SAVE unlit) */
    if (set.clash_bg >= SC_CLASH_CREW) set.clash_bg = 0;
}

void app_init(void)
{
    engine_init();
    sc_fx_zap_warm();                        /* (ZAP's frames worked out now, ~40 ms off the audio: never on the stage) */
    settings_load();
    pb_load();                               /* the preset bank (the one saved preset its slot 0, the first time) */
#ifdef APP_RELOCK
    (void)pb_relock();                       /* (the test image: every boot from no NPC beaten) */
#endif
#ifdef APP_RESET
    settings_defaults();                     /* (the reset image: a first install's settings, then no NPC beaten, no camp
                                              * played: pb_relock writes both copies) */
    (void)pb_relock();
#endif
    route_post();
    plat_stats_enable(1);    /* debug stats: a flash snapshot every 5 min (fm1.toml debug_stats; a no-op without it) */
}

/* --------------------------------------------------------------------- UI --- */
static struct {
    char msg[2][24];                     /* a short message over the header */
    uint32_t msg_until;
    uint32_t keys, btn;                  /* held at the last input */
    uint8_t vel[NKEYS], prs[NKEYS];      /* each key's last velocity, and its pressure while held */
    int32_t last_key;                    /* the key pressed last: its numbers in the header */
    uint8_t looking;                     /* Bluetooth MIDI devices: REC pressed, the scan's list up (lib/btdev) */
    uint32_t rec_t;                      /* REC went down (0: not held, or its hold already acted) */
    int32_t turns[NE];                   /* detents since boot, per encoder */
    uint32_t turned_at[NE];              /* when each was last turned: it shows lit for a moment */
    uint8_t page;                        /* SEQ: 1, the clash page (its HUD, the buttons bound to the clash) */
    uint8_t glo;                         /* GLO: 0 closed, 1..GLO_PAGES its subpage (GLO_SPK, GLO_MIDI, GLO_GLOBAL) */
    uint8_t fx;                          /* FX on the main page: 0 closed, 1..FX_PAGES a dub FX subpage (K1..K3 turn it) */
    uint8_t fxv[FX_CTLS];                /* ...its knobs' last values, CC scale (the engine's own shown beside them) */
    uint8_t se_mode, se_send, se_push;   /* the ECHO subpage's SELECT, its send (MIXER SENDS K1), OCT- held */
    uint8_t sw_mode, sw_q, sw_f;         /* PHASER's SELECT / PRESET / ALGO: the sweep filter's mode (0 off, 1 BP, 2 notch), Q, centre */
    uint8_t mute_mode, vc;               /* PREAMP: the mutes' mode (CC 24 only now: stays 0, held), OCT- vocal cancel */
    uint8_t se_tilt;                     /* ECHO VOICE SELECT: the tape's TILT (0 all bass .. 64 flat .. 127 all treble) */
    uint8_t se_in, se_sp;                /* ECHO VOICE PRESET / ALGO: the echo's INPUT drive, its spring's level */
    uint8_t se_wow, se_sync, space;      /* MIXER SENDS SELECT / K3: the echo's WOBBLE DEPTH, TEMPO SYNC (0..6); ENV's SELECT: SPACE */
    uint8_t mel[4];                      /* GLO SYNTH K1..K4: the melodica's FILTER FREQ, Q, BREATH, LEVEL (synth.h SC_MELO_*) */
    uint8_t mel_v, mel_pre;              /* ...its voicing (SC_MELO_V_*, posted with BREATH), the preset (PRESET) last picked */
    uint8_t se_wowa, se_flut;            /* MIXER SENDS PRESET / ALGO: the echo's WOW and FLUTTER (64 x 1) */
    uint32_t tap_t, tap_last, lit_t, say_at;   /* REC: down (TAP / ARM), the last tap; its LED's confirm; app_say's last */
    uint8_t taps, bpm_wait;              /* REC's taps in a run (said); a TAP / ARM waiting for its bar (said when set) */
    uint8_t bp[2][2];                    /* the ECHO / REVERB band-pass: [0 echo, 1 reverb][0 Q (PRESET), 1 centre (ALGO)] */
    uint8_t mix, mx_ext, mx_echo, mx_int;                 /* EDIT: the MIXER page (K1..K4 and the encoders its levels); SELECT's level */
    uint8_t rv_type, rv_send, rv_lvl, rv_throw;   /* the REVERB subpage's SELECT (TYPE), PRESET (SEND); its LEVEL (MIXER K2); OCT- */
    uint32_t fx_sig;                     /* ...the engine's state as last drawn (a change redraws the subpage) */
    uint8_t kill;                        /* ENV: 1, the PREAMP page (K1..K4 the kills SUB, BASS, MIDS, TOPS; PRESET, ALGO the HPFs) */
    uint8_t eq[SC_ISO_BANDS];            /* ...its EQ LEVELS subpage (ui.kill 2): the bands' levels, CC scale (64 0 dB) */
    uint8_t hpf[2];                      /* ...its HPFs' last values (echo send, reverb send), CC scale */
    uint8_t siren, siren_lvl;            /* LFO, the dub siren's trigger: 0 off, 1 held (a tap's: momentary), 2 latched
                                            on (held SIREN_LATCH_MS; the next press off); its VOLUME (CC 19), CC scale */
    uint8_t sir;                         /* the SIREN bank on the knobs (LFO pressed; FX, ENV, EDIT or GLO take it away) */
    uint8_t sr_sync;                     /* ...its LFO's TEMPO SYNC (SELECT: on, SLOW MEDIUM FAST are 1/4 1/8 1/16) */
    uint8_t sr_tune, sr_mode, sr_rate, sr_man;   /* ...its TUNE, MODE (A-I), LFO RATE (siren.h); the MANUAL MODULATION
                                            switches held (OCT-: 1, OCT+: 2) */
    int8_t sr_fine;                      /* ...its FINE (ALGO): quarter semitones (siren.h SC_SIREN_FINE_*) */
    uint8_t sr_pre;                      /* ...the siren preset (PRESET) last picked (SIR_PRE) */
    uint32_t siren_t;                    /* LFO went down (a hold this long latches) */
    uint8_t trick;                       /* SEL: the deck trick shown (a tap the next, a 0.5 s hold fires it) */
    uint32_t sel_t;                      /* SEL went down (0: not held, or its hold already fired) */
    uint8_t home_up, home_pos;           /* the main page's Home scene: on the screen; Player1's step (art.h sc_home_next) */
    uint8_t home_held;                   /* ...held on STANDING's first frame, waiting for the music (sc_home_next's) */
    uint32_t keys_t;                     /* a key last went down or up (HOME: Player1 plays the melodica; 0 never) */
    uint8_t home_walked, home_whole;     /* ...Player1's walk-in played this boot (HOME back up: STANDING at once); painted whole since up */
    uint32_t touch_t;                    /* a knob, button or MIDI FX CC last touched (HOME: SIT_PUSHBUTTON within 1 s) */
    uint32_t home_due;                   /* ...when its next step is due (it steps only while audio plays) */
    uint32_t home_step_t;                /* ...when its step began (the walk-in's slide, by the clock) */
    int16_t home_dx;                     /* ...the walk-in's slide: drawn this far right of its frame's place */
    sc_bob home_bob;                     /* ...its melodica's bob, by the keys' notes (art.h sc_bob) */
    sc_art_rect home_pend;               /* ...what is still to be drawn, in bands of SC_ART_REDRAW_PX */
    uint8_t stage;                       /* the clash page (SEQ): 1, its stage view (the art, the sound man turning) */
    uint8_t stage_up;                    /* ...its art is on the screen (0: paint it all, then only what changes) */
    sc_actor cast[SC_ART_CHARS];         /* ...each character's record (ui/art.h sc_actor: its clip, step, due, hit) */
    sc_art_rect stage_pend;              /* ...what is still to be drawn, in bands of SC_ART_REDRAW_PX from stage_pend.y0 */
    sc_art_cam stage_cam;                /* ...its camera: the shot by the clash's side, the crew's knock-outs (zero: wide) */
    sc_art_trick cam_trick;              /* ...its trick zoom (art.h sc_art_cam_rule: on whom, its cooldown) */
    uint8_t stage_groove;                /* ...the crew grooving (1) or held on frame 0 (side A, under the hype unlock) */
    uint8_t stage_wins;                  /* ...side A's wins its Player1 has attacked for */
    uint8_t stage_p1;                    /* ...Player1's attack: 0 none, 1 due (the camera going wide), 2 playing */
    uint8_t npc_atk;                     /* ...side B's NPC owed its attack (a popup of its trick; ARP: a trick): 1 its
                                            ATTACK1 (a single), 2 its ATTACK2 (a combo) */
    uint8_t npc_combo;                   /* ...its ATTACK2: 0 none, 1 due (the camera going wide: Player1 in the shot),
                                            2 playing */
    uint8_t stage_walk;                  /* ...Player1's walk-in: px still to its place (0: there) */
    uint32_t stage_walk_t;               /* ...when it starts (art.h sc_art_walk_dx: by the clock from then) */
    uint8_t stage_sway;                  /* ...Player1's footwork phase at home (art.h: 0 still, 1..6 under way) */
    uint8_t stage_combo, stage_tier;     /* ...its combo: 0 none, 1 zooming in, 2 playing; the highest tier played in
                                            side A's round (0 outside one) */
    uint32_t stage_sway_due, stage_rng;  /* ...when the next may start (a random dwell), or leave an end (a random
                                            hold); its random state */
    uint32_t home_t;                     /* HOME went down on the clash page (held a second: ABORT) */
    sc_gest_hit pop;                     /* HOME's action popup: the hit shown, its parts up (POP_*), shown at pop_t */
    uint8_t pop_up;
    uint8_t bg_rand;                     /* CLASH's venue between clashes: picked at random each time the page loads */
    uint8_t satta;                       /* DUB SATTA (SEL on ARP's select): ARP's dub with the melodica call-and-response */
    uint8_t arp, arp_cur, arp_npc;       /* ARP (arp_*): 0 off, ARP_PICK the player select, ARP_DUB an NPC dubbing; the
                                            carousel's NPC; the one picked */
    int16_t arp_pos;                     /* ...the carousel's turn (Q8 NPCs), eased toward arp_cur * 256 */
    uint32_t arp_t;                      /* ...its last step */
    uint8_t guide_dub, guide_clash, guide_home;   /* the key guide (GLO SYNTH's ALGO): on in ARP's dub / on the CLASH page / on HOME */
    uint8_t grind;                       /* ...the grind (satta.h): side A's judged notes, cashed in by its next hit */
    uint8_t grind_run, pop_mel;          /* ...its notes since (the popup's NOTES); the popup a melodica note's (its grade + 1) */
    uint8_t map, map_at, map_from;       /* the Redwoods map (HOME's SEQ): up; Player1's node (MAP_HOME, a camp); the one left */
    uint8_t map_step, camp;              /* ...its sprint's step (0: still); the camp CLASH was entered from (its NPC + 1; 0: none) */
    uint16_t map_q;                      /* ...how far along the trail (Q8: 256 there) */
    uint32_t map_t;                      /* ...its last sprint step */
    uint8_t sel_pull;                    /* SEL held on from a PULL-UP: the rewind held (SC_SCRUB_OPEN); 2 once SATAN'S SCRUB */
    uint32_t sel_pull_t;                 /* ...since (plat_ms) */
    uint8_t count_up;                    /* the match's countdown on the stage: 3, 2, 1, 4 GO! (0: none) */
    uint32_t count_t;                    /* ...when GO! went up */
    uint8_t npc_fx;                      /* CLASH: the NPC preset on the knobs (1 + npc_preset's), 0 the player's */
    uint8_t atk_tier;                    /* CLASH: Player1's attack a popup owes (1 a single: Attack1; 2, 3 a combo) */
    uint8_t judge_sent;                  /* CLASH: the verdict by score sent for this JUDGE */
    uint32_t clash_score[2], judge_t;    /* CLASH: each side's points this pair of rounds (they add up, never reset per trick) */
    uint32_t match_score[2];             /* ...and over the whole clash (the VS bar's) */
    uint32_t final_t;                    /* ...its end: the winner's card from then, FINAL_MS */
    uint8_t vs_up, final_up, final_who;  /* the VS bar up; the final card up, its winner (a character, FINAL_DRAW none) */
    uint8_t final_turn;                  /* Player1 won the match: 1 walking to centre stage, 3 there (its turnaround owed,
                                            wide), 2 the turnaround playing; 0 the close-up */
    int16_t p1_goal;                     /* ...the walk's offset at its end (px, <= 0: left); sc_art_p1_cdx the offset now */
    uint32_t p1_walk_t;                  /* ...its start (0: not yet) */
    uint8_t npc_hurt_who, p1_last;       /* the NPC hit by Player1's combo (1 + its index; its knock-back in its record,
                                            Player1's in its own); Player1's last combo */
    uint32_t final_turn_t;               /* ...since (FINAL_TURN_MS at most: the close-up anyway) */
    uint8_t final_hold;                  /* the match over: the winner's close-up kept past the card (till CLASH is entered again,
                                          * the setup, or the next clash) */
    uint8_t cont_up, cont_n, cont_sent;  /* CONTINUE? (the round cap, clash.h SC_CLASH_CONT): its card up, the count shown, END sent */
    uint32_t cont_t;                     /* ...when it was asked (CONT_MS to answer, then the clash ends) */
    uint8_t battler;                     /* side B's NPC dubbing this volley (SC_ART_SPEAKER..MC) */
    uint8_t setup_up, setup_row;         /* the match setup card (CLASH, between clashes): up; its row (SETUP_*) */
    uint8_t setup_crew, setup_songs;     /* ...its picks: 1..3 NPCs, 1..10 songs (volleys 16 bars, fixed) */
    uint8_t militant;                    /* ...its DIFFICULTY: 0 CHILL (boot), 1 MILITANT (fumbles; the NPCs harder) */
    uint8_t mega, mega_due, baton;       /* FOREST SOUND (DUB VERSION's hidden mode): 0 off, 1 assembling, 2 live; owed
                                          * (the crew's last NPC beaten: after the match's card); whose turn (0..2 an
                                          * NPC, MEGA_P1 Player1, MEGA_NONE none) */
    uint32_t mega_t, mega_bar0;          /* ...its start; the bar last seen (mega_sync) */
    uint16_t mega_n;                     /* ...its bar lines crossed (0: none yet; a song's restart only another) */
    uint8_t npc_grind;                   /* CLASH's NPC: its melodica's grind (side B), its next trick cashing it */
    uint32_t fb_pts[2], fb_last[2];      /* MILITANT's fumble, a side's (0 Player1, 1 the NPC): its chain's points so far;
                                          * its last melodica note (0: a trick last, landed) */
    uint32_t fumble_t, fumble_pts;       /* a fumble's fall begun (0 none), the points it lost */
    uint32_t npc_note_t, key_mute;       /* side B: the NPC's last melodica note (0 none: NPC_GATE_MS its alone); the keys
                                          * held through it, muted till let go */
    uint8_t npc_in;                      /* the clash's NPCs (drawn at its setup, no repeats), a bit each */
    uint8_t bars_dark;                   /* the header's and HUD's see-through faded to black (0 as ever .. 16 black): the camera's zooms */
    uint32_t bars_t;
    uint8_t stage_npc, swap, swap_lvl;   /* the one NPC on the stage; its swap (stage_swap_turn): 1 fading out, 2 the next in;
                                            its dither level (0..16) */
    uint32_t swap_t;                     /* ...when the swap's phase began */
    uint8_t lineup;                      /* the match's NPCs alone on the stage (npc_in): from PLAY GO to the next setup */
    uint32_t spot_t;                     /* CLASH entered: the camera on its venue's focal point since (0: not), SPOT_MS */
    uint8_t approach, walk_delay;        /* CLASH's walk-up (approach_turn): 1 walking in, 2 in place (the setup), BASS, MIDS, TOPS cut till the match;
                                            walk_delay: Player1's walk-in held APPROACH_WAIT_MS (the page just entered) */
    uint8_t approach_lvl[SC_ISO_BANDS];  /* ...the EQ levels posted for it (CC scale) */
    uint32_t approach_t, setup_due;      /* ...when it began; the match setup's time to come up (0: none owed) */
    uint8_t setup_slide;                 /* ...sliding: 1 in from the stage's top, 2 out off its foot (the clash started) */
    int16_t setup_y;                     /* ...its top on the screen, as last drawn */
    uint32_t setup_st;                   /* ...when the slide began */
    uint32_t setup_t;                    /* ...when it came up (its keys ignored SETUP_GUARD_MS: the air horn's press) */
    uint8_t npc_ko;                      /* the NPCs knocked out this clash (the ones who lost a round), a bit each */
    uint32_t pop_t, pop_until, chain_until, pop_anim, score_from, score_to;   /* the banner's end, the chain's; the count */
    uint32_t clash_rej;                  /* the clash's refusals, as last told */
    uint8_t clash_state, clash_round;    /* ...and its state */
    uint32_t save_t;                     /* SAVE went down (0: not held, or its hold already saved): a tap at release */
    uint8_t pb;                          /* the preset bank's screen (SAVE tapped): 0 closed, PB_BROWSE, PB_NAME, ... */
    uint8_t pb_cur, pb_to, pb_op, pb_pos;   /* ...the slot under the cursor; COPY's target; CONFIRM's op; NAME's letter */
    char pb_name[PB_NAME_N];             /* ...NAME's edit */
    uint8_t tips, tips_done;             /* the tutorial's footer: up (1) or closed; shown (or passed) this boot */
    uint8_t tips_stage, tips_pg;         /* ...its stage (TIPS_CONNECT, TIPS_MUSIC, TIPS_DUB: only forward); its page in it */
    uint8_t tips_chars, tips_dirty;      /* ...its line's letters typed so far (as drawn); the scene painted under it: owed */
    uint8_t tips_vis;                    /* ...its rows on the screen (0..TIPS_H: sliding up, or down after a close) */
    uint8_t tips_octfx;                  /* ...its keys' line as drawn: 1 OCT the FX's (FX ECHO / REVERB on the knobs) */
    uint32_t tips_at, tips_slide_at;     /* ...when its page came up (the type-on runs from it); its slide's start */
    uint8_t redraw;
} ui = { .kill = 1u, .guide_dub = 1u, .guide_home = 1u, .sr_tune = SC_SIREN_MID, .sr_rate = SC_SIREN_MEDIUM, .sr_pre = 1u, .setup_crew = SC_CLASH_CREW, .setup_songs = SC_CLASH_SONGS_DEF, .npc_in = (1u << SC_CLASH_CREW) - 1u };                    /* (the knobs' bank at boot: ENV's first, PREAMP MUTES) */

/* The clash page's buttons (status.h SC_HUD_*): the top row and PLAY, none of them used by the main page but to
 * name themselves. Nothing here is destructive: ABORT (HOME) needs a second's hold, a verdict only lands in JUDGE,
 * and the clash refuses the rest out of turn (counted, said). SEQ leaves the page; the keys play throughout. ARP (v2)
 * re-pulls: the stream's next track, between volleys only (the engine's handoff gate, CC 119 the same). */
static const uint8_t HUD_BTN[SC_HUD_ACTIONS] = {B_PLAY, NB, NB, NB, NB, B_HOME, B_ARP};   /* (DRAW: CC 105 = 2; EDIT is the MIXER) */   /* NB: no button
              (RELOAD is SEL's PULL-UP, a verdict CC 105: FX, SEL, ENV, LFO are the top row's tricks) */
static const char *const HUD_LABEL[SC_HUD_ACTIONS] = {"PLAY GO", "FX RLD", "ENV A", "LFO B", "EDIT DRW",
                                                      "HOME ABT", "ARP NXT"};
static void text_cat(char *d, const char *s);
static void int_text(int32_t v, char *b);
static void num_text(uint32_t v, char *b);
static void clash_send(sc_event e)       /* main loop: a clash command to the engine, through the keys queue */
{
    if (!sc_evq_room(&sc_keys_q)) {      /* full (a burst of keys): said, not dropped silently */
        app_say("CLASH", "BUSY");
        return;
    }
    sc_evq_push(&sc_keys_q, &e);
}
static void clash_post(uint8_t act) { clash_send(sc_hud_event(act)); }   /* a page action */
static void cont_answer(int yes);
static int setup_button(uint32_t k, uint32_t now);
static void setup_open(uint32_t now);
static int setup_slide_step(uint32_t now);
static void approach_begin(uint32_t now);
enum { ARP_OFF, ARP_PICK, ARP_DUB };
enum { PAGE_HOME, PAGE_CLASH, PAGE_PICK, PAGE_DUB, PAGE_MAP };
#define MEGA_CARD 3u                         /* FOREST SOUND: VERSION's select's card after the crew's */
#define MEGA_P1 3u                           /* ...its turns: 0..2 an NPC's, Player1's, none */
#define MEGA_NONE 255u
#define MEGA_IN_MS 4200u                     /* FOREST SOUND's assembly: its stack flown in, then the crew fades in */
#define MEGA_FADE_MS 1200u
#define MEGA_TURN_BARS 8u                    /* a turn's bars (phrase-aligned: none runs past it) */
static struct { uint32_t t; int8_t bump, sh, cone; } megaf;   /* FOREST SOUND's frame: its clock, the stack's bounce and shake,
                                              * latched with DUB VISION's (dv_turn): every repaint of the frame alike
                                              * (a box repainted between: no rectangle of another moment) */
static void npc_lost(uint32_t n);
static int arp_any(void);
static void arp_said(void);
static void arp_step(int32_t d);
static void arp_choose(void);
static int arp_open(uint32_t n);
static void satta_key(int32_t note, int on);
static int p1_gated(uint32_t now);
static int grind_live(void);
static int mega_npc_turn(void);
static uint32_t mega_bars_left(void);
static int clash_live(void);
static sc_satta_guide sat_guide;          /* the key guide's hysteresis (satta.h) */
static uint32_t guide_keys;               /* ...the keys it lights now (a bit a key, as plat_leds'): 0 none */
static uint32_t chain_fumbles[2], npc_mel_pts;   /* (the host checks: fumbles a side's; the NPC's melodica's points) */
static uint32_t chain_links;              /* (the host checks: in-key notes that kept the trick chain alive) */
static uint32_t grind_cashed, grind_notes; /* (the host checks: hits the grind multiplied; notes judged into it) */
static void arp_draw(uint32_t now);
static void arp_turn(uint32_t now);
static void map_choose(void);
static void pb_camp_played(uint32_t n);
static int pb_commit(uint32_t what);
static uint8_t pb_owe;                   /* the store owed these (PB_OWE_*), written at a quiet moment or the next save */
static void map_move(int32_t d);
static void map_draw(void);
static uint8_t map_drawn;                /* the map whole on screen under a header this tall (0: owed whole) */
static void map_turn(uint32_t now);
static const char *map_name(uint32_t n);
static void approach_end(void);
#define SPOT_MS 3000u /* CLASH entered: the camera on the venue's focal point this long, then wide */
#define FINAL_TURN_MS 4000u                  /* Player1's winning turnaround: its close-up after it, or after this at most */
#define APPROACH_WAIT_MS (SPOT_MS + SC_ART_CAM_MS + 700u)   /* ...Player1's walk-in this late (the pan back done, the bars faded) */
static uint8_t approach_off;             /* the host tests' "approach off": no walk-up, the setup at once (as before it) */
static void callout_post(uint8_t id, int forced)   /* main loop: a move's speech callout to the engine (0: none) */
{
    sc_event e = {0, SC_EV_CALLOUT, 0, SC_PORT_LOCAL, id, (uint8_t)(forced ? 1u : 0u), SC_TRACK_GLOBAL};
    if (id && sc_evq_room(&sc_keys_q)) sc_evq_push(&sc_keys_q, &e);   /* full: a callout is not worth a key (skipped) */
}
/* the buttons' lights: the scene's own button lit (HOME, ARP's select / DUB VERSION, CLASH / the map's SEQ), the
 * others that do something in it at the mid level; REC its own (the tap tempo's meter), a held button lit, SAVE lit
 * while unsaved */
static uint32_t led_lit, led_mid;        /* (the host checks: as last lit) */
static uint8_t led_play_red;             /* ...PLAY red (stopped / paused), else green */
static int music_on(void);
static uint32_t btn_named(const char *n) { uint32_t i = 0; while (i < NB && strcmp(BTN_NAME[i], n)) i++; return i; }
static uint32_t scene_btn(void) { return !ui.page ? B_HOME : ui.arp ? B_ARP : B_SEQ; }
static uint32_t btn_mapped(void)
{
    uint32_t m = ((1u << NB) - 1u) & ~(1u << B_REC | 1u << B_PLAY);   /* (REC, PLAY: their own) */
    if (ui.page && !ui.arp && !ui.map) {     /* CLASH: PLAY / HOME / ARP only while the clash takes them (its HUD's) */
        const uint32_t a = sc_hud_allowed(&sc_eng.clash);
        for (uint32_t i = 0; i < SC_HUD_ACTIONS; i++)
            if (HUD_BTN[i] < NB && !(a >> i & 1u)
                && !(i == SC_HUD_START && (sc_eng.clash.state == SC_CLASH_IDLE || sc_eng.clash.state == SC_CLASH_DONE)))
                m &= ~(1u << HUD_BTN[i]);       /* (PLAY between clashes: its setup / GO, input's) */
    }
    return m;
}
static void text_cat(char *d, const char *s)
{
    while (*d)
        d++;
    while (*s)
        *d++ = *s++;
    *d = 0;
}

static void int_text(int32_t v, char *b)     /* signed, no padding */
{
    char t[12];
    int n = 0;
    uint32_t u = (uint32_t)(v < 0 ? -v : v);
    do
        t[n++] = (char)('0' + u % 10u);
    while ((u /= 10u) && n < 11);
    if (v < 0)
        *b++ = '-';
    while (n)
        *b++ = t[--n];
    *b = 0;
}

void app_say(const char *a, const char *b)
{
    uint32_t i;
    ui.say_at = plat_ms();
    char t[48];
    for (i = 0; i < 23u && a && a[i]; i++)
        ui.msg[0][i] = a[i];
    ui.msg[0][i] = 0;
    for (i = 0; i < 23u && b && b[i]; i++)
        ui.msg[1][i] = b[i];
    ui.msg[1][i] = 0;
    ui.msg_until = plat_ms() + 1300u;
    ui.redraw = 1;
    if (ann_on()) {                          /* and to a screen reader (announce.c, fm1-reader) */
        t[0] = 0;
        text_cat(t, ui.msg[0]);
        if (ui.msg[1][0]) {
            text_cat(t, " ");
            text_cat(t, ui.msg[1]);
        }
        ann_say(t, 0, ANN_NOW);
    }
}

static void octave_text(char *t)
{
    t[0] = set.octave < 0 ? '-' : '+';
    t[1] = (char)('0' + (set.octave < 0 ? -set.octave : set.octave));
    t[2] = 0;
}

/* both cores' load and the dropouts, always in the header, as Bass Something 2's meter: "C0 48/50" over "C1 21/22 !0":
 * now (the most of the last quarter second) / the most of the last 5 s, in % of a render, then the renders that missed
 * their deadline since CPU_BOOT_MS (the boot's own left out). CPU0's includes its wait for CPU1. The screen reader's
 * whole-screen reading has them too */
#define CPU_NOW_MS 250u
#define CPU_PEAK_MS 5000u
#define CPU_BOOT_MS 5000u
static struct { uint32_t win[2], now[2], peak[2], peak_at[2], at, x0, x; } sc_cpu;
static int cpu_poll(uint32_t now)            /* a frame: 1 when the numbers shown changed */
{
    uint32_t c[2] = {plat_cpu_pct(), (sc_c2_q12 * 100u + 2048u) >> 12}, k, x;
    int ch = 0;
    if (now < CPU_BOOT_MS)
        sc_cpu.x0 = plat_xruns();
    for (k = 0; k < 2u; k++)
        if (c[k] > sc_cpu.win[k])
            sc_cpu.win[k] = c[k];
    if (now - sc_cpu.at < CPU_NOW_MS)
        return 0;
    sc_cpu.at = now;
    for (k = 0; k < 2u; k++) {
        ch |= sc_cpu.now[k] != sc_cpu.win[k];
        sc_cpu.now[k] = sc_cpu.win[k];
        sc_cpu.win[k] = 0;
        if (sc_cpu.now[k] >= sc_cpu.peak[k] || now - sc_cpu.peak_at[k] >= CPU_PEAK_MS) {
            ch |= sc_cpu.peak[k] != sc_cpu.now[k];
            sc_cpu.peak[k] = sc_cpu.now[k];
            sc_cpu.peak_at[k] = now;
        }
    }
    x = plat_xruns() - sc_cpu.x0;
    ch |= x != sc_cpu.x;
    sc_cpu.x = x;
    return ch;
}
static void cpu_text(char *t, uint32_t k)    /* core k's "48/50", joined on to t */
{
    char n[12];
    if (k && !plat_cpu2_on()) {
        text_cat(t, "OFF");
        return;
    }
    int_text((int32_t)sc_cpu.now[k], n);
    text_cat(t, n);
    text_cat(t, "/");
    int_text((int32_t)sc_cpu.peak[k], n);
    text_cat(t, n);
}
#define CPU_SHOW_PCT 65u                 /* the header's cores' load shown only past this (either core, its held peak) */
static int cpu_busy(void) { return sc_cpu.peak[0] > CPU_SHOW_PCT || (plat_cpu2_on() && sc_cpu.peak[1] > CPU_SHOW_PCT); }
static uint32_t hdr_bpm_x100(void)       /* the header's BPM: the audio detector's locked tempo (0: none yet) */
{
    return sc_bpm_st.state == SC_BPM_LOCKED ? sc_bpm_st.lock_x100 : 0u;
}
static uint32_t hdr_seen;                /* hdr_right_key() as the header last drew it */
/* the arcade header's numbers (1UP, HI, ROUND, SIDE, the clash's state): one changed, it flashes HDR_FLASH_MS; the
 * clash page idle or at CONTINUE?, its prompt blinks (HDR_BLINK_MS) */
#define HDR_FLASH_MS 600u
#define HDR_FLASH_STEP 100u
#define HDR_BLINK_MS 500u
static uint32_t hdr_num_seen, hdr_flash_t;   /* the numbers as last drawn; their flash's start (0: none) */
static uint32_t hdr_num_sig(void)
{
    const sc_clash *c = &sc_eng.clash;
    return ui.page ? hi_score * 2654435761u ^ ui.match_score[0] * 40503u ^ (uint32_t)c->round << 24 ^ (uint32_t)c->side << 31 ^ (uint32_t)c->state << 28
                   : hi_score * 2654435761u;
}
static uint32_t hdr_phase(uint32_t now)  /* the flash's step (1..), or the prompt's blink (+32), 0 steady */
{
    const uint8_t st = sc_eng.clash.state;
    if (hdr_flash_t && now - hdr_flash_t < HDR_FLASH_MS) return 1u + (now - hdr_flash_t) / HDR_FLASH_STEP;
    if (ui.page && (st == SC_CLASH_IDLE || st == SC_CLASH_DONE || st == SC_CLASH_CONT)) return 32u + (now / HDR_BLINK_MS & 1u);
    return 0;
}
static uint32_t hdr_right_key(void)      /* what the header's right side shows: it changed, the header is redrawn */
{
    const uint32_t now = plat_ms();
    return (cpu_busy() ? 1u ^ (sc_cpu.now[0] << 1) ^ (sc_cpu.peak[0] << 8) ^ (sc_cpu.now[1] << 15) ^ (sc_cpu.peak[1] << 22) ^ (sc_cpu.x << 28)
                       : (hdr_bpm_x100() + 50u) / 100u << 1) ^ hdr_num_sig() * 3u ^ hdr_phase(now) << 25 ^ (hdr_num_sig() != hdr_num_seen);
}
static void cpu_drops(char *t)
{
    char n[12];
    int_text((int32_t)(sc_cpu.x > 999u ? 999u : sc_cpu.x), n);
    text_cat(t, n);
}

/* a screen reader that has just started listening (or asks) hears the whole screen */
static void speak(void)
{
    char t[176], o[4];
    if (ann_on() && ann_where()) {
        octave_text(o);
        t[0] = 0;
        text_cat(t, APP_NAME ". OCTAVE ");
        text_cat(t, o);
        if (ui.page) {                       /* the clash page: its round and state */
            char c[SC_STATUS_LEN];
            text_cat(t, ". CLASH ");
            sc_hud_title(c, &sc_eng.clash);
            text_cat(t, c);
            text_cat(t, " ");
            sc_hud_phase(c, &sc_eng.clash, sc_eng.clock.tick);
            text_cat(t, c);
        }
        if (midi_count) {                    /* the last MIDI message in, as the screen shows it */
            static const char *const PORT[NPORTS] = {"USB", "BLE", "TRS"};
            static const char HEX[] = "0123456789ABCDEF";
            uint32_t m = midi_last, b;
            char h[10];
            for (b = 0; b < 3u; b++) {
                uint32_t v = (m >> (8u + 8u * b)) & 0xFFu;
                h[3 * b] = HEX[v >> 4];
                h[3 * b + 1] = HEX[v & 15u];
                h[3 * b + 2] = b < 2u ? ' ' : 0;
            }
            text_cat(t, ". MIDI IN ");
            text_cat(t, midi_last_port < NPORTS ? PORT[midi_last_port] : "");
            text_cat(t, " ");
            text_cat(t, h);
        }
        if (ui.pop_up & 1u) {                /* HOME's popup up: its move and points */
            char n[8];
            text_cat(t, ". POPUP ");
            text_cat(t, sc_gest_name(ui.pop.move));
            text_cat(t, " +");
            int_text((int32_t)ui.pop.points, n);
            text_cat(t, n);
        }
        if (sc_mon.latched)                  /* B3: a hard clip in the last 2 s */
            text_cat(t, ". CLIP");
        text_cat(t, ". CPU0 ");
        cpu_text(t, 0);
        text_cat(t, " CPU1 ");
        cpu_text(t, 1);
        text_cat(t, " DROPOUTS ");
        cpu_drops(t);
        ann_say(t, 0, ANN_NOW);
    }
    ann_tick(plat_ms());
}

static void note_name(int32_t note, char *b)
{
    static const char *const N[] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
    char o[12];
    b[0] = 0;
    text_cat(b, N[note % 12]);
    int_text(note / 12 - 1, o);
    text_cat(b, o);
}

static int keys_chord(char *b)           /* the keys held, two or more: their chord's name (chord.h); 0: none */
{
    uint32_t pcs = 0, bass = 0, k;
    int32_t lo = 999;
    for (k = 0; k < NKEYS; k++)
        if (ui.keys >> k & 1u) {
            const int32_t n = 53 + (int32_t)k + 12 * set.octave;
            pcs |= 1u << (uint32_t)(n % 12);
            if (n < lo) lo = n, bass = (uint32_t)(n % 12);
        }
    return sc_chord_name(pcs, bass, b);
}
static void octave_step(int32_t d)
{
    int32_t o = clamp(set.octave + d, -2, 2);
    char t[4];
    if (o == set.octave)
        return;
    voice_note = -1;                         /* a key held across the change would not find its note off */
    set.octave = (int8_t)o;
    set_dirty = 1;
    octave_text(t);
    app_say("OCTAVE", t);
}

int template_ble_off(void) { return set.ble_off; }

/* GLO's subpages (either page: no screen of their own, the settings' bank on the knobs), each kept with the settings
 * (SAVE): SYNTH (K1..K4 the melodica, OCT- / OCT+ the octave), SPEAKER (SELECT the EQ, K1..K4 BASS+), MIDI (K1..K3 one track's channel each: the synth, the clash CCs, the FX
 * CCs; K4 GROUP, the synth and the clash CCs on one channel together, both hear it: midi_route.h; OFF, OMNI (not
 * GROUP), 1..16; the router follows at once: route_post), GLOBAL (K1 BOOT TIPS, K2 USB AUDIO IN) */
static const char *const GLO_NAME[GLO_PAGES] = {"SYNTH", "SPEAKER", "MIDI", "GLOBAL"};
static const char *const CHAN_NAME[4] = {"SYNTH CH", "CLASH CH", "FX CH", "GROUP CH"};
static const char *const SPK_NAME[NSPK] = {"FLAT", "BASS+", "OFF"};
static const uint8_t GLO_TRACK[GLO_CHANS] = {SC_TRACK_SYNTH, SC_TRACK_CLASH, SC_TRACK_FX};
static void chan_text(uint8_t c, char *t)
{
    if (c == SC_CHAN_OFF || c == SC_CHAN_OMNI) {
        const char *s = c == SC_CHAN_OFF ? "OFF" : "OMNI";
        while ((*t++ = *s++) != 0)
            ;
        return;
    }
    t[0] = 'C'; t[1] = 'H'; t[2] = ' ';
    int_text((int32_t)c + 1, t + 3);
}
static uint8_t chan_step(uint8_t c, int32_t d, int omni)   /* the order: OFF, OMNI, 1..16 (wrapping) */
{
    const int32_t n = 18;
    int32_t i = c == SC_CHAN_OFF ? 0 : c == SC_CHAN_OMNI ? 1 : (int32_t)c + 2;
    do
        i = ((i + d) % n + n) % n;
    while (!omni && i == 1);
    return i == 0 ? SC_CHAN_OFF : i == 1 ? SC_CHAN_OMNI : (uint8_t)(i - 2);
}
static void chan_say(uint32_t i)         /* MIDI's knob i: its channel (GROUP skips OMNI: shown OFF) */
{
    char t[8];
    const uint8_t c = set.chan[i < GLO_CHANS ? GLO_TRACK[i] : SC_TRACK_SYNTH];
    chan_text(i >= GLO_CHANS && c == SC_CHAN_OMNI ? SC_CHAN_OFF : c, t);
    app_say(CHAN_NAME[i], t);
}
static void glo_say(void)                /* a subpage opened, or its SELECT turned */
{
    if (ui.glo == GLO_SYN)
        app_say("SYNTH", "MELODICA");
    else if (ui.glo == GLO_SPK)
        app_say("SPEAKER EQ", SPK_NAME[set.spk < NSPK ? set.spk : 0]);
    else if (ui.glo == GLO_MIDI)
        app_say("MIDI", "K1-K4 CHANNELS");
    else
        app_say("BOOT TIPS", set.tips_off ? "OFF" : "ON");
}
/* GLO SYNTH's K1..K3 and SELECT: the melodica's FILTER FREQ (200 Hz .. 19 kHz, 8 steps an octave), Q (0.3 .. 9.0),
 * BREATH (0..10: how much pressure adds), LEVEL (0..20); a step a detent, posted at once, kept with the FX knobs */
static const uint8_t MEL_DEF[4] = {SC_MELO_FREQ_DEF, SC_MELO_Q_DEF, SC_MELO_BR_DEF, SC_MELO_LV_DEF};
static const uint8_t MEL_LO[4] = {0, SC_MELO_Q_LO, 0, 0};
static const uint8_t MEL_HI[4] = {SC_MELO_FREQ_N - 1u, SC_MELO_Q_HI, SC_MELO_BR_HI, SC_MELO_LV_HI};
static void mel_post(uint32_t i)         /* (BREATH carries the voicing in its bits 4-6: synth.h) */
{
    key_post(SC_EV_MELO, (int32_t)i, i == SC_MELO_BREATH ? (int32_t)(ui.mel[i] | ui.mel_v << SC_MELO_V_SHIFT) : ui.mel[i]);
}
/* a record's melodica: each knob XOR its default; BREATH's byte keeps the voicing in bits 4-6 (a spare 0: STANDARD) */
static uint8_t mel_rec(uint32_t i) { return (uint8_t)((ui.mel[i] ^ MEL_DEF[i]) | (i == SC_MELO_BREATH ? ui.mel_v << SC_MELO_V_SHIFT : 0u)); }
static uint8_t mel_unrec(const uint8_t *m, uint32_t i) { return (uint8_t)((i == SC_MELO_BREATH ? m[i] & 15u : m[i]) ^ MEL_DEF[i]); }
static int mel_rec_ok(const uint8_t *m)  /* a record's melodica knobs (XOR their defaults) in range */
{
    if ((m[SC_MELO_BREATH] >> SC_MELO_V_SHIFT) >= SC_MELO_NV) return 0;
    for (uint32_t i = 0; i < 4u; i++) {
        const uint32_t v = mel_unrec(m, i);
        if (v < MEL_LO[i] || v > MEL_HI[i]) return 0;
    }
    return 1;
}
static void mel_knob(uint32_t i, int32_t d)
{
    static const char *const N[4] = {"FILTER FREQ", "FILTER Q", "BREATH", "LEVEL"};
    char t[12];
    ui.mel[i] = (uint8_t)sc_art_clamp((int32_t)ui.mel[i] + (d > 0 ? 1 : -1), MEL_LO[i], MEL_HI[i]);
    mel_post(i);
    if (i == 0u) {                           /* FREQ: its Hz (a K over 1000: one place) */
        const uint32_t hz = sc_melo_freq_hz(ui.mel[0]);
        if (hz >= 1000u) {
            int_text((int32_t)(hz / 1000u), t);
            text_cat(t, ".");
            { char d1[2] = {(char)('0' + hz / 100u % 10u), 0}; text_cat(t, d1); }
            text_cat(t, "K HZ");
        } else {
            int_text((int32_t)hz, t);
            text_cat(t, " HZ");
        }
    } else if (i == 1u) {                    /* Q: tenths */
        int_text(ui.mel[1] / 10u, t);
        text_cat(t, ".");
        { char d1[2] = {(char)('0' + ui.mel[1] % 10u), 0}; text_cat(t, d1); }
    } else
        int_text(ui.mel[i], t);
    app_say(N[i], t);
    ui.redraw = 1;
}
/* GLO SYNTH PRESET: the melodica presets, each every knob on the page (K1-K3, K4 VELOCITY, SELECT LEVEL) and a voicing
 * (synth.c's trimmer sets): a switch puts them all back to the preset's, the knobs then work on it from there. FREQ is
 * the knob's step (200 Hz x 2^(i / 8)), Q x 10 */
typedef struct { const char *name; uint8_t freq, q, breath, level, voice, vel; } mel_pre_t;
static const mel_pre_t MEL_PRE[] = {
    {"STANDARD", SC_MELO_FREQ_DEF, SC_MELO_Q_DEF, SC_MELO_BR_DEF, SC_MELO_LV_DEF, SC_MELO_V_STANDARD, VC_NORMAL},   /* as made */
    {"FAR EAST", 49, 10, 7, 10, SC_MELO_V_FAR_EAST, VC_NORMAL},    /* Augustus Pablo: reedy and nasal */
    {"ROCKERS", 36, 10, 6, 11, SC_MELO_V_MELLOW, VC_NORMAL},       /* round and soft, 4.5 kHz */
    {"BREATHY", 44, 10, 9, 10, SC_MELO_V_BREATHY, VC_SOFT},
    {"DANCEHALL", 49, 12, 5, 10, SC_MELO_V_REEDY, VC_HARD},        /* raw buzz, quick */
    {"WORN REEDS", 40, 10, 6, 10, SC_MELO_V_WORN, VC_NORMAL},      /* an old one, detuned */
    {"HONKY", 44, 14, 6, 10, SC_MELO_V_HONKY, VC_NORMAL},
    {"SKANK", 46, 10, 4, 10, SC_MELO_V_STACCATO, VC_HARD},         /* quick in, quick out: the offbeat chop */
    {"DUB WAH", 32, 50, 8, 9, SC_MELO_V_STANDARD, VC_NORMAL},      /* 3.2 kHz, Q 5: the breath sweeps it */
    {"DARK ROOM", 28, 7, 6, 11, SC_MELO_V_MELLOW, VC_NORMAL},      /* 2.3 kHz, mellow */
};
#define MEL_PRES (sizeof MEL_PRE / sizeof MEL_PRE[0])
static void mel_pre_match(void)          /* the preset the knobs are on, if any (PRESET goes on from it) */
{
    for (uint32_t i = 0; i < MEL_PRES; i++)
        if (MEL_PRE[i].freq == ui.mel[0] && MEL_PRE[i].q == ui.mel[1] && MEL_PRE[i].breath == ui.mel[2]
            && MEL_PRE[i].level == ui.mel[3] && MEL_PRE[i].voice == ui.mel_v && MEL_PRE[i].vel == vcurve()) ui.mel_pre = (uint8_t)i;
}
static void mel_pre_turn(int32_t e)      /* (held at an end: the preset there put back again) */
{
    ui.mel_pre = (uint8_t)sc_art_clamp((int32_t)ui.mel_pre + (e > 0 ? 1 : -1), 0, (int32_t)MEL_PRES - 1);
    const mel_pre_t *p = &MEL_PRE[ui.mel_pre];
    ui.mel[0] = p->freq; ui.mel[1] = p->q; ui.mel[2] = p->breath; ui.mel[3] = p->level; ui.mel_v = p->voice;
    for (uint32_t i = 0; i < 4u; i++) mel_post(i);
    if (vcurve() != p->vel) { set.vel1 = (uint8_t)(p->vel ^ VC_NORMAL); set_dirty = 1; }   /* K4 VELOCITY (a setting) */
    app_say("MELODICA", p->name);
    ui.redraw = 1;
}
static void spk_knob(uint32_t i, int32_t d)   /* GLO SPEAKER's K1..K4: BASS+ LEVEL, DRIVE, TUNE, KICK (kept with SAVE) */
{
    static const char *const N[SPK_NK] = {"BASS+ LEVEL", "DRIVE", "TUNE", "KICK"};
    char t[12];
    set.bassp[i] = (uint8_t)((uint32_t)sc_art_clamp((int32_t)spk_k(i) + (d > 0 ? 1 : -1), SPK_K_LO[i], SPK_K_HI[i])
                             ^ SPK_K_DEF[i]);
    int_text(i == 2u ? (int32_t)SPK_TUNE_HZ[spk_k(i)] : (int32_t)spk_k(i), t);
    if (i == 2u)
        text_cat(t, " HZ");
    app_say(N[i], t);
    set_dirty = 1;
}
static void glo_turn(int32_t d)          /* SELECT: SPEAKER's EQ (FLAT, BASS+, OFF, held at the ends; the speaker alone, at
                                          * once); on MIDI and GLOBAL nothing but the page said again (SYNTH's: LEVEL) */
{
    if (ui.glo == GLO_SPK) {
        set.spk = (uint8_t)sc_art_clamp((int32_t)set.spk + (d > 0 ? 1 : -1), 0, NSPK - 1);
        set_dirty = 1;
    }
    glo_say();
}
static void clash_send(sc_event e);
static void glo_knob(uint32_t i, int32_t d)   /* K1..K4 on MIDI and GLOBAL */
{
    if (ui.glo == GLO_GLOBAL) {
        if (i == 0u) {
            set.tips_off ^= 1u;              /* BOOT TIPS: any detent flips it */
            app_say("BOOT TIPS", set.tips_off ? "OFF" : "ON");
        } else if (i == 1u) {
            set.usb_off ^= 1u;               /* USB AUDIO IN: any detent flips it (the main loop follows: usb_in_poll) */
            app_say("USB AUDIO IN", set.usb_off ? "OFF" : "ON");
        } else if (i == 2u) {                /* CALLOUTS: ON, ROBOT OFF, SFX OFF, BOTH OFF (a detent a step, held at the ends) */
            static const char *const CN[4] = {"ON", "ROBOT OFF", "SFX OFF", "BOTH OFF"};
            set.call_mute = (uint8_t)sc_art_clamp((int32_t)(set.call_mute & 3u) + (d > 0 ? 1 : -1), 0, 3);
            sc_event m = {0, SC_EV_CLASH, 0, SC_PORT_LOCAL, SC_CLASH_CALL_MUTE, set.call_mute, SC_TRACK_GLOBAL};
            clash_send(m);
            app_say("CALLOUTS", CN[set.call_mute]);
        } else {                             /* K4 CALLOUT VOLUME: 0..10, a detent a step, held at the ends */
            char t[8];
            set.call_vol10 = (uint8_t)(sc_art_clamp((int32_t)call_vol() + (d > 0 ? 1 : -1), 0, SC_CALL_VOL_MAX) ^ SC_CALL_VOL_MAX);
            sc_event v = {0, SC_EV_CLASH, 0, SC_PORT_LOCAL, SC_CLASH_CALL_VOL, call_vol(), SC_TRACK_GLOBAL};
            clash_send(v);
            int_text((int32_t)call_vol(), t);
            app_say("CALLOUT VOLUME", t);
        }
    } else if (i < GLO_CHANS) {
        set.chan[GLO_TRACK[i]] = chan_step(set.chan[GLO_TRACK[i]], d, 1);
        route_post();
        chan_say(i);
    } else {                                 /* GROUP: the synth and the clash CCs together */
        const uint8_t c = chan_step(set.chan[SC_TRACK_SYNTH] == SC_CHAN_OMNI ? SC_CHAN_OFF : set.chan[SC_TRACK_SYNTH], d, 0);
        set.chan[SC_TRACK_SYNTH] = set.chan[SC_TRACK_CLASH] = c;
        route_post();
        chan_say(i);
    }
    set_dirty = 1;
}

/* FX's subpages (the top row's FX, either page): the preamp and dub FX, K1..K3 posting their CCs on the FX track
 * (key_post's queue: the path an FX-channel CC takes, no audio-path code of its own); each shows the engine's own
 * state where it keeps one (MIDI may move it too), else the knob's value */
static const char *const FX_NAME[FX_PAGES] = {"ECHO", "ECHO VOICE", "REVERB", "PHASER"};
static const struct { uint8_t cc; const char *name; } FX_CTL[FX_CTLS] = {
    {SC_CC_ECHO_RATE, "RATE"}, {SC_CC_ECHO_FB, "INTENSITY"}, {SC_CC_ECHO_FEEDBACK, "FEEDBACK"}, {SC_CC_ECHO_VOL, "VOLUME"},
    {SC_CC_ECHO_MULTI, "MULTI-HEAD"}, {SC_CC_ECHO_SAT, "SATURATION"}, {SC_CC_ECHO_SP_DRIP, "SPRING DRIP"},
    {SC_CC_ECHO_SP_DECAY, "SPRING DECAY"},
    {SC_CC_REVERB_DECAY, "DECAY"}, {SC_CC_REVERB_TONE, "TONE"}, {SC_CC_REVERB_K3, "INPUT TONE"}, {SC_CC_REVERB_K4, "K4"},
    {SC_CC_PHASER_STAGES, "STAGES"}, {SC_CC_PHASER_RATE, "RATE"}, {SC_CC_PHASER_DEPTH, "DEPTH"}, {SC_CC_PHASER_FB, "FEEDBACK"}};
static const uint8_t FX_FIRST[FX_PAGES + 1u] = {0, 4, 8, 12, FX_CTLS};   /* each subpage's first control */
static const uint8_t FX_INIT[FX_CTLS] = {64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 0, 0, 64, 0, 0};
static int fx_switch(uint8_t cc) { return cc == SC_CC_PHASER_STAGES; }
static void gest_cc(uint8_t cc, uint8_t v);
static uint8_t fx_applying;              /* fx_apply posts a record (boot, a LOAD, an NPC's set, a restore): no gesture */
static void fx_cc(uint8_t cc, uint8_t v)  /* an FX CC on the FX track (the engine's FX-channel gate: sc_cc_fx) */
{
    sc_event e = {0, SC_EV_CC, 0, SC_PORT_LOCAL, cc, v, SC_TRACK_FX};
    gest_cc(cc, v);                          /* HOME's gestures (main loop) */
    sc_evq_push(&sc_keys_q, &e);             /* full: dropped and counted */
}
static void fx_cc_quiet(uint8_t cc, uint8_t v)   /* the same, unread by the gestures (the panel's own housekeeping) */
{
    sc_event e = {0, SC_EV_CC, 0, SC_PORT_LOCAL, cc, v, SC_TRACK_FX};
    sc_evq_push(&sc_keys_q, &e);
}
/* ECHO RATE turned under a TEMPO SYNC (not FREE): the echo freed while it moves (the rate heard, not the division),
 * the setting kept; RATE_FREE_MS after its last turn, the echo back on the setting's division. Unread by the gestures
 * (the rate's own turns are: TAPE GLIDE), so the switch and the snap back score nothing. Main loop only */
#define RATE_FREE_MS 2000u
static uint8_t sync_cc(uint8_t s);
static uint32_t rate_free_at;            /* the rate's last turn with the sync freed (0: not freed) */
static void rate_free(uint32_t now)
{
    if (!ui.se_sync) { rate_free_at = 0; return; }
    if (!rate_free_at) fx_cc_quiet(SC_CC_ECHO_SYNC, 0);
    rate_free_at = now | 1u;
}
static void rate_free_frame(uint32_t now)
{
    if (rate_free_at && now - rate_free_at >= RATE_FREE_MS) {
        rate_free_at = 0;
        fx_cc_quiet(SC_CC_ECHO_SYNC, sync_cc(ui.se_sync));
    }
}
static uint32_t q15_pct(int16_t q) { return q > 0 ? (uint32_t)q * 100u / 32767u : 0u; }
static uint32_t fx_sig(void)             /* the engine's FX state: a change redraws (the header's bank) */
{
    return (uint32_t)!sc_siren_quiet(&sc_eng.dsiren) | (uint32_t)sc_eng.phaser.six << 1 | (uint32_t)sc_eng.phaser.on << 2
           | (q15_pct(sc_eng.dsiren.level.target) ^ q15_pct(sc_eng.phaser.depth.target) << 7
              ^ q15_pct(sc_eng.echo.send.target) << 14 ^ q15_pct(sc_eng.reverb.send.target) << 21 ^ (uint32_t)sc_eng.pre.hpf.step << 25 ^ (uint32_t)sc_eng.spring_hpf.step << 20) << 3;
}
static void fx_title(char *t)            /* "FX 3/4 REVERB" */
{
    char n[4];
    t[0] = 0;
    text_cat(t, "FX ");
    int_text((int32_t)ui.fx, n);
    text_cat(t, n);
    text_cat(t, "/4 ");
    text_cat(t, FX_NAME[(ui.fx - 1u) % FX_PAGES]);
}
static void fx_say(void) { app_say("FX", FX_NAME[(ui.fx - 1u) % FX_PAGES]); }
/* the ECHO subpage's other controls, as Bass Something 2's Space Echo: SELECT its MODE (1..12), PRESET the SEND, ALGO
 * the TILT (BASS and TREBLE on one knob: 0 all bass, 64 both flat, 127 all treble); OCT- PUSH (held), OCT+ HOLD (a tap
 * toggles it). The REVERB subpage's PRESET is its SEND too */
/* the ECHO and REVERB subpages' send band-pass (fmath.h sc_sbp): PRESET its Q (0 OFF), ALGO its centre; said as
 * the engine sets them (Q to a tenth, the centre in Hz) */
static void bp_turn(uint32_t rv, uint32_t freq, int32_t d)
{
    static const uint8_t CC[2][2] = {{SC_CC_ECHO_BPQ, SC_CC_ECHO_BPF}, {SC_CC_REVERB_BPQ, SC_CC_REVERB_BPF}};
    uint8_t *v = &ui.bp[rv][freq];
    char t[12], n[8];
    *v = (uint8_t)sc_art_clamp((int32_t)*v + d * 4, 0, 127);
    fx_cc(CC[rv][freq], *v);
    t[0] = 0;
    if (freq) {
        const int32_t hz = (int32_t)(sc_sbp_hz(*v) + 0.5f);
        int_text(hz < 1000 ? hz : hz / 1000, n);
        text_cat(t, n);
        if (hz >= 1000) { text_cat(t, "."); int_text(hz / 100 % 10, n); text_cat(t, n); }
        text_cat(t, hz < 1000 ? "HZ" : "KHZ");
    } else if (!*v) {
        text_cat(t, "OFF");
    } else {
        const int32_t q = (int32_t)(sc_sbp_q(*v) * 10.0f + 0.5f);
        int_text(q / 10, n); text_cat(t, n); text_cat(t, "."); int_text(q % 10, n); text_cat(t, n);
    }
    app_say(freq ? "BP FREQ" : "BP Q", t);
    ui.redraw = 1;
}
/* the MODE SELECTOR's positions named by what they play (echo.c SE_HEADS; 5-11 with the spring), as BS2's header */
static const char *const SE_MODE_NAME[SC_ECHO_MODES] = {
    "HEAD 1", "HEAD 2", "HEAD 3", "HEADS 2+3", "HEAD 1 SPRING", "HEAD 2 SPRING", "HEAD 3 SPRING", "HEADS 1+2 SPRING",
    "HEADS 2+3 SPRING", "HEADS 1+3 SPRING", "HEADS 1+2+3 SPRING", "REVERB ONLY"};
static void echo_enc(uint32_t k, int32_t d)
{
    char t[24];
    if (k == EN_SELECT) {
        ui.se_mode = (uint8_t)sc_art_clamp((int32_t)ui.se_mode + (d > 0 ? 1 : -1), 0, SC_ECHO_MODES - 1);
        fx_cc(SC_CC_ECHO_MODE, sc_echo_mode_cc(ui.se_mode));
        int_text(ui.se_mode + 1, t);
        text_cat(t, " ");
        text_cat(t, SE_MODE_NAME[ui.se_mode]);   /* "11 HEADS 1+2+3 SPRING": 21 of the line's 23 */
        app_say("MODE", t);
    } else {
        bp_turn(0, k == EN_ALGO, d);
    }
    ui.redraw = 1;
}
/* the REVERB subpage: SELECT its TYPE; K1..K3 the type's own three (Bass Something 2's names), K4 the send */
static const char *const RV_TYPE[SC_RV_NTYPE] = {"ROOM", "PLATE", "HALL", "CHAMBER", "GATED", "SPRING"};
static const char *const RV_PN[SC_RV_NTYPE][4] = {{"DECAY", "TONE", "INPUT TONE", "PRE-DELAY"},
                                                {"DECAY", "DAMPING", "PRE-DELAY", "MOD DEPTH"},
                                                {"DECAY", "SIZE", "PRE-DELAY", "MOD DEPTH"}, {"DECAY", "TONE", "EARLY", "PRE-DELAY"},
                                                {"LENGTH", "TONE", "DENSITY", "PRE-DELAY"}, {"DECAY", "TONE", "DRIP", "DWELL"}};
static void rv_type_turn(int32_t d)
{
    ui.rv_type = (uint8_t)sc_art_clamp((int32_t)ui.rv_type + (d > 0 ? 1 : -1), 0, SC_RV_NTYPE - 1);
    fx_cc(SC_CC_REVERB_TYPE, (uint8_t)((ui.rv_type * 128u + 64u) / SC_RV_NTYPE));
    app_say("TYPE", RV_TYPE[ui.rv_type]);
    ui.redraw = 1;
}
/* a knob's value said as a number (CC scale), its CC posted: the shared step for the simple controls */
static void val_turn(uint8_t *v, uint8_t cc, const char *name, int32_t d)
{
    char t[8];
    *v = (uint8_t)sc_art_clamp((int32_t)*v + d * 4, 0, 127);
    fx_cc(cc, *v);
    int_text(*v, t);
    app_say(name, t);
    ui.redraw = 1;
}
static void dec_text(char *t, int32_t x10)   /* x10 tenths as "1.5", "-0.4" */
{
    char n[8];
    const int32_t a = x10 < 0 ? -x10 : x10;
    t[0] = 0;
    if (x10 < 0) text_cat(t, "-");
    int_text(a / 10, n); text_cat(t, n); text_cat(t, "."); int_text(a % 10, n); text_cat(t, n);
}
/* PHASER's encoders: the sweep filter (sweep.h, a bus insert before the phaser): SELECT its mode, PRESET its Q
 * (0.7 .. 4), ALGO its centre (200 Hz .. 5 kHz) */
static void sweep_enc(uint32_t k, int32_t d)
{
    static const char *const MODE[3] = {"OFF", "BAND-PASS", "NOTCH"};
    char t[12];
    if (k == EN_SELECT) {
        ui.sw_mode = (uint8_t)sc_art_clamp((int32_t)ui.sw_mode + (d > 0 ? 1 : -1), 0, 2);
        fx_cc(SC_CC_SWEEP_MODE, (uint8_t)(ui.sw_mode * 64u - (ui.sw_mode == 2u)));
        app_say("SWEEP", MODE[ui.sw_mode]);
    } else {
        uint8_t *v = k == EN_PRESET ? &ui.sw_q : &ui.sw_f;
        *v = (uint8_t)sc_art_clamp((int32_t)*v + d * 4, 0, 127);
        fx_cc(k == EN_PRESET ? SC_CC_SWEEP_Q : SC_CC_SWEEP_FREQ, *v);
        if (k == EN_PRESET) {
            dec_text(t, (int32_t)(7.0f * fm_exp2f((float)*v * (2.514573f / 127.0f)) + 0.5f));   /* 0.7 x (4 / 0.7)^(v / 127) */
        } else {
            const int32_t hz = (int32_t)(200.0f * fm_exp2f((float)*v * (4.643856f / 127.0f)) + 0.5f);   /* 200 x 25^(v / 127) */
            char n[8];
            t[0] = 0;
            if (hz < 1000) { int_text(hz, n); text_cat(t, n); text_cat(t, "HZ"); }
            else { dec_text(t, hz / 100); text_cat(t, "KHZ"); }
        }
        app_say(k == EN_PRESET ? "SWEEP Q" : "SWEEP FREQ", t);
    }
    ui.redraw = 1;
}
/* the echo's TEMPO SYNC (MIXER SENDS K3): FREE (its RATE), else a note at the engine's tempo (the internal clock's, or
 * an external MIDI clock's; a later BT / USB audio BPM sets the internal one: clocksrc.h SC_EV_TEMPO) */
static const char *const SYNC_NAME[SC_ECHO_NSYNC] = {"FREE", "1/16", "1/8", "1/8D", "1/4", "1/4D", "1/2"};
static uint8_t sync_cc(uint8_t s) { return s ? (uint8_t)(16u + ((s - 1u) * 112u + 5u) / 6u) : 0u; }
/* EDIT's MIXER page (either page): each sound path's level. SELECT the external audio (Bluetooth + routed USB, CC 9),
 * K1 the Space Echo's return (its VOLUME, CC 75: as the ECHO page's K3), K2 the reverb's (its LEVEL, CC 84), K3 the
 * dub siren's (CC 19, as LFO held + K1); K4 the internal stream's (CC 53); PRESET, ALGO and OCT- / OCT+ free */
static void mix_turn(uint32_t k, int32_t d)
{
    if (ui.mix == 2u) {                  /* the SENDS subpage: K1 the echo's, K2 the reverb's */
        static const char *const SN[2] = {"ECHO SEND", "REVERB SEND"};
        const uint32_t s = k - EN_K1;
        uint8_t *sv = s ? &ui.rv_send : &ui.se_send;
        char st[8];
        if (k == EN_K3) {
            ui.se_sync = (uint8_t)sc_art_clamp((int32_t)ui.se_sync + (d > 0 ? 1 : -1), 0, SC_ECHO_NSYNC - 1);
            rate_free_at = 0;                /* (the rate's freeing over: the new setting now) */
            fx_cc(SC_CC_ECHO_SYNC, sync_cc(ui.se_sync));
            app_say("TEMPO SYNC", SYNC_NAME[ui.se_sync]);
            ui.redraw = 1;
            return;
        }
        if (k == EN_SELECT) { val_turn(&ui.se_wow, SC_CC_ECHO_DEPTH, "WOBBLE DEPTH", d); return; }
        if (k == EN_PRESET) { val_turn(&ui.se_wowa, SC_CC_ECHO_WOW_AMT, "WOW", d); return; }   /* the wobble's parts */
        if (k == EN_ALGO) { val_turn(&ui.se_flut, SC_CC_ECHO_FLUT_AMT, "FLUTTER", d); return; }
        if (k != EN_K1 && k != EN_K2) return;
        *sv = (uint8_t)sc_art_clamp((int32_t)*sv + d * 4, 0, 127);
        fx_cc(s ? SC_CC_REVERB_SEND : SC_CC_ECHO_SEND, *sv);
        int_text(*sv, st);
        app_say(SN[s], st);
        ui.redraw = 1;
        return;
    }
    if (k == EN_PRESET || k == EN_ALGO) return;   /* (LEVELS: free) */
    static const char *const NAME[5] = {"EXT LEVEL", "ECHO LEVEL", "REVERB LEVEL", "SIREN LEVEL", "SYNTH LEVEL"};
    static const uint8_t CC[5] = {SC_CC_EXT_LEVEL, SC_CC_ECHO_VOL, SC_CC_REVERB_LEVEL, SC_CC_DSIREN_LEVEL, SC_CC_INT_LEVEL};
    const uint32_t i = k == EN_SELECT ? 0u : k - EN_K1 + 1u;
    uint8_t *v = i == 0u ? &ui.mx_ext : i == 1u ? &ui.mx_echo : i == 2u ? &ui.rv_lvl : i == 3u ? &ui.siren_lvl : &ui.mx_int;
    char t[8];
    *v = (uint8_t)sc_art_clamp((int32_t)*v + d * 4, 0, 127);
    fx_cc(CC[i], *v);
    int_text(*v, t);
    app_say(NAME[i], t);
    ui.redraw = 1;
}
static void fx_turn(uint32_t knob, int32_t d)   /* K1..K4 on an FX subpage: the control's CC, posted */
{
    const uint32_t i = FX_FIRST[ui.fx - 1u] + knob;
    char t[8];
    int32_t v;
    if (i >= FX_FIRST[ui.fx])
        return;
    uint8_t *pv = FX_CTL[i].cc == SC_CC_ECHO_VOL ? &ui.mx_echo : &ui.fxv[i];   /* ECHO K4: the MIXER's ECHO LEVEL, one value */
    if (fx_switch(FX_CTL[i].cc))
        v = d > 0 ? 127 : 0;                 /* a switch: right on (six stages, bright), left off */
    else
        v = sc_art_clamp((int32_t)*pv + d * 4, 0, 127);
    *pv = (uint8_t)v;
    if (FX_CTL[i].cc == SC_CC_ECHO_RATE) rate_free(plat_ms());   /* (a TEMPO SYNC: freed while it turns) */
    fx_cc(FX_CTL[i].cc, (uint8_t)v);
    if (FX_CTL[i].cc == SC_CC_PHASER_STAGES) { t[0] = 0; text_cat(t, v >= 64 ? "6-STAGE" : "4-STAGE"); }   /* (phaser.h: < 64 four) */
    else int_text(v, t);
    app_say(ui.fx == FX_REVERB ? RV_PN[ui.rv_type][knob] : FX_CTL[i].name, t);
    ui.redraw = 1;
}

/* SEL's deck tricks (the top row's SEL, either page): a tap shows the next, a 0.5 s hold fires the one shown, as the
 * clash command the engine gates: PULL-UP (REWIND: the BT tune rewound and ducked, the record's backspin) in a volley,
 * never in a reload or under live MIDI; DUBPLATE SLAM (engine.c slam: the slam, and in side A's volley a NEXT at once,
 * once a volley; between volleys the re-pull); refused ones counted and said as the page's commands are */
static int gest_on(void);
static const char *const TRICK_NAME[DECK_TRICKS] = {"PULL-UP", "DUBPLATE SLAM"};
static void dv_kick(int mel);
static void trick_fire(void)
{
    sc_event e = sc_hud_event(SC_HUD_REPULL);
    if (ui.trick == 0u) {                    /* REWIND, the pull-up: mid-volley too; held till SEL is let go (CC 92: its default beats) */
        e.d1 = SC_CLASH_REWIND;
        e.d2 = SC_SCRUB_OPEN;
        ui.sel_pull = 1;
        ui.sel_pull_t = plat_ms();
    } else e.d1 = SC_CLASH_SLAM, e.d2 = 0;   /* the DUBPLATE SLAM */
    clash_send(e);
    if (ui.trick == 0u) {                    /* the pull-up gesture */
        gest_cc(SC_CC_REWIND, 127);
        gest_cc(SC_CC_REWIND, 0);
    }
    app_say(TRICK_NAME[ui.trick % DECK_TRICKS], "GO");
    dv_kick(0);
}

/* ENV's PREAMP page (either page): PRESET the echo send's HPF (CC 25), ALGO the reverb send's (CC 91), each stepped
 * by the engine (0 FLAT); and the kill switches: the preamp's 4-band isolator, the bus insert every source passes (the synth,
 * riddims, BT, USB routed): K1..K4 SUB / BASS / MIDS / TOPS, right a kill (the band key pressed, CC 20-23 127),
 * left open (released, 0), on the FX track as FX-channel CCs; the isolator ramps each over 10 ms (preamp.h) */
/* each band said with its range (preamp.h: the isolator's crossovers at 90 / 300 / 3000 Hz) */
static const char *const KILL_NAME[SC_ISO_BANDS] = {"SUB <90HZ", "BASS 90-300HZ", "MIDS 300HZ-3KHZ", "TOPS >3KHZ"};
static void kill_turn(uint32_t band, int32_t d)
{
    fx_cc((uint8_t)(SC_CC_ISO_SUB + band), d > 0 ? 127 : 0);
    app_say(KILL_NAME[band % SC_ISO_BANDS], d > 0 ? "KILL" : "OPEN");
    ui.redraw = 1;
}
/* ...its EQ LEVELS subpage (a second ENV tap): K1..K4 the SUB / BASS / MIDS / TOPS levels (CC 54-57), said in dB */
static void eq_turn(uint32_t band, int32_t d)
{
    uint8_t *v = &ui.eq[band % SC_ISO_BANDS];
    char t[12], n[8];
    *v = (uint8_t)sc_art_clamp((int32_t)*v + d * 4, 0, 127);
    fx_cc((uint8_t)(SC_CC_ISO_LVL + band), *v);
    t[0] = 0;
    if (!*v) {
        text_cat(t, "OFF");
    } else {
        const int32_t db = sc_iso_db10(*v), a = db < 0 ? -db : db;
        text_cat(t, db < 0 ? "-" : "+");
        int_text(a / 10, n); text_cat(t, n); text_cat(t, "."); int_text(a % 10, n); text_cat(t, n);
        text_cat(t, "DB");
    }
    app_say(KILL_NAME[band % SC_ISO_BANDS], t);
    ui.redraw = 1;
}
static void hpf_turn(uint32_t i, int32_t d)   /* said as its corner (preamp.h's positions), not the CC value */
{
    static const char *const HZ[SC_HPF_STEPS] = {"FLAT", "70HZ", "100HZ", "150HZ", "250HZ", "500HZ", "1KHZ", "2KHZ",
                                                 "3KHZ", "5KHZ", "7.5KHZ"};
    ui.hpf[i] = (uint8_t)sc_art_clamp((int32_t)ui.hpf[i] + d * 4, 0, 127);
    fx_cc(i ? SC_CC_SPRING_HPF : SC_CC_HPF, ui.hpf[i]);
    app_say(i ? "REVERB HPF" : "ECHO HPF", HZ[sc_hpf_step_of(ui.hpf[i])]);
    ui.redraw = 1;
}
/* the SIREN bank (LFO): the dub siren's panel on the knobs, each stepped a detent at a time but VOLUME */
#define SIREN_LATCH_MS 500u               /* LFO held this long: the siren latched on at its release */
static const char *const SR_TUNE[SC_SIREN_TUNES] = {"LOW", "MID", "HIGH"};
static const char *const SR_MODE[SC_SIREN_MODES] = {"SINE 1", "SINE 2", "TEST TONE", "SQUARE", "LASER",
                                                     "MACHINE GUN", "AIR HORN", "RICOCHET", "CLASSIC"};
static const char *const SR_RATE[SC_SIREN_RATES] = {"SLOW", "MEDIUM", "FAST", "MANUAL"};
static const char *const SR_SYNCED[SC_SIREN_RATES] = {"1/4", "1/8", "1/16", "MANUAL"};   /* ...TEMPO SYNC on */
static uint8_t sir_rate_cc(uint32_t r, uint32_t sync) { return (uint8_t)(r * 32u + (sync ? 24u : 8u)); }   /* RATE (v >> 5), SYNC (v >> 4 & 1) */
#define SIR_DEF (SC_SIREN_MID | SC_SIREN_MEDIUM << 4)   /* the record's siren byte, XOR'd: a spare 0 reads as these */
static uint8_t sir_mode_cc(uint32_t m) { return (uint8_t)sc_siren_mode_cc(m); }   /* MODE's (v / 14) */
static uint8_t sir_tune_cc(uint32_t t, int32_t f) { return (uint8_t)sc_siren_tune_cc(t, f); }   /* TUNE + FINE's */
/* the siren presets (PRESET on the SIREN bank): each the panel's TUNE, MODE, LFO RATE, TEMPO SYNC and FINE (VOLUME left
 * as it is), the engine's own controls: every knob still works on one, from where it put them */
typedef struct { const char *name; uint8_t tune, mode, rate, sync; int8_t fine; } sir_pre_t;
static const sir_pre_t SIR_PRE[] = {
    {"CLASSIC", SC_SIREN_HIGH, SC_SIREN_CLASSIC, SC_SIREN_FAST, 0, 0},     /* the original LFO siren: A5 falling to A4 */
    {"WAIL", SC_SIREN_MID, SC_SIREN_SINE1, SC_SIREN_MEDIUM, 0, 0},         /* the default */
    {"RAW WAIL", SC_SIREN_MID, SC_SIREN_SINE2, SC_SIREN_FAST, 0, 0},
    {"TEST BEEP", SC_SIREN_HIGH, SC_SIREN_TEST, SC_SIREN_FAST, 1, 0},      /* beeps on the 1/16s */
    {"HI-LO", SC_SIREN_MID, SC_SIREN_SQUARE, SC_SIREN_SLOW, 0, 0},
    {"LASER", SC_SIREN_HIGH, SC_SIREN_LASER, SC_SIREN_FAST, 0, 0},
    {"PEW PEW", SC_SIREN_MID, SC_SIREN_LASER, SC_SIREN_MEDIUM, 1, 0},      /* zaps on the 1/8s */
    {"MACHINE GUN", SC_SIREN_LOW, SC_SIREN_GUN, SC_SIREN_MEDIUM, 0, 0},
    {"AIR HORN", SC_SIREN_LOW, SC_SIREN_HORN, SC_SIREN_MANUAL, 0, -18},    /* ~302 Hz (sfx.c's 304): held, OCT+ re-blasts */
    {"RICOCHET", SC_SIREN_LOW, SC_SIREN_RICO, SC_SIREN_SLOW, 0, 17},       /* the whistle from ~2 kHz (sfx.c's) */
};
#define SIR_PRES (sizeof SIR_PRE / sizeof SIR_PRE[0])
static void fine_text(int32_t f, char *t)   /* quarter semitones as semitones: "+1.25", "0", "-4.5" */
{
    static const char *const FR[4] = {"", ".25", ".5", ".75"};
    const uint32_t a = (uint32_t)(f < 0 ? -f : f);
    t[0] = f < 0 ? '-' : '+'; t[1] = 0;
    if (!f) { t[0] = '0'; return; }
    int_text(a / 4u, t + 1);
    text_cat(t, FR[a & 3u]);
}
static uint8_t step_in(uint8_t v, int32_t e, uint32_t n) { return (uint8_t)sc_art_clamp((int32_t)v + (e > 0 ? 1 : -1), 0, (int32_t)n - 1); }
static void siren_turn(uint32_t i, int32_t e)
{
    char t[12];
    if (i == 0u) {
        ui.sr_tune = step_in(ui.sr_tune, e, SC_SIREN_TUNES);
        fx_cc(SC_CC_SIREN_TUNE, sir_tune_cc(ui.sr_tune, ui.sr_fine));
        app_say("SIREN TUNE", SR_TUNE[ui.sr_tune]);
    } else if (i == 5u) {                   /* ALGO: FINE, a quarter semitone a detent */
        ui.sr_fine = (int8_t)sc_art_clamp((int32_t)ui.sr_fine + (e > 0 ? 1 : -1), SC_SIREN_FINE_MIN, SC_SIREN_FINE_MAX);
        fx_cc(SC_CC_SIREN_TUNE, sir_tune_cc(ui.sr_tune, ui.sr_fine));
        fine_text(ui.sr_fine, t);
        app_say("SIREN FINE", t);
    } else if (i == 6u) {                   /* PRESET: the siren presets, a detent each (from the last picked) */
        ui.sr_pre = step_in(ui.sr_pre, e, SIR_PRES);
        const sir_pre_t *p = &SIR_PRE[ui.sr_pre];
        ui.sr_tune = p->tune; ui.sr_mode = p->mode; ui.sr_rate = p->rate; ui.sr_sync = p->sync; ui.sr_fine = p->fine;
        fx_cc(SC_CC_SIREN_TUNE, sir_tune_cc(ui.sr_tune, ui.sr_fine));
        fx_cc(SC_CC_SIREN_MODE, sir_mode_cc(ui.sr_mode));
        fx_cc(SC_CC_SIREN_RATE, sir_rate_cc(ui.sr_rate, ui.sr_sync));
        app_say("SIREN PRESET", p->name);
    } else if (i == 1u) {
        ui.sr_mode = step_in(ui.sr_mode, e, SC_SIREN_MODES);
        fx_cc(SC_CC_SIREN_MODE, sir_mode_cc(ui.sr_mode));
        app_say("SIREN MODE", SR_MODE[ui.sr_mode]);
    } else if (i == 2u) {                   /* K3 LFO RATE, K4 VOLUME */
        ui.sr_rate = step_in(ui.sr_rate, e, SC_SIREN_RATES);
        fx_cc(SC_CC_SIREN_RATE, sir_rate_cc(ui.sr_rate, ui.sr_sync));
        app_say("LFO RATE", (ui.sr_sync ? SR_SYNCED : SR_RATE)[ui.sr_rate]);
    } else if (i == 4u) {                   /* SELECT: the LFO's TEMPO SYNC, on (right) / off (left) */
        ui.sr_sync = step_in(ui.sr_sync, e, 2u);
        fx_cc(SC_CC_SIREN_RATE, sir_rate_cc(ui.sr_rate, ui.sr_sync));
        app_say("TEMPO SYNC", ui.sr_sync ? (ui.sr_rate == SC_SIREN_MANUAL ? "ON (RATE MANUAL)" : SR_SYNCED[ui.sr_rate]) : "OFF");
    } else {
        ui.siren_lvl = (uint8_t)sc_art_clamp((int32_t)ui.siren_lvl + e * 4, 0, 127);
        fx_cc(SC_CC_DSIREN_LEVEL, ui.siren_lvl);
        int_text(ui.siren_lvl, t);
        app_say("SIREN VOLUME", t);
    }
    ui.redraw = 1;
}
/* the header's bank: K1..K4's context now: the siren's tone (LFO's bank; ON / LATCH while it sounds), KILL and the bands killed (S B M T, '.' open), the
 * FX subpage's name; empty with none */
static void bank_text(char *t)
{
    t[0] = 0;
    if (ui.sir) {
        text_cat(t, SR_MODE[ui.sr_mode % SC_SIREN_MODES]);   /* (its tone's name) */
        if (ui.siren) text_cat(t, ui.siren == 2u ? " LATCH" : " ON");
    }
    else if (ui.kill) {
        static const char L[SC_ISO_BANDS] = {'S', 'B', 'M', 'T'};
        uint32_t i;
        text_cat(t, ui.kill == 2u ? "EQ  " : "PREAMP ");
        const uint32_t n = ui.kill == 2u ? 4u : 7u;
        for (i = 0; i < SC_ISO_BANDS; i++) t[n + i] = sc_eng.pre.kill >> i & 1u ? L[i] : '.';
        t[n + SC_ISO_BANDS] = 0;
    } else if (ui.fx)
        text_cat(t, FX_NAME[(ui.fx - 1u) % FX_PAGES]);
    else if (ui.mix)
        text_cat(t, ui.mix == 1u ? "MIXER" : "SENDS");
    else if (ui.glo)
        text_cat(t, GLO_NAME[(ui.glo - 1u) % GLO_PAGES]);
}

/* REC held a second: Bluetooth off or on (kept with the settings, so it stays so at the next power-on) */
static void bpm_post(uint8_t cmd, uint8_t arg)   /* an SC_EV_BPM command to the engine, through the keys queue */
{
    sc_event e = {0, SC_EV_BPM, 0, SC_PORT_LOCAL, cmd, arg, SC_TRACK_GLOBAL};
    sc_evq_push(&sc_keys_q, &e);             /* full: dropped (as an FX CC) */
}
/* the BPM SYNC as CC 40 sets it (z: 0 OFF, 2 FOLLOW, 3 AUTO; AUTO's own mode DISPLAY, the tier picks) */
static void bpm_sync_post(uint8_t z)
{
    bpm_post(SC_BPM_CMD_AUTO, 0);
    bpm_post(SC_BPM_CMD_MODE, z == 2u ? SC_BPM_FOLLOW : SC_BPM_DISPLAY);
    if (z == 3u) bpm_post(SC_BPM_CMD_AUTO, 1);
}
/* REC (off the GLO pages): each press a TAP (the engine times it; 3 in a run set a tempo, at the next bar line),
 * let go after 0.5 s an ARM (the lock, once, at the next bar line), held 2 s the BPM SYNC's next (OFF, FOLLOW, AUTO;
 * saved). Said as it goes; the LED confirms each */
static void rec_tap(void)
{
    char n[8];
    const uint32_t now = plat_ms();
    bpm_post(SC_BPM_CMD_TAP, 0);
    ui.taps = ui.taps && now - ui.tap_last <= 2000u && ui.taps < 99u ? (uint8_t)(ui.taps + 1u) : 1u;
    ui.tap_last = ui.tap_t = ui.lit_t = now;
    if (ui.taps >= 3u) ui.bpm_wait = 1;
    int_text(ui.taps, n);
    app_say("TAP", n);
}
/* REC's LED: lit 150 ms on a TAP / ARM; else a beat flash (the clock's first sixth of each beat) while BT or routed
 * USB audio comes in (dark on silence, a dropout or the route off) */
static uint32_t rec_led(void)
{
    const uint8_t h = sc_bpm_st.hold;
    const int in = sc_engine_stream_audible(&sc_eng) && h != SC_BPM_HOLD_USB_OFF && h != SC_BPM_HOLD_NOSTREAM;
    return plat_ms() - ui.lit_t < 150u || (in && sc_eng.cauto.tick_in_beat < SC_PPQN / 6u) ? 1u << B_REC : 0u;
}
static void ble_toggle(void)
{
    set.ble_off = (uint8_t)!set.ble_off;
    set_dirty = 1;
    plat_ble_enable(!set.ble_off);
    app_say("BLUETOOTH", set.ble_off ? "OFF" : "ON");
}

/* REC: a Bluetooth MIDI device (FM1B_BLE_CENTRAL, lib/btdev): look for devices, then connect to the one ALGORITHM
 * picks, then let it go */
static void ble_device_say(void)
{
    char name[21];
    if (btdev_found(btdev_pick(), name, 0))
        app_say("DEVICE", name);
    else
        app_say("BLE", "SCANNING");
}
static void ble_device_button(void)
{
    int ev;
    if (!btdev_busy() && !ui.looking) {
        ui.looking = 1;
        app_say("BLE", "SCANNING");
        return;
    }
    ev = btdev_save();
    ui.looking = 0;
    app_say(ev == BTDEV_CONNECTING ? btdev_word(ev) : "BLE", ev == BTDEV_CONNECTING ? btdev_name() : btdev_word(ev));
}

#ifdef APP_BT_RECEIVER
/* PLAY on the main page, a source connected: PAUSE and PLAY in turn (AVRCP 0x46 / 0x44). The turn follows what was
 * last sent, not the AVDTP state at the tap: iOS keeps STREAMING for a while after a PAUSE, so a second tap read by
 * that state would send PAUSE again. bt_transport_sync (main loop) puts the turn back to the stream's state whenever
 * that state changes or the link comes up, so a pause or play from the phone itself is followed too. No STOP: iOS
 * treats PASS THROUGH STOP as the end of the session */
static uint8_t bt_playing, bt_was_streaming, bt_was_conn;
static void bt_transport_sync(void)
{
    int conn = plat_bt_receiver_connected(), st = plat_bt_receiver_streaming();
    if (conn != bt_was_conn || st != bt_was_streaming)
        bt_playing = (uint8_t)st;
    bt_was_conn = (uint8_t)conn, bt_was_streaming = (uint8_t)st;
}
static void bt_transport_tap(void)
{
    unsigned op = bt_playing ? PLAT_BT_PAUSE : PLAT_BT_PLAY;
    if (!plat_bt_receiver_transport(op)) {
        app_say("BT", "BUSY");
        return;
    }
    bt_playing = (uint8_t)!bt_playing;
    app_say("BT", op == PLAT_BT_PAUSE ? "PAUSE" : "PLAY");
}
/* Clash mode v2's turn handoff (engine/handoff.h): the engine's gated NEXT requests, one AVRCP NEXT (0x4B) per change
 * however many queued up (never a double skip). Main loop only; the PLAY / PAUSE turn above is not touched (a NEXT
 * keeps the source playing). No link, or no room in the AVRCP queue: dropped and counted, never retried late */
static uint32_t bt_next_seen, bt_next_sent, bt_next_drop;
static void bt_handoff_sync(void)
{
    uint32_t rq = sc_eng.handoff.req;
    if (rq == bt_next_seen)
        return;
    bt_next_seen = rq;
    if (plat_bt_receiver_connected() && plat_bt_receiver_transport(PLAT_BT_NEXT))
        bt_next_sent++;
    else
        bt_next_drop++;
}
/* v2 slice 3 (engine/scrub.h): the engine's gated BACK / REWIND requests. BACK is a tap like NEXT (dropped and counted
 * with no link or no room). REWIND is held: one press, a refresh each second, one release on its tick count, a cancel
 * (ABORT, START, MIDI Stop), the link or USB audio taking over, or the wall-clock cap. The release takes the CT's
 * latched path, never NEXT's drop-on-full queue. A stream that suspends while scrubbed does not end the hold (some
 * sources do). The duck window (hold + 1 beat; none after a cancel / link loss) is published to the render. Main loop only */
static sc_hold bt_hold;
static uint32_t bt_back_sent, bt_back_drop, bt_rew_drop;
static void bt_scrub_sync(void)
{
    sc_hold_in in = { plat_ms(), sc_eng.clock.tick, sc_eng.clock.bpm_x100,
                      (uint8_t)(plat_bt_receiver_connected() && !sc_eng.usb_live), (uint8_t)!ui.sel_pull };
    switch (sc_hold_step(&bt_hold, sc_eng.scrub.req, sc_eng.scrub.cancel, &in)) {
    case SC_ACT_BACK:
        if (in.bt && plat_bt_receiver_transport(PLAT_BT_BACK)) bt_back_sent++; else bt_back_drop++;
        break;
    case SC_ACT_PRESS:
        if (!in.bt || !plat_bt_receiver_hold(PLAT_BT_REWIND, 1)) { sc_hold_refused(&bt_hold); bt_rew_drop++; }
        break;
    case SC_ACT_REFRESH:                     /* refused (queue full): the next refresh, or the release, follows */
        (void)plat_bt_receiver_hold(PLAT_BT_REWIND, 1);
        break;
    case SC_ACT_RELEASE:
        (void)plat_bt_receiver_hold(PLAT_BT_REWIND, 0);
        break;
    }
    sc_eng.scrub.duck = (uint8_t)sc_hold_duck(&bt_hold);
}
#endif
static int intro_on(void);
static int intro_button(void);
/* The page switch (SEQ, HOME): PG_TOGGLE the SEQ key's (into the clash page: its venue picked, READY, the walk-up;
 * out: the mix back), PG_OPEN a page alone (in a round), PG_HOME HOME's tap. Through the smoke-out: done under its
 * cover (smk_turn), the venue picked unseen */
enum { PG_TOGGLE, PG_OPEN, PG_HOME, PG_ARP, PG_MAP };   /* PG_ARP: ARP's player select or its dub (PAGE_PICK, PAGE_DUB);
                                              * PG_MAP: the Redwoods map (PAGE_MAP) */
static uint32_t bg_lfsr = 0x2545F491u;
static void map_said(void);
static void final_off(void);
static void dv_off(void);
static void mega_cut(void);
static void page_apply(uint8_t to, uint8_t kind)
{
    const int idle = sc_eng.clash.state == SC_CLASH_IDLE || sc_eng.clash.state == SC_CLASH_DONE;
    ui.mega = 0, ui.baton = MEGA_NONE, sc_art_flip_rt = 0;   /* (FOREST SOUND left: its turns, PROF-SCI's mirror) */
    dv_off();                                /* (DUB VISION's too: its backdrop off; begun anew where it is) */
    if (kind == PG_MAP) {                    /* the Redwoods map (HOME's SEQ, between clashes): the whole screen its own */
        final_off();
        approach_end();
        ui.setup_due = 0, ui.lineup = 0;
        ui.npc_ko = 0;
        ui.stage_cam.ko = ui.stage_cam.want_ko = ui.stage_cam.fade = 0;
        ui.arp = ARP_OFF, ui.satta = 0;
        ui.map = 1, ui.camp = 0, ui.map_step = 0, ui.map_q = 256u, ui.map_from = ui.map_at, map_drawn = 0;
        ui.page = 1, ui.stage = 0, ui.stage_up = 0;
        ui.redraw = 1;
        map_said();
        return;
    }
    ui.map = 0;
    if (kind == PG_ARP) ui.camp = 0;         /* (a camp's CLASH: only till the page is left) */
    if (kind == PG_ARP) {                    /* ARP (between clashes): on the clash page, its stage ARP's own */
        final_off();
        approach_end();
        ui.setup_due = 0, ui.lineup = 0;
        ui.npc_ko = 0;
        ui.stage_cam.ko = ui.stage_cam.want_ko = ui.stage_cam.fade = 0;
        ui.arp = to == PAGE_DUB ? ARP_DUB : ARP_PICK;
        ui.satta = (uint8_t)(ui.arp == ARP_DUB);   /* (DUB VERSION: DUB SATTA's call-and-response, its notes scored) */
        if (ui.arp == ARP_DUB && ui.arp_cur == MEGA_CARD) {   /* FOREST SOUND: freeform, the crew's turns (mega_turn) */
            ui.mega = 1, ui.mega_t = plat_ms(), ui.satta = 0, ui.arp_npc = 0;
            mega_cut();                      /* (its pieces from the venues, under the smoke) */
            sc_art_flip_rt = (uint8_t)(1u << SC_ART_SPEAKER | 1u << SC_ART_PLAYER1);   /* (TUBBY-BOT and Player1, on the right:
                                              * facing in) */
        }
        if (ui.arp == ARP_DUB) sc_satta_init(&sat);   /* (a dub's ear from nothing: its key from its own music; off till then) */
        ui.page = 1, ui.stage = ui.arp == ARP_DUB, ui.stage_up = 0;
        if (ui.arp == ARP_DUB)               /* the NPC alone on its venue: its focal point first, as CLASH's opening */
            ui.stage_npc = ui.battler = ui.arp_npc, ui.walk_delay = (uint8_t)!ui.mega;
        else
            ui.arp_pos = (int16_t)(ui.arp_cur * 256), ui.arp_t = 0;
        ui.redraw = 1;
        arp_said();
        return;
    }
    if (ui.arp) ui.stage_up = 0;             /* (ARP left: the stage from its start, CLASH's or none) */
    ui.arp = ARP_OFF;
    ui.satta = 0;
    if (!to) ui.camp = 0;
    if (to && ui.camp) ui.bg_rand = (uint8_t)((ui.camp - 1u) % SC_CLASH_CREW);   /* (a camp's: its NPC's own venue) */
    else if (to && idle && bg_host) {        /* CLASH's venue between clashes: another one, at random */
        bg_lfsr ^= plat_ms(); bg_lfsr ^= bg_lfsr << 13; bg_lfsr ^= bg_lfsr >> 17; bg_lfsr ^= bg_lfsr << 5;
        ui.bg_rand = (uint8_t)((ui.bg_rand + 1u + (bg_lfsr >> 7) % (SC_CLASH_CREW - 1u)) % SC_CLASH_CREW);
    }
    if (to && kind == PG_TOGGLE) {           /* CLASH entered again: as at its first time (wide, the crew back, the walk-in) */
        sc_satta_init(&sat);                 /* (its ear from nothing: this venue's music; the guide and the grind too) */
        sat_guide = (sc_satta_guide){0, 0, 0}, ui.grind = 0;
        final_off();
        ui.npc_ko = 0;
        ui.stage_cam.ko = ui.stage_cam.want_ko = ui.stage_cam.fade = 0;
    }
    ui.page = ui.stage = to;
    ui.redraw = 1;
    if (kind == PG_HOME) { app_say("HOME", ""); return; }
    if (kind != PG_TOGGLE) return;
    app_say(to ? "CLASH" : "MAIN", "PAGE");
    if (to) callout_post(SC_CALL_READY, 1);  /* in: the mix ducked, READY PLAYER ONE, the air horn */
    if (to && approach_off) setup_open(plat_ms());   /* (the host tests': the setup at once) */
    else if (to) approach_begin(plat_ms());  /* ...the walk-up: the sound system heard from afar, then the match setup
                                              * over the stage once Player1 is in place */
    else approach_end();
}
#ifdef PLAT_HOST
static uint32_t smk_skew;                 /* (the host checks: the smoke-out's stamp this far ahead of the loop's now) */
#endif
static void smk_cmd(uint8_t arg)         /* the engine's half of the smoke-out (SC_CLASH_SMOKE) */
{
    sc_event e = sc_hud_event(SC_HUD_REPULL);
    e.d1 = SC_CLASH_SMOKE; e.d2 = arg;
    clash_send(e);
}
static void page_go(uint8_t to, uint8_t kind)   /* to the page, through the smoke-out (the host's scripts: at once) */
{
    if (!smk_host) { page_apply(to, kind); return; }
    smk.on = 1; smk.ph = SMK_PH_IN; smk.to = to; smk.kind = kind; smk.unduck = 0;
    smk.t0 = smk.ph_t = plat_ms(); smk.last = 0; smk.t = 0;
#ifdef PLAT_HOST
    smk.t0 += smk_skew, smk.ph_t += smk_skew;
#endif
    bg_lfsr ^= smk.t0 * 0x9E3779B9u; bg_lfsr ^= bg_lfsr << 13; bg_lfsr ^= bg_lfsr >> 17; bg_lfsr ^= bg_lfsr << 5;
    smk.seed = bg_lfsr;                      /* (a new smoke each time) */
    smk_tip_up = 0, smk_tip = (uint8_t)(bg_lfsr >> 9);   /* (a trick or a combo at random: smk_tip_paint) */
    smk_cmd(1);                              /* the music faded out, the bong hit */
    ui.redraw = 1;
}
static void smk_turn(uint32_t now)       /* main loop: the smoke's phase and frame, the page swapped under its cover */
{
    if (!smk.on) return;
    const uint32_t t = ms_since(now, smk.ph_t);   /* (real time from its own stamp: never ahead, never wrapped) */
    if (smk.ph == SMK_PH_IN) {
        smk.t = t * SMK_IN_MS / SMK_BONG_MS;   /* (the smoke's timeline, stretched to the bong's) */
        if (t >= SMK_BONG_MS) {              /* the bong over, the room full: the new page under the smoke (its venue now) */
            smk.ph = SMK_PH_OUT; smk.ph_t = now; smk.t = SMK_IN_MS + SMK_HOLD_MS;
            smk_cmd(2);                      /* ...the robot coughs twice (SC_CALL_COUGH; the page's own callout after it) */
            if (pb_owe) (void)pb_commit(0);  /* (the quiet moment: the music out, the bong over, the
                                              * room full: what is owed written, its stall unheard and unseen) */
            page_apply(smk.to, smk.kind);
        }
    } else {
        smk.t = SMK_IN_MS + SMK_HOLD_MS + t;
        if (t >= SMK_OUT_MS) { smk.on = 0; smk.paint = 1; smk.unduck = 1; return; }   /* (the last: clean, then the music) */
    }
    if (ms_since(now, smk.last) >= SMK_FRAME_MS || !smk.last) { smk.last = now ? now : 1u; smk.paint = 1; }
}
static uint32_t p1_muted, p1_counter_pts;   /* (the host checks: keys muted by the NPC's gate; side B's counter-points) */
static void input(void)
{
    uint32_t keys, btn = plat_buttons(), k;
    int32_t e;
    const int locked = sc_ok && sc_eng.clash.state != SC_CLASH_CONT   /* (CONTINUE?: SEL its no, never held back) */
                       && (ui.npc_fx || npc_on()) && (!ui.arp || ui.mega);   /* side B's volley (FOREST SOUND: an NPC's
                                              * turn): the NPC's knobs; the player's wait
                                              * (ARP's NPC: the player's too) */
    if (locked && ui.pb)                     /* side B's NPC set up: the bank shut (its knobs are the NPC's) */
        pb_close();
    if (locked)                              /* the top row's tricks (GLO kept) read as up; the bottom row and keys play */
        btn &= ~(uint32_t)(1u << B_FX | 1u << B_SEL | 1u << B_ENV | 1u << B_LFO | 1u << B_EDIT);
    touch_poll();                            /* the sensed keys' presses, velocities and pressure */
    keys = touch_keys();
    {
        const int gate = p1_gated(plat_ms());
        for (k = 0; k < NKEYS; k++) {        /* side B, the NPC's melodica: Player1's keys silent (held ones let go now,
                                              * cleanly; new ones muted), each till it is let go */
            const uint32_t bit = 1u << k;
            const int32_t note = 53 + (int32_t)k + 12 * set.octave;
            if (!(keys & bit)) { if (ui.key_mute & bit) ui.key_mute &= ~bit, ui.keys &= ~bit; continue; }
            if (!gate || (ui.key_mute & bit)) continue;
            if (ui.keys & bit) {
                note_off(note);
                satta_key(note, 0);
                plat_midi_send(0x08u | 0x80u << 8 | (uint32_t)note << 16, TO_USB | TO_BLE);
            }
            ui.key_mute |= bit, ui.keys |= bit, ui.prs[k] = 0;
            p1_muted++;
        }
    }
    for (k = 0; k < NKEYS; k++) {            /* key 0 is F3 (MIDI 53) */
        uint32_t bit = 1u << k, v;
        int32_t note = 53 + (int32_t)k + 12 * set.octave;
        if (ui.key_mute & bit) continue;     /* (muted: the NPC's) */
        if ((keys & bit) && !(ui.keys & bit)) {
            v = vel_curve(touch_vel(k));
            ui.vel[k] = (uint8_t)v;
            ui.prs[k] = 0;
            ui.last_key = (int32_t)k;
            note_on(note, v);
            satta_key(note, 1);
            plat_midi_send(0x09u | 0x90u << 8 | (uint32_t)note << 16 | v << 24, TO_USB | TO_BLE);   /* BLE: if built with it */
        } else if (!(keys & bit) && (ui.keys & bit)) {
            ui.prs[k] = 0;
            note_off(note);
            satta_key(note, 0);
            plat_midi_send(0x08u | 0x80u << 8 | (uint32_t)note << 16, TO_USB | TO_BLE);
        } else if ((keys & bit) && touch_pressure(k) != ui.prs[k]) {   /* pressure: poly aftertouch, the melodica's breath */
            ui.prs[k] = touch_pressure(k);
            ui.redraw = 1;
            key_post(SC_EV_POLY_AT, note, ui.prs[k]);
            plat_midi_send(0x0Au | 0xA0u << 8 | (uint32_t)note << 16 | (uint32_t)ui.prs[k] << 24, TO_USB | TO_BLE);
        }
    }
    for (k = 0; k < NB; k++) {               /* a button pressed: its name, and what it does here */
        uint32_t bit = 1u << k;
        if (!(btn & bit) || (ui.btn & bit))
            continue;
        if (intro_on() && intro_button())   /* the opening scene: any button its own (on to the title, READY, HOME) */
            continue;
        if (note.up && note_button(k))      /* a popup up: PLAY or HOME closes it (the rest wait) */
            continue;
        if (sc_ok && sc_eng.clash.state == SC_CLASH_CONT && (k == B_PLAY || k == B_SEL)) {   /* CONTINUE?: PLAY yes, SEL no */
            cont_answer(k == B_PLAY);
            continue;
        }
        ui.touch_t = plat_ms() | 1u;         /* HOME: Player1 pushes a button */
        if (ui.setup_up && !ui.map && setup_button(k, plat_ms()))   /* the match setup up: PLAY, SEL, OCT- / OCT+ its own */
            continue;
        if (k == B_SAVE) {                   /* any screen: a second's hold saves; a tap (at release) the preset bank */
            ui.save_t = plat_ms() | 1u;
            continue;
        }
        if (ui.tips && tips_button(k))       /* the boot hints up: OCT- / OCT+ their own; another button its own (they stay) */
            continue;
        if (ui.pb && pb_button(k))           /* the bank up: its own buttons; another closes it, then does its own */
            continue;
        if (ui.arp == ARP_PICK && (k == B_PLAY || k == B_OCTDN || k == B_OCTUP)) {   /* ARP's select: OCT- / OCT+ turn,
                                              * PLAY picks (DUB VERSION); SEL its own (PULL-UP / DUBPLATE SLAM, as HOME's) */
            if (smk.on) continue;
            if (k == B_PLAY) arp_choose(); else arp_step(k == B_OCTUP ? 1 : -1);
            continue;
        }
        if (ui.map && (k == B_PLAY || k == B_OCTDN || k == B_OCTUP)) {   /* the map: OCT- / OCT+ along the trail, PLAY
                                              * the node's (a camp: its CLASH; HOME: HOME); SEL its own (PULL-UP / SLAM) */
            if (smk.on) continue;
            if (k == B_PLAY) map_choose(); else map_move(k == B_OCTDN ? -1 : 1);
            continue;
        }
        if (k == B_ARP && (sc_eng.clash.state == SC_CLASH_IDLE || sc_eng.clash.state == SC_CLASH_DONE)) {
            if (smk.on) continue;            /* ARP out of a match (HOME or CLASH): its select (an NPC beaten first); there,
                                              * back HOME (in a match, the clash page's ARP: NXT) */
            if (!arp_any()) {
                app_say("BEAT A SOUND SYSTEM IN", "CLASH MODE TO UNLOCK");
                ui.msg_until = plat_ms() + 3000u;
                continue;
            }
            ui.home_t = 0;
            if (ui.arp == ARP_PICK) page_go(PAGE_HOME, PG_HOME); else page_go(PAGE_PICK, PG_ARP);
            continue;
        }
        if (k == B_SEQ) {                    /* any screen: the Redwoods map (through the smoke-out); a match on: kept, the
                                              * header says how to leave it (HOME held: ABORT) */
            if (smk.on) continue;            /* (a page on its way already) */
            if (sc_eng.clash.state != SC_CLASH_IDLE && sc_eng.clash.state != SC_CLASH_DONE) {   /* in a round: the page */
                if (!ui.page) page_go(1u, PG_OPEN);   /* stays (no READY: the match is on) */
                app_say("MATCH ON", "HOLD HOME TO ABORT");
                continue;
            }
            ui.home_t = 0;                   /* (the knobs keep their bank) */
            if (ui.map) continue;            /* (on it already) */
            if (map_host) { page_go(PAGE_MAP, PG_MAP); continue; }   /* HOME, VERSION's select or dub, CLASH: the map */
            page_go(ui.arp ? (uint8_t)PAGE_CLASH : (uint8_t)!ui.page, PG_TOGGLE);   /* (the host's map off: as it was) */
            continue;
        }
        if (k == B_EDIT) {                   /* either page: K1..K4 and the encoders to the MIXER's levels, or back */
            ui.mix = ui.mix == 1u ? 2u : 1u;    /* LEVELS, SENDS, round (FX, ENV, HOME or SEQ take the knobs away) */
            ui.fx = ui.kill = ui.glo = ui.sir = 0;
            app_say("MIXER", ui.mix == 1u ? "LEVELS" : "SENDS");
            ui.redraw = 1;
            continue;
        }
        if (k == B_FX) {                     /* either page: the next FX bank, round (ENV, EDIT or HOME take the knobs away) */
            ui.fx = (uint8_t)(ui.fx % FX_PAGES + 1u);
            ui.kill = ui.mix = ui.glo = ui.sir = 0;                /* one bank on the knobs at a time; no screen changes */
            fx_say();
            ui.redraw = 1;
            continue;
        }
        if (k == B_ENV) {                    /* either page: K1..K4 to the band kills, or back */
            ui.kill = ui.kill == 1u ? 2u : 1u;  /* MUTES, EQ LEVELS, round (FX, EDIT, HOME or SEQ take the knobs away) */
            ui.fx = ui.mix = ui.glo = ui.sir = 0;
            app_say(ui.kill == 2u ? "EQ" : "PREAMP", ui.kill == 2u ? "LEVELS" : "MUTES");
            ui.redraw = 1;
            continue;
        }
        if (k == B_HOME) {                   /* any screen: acted on at release (a tap) or a second's hold */
            ui.home_t = plat_ms();
            continue;
        }
        if (k == B_LFO) {                    /* either page: the dub siren's trigger (a tap momentary, held SIREN_LATCH_MS
                                              * latched on, the next press off); its panel on the knobs (the SIREN bank) */
            ui.sir = 1;
            ui.fx = ui.kill = ui.mix = ui.glo = 0;
            ui.redraw = 1;
            if (ui.siren == 2u) {
                ui.siren = 0;
                fx_cc(SC_CC_DSIREN, 0);
                app_say("SIREN", "OFF");
                continue;
            }
            ui.siren = 1, ui.siren_t = plat_ms();
            fx_cc(SC_CC_DSIREN, 127);
            if (ui.sr_man & 1u) fx_cc(SC_CC_SIREN_DOWN, 127);   /* (a switch still held: the last release let it go) */
            if (ui.sr_man & 2u) fx_cc(SC_CC_SIREN_UP, 127);
            app_say("SIREN", "ON");
            continue;
        }
        if (k == B_SEL) {                    /* either page: a press, acted on when held (or on release) */
            ui.sel_t = plat_ms();
            continue;
        }
        if (ui.sir && (k == B_OCTDN || k == B_OCTUP)) {   /* SIREN: the MANUAL MODULATION switches, held (LFO RATE MANUAL;
                                                 * A and D both, B and C OCT+ alone) */
            const uint8_t b = k == B_OCTUP ? 2u : 1u;
            ui.sr_man |= b;
            fx_cc(b == 2u ? SC_CC_SIREN_UP : SC_CC_SIREN_DOWN, 127);
            app_say("MANUAL MOD", ui.sr_rate != SC_SIREN_MANUAL ? "RATE NOT MANUAL"
                    : b == 2u ? "UP" : sc_siren_both_switches(ui.sr_mode) ? "DOWN" : "OCT+ ONLY");
            continue;
        }
        if (ui.fx == FX_REVERB && (k == B_OCTDN || k == B_OCTUP)) {   /* the REVERB subpage (either page): THROW, KILL TAIL */
            if (k == B_OCTDN) {
                ui.rv_throw = 1;
                fx_cc(SC_CC_REVERB_THROW, 127);
                app_say("THROW", "ON");
            } else {
                fx_cc(SC_CC_REVERB_KILL, 127);
                app_say("KILL", "TAIL");
            }
            ui.redraw = 1;
            continue;
        }
        if (ui.kill && k == B_OCTDN) {        /* PREAMP (either page): OCT- the vocal cancel, on or off */
            ui.vc ^= 1u;
            fx_cc(SC_CC_VCANCEL, ui.vc ? 127 : 0);
            app_say("VOCAL CANCEL", ui.vc ? "ON" : "OFF");
            ui.redraw = 1;
            continue;
        }
        if (ui.fx == FX_ECHO && (k == B_OCTDN || k == B_OCTUP)) {   /* the ECHO subpage (either page): PUSH, HOLD */
            if (k == B_OCTDN) {
                ui.se_push = 1;
                fx_cc(SC_CC_ECHO_PUSH, 127);
                app_say("PUSH", "ON");
            } else {
                const int on = !sc_eng.echo.held;
                fx_cc(SC_CC_ECHO_HOLD, on ? 127 : 0);
                app_say("HOLD", on ? "ON" : "OFF");
            }
            ui.redraw = 1;
            continue;
        }
        if (ui.page && !ui.arp && !ui.map) {
            uint8_t a;
            for (a = 0; a < SC_HUD_ACTIONS && HUD_BTN[a] != k; a++)
                ;
            if (a == SC_HUD_START && (sc_eng.clash.state == SC_CLASH_IDLE || sc_eng.clash.state == SC_CLASH_DONE)) {
                ui.setup_due = 0;
                setup_open(plat_ms());       /* a new clash: its setup first (PLAY there starts it) */
                continue;
            }
            if (a < SC_HUD_ACTIONS) {
                clash_post(a);
                continue;
            }
        }
        if (k == B_GLO) {                    /* either page, no screen of its own: the settings' bank on the knobs, its
                                              * subpages round (no closed step: FX, ENV or EDIT take the knobs away) */
            ui.glo = (uint8_t)(ui.glo % GLO_PAGES + 1u);
            ui.fx = ui.kill = ui.mix = ui.sir = 0;
            ui.redraw = 1;
            glo_say();
        } else if ((k == B_OCTDN || k == B_OCTUP) && ui.glo == GLO_SYN)   /* the octave: GLO SYNTH's alone */
            octave_step(k == B_OCTUP ? 1 : -1);
        else if (k == B_REC && ui.glo && FM1B_BLE)
            ui.rec_t = plat_ms();                /* a GLO page: Bluetooth's (a press a device; a 1 s hold on / off) */
        else if (k == B_REC)
            rec_tap();                           /* else (either page): a TAP, and a 0.5 s hold ARMs */
#ifdef APP_BT_RECEIVER
        else if (k == B_PLAY && plat_bt_receiver_connected())
            bt_transport_tap();                  /* the main page: the source's PLAY / PAUSE (AVRCP) */
#endif
        else {
            app_say("BUTTON", BTN_NAME[k]);
        }
    }
    if (ui.save_t) {                         /* SAVE: held a second, the knobs into the active slot (no tap at release) */
        if (btn >> B_SAVE & 1u) {
            if ((int32_t)(plat_ms() - ui.save_t) >= 1000) {   /* (signed: save_t, now | 1, may be 1 ms ahead) */
                ui.save_t = 0;
                save_hold(locked);
            }
        } else {
            ui.save_t = 0;
            save_tap(locked);
        }
    }
    if (ui.tap_t) {                          /* REC: let go under 0.5 s a tap; 0.5-2 s an ARM; held 2 s the next mode */
        const uint32_t held = plat_ms() - ui.tap_t;
        if (!(btn >> B_REC & 1u)) {
            if (held >= 500u) {
                bpm_post(SC_BPM_CMD_ARM, 0);
                ui.lit_t = plat_ms(); ui.bpm_wait = 1; ui.taps = 0;
                app_say("BPM ARM", sc_bpm_st.state == SC_BPM_LOCKED ? "AT THE BAR" : "WAITS FOR A LOCK");
            }
            ui.tap_t = 0;
        } else if (held >= 2000u) {
            const uint8_t m = sc_eng.cauto.on ? 3u : sc_bpm_st.mode == SC_BPM_FOLLOW ? 2u : 0u;
            const uint8_t z = m == 0u ? 2u : m == 2u ? 3u : 0u;   /* OFF -> FOLLOW -> AUTO -> OFF */
            set.sync3 = z ^ 3u; set_dirty = 1;
            bpm_sync_post(z);
            ui.lit_t = plat_ms(); ui.taps = 0; ui.tap_t = 0;   /* (said by the readout: BPM SYNC ...) */
        }
    }
    if (FM1B_BLE && ui.rec_t) {             /* REC: held a second, Bluetooth on / off; a press, a device */
        if (btn >> B_REC & 1u) {
            if (plat_ms() - ui.rec_t >= 1000u) {
                ui.rec_t = 0;
                ble_toggle();
            }
        } else {
            ui.rec_t = 0;
            if (FM1B_BLE_CENTRAL && !set.ble_off)
                ble_device_button();
            else
                app_say("BUTTON", "REC");
        }
    }
    if (ui.se_push && !(btn >> B_OCTDN & 1u)) {   /* OCT- let go: PUSH released */
        ui.se_push = 0;
        fx_cc(SC_CC_ECHO_PUSH, 0);
        app_say("PUSH", "OFF");
    }
    if (ui.rv_throw && !(btn >> B_OCTDN & 1u)) {   /* OCT- let go: THROW released */
        ui.rv_throw = 0;
        fx_cc(SC_CC_REVERB_THROW, 0);
        app_say("THROW", "OFF");
    }
    if (ui.siren == 1u && !(btn >> B_LFO & 1u)) {   /* LFO let go: a tap's siren released (its own tail, CC 18 < 64);
                                                     * held SIREN_LATCH_MS, it stays on */
        if (plat_ms() - ui.siren_t >= SIREN_LATCH_MS) {
            ui.siren = 2;
            app_say("SIREN", "LATCHED");
        } else {
            ui.siren = 0;
            fx_cc(SC_CC_DSIREN, 0);
        }
    }
    if ((ui.sr_man & 1u) && !(btn >> B_OCTDN & 1u)) { ui.sr_man &= (uint8_t)~1u; fx_cc(SC_CC_SIREN_DOWN, 0); }   /* a manual switch let go */
    if ((ui.sr_man & 2u) && !(btn >> B_OCTUP & 1u)) { ui.sr_man &= (uint8_t)~2u; fx_cc(SC_CC_SIREN_UP, 0); }
    if (ui.sel_pull && !(btn >> B_SEL & 1u)) ui.sel_pull = 0;   /* PULL-UP's SEL let go: the rewind ends (bt_scrub_sync) */
    if (ui.sel_pull == 1u && plat_ms() - ui.sel_pull_t >= SC_GEST_SATAN_MS) {   /* scrubbed back 5 s: SATAN'S SCRUB */
        ui.sel_pull = 2;
        if (gest_on()) {
            sc_gest_bar(&sc_gest_st, sc_eng.cauto.beat, sc_eng.clock.bpm_x100);
            (void)sc_gest_satan(&sc_gest_st, plat_ms(), sc_eng.cauto.tick_in_beat);
        }
        app_say("TRICK", "SATAN'S SCRUB");
    }
    if (ui.sel_t) {                          /* SEL: held 0.5 s, the trick fires; a tap, the next one */
        if (btn >> B_SEL & 1u) {
            if (plat_ms() - ui.sel_t >= 500u) {
                ui.sel_t = 0;
                trick_fire();
            }
        } else {
            ui.sel_t = 0;
            ui.trick = (uint8_t)((ui.trick + 1u) % DECK_TRICKS);
            app_say("TRICK", TRICK_NAME[ui.trick]);
            ui.redraw = 1;
        }
    }
    if (ui.home_t) {                         /* HOME: in a round, a second's hold ABORTs (a tap does nothing); out of
                                                one, a tap goes to the Home Screen from any screen */
        const int round = sc_eng.clash.state != SC_CLASH_IDLE && sc_eng.clash.state != SC_CLASH_DONE;
        if (btn >> B_HOME & 1u) {
            if (round && plat_ms() - ui.home_t >= 1000u) {
                ui.home_t = 0;
                clash_post(SC_HUD_ABORT);
                page_go(0, PG_OPEN);         /* the clash left: back to the main page (through the smoke-out) */
            }
        } else {
            ui.home_t = 0;
            if (!round && ui.page && !smk.on)   /* (the knobs keep their bank: HOME and CLASH map none of their own) */
                page_go(0, PG_HOME);
        }
    }
    for (k = 0; k < NE; k++) {               /* an encoder turned: its count */
        char t[12];
        if ((e = plat_enc((int)k)) == 0)
            continue;
        if (locked) {                        /* (the turn spent: nothing waits for side A) */
            knob_locked++;
            app_say("SIDE B", "KNOBS LOCKED");
            continue;
        }
        ui.touch_t = plat_ms() | 1u;         /* HOME: Player1 pushes a button */
        ui.turns[k] += e;
        ui.turned_at[k] = plat_ms();
        ui.redraw = 1;
        if (ui.pb && pb_turn(k, e))          /* the bank up: SELECT / PRESET / ALGO its cursor (NAME: K1, K2 too) */
            continue;
        if (ui.arp == ARP_PICK && k == EN_SELECT) {   /* ARP's select: SELECT turns the carousel */
            if (!smk.on) arp_step(e);
            continue;
        }
        if (ui.sir && k >= EN_K1 && k <= EN_K4) {   /* SIREN: K1 TUNE, K2 MODE, K3 LFO RATE, K4 VOLUME */
            siren_turn(k - EN_K1, e);
        } else if (ui.sir && !ui.glo && k == EN_SELECT) {   /* ...SELECT its LFO's TEMPO SYNC */
            siren_turn(4u, e);
        } else if (ui.sir && !ui.glo && (k == EN_ALGO || k == EN_PRESET)) {   /* ...ALGO FINE, PRESET the siren presets */
            siren_turn(k == EN_ALGO ? 5u : 6u, e);
        } else if (ui.kill && k >= EN_K1 && k < EN_K1 + SC_ISO_BANDS) {   /* the PREAMP page (either page) */
            if (ui.kill == 2u) eq_turn(k - EN_K1, e);
            else kill_turn(k - EN_K1, e);
        } else if (ui.kill && !ui.glo && (k == EN_PRESET || k == EN_ALGO)) {   /* ...PRESET, ALGO its HPFs */
            hpf_turn(k == EN_ALGO, e);
        } else if (ui.kill && !ui.glo && k == EN_SELECT) {   /* ...SELECT SPACE (either ENV page, as the HPFs) */
            val_turn(&ui.space, SC_CC_SPACE, "SPACE", e);
        } else if (ui.mix && !ui.glo && (k == EN_SELECT || (k >= EN_K1 && k <= EN_K4) || (ui.mix == 2u && (k == EN_PRESET || k == EN_ALGO)))) {   /* the MIXER page */
            mix_turn(k, e);
        } else if (ui.fx == FX_PHASER && !ui.glo && (k == EN_SELECT || k == EN_PRESET || k == EN_ALGO)) {
            sweep_enc(k, e);
        } else if (ui.fx && k >= EN_K1 && k < EN_K1 + 4u) {   /* an FX subpage open (either page): its controls */
            fx_turn(k - EN_K1, e);
        } else if (ui.fx == FX_ECHO && !ui.glo && (k == EN_SELECT || k == EN_PRESET || k == EN_ALGO)) {
            echo_enc(k, e);
        } else if (ui.fx == FX_VOICE && !ui.glo && k == EN_SELECT) {   /* ECHO VOICE: SELECT the tape's TILT */
            char t2[8];
            ui.se_tilt = (uint8_t)sc_art_clamp((int32_t)ui.se_tilt + e * 4, 0, 127);
            fx_cc(SC_CC_ECHO_BASS, (uint8_t)(127u - ui.se_tilt));
            fx_cc(SC_CC_ECHO_TREBLE, ui.se_tilt);
            int_text((int32_t)ui.se_tilt - 64, t2);
            app_say("EQ TILT", t2);
            ui.redraw = 1;
        } else if (ui.fx == FX_VOICE && !ui.glo && (k == EN_PRESET || k == EN_ALGO)) {   /* ...PRESET the drive, ALGO the spring */
            if (k == EN_ALGO) {
                val_turn(&ui.se_sp, SC_CC_ECHO_SPRING, "ECHO SPRING", e);
            } else {
                char t2[12];
                ui.se_in = (uint8_t)sc_art_clamp((int32_t)ui.se_in + e * 4, 0, 127);
                fx_cc(SC_CC_ECHO_INPUT, ui.se_in);
                dec_text(t2, (int32_t)ui.se_in * 240 / 127 - 120);   /* -12 .. +12 dB (echo.c: 2^(4u - 2)) */
                text_cat(t2, "DB");
                app_say("ECHO DRIVE", t2);
                ui.redraw = 1;
            }
        } else if (ui.fx == FX_REVERB && !ui.glo && k == EN_SELECT) {
            rv_type_turn(e);
        } else if (ui.fx == FX_REVERB && !ui.glo && (k == EN_PRESET || k == EN_ALGO)) {   /* REVERB: its band-pass */
            bp_turn(1, k == EN_ALGO, e);
        } else if (k == EN_PRESET && ui.glo == GLO_SYN) {   /* GLO SYNTH: PRESET the melodica presets */
            mel_pre_turn(e);
        } else if (k == EN_ALGO && ui.glo == GLO_SYN) {   /* GLO SYNTH: ALGO the key guide, on (right) / off (left): ARP's
                                              * dub's and the CLASH page's each its own (the dub's on, CLASH's off at boot) */
            uint8_t *g = ui.map ? &ui.guide_dub : !ui.page && ui.arp == ARP_OFF ? &ui.guide_home
                       : ui.page && ui.arp == ARP_OFF ? &ui.guide_clash : &ui.guide_dub;   /* (HOME's its own, on at boot) */
            *g = (uint8_t)(e > 0);
            app_say("KEY GUIDE", *g ? "ON" : "OFF");
        } else if (k == EN_SELECT && ui.glo == GLO_SYN) {   /* GLO SYNTH: SELECT the melodica's LEVEL */
            mel_knob(SC_MELO_LEVEL, e);
        } else if (k == EN_SELECT && ui.glo) {
            glo_turn(e);
        } else if (ui.glo == GLO_SYN && k == EN_K4) {   /* ...K4 the keys' VELOCITY (kept with the settings) */
            set.vel1 = (uint8_t)((uint32_t)sc_art_clamp((int32_t)vcurve() + (e > 0 ? 1 : -1), 0, NVC - 1) ^ VC_NORMAL);
            set_dirty = 1;
            app_say("VELOCITY", VC_NAME[vcurve()]);
        } else if (ui.glo == GLO_SYN && k >= EN_K1 && k <= EN_K3) {   /* ...K1..K3 FILTER FREQ, Q, BREATH */
            mel_knob(k - EN_K1, e);
        } else if (ui.glo == GLO_SPK && k >= EN_K1 && k <= EN_K4) {   /* GLO SPEAKER: BASS+'s knobs */
            spk_knob(k - EN_K1, e);
        } else if (ui.glo && k >= EN_K1 && k <= EN_K4) {   /* GLO MIDI: the channels; GLOBAL: K1 BOOT TIPS */
            glo_knob(k - EN_K1, e);
        } else if (k == EN_ALGO && FM1B_BLE_CENTRAL && ui.looking) {
            btdev_choose(btdev_pick() + e);
            ble_device_say();
        } else {
            int_text(ui.turns[k], t);
            app_say(ENC_NAME[k], t);
        }
    }
    if (keys != ui.keys || btn != ui.btn)
        ui.redraw = 1;
    if (keys != ui.keys)                     /* HOME: Player1 plays the melodica while they play */
        ui.keys_t = plat_ms() | 1u;
    if (keys & ~ui.keys)                     /* ...a key down: a note-on, the head's bob */
        sc_bob_note(&ui.home_bob, plat_ms());
    ui.keys = keys;
    ui.btn = btn;
    plat_glow(1);                            /* the unlit buttons glow, readable in the dark */
    led_lit = btn | rec_led() | ((!ui.npc_fx || ui.arp) && (set_dirty || fx_unsaved()) ? 1u << B_SAVE : 0u) | 1u << scene_btn()
              | 1u << B_PLAY;                /* PLAY its own: lit, green while the music plays, red stopped / paused */
    led_play_red = (uint8_t)!music_on();
    plat_play_red(led_play_red);
    led_mid = btn_mapped() & ~led_lit;       /* the rest that do something here: the mid level (REC its own: the tempo) */
    plat_leds(led_lit, keys);
    plat_lights_mid(led_mid, guide_keys & ~keys);   /* ...and the key guide: the held key's keys (a held one lit) */
}

void app_input_only(void) { input(); }

static void cell(int32_t x, int32_t y, int32_t w, const char *s, int on)   /* a labelled box, lit when on */
{
    cv_rect(x, y, w, 18, on ? C_HI : C_LINE);
    cv_text(x + (w - text_w(&FONT_XS, s)) / 2, y + 2, &FONT_XS, s, on ? C_BLACK : C_GRAY);
}

static void key_cell(int32_t x, int32_t y, int32_t w, int32_t h, uint32_t k, uint16_t off)
{
    int32_t v, p;
    cv_rect(x, y, w, h, off);
    if (!(ui.keys >> k & 1u))
        return;
    v = (ui.vel[k] * h + 126) / 127;
    p = (ui.prs[k] * h + 126) / 127;
    cv_rect(x, y + h - v, w, v, C_HI);
    if (p)
        cv_rect(x + 2, y + h - p, w - 4, p, C_WHITE);
}

/* Stage B3: the output meter strip under the header (y 26..31) and the CLIP readout (ui/meter.h, docs/METERS.md).
 * Fixed colours, not the palette's: GREEN, AMBER, RED, HOLD (the echo frozen). */
#define RASTA_RED RGB(214, 24, 40)          /* reggae's red, gold and green */
#define RASTA_GOLD RGB(252, 206, 22)
#define RASTA_GREEN RGB(0, 158, 60)
static int32_t pox, poy;                 /* where a part's (0, 0) is in the canvas */
static void pb_num(uint32_t s, char *t);
static uint32_t pb_cursor(void);
static uint32_t pb_active_slot(void);
static const char *const PB_MODE[5] = {"", "PRESETS", "NAME", "COPY TO", "SURE?"};   /* the bank's modes (ui.pb) */
#define HDR_SCENE_H 40u                  /* the header over a scene (its meter the last 6 rows) */
static uint8_t hdr_owed;                 /* the scene's rows under the header drawn anew: the header owed */
static int hdr_scene(void) { return ui.pb || (ui.page && ui.stage) || (!ui.page && ui.home_up) || ui.arp == ARP_PICK || ui.map; }   /* (SAVE: over the stage's backdrop) */
static uint32_t hdr_h(void) { return hdr_scene() ? HDR_SCENE_H : (uint32_t)SC_ART_MTR1; }
/* the scene's rows y0..y1 under the header, dimmed. HOME: its scene's (SC_ART_TOP..). The stage: its backdrop still
 * (the camera's moves not under it), the art's meter rows skipped: screen rows SC_ART_MTR0.. the world's SC_ART_MTR1.. */
/* the see-through under a bar (the header, its meter, the tutorial footer, the stage's HUD, the wipe's sky): the scene
 * dimmed (sc_art_dim), one palette for HOME or CLASH, each scene's level (/ 256) set so the two read the same (the
 * stage's backdrop is darker: lit more) */
static uint8_t home_bars_dark;             /* HOME's bars toward black (0..16): its DUB VISION's (home_dv_look) */
#define DIM_HOME  64u                    /* 25 % */
#define DIM_CLASH 141u                   /* 55 % */
static const uint16_t *scene_dim_pal(void)
{
    static uint16_t pal[16];
    static uint32_t made;                    /* the level it holds (0: none yet) */
    const uint32_t k = ui.page || ui.pb ? DIM_CLASH * (16u - (ui.page ? ui.bars_dark : 0u)) / 16u : DIM_HOME * (16u - home_bars_dark) / 16u;   /* (HOME's DUB VISION too) */   /* (a zoom: to black) */
    if (made != k) { sc_art_dim(pal, SC_ART_PAL, k); made = k; }
    return pal;
}
/* the bars (the header, the stage's HUD, HOME's tutorial footer) hidden while the smoke is up: their rows only the scene,
 * undimmed, no lettering (the text redrawn each smoke frame stuttered it); drawn by the smoke's own frames alone, back
 * whole with its last, clean one (smk_paint) */
static int bars_hidden(void) { return smk.on; }
static uint8_t smk_painting;             /* (smk_paint drawing its frame: the bars' rows owed it) */
static uint32_t smk_bar_text;            /* (the host checks: a bar's lettering drawn while the smoke is up) */
static uint8_t draw_in;                  /* (draw() or header() drawing: their strip with them, not alone) */
static uint32_t smk_lone_mtr;            /* (...the VU strip drawn alone, between its frames, while it is up) */
static const uint16_t *bar_pal(void) { return bars_hidden() ? SC_ART_PAL : scene_dim_pal(); }
#define HDR_STAGE_OY (SC_ART_TOP + SC_ART_MTR1 - SC_ART_MTR0)
static void home_bar_draw_to(uint16_t *dst, sc_art_rect r, const uint16_t *pal)   /* HOME's scene under a bar (the header,
                                              * the footer, the tutorial's): its DUB VISION left out, the bars dark as FOREST
                                              * SOUND's (the picture undimmed in them, stale till the bar was drawn again:
                                              * the footer's odd see-through look) */
{
    void (*post)(uint16_t *, sc_art_rect) = sc_home_bg_post;
    const uint8_t skip = sc_home_bg_skip;
    sc_home_bg_post = 0, sc_home_bg_skip = 0;
    sc_home_draw_d(&home_mem, dst, r, ui.home_pos, pal, ui.home_dx);
    sc_home_bg_post = post, sc_home_bg_skip = skip;
}
static void home_bar_draw(sc_art_rect r) { home_bar_draw_to(cv_px, r, scene_dim_pal()); }
static void hdr_under(uint16_t *dst, int32_t y0, int32_t y1)
{
    const sc_art_rect r = {0, y0, 240, y1};
    if (ui.arp == ARP_PICK && !ui.pb) return;   /* (ARP's select: black under its header) */
    if (ui.map && !ui.pb) return;            /* (the map: black under its header, the venue's buffer the map's) */
    if (!ui.page && !ui.pb) home_bar_draw_to(dst, r, bar_pal());
    else sc_art_bg_v(dst, r, bar_pal(), 0, HDR_STAGE_OY, 0);
}
/* strips: the rows a bar takes from a scene, the header's at the top (hdr_h) and the tutorial footer's at the bottom
 * (HOME, as far as it has slid up). Each draws the scene dimmed under itself (scene_dim_pal); a scene band trimmed to
 * the rows between them (scene_clip) owes a strip it met its redraw (HOME's: the stage's backdrop under the header is
 * still) */
static int32_t strip_top(void) { return (int32_t)hdr_h(); }
static int32_t strip_bot(void) { return !ui.page && ui.tips_vis && !bars_hidden() ? 240 - (int32_t)ui.tips_vis : 240; }
static int tips_big(void);
static int scene_clip(sc_art_rect *r)    /* r to the scene's own rows; 0: none left */
{
    const int32_t t = strip_top(), b = strip_bot();
    if (r->y0 < t) { if (!ui.page) hdr_owed = 1; r->y0 = t; }
    if (r->y1 > b) { if (!tips_big()) ui.tips_dirty = 1; r->y1 = b; }   /* (grown: the scene under it still, not owed) */
    return r->y0 < r->y1;
}
static void meter_strip(uint32_t now)
{
    smk_lone_mtr += smk.on && !smk_painting && !draw_in;
    const uint32_t hh = hdr_h();
    cv_begin(240, 6, C_BLACK);
    if (hh > SC_ART_TOP)                 /* over a scene: its rows, dimmed under the meter as under the header */
        hdr_under(cv_px, (int32_t)hh - 6, (int32_t)hh);
    else if (!ui.page && ui.home_up)     /* HOME: its backdrop's rows (the stage's art has none: black there) */
        sc_home_sky(&home_mem, cv_px, (sc_art_rect){0, SC_ART_MTR0, 240, SC_ART_MTR1}, scene_dim_pal());
    cv_rect(MTR_X, 3, (int32_t)MTR_W, 1, C_LINE);                     /* the track */
    if (sc_mon.bar_px)                                                  /* the output's RMS */
        cv_rect(MTR_X, 2, (int32_t)sc_mon.bar_px, 3, MTR_C[sc_mon.colour]);
    if (sc_mon.tick_px)                                                 /* its held peak */
        cv_rect(MTR_X + (int32_t)sc_mon.tick_px - 2, 0, 2, 6, MTR_C[sc_mon.colour]);
    cv_rect(222, 1, 12, 4, sc_mon.pre_colour == SC_MTR_GREEN ? C_DIM : MTR_C[sc_mon.pre_colour]);   /* pre-clip drive */
    cv_blit(0, hh - 6u);
    sc_mon_sig = sc_clipmon_sig(&sc_mon);
    sc_mon.drawn_at = now;
}

/* The arcade header: a cabinet's score bar in the trick banner's lettering (pop_text: FONT_XS labels in the rasta
 * colours over FONT_B values, outlined, a drop shadow), over the scene dimmed. Three columns, by the scene: HOME
 * HIGH SCORE | the open bank (or DUB CLASH) over SEL's trick or the note held | BPM; the clash page 1UP | ROUND n/cap and
 * the side (PRESS PLAY or CONTINUE? blinking when no round is on) | HIGH. A number changed: it flashes. A message
 * (app_say) for a moment: its label over its value, across the bar. The cores' load, past CPU_SHOW_PCT, on the right.
 * Over a scene it is HDR_SCENE_H rows (the scene's rows SC_ART_TOP.. under it, dimmed: the scene's own blits start
 * below it), the meter its last 6; else HDR_H */
/* outlined text, every page's: an outline (1 px, TX_THICK 2 px) round the face, a drop shadow 2 px down-right
 * (TX_SHADOW), word gaps doubled (TX_GAP: a letter's shadow never reads as a letter); x past the last. text_fx_at: x the
 * left edge, the centre or the right edge (TX_LEFT, TX_CENTRE, TX_RIGHT) */
enum { TX_SHADOW = 1, TX_GAP = 2, TX_THICK = 4 };
enum { TX_LEFT, TX_CENTRE, TX_RIGHT };
static const char *text_gap(const char *s, char *w, uint32_t n)   /* s with its word gaps doubled, in w (n bytes) */
{
    uint32_t i, k;
    for (i = k = 0; s[i] && k < n - 3u; i++) {
        w[k++] = s[i];
        if (s[i] == ' ') w[k++] = ' ';
    }
    w[k] = 0;
    return w;
}
static int32_t text_fx_w(const felucca_font_t *f, const char *s, uint32_t fl)
{
    char w[48];
    return text_w(f, fl & TX_GAP ? text_gap(s, w, sizeof w) : s);
}
static int32_t text_fx(int32_t x, int32_t y, const felucca_font_t *f, const char *s, uint16_t face, uint16_t outline,
                       uint16_t shadow, uint32_t fl)
{
    static const int8_t D[8][2] = {{-1, -1}, {0, -1}, {1, -1}, {-1, 0}, {1, 0}, {-1, 1}, {0, 1}, {1, 1}};
    const int32_t k = fl & TX_THICK ? 2 : 1;
    char w[48];
    if (fl & TX_GAP) s = text_gap(s, w, sizeof w);
    if (fl & TX_SHADOW) cv_text(x + 2, y + 2, f, s, shadow);
    for (uint32_t i = 0; i < 8u; i++) cv_text(x + D[i][0] * k, y + D[i][1] * k, f, s, outline);
    return cv_text(x, y, f, s, face);
}
static int32_t text_fx_at(int align, int32_t x, int32_t y, const felucca_font_t *f, const char *s, uint16_t face,
                          uint16_t outline, uint16_t shadow, uint32_t fl)
{
    const int32_t w = align == TX_LEFT ? 0 : text_fx_w(f, s, fl);
    return text_fx(align == TX_CENTRE ? x - w / 2 : x - w, y, f, s, face, outline, shadow, fl);
}
/* the banners' and cards' lettering (pop_text): black outline, a shadow, the gaps doubled; at a part's (pox, poy) */
#define POP_TX (TX_SHADOW | TX_GAP)
static int32_t pop_text(int32_t x, int32_t y, const felucca_font_t *f, const char *s, uint16_t c, uint16_t shadow)
{
    return text_fx(x + pox, y + poy, f, s, c, C_BLACK, shadow, POP_TX) - pox;
}
static int32_t pop_text_at(int align, int32_t x, int32_t y, const felucca_font_t *f, const char *s, uint16_t c, uint16_t shadow)
{
    return text_fx_at(align, x + pox, y + poy, f, s, c, C_BLACK, shadow, POP_TX) - pox;
}
static void satta_frz(char *v)            /* FROZEN and why: S scrub / REWIND, B backspin, D drop (BT starved), M smoke, P paused, U pull-up */
{
    static const char L[7] = "SBDMPU";
    const uint8_t h = (uint8_t)(sat.hold_eng | sat.hold_app);
    uint32_t n = 0;
    char w[8];
    for (uint32_t k = 0; k < 6u; k++) if (h >> k & 1u) w[n++] = L[k];
    w[n] = 0;
    text_cat(v, "FROZEN ");
    text_cat(v, w);
}
static void satta_text(char *t, char *v)   /* DUB SATTA's readout: "G+D  KEY A" over "DORIAN 82%" (frozen: FROZEN) */
{
    char n[8];
    t[0] = v[0] = 0;
    if (!sat.locked) { text_cat(t, "DUB VERSION"); if (sat.frozen) satta_frz(v); else text_cat(v, "LISTENING"); return; }
    {
        const uint8_t b = sat.bass >= 0 ? (uint8_t)(sat.bass % 12) : sat.root;
        text_cat(t, sc_satta_pc_name(b)); text_cat(t, "+"); text_cat(t, sc_satta_pc_name((uint8_t)(b + 7u)));
        text_cat(t, "  KEY "); text_cat(t, sc_satta_pc_name(sat.root));
    }
    if (sat.frozen) { satta_frz(v); return; }
    text_cat(v, sc_satta_fam_name(sat.fam)); text_cat(v, " ");
    int_text(sat.conf, n); text_cat(v, n); text_cat(v, "%");
}
#ifdef PLAT_HOST
static char hdr_seen_lab[24], hdr_seen_val[24], hdr_seen_left[40], hdr_seen_right[24];   /* (the host checks: the centre's label, its last line shown) */
#endif
static void arc_col(int align, const char *label, uint16_t lc, const char *val, uint16_t vc)
{
    smk_bar_text += bars_hidden();
    const int32_t x = align == TX_LEFT ? 6 : align == TX_CENTRE ? 120 : 234;
#ifdef PLAT_HOST
    if (align == TX_CENTRE) {
        snprintf(hdr_seen_lab, sizeof hdr_seen_lab, "%s", label);
        if (val[0]) snprintf(hdr_seen_val, sizeof hdr_seen_val, "%s", val);
    }
    if (align == TX_LEFT) snprintf(hdr_seen_left, sizeof hdr_seen_left, "%s %s", label, val);
    if (align == TX_RIGHT) snprintf(hdr_seen_right, sizeof hdr_seen_right, "%s", label);
#endif
    pop_text_at(align, x, 1, &FONT_XS, label, lc, C_BLACK);
    pop_text_at(align, x, 15, &FONT_B, val, vc, RASTA_RED);
}
static void header(uint32_t now)
{
    char t[SC_STATUS_LEN], v[24];
    int32_t note = voice_note;
    const sc_clash *cl = &sc_eng.clash;
    const uint32_t num = hdr_num_sig();
    if (num != hdr_num_seen) { if (hdr_num_seen || hi_score) hdr_flash_t = now | 1u; hdr_num_seen = num; }
    const uint32_t ph = hdr_phase(now);
    const uint16_t fl = ph && ph < 32u && (ph & 1u) ? RASTA_GOLD : C_WHITE;   /* a changed number: gold and white by turns */
    const uint32_t hh = hdr_h();
    if (bars_hidden() && !smk_painting) return;   /* (the smoke's frames draw it: bare) */
    cv_begin(240, hh, C_BLACK);
    if (bars_hidden() && (ui.pb || ui.page)) { cv_blit(0, 0); return; }   /* (the stage hidden: black, as a zoom's bars;
                                              * its still backdrop never matched the camera's shot) */
    if (ui.pb || (ui.page && ui.stage)) {    /* the stage's sky, dimmed under the text, its backdrop on down (still; SAVE's too) */
        sc_art_bg(cv_px, (sc_art_rect){0, 0, 240, SC_ART_MTR0}, bar_pal());
        hdr_under(cv_px + SC_ART_MTR0 * 240u, SC_ART_MTR0, (int32_t)hh);
    } else if (!ui.page && ui.home_up) {     /* HOME: the clearing's rows above the scene, dimmed the same */
        sc_home_sky(&home_mem, cv_px, (sc_art_rect){0, 0, 240, SC_ART_TOP}, bar_pal());
        if (hh > SC_ART_TOP) hdr_under(cv_px + SC_ART_TOP * 240u, SC_ART_TOP, (int32_t)hh);
    }
    if (bars_hidden()) { cv_blit(0, 0); return; }   /* (hidden: the scene alone) */
    pox = poy = 0;
    if (now < ui.msg_until) {                /* a message: across the bar */
        pop_text(6, 1, &FONT_XS, ui.msg[0], RASTA_GOLD, C_BLACK);
        pop_text(6, 15, &FONT_B, ui.msg[1], C_WHITE, RASTA_RED);
    } else {
        int right = 1;
        if (ui.pb) {                         /* SAVE (the preset bank): its mode | the slot at the cursor | the active one */
            pb_num(pb_cursor(), v);
            arc_col(TX_LEFT, "SAVE", RASTA_RED, PB_MODE[ui.pb < 5u ? ui.pb : 0u], C_WHITE);
            arc_col(TX_CENTRE, "SLOT", RASTA_GOLD, v, C_WHITE);
            right = 0;
        } else if (ui.map) {                 /* the map: its name | the node Player1 is on */
            arc_col(TX_CENTRE, "REDWOODS", RASTA_GOLD, map_name(ui.map_step ? 0xFFu : ui.map_at), C_WHITE);
        } else if (ui.arp) {                 /* ARP: the select | the NPC dubbing */
            if (ui.arp == ARP_PICK)
                arc_col(TX_CENTRE, "DUB VERSION", RASTA_GOLD, ph == 33u ? "" : "PICK SELECTOR", C_WHITE);
            else {
                arc_col(TX_LEFT, "DUB", RASTA_RED, "VERSION", C_WHITE);   /* (the mode's name, as the select's DUB VERSION) */
                if ((sat.locked || ui.satta) && !ui.mega) {   /* the ear's lock: the bass now's R+5th, the key, its scale,
                                              * how sure; frozen (FOREST SOUND: whose turn instead) */
                    satta_text(t, v);
                    arc_col(TX_CENTRE, t, RASTA_GOLD, v, sat.frozen ? RASTA_GOLD : C_WHITE);
                } else
                    arc_col(TX_CENTRE, "NOW DUBBING", RASTA_GOLD, ui.mega ? (ui.baton < SC_CLASH_CREW ? NPC_NAME[ui.baton]
                            : ui.baton == MEGA_P1 ? "DUB-1" : "FOREST SOUND") : NPC_NAME[ui.arp_npc % SC_ART_CHARS], C_WHITE);
                right = 2;                       /* (freeform: no score shown; the BPM on the right) */
            }
        } else if (ui.page) {                /* the clash page: 1UP | ROUND | HI */
            num_text(ui.match_score[0], v);
            arc_col(TX_LEFT, "1UP", RASTA_RED, v, fl);
            if (cl->state == SC_CLASH_CONT)
                arc_col(TX_CENTRE, "INSERT DUB", RASTA_GOLD, ph == 32u ? "" : "CONTINUE?", C_WHITE);
            else if (cl->state == SC_CLASH_IDLE || cl->state == SC_CLASH_DONE)
                arc_col(TX_CENTRE, "DUB CLASH", RASTA_GOLD, ph == 33u ? "" : "PRESS PLAY", C_WHITE);
            else {
                char n[8];
                t[0] = 0; text_cat(t, "ROUND  SIDE "); text_cat(t, cl->side ? "B" : "A");
                int_text(cl->round + 1u, v); text_cat(v, "/");
                int_text(cl->cap ? cl->cap : SC_CLASH_MAX_ROUNDS, n); text_cat(v, n);
                arc_col(TX_CENTRE, t, RASTA_GOLD, v, fl);
            }
        } else {                             /* HOME: HI-SCORE | the bank over the trick (or the note) | BPM */
            num_text(hi_score, v);
            arc_col(TX_LEFT, "HIGH SCORE", RASTA_RED, v, fl);
            bank_text(t);
            if (!t[0]) text_cat(t, APP_NAME);
            if (note >= 0) {                 /* the note (or the keys' chord), and the last key's velocity and pressure */
                if (!keys_chord(v)) note_name(note, v);
                if (ui.keys >> ui.last_key & 1u) {
                    char n[8];
                    t[0] = 0; text_cat(t, "V"); int_text(ui.vel[ui.last_key], n); text_cat(t, n);
                    text_cat(t, " P"); int_text(ui.prs[ui.last_key], n); text_cat(t, n);
                }
                arc_col(TX_CENTRE, t, RASTA_GOLD, v, RASTA_GOLD);
            } else
                arc_col(TX_CENTRE, t, RASTA_GOLD, TRICK_NAME[ui.trick % DECK_TRICKS], C_WHITE);
            right = 2;
        }
        if (cpu_busy()) {                    /* a core past CPU_SHOW_PCT: the cores' load and the dropouts, over the right */
            t[0] = 0;
            text_cat(t, "C0 ");
            cpu_text(t, 0);
            cv_text(234 - text_w(&FONT_XS, t), 0, &FONT_XS, t, C_GRAY);
            t[0] = 0;
            text_cat(t, "C1 ");
            cpu_text(t, 1);
            text_cat(t, " !");
            cpu_drops(t);
            cv_text(234 - text_w(&FONT_XS, t), 11, &FONT_XS, t, sc_cpu.x ? C_HI : C_GRAY);
        } else if (!right) {
            pb_num(pb_active_slot(), v);
            arc_col(TX_RIGHT, "ACTIVE", RASTA_GREEN, v, C_WHITE);
        } else if (right == 1) {
            num_text(hi_score > ui.match_score[0] ? hi_score : ui.match_score[0], v);   /* (beaten: the new one) */
            arc_col(TX_RIGHT, "HIGH", RASTA_GREEN, v, fl);
        } else {
            if (hdr_bpm_x100()) int_text((int32_t)((hdr_bpm_x100() + 50u) / 100u), v);
            else { v[0] = '-'; v[1] = '-'; v[2] = 0; }
            t[0] = 0;
            if (FM1B_BLE && plat_ble_connected()) text_cat(t, "BLE ");
            if (FM1B_BLE_CENTRAL && plat_ble_device() == BLE_DEV_READY) text_cat(t, "DEV ");
            text_cat(t, "BPM");
            arc_col(TX_RIGHT, t, RASTA_GREEN, v, C_WHITE);
        }
    }
    hdr_seen = hdr_right_key();
    hdr_owed = 0;
    cv_blit(0, 0);
    draw_in++;                               /* (the header's own strip: not alone) */
    meter_strip(now);
    draw_in--;
}

/* The clash page's stage view (ui/art.h): the art from flash, unpacked into the canvas, never the whole screen at
 * once. Painted whole when it comes up; then a frame's change redraws its dirty rectangle, a clash change the HUD band.
 * Main loop only: the render never waits for it. */
#define STAGE_HUD_Y ((int32_t)SC_ART_HUD_Y)  /* the HUD band: rows 198..239, the art dimmed under it */
static int music_on(void);
#define MEGA_MEL_MS 3000u                    /* FOREST SOUND: Player1 stands with the melodica this long after a key */
static uint32_t mega_p1_frame(void)      /* FOREST SOUND's Player1: HOME's, sat at the FM-1 (SITTING, on the beat), up
                                          * with the melodica in its turn while it plays (PLAYING, its bob by the notes) */
{
    if (ui.baton == MEGA_P1 && ui.keys_t && plat_ms() - ui.keys_t < MEGA_MEL_MS)
    {
        static const uint8_t FIT[SC_BOB_FRAMES] = {0, 1, 2, 3, 4, 3, 4, 3, 0};   /* (the bob on PLAYING's first 5: the stage's
                                              * slot holds those, sc_art_stage_load) */
        return SC_ART_FRAMES + SC_HOME_PLAYING + FIT[ui.home_bob.f % SC_BOB_FRAMES];
    }
    return SC_ART_FRAMES + SC_HOME_SITTING + (music_on() ? sc_eng.clock.tick / (SC_HOME_LOOP_TICKS / 4u) % 4u : 0u);
}
static uint32_t stage_frame(uint32_t i)
{
    if (ui.mega && i == SC_ART_PLAYER1) return mega_p1_frame();
    return sc_art_frame_of(i, ui.cast[i].clip, ui.cast[i].pos);
}
/* the music on (sc_engine_audible: the BT / USB stream inside its 2 s silence gate, or the synth playing): HOME's
 * Player1 sits for it; the stage's NPCs groove to it, else hold their key frame (their idle's frame 0, the attacks'
 * start) till it plays again */
static int music_on(void)
{
#ifdef APP_BT_RECEIVER
    /* (the A2DP sink: BT paused, by PLAY here or on the phone (bt_transport_sync), is silence at once, not after the
     * stream's 2 s gate: the NPCs freeze on their key frame, HOME's Player1 stands, on the pause itself) */
    if (sc_ok && sc_engine_source(&sc_eng) == SC_SRC_BT && plat_bt_receiver_connected() && !bt_playing)
        return !sc_synth_quiet(&sc_eng.synth);
#endif
    return sc_ok && sc_engine_audible(&sc_eng);
}
static uint32_t stage_step_ms(uint32_t i)   /* a character's frame time: its idle / groove loop on the beat (once in
                                              * SC_ART_LOOP_BEATS); an attack (a one-shot) at its own baked pace */
{
    const sc_art_clip *c = sc_art_clip_of(i, ui.cast[i].clip);
    uint32_t ms;
    if (ui.cast[i].clip != SC_ART_IDLE[i] || !sc_eng.clock.bpm_x100) return c->frame_ms;
    ms = sc_art_beat_step_ms(sc_eng.clock.bpm_x100, c->frame_count, SC_ART_LOOP_BEATS);
    return ms < SC_ART_LOOP_MS_MIN ? SC_ART_LOOP_MS_MIN : ms > SC_ART_LOOP_MS_MAX ? SC_ART_LOOP_MS_MAX : ms;
}
#define STAGE_CV_PX (240u * 144u)        /* the canvas (gfx.c): a band at its start, a moving camera's world rect at its end */
#define STAGE_TMP_PX (241u * 29u)        /* (a band is <= SC_ART_REDRAW_PX px, at most 240 x 27; its world rect 1 more each way) */
_Static_assert(SC_ART_REDRAW_PX + STAGE_TMP_PX <= STAGE_CV_PX && SC_ART_REDRAW_PX / 240u + 2u <= 29u, "the stage's canvas");
static uint32_t stage_walk_at(uint32_t now, uint32_t *pos)   /* the walk-in at now (HOME's: a step each SC_HOME_WALK_MS,
                                                               * slid by sc_home_walk_dx): px still to go, *pos its step */
{
    const uint32_t t = now - ui.stage_walk_t, p = t / SC_HOME_WALK_MS;
    const uint32_t dx = (uint32_t)sc_home_walk_dx(p, t % SC_HOME_WALK_MS);
    *pos = dx ? p % SC_ART_CLIP[SC_ART_PLAYER1_WALK].frame_count : 0u;
    return dx;
}
static int32_t stage_p1_dx(void)          /* Player1 drawn this far right: its walk-in, its footwork, its walk to centre */
{
    return (int32_t)ui.stage_walk + sc_art_sway_dx(ui.stage_sway) + sc_art_p1_cdx + ui.cast[SC_ART_PLAYER1].hit_dx;
}
static sc_art_rect stage_box(uint32_t i, uint32_t f)   /* character i's frame f on the stage (Player1: moved by its offset) */
{
    return i == SC_ART_PLAYER1 ? sc_art_shift(sc_art_box(f), stage_p1_dx())
         : sc_art_shift(sc_art_box(f), ui.cast[i % SC_ART_CHARS].hit_dx);
}
static void efx_scene(sc_art_scene *sc);
/* CLASH's venues: each NPC's backdrop (clash_bg.h's, or clash_art.h's own: NPC1's, the install's default). A clash
 * plays on the venue picked as the page loaded (under the smoke-out's cover), as between clashes. A venue's unpacks into
 * home_mem's backdrop buffer (img_ok 3 + its stream: HOME's unpacks over it when HOME next draws) */
static uint32_t npc_battler(const sc_clash *cl);
static int npc_dub(void);
/* the NPC's melodica (DUB VERSION / DUB SATTA, clash_art.h): raised for its phrase, played (a frame a step while a note
 * sounds: a SKANK in bursts, a SOLO held), lowered after; its clips from its idle */
enum { NPC_MEL_UP = 3, NPC_MEL_PLAY = 4, NPC_MEL_DOWN = 5 };
_Static_assert(SC_ART_SPEAKER_MELUP == SC_ART_SPEAKER_IDLE + NPC_MEL_UP && SC_ART_SELECTOR_MELPLAY == SC_ART_SELECTOR_IDLE + NPC_MEL_PLAY
               && SC_ART_MC_MELDOWN == SC_ART_MC_IDLE + NPC_MEL_DOWN, "the NPC's melodica clips");
static int npc_mel_due(void);            /* its phrase on (the melodica wanted up) */
static int npc_mel_sounding(void);       /* a note of it sounding */
static uint32_t npc_mel_ups, npc_mel_wins;   /* (tests: the melodica raised; tricks / combos dropped for it) */
static void stage_pending(sc_art_rect r);
static uint16_t stage_key[SC_ART_CHARS];  /* the frame each cast slot of home_mem.clip holds (art.h sc_art_stage_load) */
#define STAGE_CLIP_AT 0xFFu                /* home_mem.clip_at: the clip buffer is the stage cast's (HOME's draw reloads its own) */
static void stage_load(const uint8_t frame[SC_ART_CHARS])   /* the cast's frames now in their slots, unpacked if not */
{
    if (home_mem.clip_at != STAGE_CLIP_AT) {  /* (HOME's, BOOT's, or the title's masks were in it: every slot again) */
        memset(stage_key, 0, sizeof stage_key);
        home_mem.clip_at = STAGE_CLIP_AT;
    }
    home_mem.bad += (uint16_t)sc_art_stage_load(home_mem.clip, stage_key, frame);
}
enum { BG_SEQUOIA, BG_CANNABIS, BG_MOUNTAIN };   /* the venues: their streams in SC_CLASH_BG_PACK */
static const int16_t BG_SPOT[3][2] = {{75, 105}, {202, 118}, {230, 84}};   /* each venue's focal point (world px): the
                                            * speaker stack, the UFO, the sun */
static const uint8_t NPC_BG[SC_CLASH_CREW] = {BG_SEQUOIA, BG_CANNABIS, BG_MOUNTAIN};   /* NPC1 (the install's default: the
                                            * sound system in the sequoias), NPC2 (the cannabis field, the UFO), NPC3
                                            * (VENUE3: the cannabis field on a mountain top, the sun setting) */
_Static_assert(SC_CLASH_BGS == 3u, "NPC_BG names every venue stream");
static uint8_t stage_bg_npc(void)        /* the NPC whose venue the CLASH page shows now: the one picked as the page
                                          * loaded (under the smoke-out's full cover, page_apply), kept through a clash
                                          * and after it: the backdrop never changes in view (no smoke over it) */
{
    return (ui.arp ? ui.arp_npc : ui.bg_rand) % SC_CLASH_CREW;   /* (ARP: its NPC's own venue) */
}
static int stage_lined(void)             /* a match's line-up on the stage (PLAY GO to the next setup, or a clash on) */
{
    const sc_clash *cl = &sc_eng.clash;
    return ui.lineup || (cl->state != SC_CLASH_IDLE && cl->state != SC_CLASH_DONE);
}
static uint8_t stage_out(void)           /* the NPCs off the stage, a bit each: all but the one on it (ui.stage_npc) */
{
    if (ui.mega) return 0;                   /* (FOREST SOUND: the whole crew) */
    return (uint8_t)(~(1u << (ui.stage_npc % SC_CLASH_CREW)) & ((1u << SC_ART_PLAYER1) - 1u));
}
/* the match's NPC positions: its NPCs take them in the stage's order (1 V 1: position 1 alone); between clashes the
 * whole crew stands, as in a 3 V 1. A position: where its NPC's feet stand (their centre) and its size (Q8, 256 1:1):
 * the one NPC (1 V 1, and each round's in 2 V 1, 3 V 1) at 1 / 1.5 (Q8 171); (two or three: unused, kept) in a 3 V 1 the three smaller (they would not fit), position 3 further back, behind Player1's
 * shoulder (higher on the stage, smaller still). Player1's place never moves */
typedef struct { int16_t x, feet; uint16_t q; } stage_spot;
static const stage_spot STAGE_SPOT[SC_CLASH_CREW][SC_CLASH_CREW] = {   /* by how many stand (1..3): positions 1, 2, 3 */
    { {74, 194, 171} },                      /* (the one NPC on the stage: 1 / 1.5, to Player1's perspective) */
    { {92, 194, 256}, {40, 190, 256} },
    { {94, 194, 184}, {34, 190, 184}, {168, 172, 168} } };
#define MEGA_Q 150u                          /* FOREST SOUND: the whole crew one size, on one row */
#define MEGA_FEET 188
static const stage_spot MEGA_SPOT[SC_ART_CHARS] = { {212, MEGA_FEET, MEGA_Q}, {84, MEGA_FEET, MEGA_Q}, {28, MEGA_FEET, MEGA_Q},
                                                    {156, MEGA_FEET, MEGA_Q} };   /* (Player1, TUBBY-BOT: mirrored, facing in) */   /* FOREST SOUND:
                                              * round the stack (Player1 in its own place) */
static uint8_t mega_slid;
static uint8_t mega_br[SC_ART_CHARS];     /* each one's breath: 1 px down on the 8ths, a 16th off the frames' grid */                /* FOREST SOUND: the slide placed (its bars_dark, 0..16; 255: none) */
static void mega_place(void)             /* FOREST SOUND's places: the crew on one row, one size; zoomed (the bars going
                                          * dark, ui.bars_dark), the one whose turn it is slid to centre stage */
{
    const uint32_t s = ui.mega == 2u && ui.baton <= MEGA_P1 ? ui.bars_dark : 0u;
    mega_slid = (uint8_t)s;
    for (uint32_t c = 0; c < SC_ART_CHARS; c++) {
        const stage_spot *p = &MEGA_SPOT[c];
        const int32_t x = p->x + (c == ui.baton ? (120 - p->x) * (int32_t)s / 16 : 0);
        sc_art_cs[c] = p->q;
        if (c < SC_ART_PLAYER1) {
            sc_art_cdx[c] = (int16_t)(x - sc_art_fx[c]), sc_art_cdy[c] = (int16_t)(p->feet - sc_art_fy[c] + mega_br[c]);
            continue;
        }
        sc_art_cdx[c] = sc_art_cdy[c] = 0;   /* (Player1: HOME's frames, scaled and mirrored: its seat's box on the spot) */
        sc_art_rect u = sc_art_box(SC_ART_FRAMES + SC_HOME_SITTING);
        for (uint32_t k = 1; k < 4u; k++) u = sc_art_join(u, sc_art_box(SC_ART_FRAMES + SC_HOME_SITTING + k));
        sc_art_cdx[c] = (int16_t)(x - (u.x0 + u.x1) / 2), sc_art_cdy[c] = (int16_t)(p->feet - u.y1 + mega_br[c]);
        for (uint32_t k = 0; k < 9u; k++) u = sc_art_join(u, sc_art_box(SC_ART_FRAMES + SC_HOME_PLAYING + k % 5u));
        u = sc_art_box(SC_ART_FRAMES + SC_HOME_SITTING);   /* (its zoom's body: its seat and its melodica, where they are) */
        for (uint32_t k = 1; k < 9u; k++) u = sc_art_join(u, sc_art_box(SC_ART_FRAMES + (k < 4u ? SC_HOME_SITTING + k : SC_HOME_PLAYING + k - 4u)));
        sc_art_p1_body = u;
    }
}
static void stage_place(uint32_t lined)  /* each NPC's place and size for the line-up (lined: stage_lined() << 8 | stage_out()) */
{
    const uint32_t out = lined & 0xFFu;
    uint32_t c, k = 0, n = 0;
    if (!sc_art_feet_ok) sc_art_feet();
    sc_art_p1_body.x1 = 0;
    if (ui.mega) { mega_place(); return; }
    for (c = 0; c < SC_ART_PLAYER1; c++) n += !(out >> c & 1u);
    for (c = 0; c < SC_ART_PLAYER1; c++) {
        const stage_spot *p = n && !(out >> c & 1u) ? &STAGE_SPOT[n - 1u][k++ % SC_CLASH_CREW] : 0;
        sc_art_cdx[c] = (int16_t)(p ? p->x - sc_art_fx[c] : 0);
        sc_art_cdy[c] = (int16_t)(p ? p->feet - sc_art_fy[c] : 0);
        sc_art_cs[c] = p ? p->q : 256u;
    }
    sc_art_cdx[SC_ART_PLAYER1] = sc_art_cdy[SC_ART_PLAYER1] = 0, sc_art_cs[SC_ART_PLAYER1] = 256u;
}
static void stage_bg_sync(void)          /* main loop, each pass: the stage's backdrop as the page needs it (and its cast) */
{
    static uint32_t seen = 0xFFFFFFFFu;     /* (the first pass: placed) */
    const uint32_t lined = (uint32_t)stage_lined() << 8 | stage_out() | (uint32_t)!!ui.mega << 9;
    if (lined != seen) {                     /* the line-up changed: placed, the stage painted whole */
        seen = lined;
        stage_place(lined);
        if (ui.page && ui.stage && ui.stage_up) stage_pending((sc_art_rect){0, SC_ART_MTR1, 240, STAGE_HUD_Y});
    }
    if (ui.map) return;                      /* (the map: its own backdrop in the buffer, map_img) */
    static uint8_t bad;                      /* a venue that would not unpack (its CRC): not tried again, the stage blank */
    const uint32_t bg = NPC_BG[stage_bg_npc() % SC_CLASH_CREW];
    const int home = ui.mega || ui.arp == ARP_PICK;   /* (FOREST SOUND: HOME's clearing, as sc_home_load's; the select:
                                              * its card's redwood, arp_card) */
    const uint8_t want = home ? 1u : (uint8_t)(3u + bg);
    sc_art_spot_x = BG_SPOT[bg % 3u][0], sc_art_spot_y = BG_SPOT[bg % 3u][1];   /* (the camera's opening shot on it) */
    if (ui.page && home_mem.img_ok != want && bad != want) {
        const int ok = home ? sc_art_unpack(home_mem.img, sizeof home_mem.img, &SC_HOME_PACK[0])
                               : sc_art_unpack_z(home_mem.img, sizeof home_mem.img, &SC_CLASH_BG_PACK[bg], SC_CLASH_BG_Z);
        home_mem.img_ok = ok ? want : 0u;
        if (!ok) bad = want;
    }
    const uint8_t *px = ui.page && home_mem.img_ok == want ? home_mem.img : 0;
    if (px == sc_art_bg_img) return;
    sc_art_bg_img = px;
    if (ui.page && ui.stage && ui.stage_up) {   /* shown: painted whole again, the header's rows too */
        stage_pending((sc_art_rect){0, SC_ART_MTR1, 240, STAGE_HUD_Y});
        ui.redraw = 1;
    }
}
static void stage_paint(sc_art_rect r)   /* a rectangle of the stage into the canvas: the background, the cast, through the camera */
{
    sc_art_scene sc;
    uint32_t i;
    for (i = 0; i < SC_ART_CHARS; i++) sc.frame[i] = (uint8_t)stage_frame(i);
    {
        MON_T0();
        stage_load(sc.frame);                /* (each one's frame unpacked into its slot, as HOME's clip) */
        MON_MAX(ld);
    }
    sc_art_cam_scene(&ui.stage_cam, &sc);
    for (i = 0; i < SC_ART_PLAYER1; i++) if (stage_out() >> i & 1u) sc.keep[i] = 0;   /* (not on the stage) */
    if (ui.arp && !ui.mega) sc.keep[SC_ART_PLAYER1] = 0;  /* (ARP: the NPC alone) */
    if (ui.mega == 1u) {                     /* FOREST SOUND assembling: the crew not yet, then faded in round it */
        const uint32_t t = megaf.t, k = t < MEGA_IN_MS ? 0u : t >= MEGA_IN_MS + MEGA_FADE_MS ? 16u
                         : (t - MEGA_IN_MS) * 16u / MEGA_FADE_MS;
        for (i = 0; i < SC_ART_CHARS; i++) sc.keep[i] = (uint8_t)k;
    } else if (ui.mega && mega_slid)         /* FOREST SOUND zooming: the others fade as the bars go dark */
        for (i = 0; i < SC_ART_CHARS; i++)
            if (i != ui.baton && sc.keep[i] > 16u - mega_slid) sc.keep[i] = (uint8_t)(16u - mega_slid);

    if (ui.swap && sc.keep[ui.stage_npc % SC_CLASH_CREW] > ui.swap_lvl) sc.keep[ui.stage_npc % SC_CLASH_CREW] = ui.swap_lvl;
    sc.p1_dx = (int16_t)stage_p1_dx();
    if (ui.cast[SC_ART_PLAYER1].hit_fl && !ui.arp) sc.flash = 1u << SC_ART_PLAYER1;   /* (hit: white for a moment) */
    if (ui.npc_hurt_who && !ui.arp) {        /* (the NPC Player1 hit: knocked back, white for a moment) */
        sc.hit_who = ui.npc_hurt_who, sc.hit_dx = ui.cast[(ui.npc_hurt_who - 1u) % SC_ART_CHARS].hit_dx;
        if (ui.cast[(ui.npc_hurt_who - 1u) % SC_ART_CHARS].hit_fl) sc.flash |= (uint8_t)(1u << (ui.npc_hurt_who - 1u));
    }
    efx_scene(&sc);                          /* the world effects over the cast */
    cv_begin((uint32_t)(r.x1 - r.x0), (uint32_t)(r.y1 - r.y0), C_BLACK);
    {
        MON_T0();
        sc_art_draw(cv_px, r, &sc, sc_art_cam_view(&ui.stage_cam), cv_px + STAGE_CV_PX - STAGE_TMP_PX, STAGE_TMP_PX);
        MON_MAX(art);
    }
}
static void stage_part(sc_art_rect r)    /* ...and on the screen (the strips' rows left to them) */
{
    if (!scene_clip(&r)) return;
    stage_paint(r);
    cv_blit((uint32_t)r.x0, (uint32_t)r.y0);
}
static void overlays_into(sc_art_rect band);
static void vs_paint(void);
static int vs_on(void);
#define FINAL_DRAW 0xFFu
static uint32_t npc_battler(const sc_clash *cl);
static void npc_fx_turn(const sc_clash *cl);
#define BAND_MS 16u                          /* a scene's repaint, a pass's budget (bands on till it is spent): a band
                                              * a pass and base's ~17 ms between ran a whole frame at 7-14 fps; the BT
                                              * ring's least 34 ms at 16 (FOREST SOUND, hw) */
#define ATOMIC_PX (240u * 110u)              /* a repaint up to this: whole, now (a figure never half drawn: smooth); past
                                              * it (the scene whole): BAND_MS a pass, the rest the next passes' */
static sc_art_rect stage_wrap;           /* a whole repaint's top, owed after the rest (stage_pending: one come in mid-way) */
static uint32_t stage_pass_t0;           /* stage_turn's pass start: its band loops share one BAND_MS (0: none, a loop's own;
                                          * each its own ran passes to 130 ms, hw, as HOME's) */
static uint8_t stage_pass_on;            /* (set: stage_pass_t0 the pass's; a flag of its own: t0 | 1 ran 1 ms ahead, review) */
static uint32_t stage_t0(void) { return stage_pass_on ? stage_pass_t0 : plat_ms(); }
static void stage_band(void)             /* the next band of what is pending */
{
    sc_art_rect r = sc_art_band(ui.stage_pend, ui.stage_pend.y0);
    ui.stage_pend.y0 = r.y1;
    if (ui.stage_pend.y0 >= ui.stage_pend.y1 && stage_wrap.y0 < stage_wrap.y1)
        ui.stage_pend = stage_wrap, stage_wrap = (sc_art_rect){0, 0, 0, 0};
    if (!scene_clip(&r)) return;
    stage_paint(r);
    overlays_into(r);
    {
        MON_T0();
        cv_blit((uint32_t)r.x0, (uint32_t)r.y0);
        MON_MAX(blit);
    }
}
/* r to be drawn: whole, now, in canvas-sized bands (as BOOT's and HOME's: one pass, no half-drawn figure, the top of
 * it the new frame and the rest the old: a jitter); nothing, if it is off the stage */
static void stage_pending(sc_art_rect r)
{
    const sc_art_rect q = ui.stage_pend;
    if (q.y0 < q.y1 && !(r.x0 <= q.x0 && r.y0 <= q.y0 && r.x1 >= q.x1 && r.y1 >= q.y1)) {   /* (a frame's rest still
                                              * pending, r not over all of it: r joined to it, not over it (DUB VISION's
                                              * last frame was left on the stack, zooming out); r over it all (the
                                              * smoke's frame, whole): painted now, as ever) */
        if (r.x0 < r.x1 && r.y0 < r.y1) ui.stage_pend = sc_art_join(q, r);
        return;
    }
    if (q.y0 < q.y1 && q.y0 > r.y0 && r.x0 < r.x1) {   /* (r over a repaint drawn part way: on down from where it is,
                                              * r's top owed after: no restart from the top, its bottom never reached) */
        const sc_art_rect top = {r.x0, r.y0, r.x1, q.y0};
        stage_wrap = stage_wrap.y0 < stage_wrap.y1 ? sc_art_join(stage_wrap, top) : top;
        r.y0 = q.y0;
    }
    ui.stage_pend = r;
    if (r.x0 < r.x1 && r.y0 < r.y1) {        /* (BAND_MS of it now, the rest stage_turn's next passes: no long pass,
                                              * the audio's ring kept fed) */
        const uint32_t t0 = stage_t0(), big = (uint32_t)((r.x1 - r.x0) * (r.y1 - r.y0)) > ATOMIC_PX;
        do stage_band(); while (ui.stage_pend.y0 < ui.stage_pend.y1 && (!big || plat_ms() - t0 < BAND_MS));
    } else
        ui.stage_pend.y0 = ui.stage_pend.y1 = 0;
}
static void stage_owe(sc_art_rect r)     /* r to be drawn, in the passes' bands (BAND_MS a pass, stage_turn): not now */
{
    if (r.x0 >= r.x1 || r.y0 >= r.y1) return;
    ui.stage_pend = ui.stage_pend.y0 < ui.stage_pend.y1 ? sc_art_join(ui.stage_pend, r) : r;
}
static void stage_attack(uint32_t i, uint32_t clip, uint32_t now)   /* character i's attack from its first frame, now */
{
    const uint32_t from = stage_frame(i);
    ui.cast[i].clip = (uint8_t)clip;     /* (stage_step_ms: by the clip) */
    sc_actor_play(&ui.cast[i], clip, stage_step_ms(i), now);
    stage_pending(sc_art_on_screen(sc_art_join(stage_box(i, from), stage_box(i, stage_frame(i))), sc_art_cam_view(&ui.stage_cam)));
}

/* Player1 hit by a combo's throw (arcade style, all in code: no frames of its own): white for a moment (twice), knocked
 * back away from the NPC, stumbling a few steps, then eased home; t: ms since the throw landed */
#define P1_HIT_MS 950u
static int32_t p1_hit_at(uint32_t t, uint8_t *fl)
{
    static const int8_t STUMBLE[4] = {13, 17, 14, 16};   /* (its feet catching up, a step each 55 ms) */
    *fl = (uint8_t)(t < 70u || (t >= 140u && t < 190u));
    if (t < 110u) return (int32_t)(16 * sc_art_ease((int32_t)(t * 256u / 110u)) / 256);   /* the knock: fast */
    if (t < 330u) return STUMBLE[(t - 110u) / 55u % 4u];
    if (t < P1_HIT_MS) return (int32_t)(16 - 16 * sc_art_ease((int32_t)((t - 330u) * 256u / (P1_HIT_MS - 330u))) / 256);
    return 0;
}
/* a hit's knock-back, one character's (Player1's: right, sign 1; the NPC's: left, -1): its offset and flash at now
 * (p1_hit_at), the hit over at its end (*t 0); 1 when it moved or flashed (its box repainted, a pass of its own) */
static int hit_step(sc_actor *a, uint32_t chr, int32_t sign, uint32_t now)
{
    uint8_t f;
    const uint32_t e = ms_since(now, a->hit_t);
    const int32_t d = sign * p1_hit_at(e, &f);
    if (e >= P1_HIT_MS) a->hit_t = 0;
    if (d == a->hit_dx && f == a->hit_fl) return 0;
    {
        const sc_art_rect was = stage_box(chr, stage_frame(chr));
        a->hit_dx = (int8_t)d, a->hit_fl = f;
        stage_pending(sc_art_on_screen(sc_art_join(was, stage_box(chr, stage_frame(chr))), sc_art_cam_view(&ui.stage_cam)));
    }
    return 1;
}
/* The NPCs' attacks' effects (fx_art.h, drawn in code: tools/convert_fx.py --coded), fired on their frames: ATTACK1
 * (a single: its FM-1 at its waist, its buttons pushed) drives the venue's sound system (zap_fire, cone_turn: below);
 * ATTACK2 (a combo, wide) throws
 * its own at Player1: TUBBY-BOT a dubplate, ARK-201 a sound-wave blast, PROF-SCI a bass drop's shockwave along the
 * ground. Points in the world from its idle's box (art.h sc_art_idle_box); ARP (no Player1): off the stage's right */
static int efx_fire(uint32_t kind, int32_t x0, int32_t y0, int32_t x1, int32_t y1, uint32_t ms, int flip, int screen);
static uint8_t efx_who;                      /* the next effect's: 0 Player1, 1 + n NPC n (its colours) */
typedef struct { int8_t hand[2]; uint8_t kind, at[2], ms; } npc_fxp;
static const npc_fxp NPC_FXP[SC_CLASH_CREW] = {    /* its throwing hand; ATTACK2's kind, its frames, its flight (x10 ms) */
    {{95, 87}, SC_FX_DUBPLATE, {5, 6}, 80},        /* TUBBY-BOT: a record */
    {{110, 67}, SC_FX_BLAST, {3, 5}, 85},          /* ARK-201: the blast */
    {{112, 114}, SC_FX_SHOCK, {3, 255}, 90},       /* PROF-SCI: the ground's shockwave */
};
static uint32_t npc_fx_fired, npc_hits_fx;   /* attack effects fired, hit sparks (the host checks) */
#define NPC_TAP0 4u                         /* ATTACK1's steps: 4 raising its FM-1 (edge-on), 8 tapping, 4 lowering */
#define NPC_TAP1 12u
#define NPC_HITS 3u
static struct { uint32_t t; int16_t x, y; uint8_t on, who; } npc_hit[NPC_HITS];   /* who: 0 Player1, 1 + an NPC */   /* a hit spark due where a throw lands */
static void hit_due(int32_t x, int32_t y, uint32_t at, uint32_t who)
{
    for (uint32_t k = 0; k < NPC_HITS; k++)
        if (!npc_hit[k].on) {
            npc_hit[k].on = 1, npc_hit[k].t = at, npc_hit[k].x = (int16_t)x, npc_hit[k].y = (int16_t)y, npc_hit[k].who = (uint8_t)who;
            return;
        }
}
#define npc_hit_due(x, y, at) hit_due(x, y, at, 0u)
static int npc_hit_live(void)            /* a combo's throw still in the air, or Player1 still stumbling from it */
{
    for (uint32_t k = 0; k < NPC_HITS; k++) if (npc_hit[k].on) return 1;
    return ui.cast[SC_ART_PLAYER1].hit_t != 0u || ui.npc_hurt_who != 0u;
}
static void npc_hit_turn(uint32_t now)    /* each pass: a throw landed on Player1: its hit spark (dropped off the stage) */
{
    for (uint32_t k = 0; k < NPC_HITS; k++)
        if (npc_hit[k].on && (int32_t)(now - npc_hit[k].t) >= 0) {
            npc_hit[k].on = 0;
            if (ui.page && ui.stage && !ui.arp) {
                npc_hits_fx += efx_fire(SC_FX_HIT, npc_hit[k].x, npc_hit[k].y, npc_hit[k].x, npc_hit[k].y, 330, 0, 0) >= 0;
                if (!npc_hit[k].who) ui.cast[SC_ART_PLAYER1].hit_t = now | 1u;   /* (Player1 feels it: knocked back, stumbling: stage_turn) */
                else ui.npc_hurt_who = npc_hit[k].who, ui.cast[(npc_hit[k].who - 1u) % SC_ART_CHARS].hit_t = now | 1u;   /* (...or the NPC, Player1's) */
            }
        }
}
/* a trick's sound waves (ATTACK1's taps: Player1's; the NPCs' drive the venue's sound system instead, zap_fire): aimed
 * at its opponent (an NPC at Player1; ARP, no Player1: out to the right, off the stage's edge, where it ends), from the
 * side of it facing them (a speaker on its far side: its near edge); kept inside the rows the shot shows (art.h
 * sc_art_pulse_fit); 1 fired */
static int32_t pulse_dir(uint32_t i)      /* +1 right, -1 left */
{
    const uint32_t b = ui.battler % SC_CLASH_CREW, opp = i == SC_ART_PLAYER1 ? b : SC_ART_PLAYER1;
    const sc_art_rect a = stage_box(i, stage_frame(i));
    if (i < SC_ART_PLAYER1 && ui.arp) return 1;
    {
        const sc_art_rect t = stage_box(opp, stage_frame(opp));
        return t.x0 + t.x1 >= a.x0 + a.x1 ? 1 : -1;
    }
}
static uint32_t pulse_dirs;               /* (the host checks: the last pulse's direction, + 2 for Player1's) */
static int pulse_fire(uint32_t i, sc_art_rect o, int32_t x, int32_t y)
{
    const int32_t dir = pulse_dir(i), cx = (o.x0 + o.x1) / 2;
    if (dir > 0 && x < cx) x = o.x1 - 12;   /* (behind it: from its front) */
    else if (dir < 0 && x > cx) x = o.x0 + 12;
    sc_art_pulse_fit(x, &y, dir, sc_art_shot(ui.stage_cam.to, ui.stage_cam.ko));
    pulse_dirs = (dir > 0 ? 1u : 0u) + (i == SC_ART_PLAYER1 ? 2u : 0u);
    efx_who = (uint8_t)(i == SC_ART_PLAYER1 ? 0u : 1u + i % SC_CLASH_CREW);
    return efx_fire(SC_FX_PULSE, x, y, x + dir * SC_ART_PULSE_DX, y - SC_ART_PULSE_DY, 560, dir < 0, 0) >= 0;
}
/* An NPC's ATTACK1 (a trick: its FM-1 at its waist, its buttons pushed): it drives the venue's own sound system, past
 * its limits: electricity crackling in the air round it (SC_FX_ZAP, a spark a step at random about its body, now and
 * then on its FM-1), and the backdrop stack's cones vibrating (art.h sc_art_cone_*, flipped every CONE_FLIP_MS while it
 * taps, each cone's rect repainted). The cones per venue: world px, read off the backdrops (.staging/clash_bg) */
static const sc_art_cone CONES_SEQUOIA[] = {{43, 139, 11}, {67, 139, 11}, {90, 139, 11}, {111, 139, 9}, {47, 81, 4}, {47, 89, 4}, {122, 141, 5}};
static const sc_art_cone CONES_CANNABIS[] = {{25, 105, 11}, {25, 144, 11}, {55, 94, 12}, {85, 94, 12}, {107, 105, 7}, {107, 130, 7}, {131, 116, 5}, {32, 41, 9}};
static const sc_art_cone CONES_MOUNTAIN[] = {{60, 112, 9}, {82, 112, 9}, {29, 49, 5}, {41, 50, 5}, {97, 65, 4}, {105, 66, 4}};
static const struct { const sc_art_cone *c; uint8_t n; } VENUE_CONES[3] = {
    {CONES_SEQUOIA, sizeof CONES_SEQUOIA / sizeof CONES_SEQUOIA[0]}, {CONES_CANNABIS, sizeof CONES_CANNABIS / sizeof CONES_CANNABIS[0]},
    {CONES_MOUNTAIN, sizeof CONES_MOUNTAIN / sizeof CONES_MOUNTAIN[0]}};
#define CONE_FLIP_MS 45u                   /* out, in: ~11 Hz */
#define CONE_A 56                          /* the lens at the centre: x 1.28 / 0.78 */
#define CONE_HOLD_MS 140u                  /* a tap's push: the cones go on this long after it */
static uint32_t cone_until, cone_t, cone_flips, cone_kicks, npc_zaps;   /* (cone_flips, npc_zaps: the host checks) */
static uint32_t zap_rng = 0x2545F491u;
static void stage_owe(sc_art_rect r);
static void cone_paint(void)              /* the cones' rects again (joined: one repaint), through the camera, owed to the
                                          * passes' bands (each cone at once, a ring step a beat's fifth: 100-210 ms
                                          * passes in CLASH, underruns, hw) */
{
    sc_art_rect u = {0, 0, 0, 0};
    for (uint32_t k = 0; k < sc_art_ncones; k++) {
        const sc_art_cone *c = &sc_art_cones[k];
        const sc_art_rect w = {c->x - c->r - 1, c->y - c->r - 1, c->x + c->r + 2, c->y + c->r + 2};
        u = u.x1 > u.x0 ? sc_art_join(u, w) : w;
    }
    if (u.x1 > u.x0) stage_owe(sc_art_on_screen(u, sc_art_cam_view(&ui.stage_cam)));
}
#define CONE_RING_MS 33u                   /* the beat's kick: a step of its ring this often */
static int32_t cone_ring(int32_t a, uint32_t *beat_seen)   /* the woofers on the beat: kicked out (CONE_A) on its
                                          * beat, then ringing out a step a frame: in, out, damped, at rest */
{
    if (music_on() && sc_eng.cauto.beat != *beat_seen) a = CONE_A, cone_kicks++;
    else a = -a * 9 / 16;
    *beat_seen = sc_eng.cauto.beat;
    return a > -5 && a < 5 ? 0 : a;
}
static void cone_turn(uint32_t now)       /* each pass on the stage: the cones on while an NPC taps, flipped; else kicked
                                          * on the beat (cone_ring); then at rest */
{
    static uint32_t beat_seen, ring_t;
    const uint32_t v = NPC_BG[stage_bg_npc()] % 3u;
    sc_art_cones = VENUE_CONES[v].c, sc_art_ncones = ui.mega ? 0u : VENUE_CONES[v].n;   /* (FOREST SOUND: no venue's cones) */
    if (cone_until && (int32_t)(now - cone_until) < 0) {
        if (!sc_art_cone_a || ms_since(now, cone_t) >= CONE_FLIP_MS) {
            sc_art_cone_a = sc_art_cone_a > 0 ? -CONE_A : CONE_A, cone_t = now, cone_flips++;
            cone_paint();
        }
    } else if (cone_until) {
        cone_until = 0, sc_art_cone_a = 0;
        cone_paint();                        /* (at rest: as the backdrop is) */
    } else if (sc_art_ncones && ms_since(now, ring_t) >= CONE_RING_MS) {   /* (VERSION, CLASH: on the beat) */
        const int32_t a = cone_ring(sc_art_cone_a, &beat_seen);
        ring_t = now;
        if (a != sc_art_cone_a) sc_art_cone_a = a, cone_flips++, cone_paint();
    }
}
static void cone_off(void) { cone_until = 0, sc_art_cone_a = 0; }   /* (off the stage: nothing to repaint) */
static void zap_fire(uint32_t i, sc_art_rect o, uint32_t now)   /* a spark in the air round NPC i (its idle box o) */
{
    const uint32_t a = sc_art_rand(&zap_rng), h = (uint32_t)(o.y1 - o.y0);
    int32_t x, y;
    if (a % 3u == 0u) x = (o.x0 + o.x1) / 2 + (int32_t)(a >> 4 & 15u) - 8, y = o.y0 + (int32_t)(h * 55u / 100u);   /* its FM-1 */
    else {
        x = a & 2u ? o.x0 - 6 + (int32_t)(a >> 8 & 15u) : o.x1 + 6 - (int32_t)(a >> 8 & 15u);   /* its sides */
        y = o.y0 + 6 + (int32_t)((a >> 12) % (h * 2u / 3u + 1u));
    }
    npc_zaps += efx_fire(SC_FX_ZAP, x, y, x, y, 240, (int)(a >> 20 & 1u), 0) >= 0;
    cone_until = now + CONE_HOLD_MS;
    if (!cone_until) cone_until = 1u;
    (void)i;
}
static void npc_atk_fx(uint32_t i, uint32_t now)   /* character i (an NPC) on its step: its attack's effects for this frame */
{
    const uint32_t clip = ui.cast[i].clip, pos = ui.cast[i].pos, n = i % SC_CLASH_CREW;
    const npc_fxp *p = &NPC_FXP[n];
    const sc_art_rect o = sc_art_idle_box(i);
    efx_who = (uint8_t)(1u + n);
    if (clip == SC_ART_IDLE[i] + 1u && pos >= NPC_TAP0 && pos < NPC_TAP1) {   /* its buttons pushed: the sound system driven */
        zap_fire(i, o, now);
        npc_fx_fired++;
    } else if (clip == SC_ART_IDLE[i] + 2u && (pos == p->at[0] || pos == p->at[1])) {   /* its combo's throw */
        const sc_art_rect t = ui.arp ? (sc_art_rect){SC_ART_W + 40, o.y0 + p->hand[1] - 12, SC_ART_W + 40, o.y1}
                                     : stage_box(SC_ART_PLAYER1, stage_frame(SC_ART_PLAYER1));
        const int32_t x = o.x0 + p->hand[0], y = o.y0 + p->hand[1], tx = (t.x0 + t.x1) / 2 - 6;
        const uint32_t ms = p->ms * 10u;
        int32_t ty;
        if (p->kind == SC_FX_SHOCK) {        /* (along the ground: its base on the floor, from its feet to Player1's) */
            ty = t.y1 - 24;                  /* (its base a little over the HUD band's top: all of it seen) */
            npc_fx_fired += efx_fire(p->kind, x, o.y1 - 24, tx, ty, ms, 0, 0) >= 0;
            ty = t.y1 - 40;
        } else {
            ty = (t.y0 + t.y1) / 2 + (pos == p->at[1] ? 10 : -4);
            npc_fx_fired += efx_fire(p->kind, x, y, tx, ty, ms, 0, 0) >= 0;
        }
        if (!ui.arp) npc_hit_due(tx + 8, ty, now + ms - ms / 8u);   /* (landing: its spark on Player1) */
    }
}
/* Player1's attacks' effects, as the NPCs' (on its frames): ATTACK1 (a single: its FM-1 tapped) pumps sound waves out
 * of its backpack's speakers; its combos (ATTACK2..4, one at random, wide) hit the NPC: a dubplate thrown like a
 * frisbee, the FM-1 fired like a siren cannon (a blast), a bass stomp (a shockwave along the ground) */
static const struct { uint8_t at; int8_t hand[2]; uint8_t kind, ms; } P1_FXP[3] = {   /* its frame; its hand (from its idle box) */
    {4, {4, 52}, SC_FX_DUBPLATE, 75},        /* ATTACK2: the frisbee (x10 ms) */
    {3, {8, 50}, SC_FX_BLAST, 80},           /* ATTACK3: the siren cannon */
    {3, {24, 92}, SC_FX_SHOCK, 85},          /* ATTACK4: the stomp */
};
static uint32_t p1_fx_fired;                 /* (the host checks) */
static uint32_t p1_combo_clip(void)          /* a combo's attack at random (never the last one twice running) */
{
    uint32_t r;
    ui.stage_rng = ui.stage_rng * 1664525u + 1013904223u;
    r = (ui.stage_rng >> 24) % 2u;
    ui.p1_last = (uint8_t)((ui.p1_last + 1u + r) % 3u);
    return ui.p1_last == 2u ? SC_ART_PLAYER1_ATTACK4 : SC_ART_PLAYER1_ATTACK2 + ui.p1_last;
}
static void p1_atk_fx(uint32_t now)
{
    const uint32_t clip = ui.cast[SC_ART_PLAYER1].clip, pos = ui.cast[SC_ART_PLAYER1].pos;
    const sc_art_rect o = sc_art_shift(sc_art_idle_box(SC_ART_PLAYER1), stage_p1_dx());
    const uint32_t k = clip == SC_ART_PLAYER1_ATTACK2 ? 0u : clip == SC_ART_PLAYER1_ATTACK3 ? 1u
                     : clip == SC_ART_PLAYER1_ATTACK4 ? 2u : 3u;
    if (ui.arp) return;
    efx_who = 0;
    if (clip == SC_ART_PLAYER1_ATTACK1 && pos >= NPC_TAP0 && pos < NPC_TAP1 && !(pos & 1u)) {   /* each tap: its backpack */
        int32_t x, y;
        sc_art_p1_pulse_at(o, pos >> 1 & 1u, &x, &y);
        p1_fx_fired += pulse_fire(SC_ART_PLAYER1, o, x, y);
    } else if (k < 3u && pos == P1_FXP[k].at) {   /* its combo: at the NPC dubbing against it */
        const uint32_t b = ui.battler % SC_CLASH_CREW;
        const sc_art_rect t = stage_box(b, stage_frame(b));
        const int32_t x = o.x0 + P1_FXP[k].hand[0], y = o.y0 + P1_FXP[k].hand[1], tx = (t.x0 + t.x1) / 2 + 6;
        const uint32_t ms = P1_FXP[k].ms * 10u;
        const int32_t ty = P1_FXP[k].kind == SC_FX_SHOCK ? t.y1 - 24 : (t.y0 + t.y1) / 2;
        p1_fx_fired += efx_fire(P1_FXP[k].kind, x, y, tx, ty, ms, 1, 0) >= 0;
        hit_due(tx - 8, P1_FXP[k].kind == SC_FX_SHOCK ? t.y1 - 40 : ty, now + ms - ms / 8u, b + 1u);
    }
}
static void stage_hud(void)              /* round and phase, reloads left, the phase's progress */
{
    char t[SC_STATUS_LEN];
    const sc_clash *c = &sc_eng.clash;
    uint32_t den, at = sc_hud_progress(c, sc_eng.clock.tick, &den);
    if (bars_hidden() && !smk_painting) return;   /* (the smoke's frames draw it: bare) */
    cv_begin(240, 240 - STAGE_HUD_Y, C_BLACK);
    if (bars_hidden()) { cv_blit(0, (uint32_t)STAGE_HUD_Y); return; }   /* (hidden: black, as the header's) */
    sc_art_bg(cv_px, (sc_art_rect){0, STAGE_HUD_Y, 240, 240}, bar_pal());
    if (ui.arp) {                            /* ARP: the NPC dubbing, freeform (no rounds, no score); its keys */
        cv_text(10, 1, &FONT_B, ui.mega ? "FOREST SOUND" : NPC_NAME[ui.arp_npc % SC_ART_CHARS], RASTA_GOLD);
        cv_text(230 - text_w(&FONT_XS, "ARP: PICK SELECTOR"), 5, &FONT_XS, "ARP: PICK SELECTOR", C_GRAY);   /* (ARP: back to the select) */
        cv_text(10, 21, &FONT_XS, ui.mega ? "ONE AT A TIME" : "FREEFORM DUB", C_HI);
        cv_text(230 - text_w(&FONT_XS, "SAVE: KEEP ITS SET"), 21, &FONT_XS, "SAVE: KEEP ITS SET", C_WHITE);
        cv_rect(10, 36, 220, 4, C_LINE);
        cv_blit(0, STAGE_HUD_Y);
        return;
    }
    sc_hud_title(t, c);
    cv_text(10, 1, &FONT_B, t, C_WHITE);
    sc_hud_phase(t, c, sc_eng.clock.tick);
    cv_text(10, 21, &FONT_XS, t, c->state == SC_CLASH_IDLE ? C_GRAY : C_HI);
    sc_hud_limits(t, c);
    cv_text(230 - text_w(&FONT_XS, t), 21, &FONT_XS, t, C_WHITE);
    cv_rect(10, 36, 220, 4, C_LINE);
    if (den)
        cv_rect(10, 36, (int32_t)(den > 0xFFFFFFu ? at / (den / 220u) : 220u * at / den), 4, C_HI);   /* at <= den */
    cv_blit(0, STAGE_HUD_Y);
}

static int cam_zoomed(uint32_t shot) { return sc_art_shot(shot, ui.stage_cam.ko).step != 65536; }
static uint32_t stage_side_cam(void)     /* the clash's side shot: wide, either side (art.h sc_art_cam_rule: the camera zooms
                                          * only for a trick, on its actor); 2 + i would hold it on side B's NPC */
{
    return 0u;
}
static void stage_draw(uint32_t now)
{
    uint32_t i;
    if (!ui.stage_up) {                      /* the idles from their first frame, each a quarter frame apart */
        ui.stage_up = 1;
        for (i = 0; i < SC_ART_CHARS; i++) {
            ui.cast[i].clip = SC_ART_IDLE[i];
            /* the player steps first, then the NPCs in order: one character's rectangle a step */
            sc_actor_reset(&ui.cast[i], SC_ART_IDLE[i], now + stage_step_ms(i) + (i + 1u) % SC_ART_CHARS * stage_step_ms(i) / SC_ART_CHARS);
        }
        sc_art_cam_cut(&ui.stage_cam, stage_side_cam());   /* the shot the clash is in, cut to (none: wide) */
        ui.spot_t = 0;
        if (ui.walk_delay && (sc_eng.clash.state == SC_CLASH_IDLE || sc_eng.clash.state == SC_CLASH_DONE)) {
            ui.spot_t = now ? now : 1u;      /* CLASH entered: the venue's focal point first (the camera pans back wide; not
                                              * now | 1: one ms ahead of now read as long past, the hold skipped) */
            ui.stage_cam.from = ui.stage_cam.to = SC_ART_SHOT_SPOT;
        }
        ui.bars_dark = cam_zoomed(ui.stage_cam.to) ? 16u : 0u;   /* (the bars as that shot has them) */
        ui.cam_trick = (sc_art_trick){0, 0, 0, 0};   /* (no trick zoom, no cooldown) */
        ui.stage_p1 = ui.stage_combo = 0;    /* (an attack under way is dropped: the idles from their first frame) */
        if (!ui.final_hold) sc_art_p1_cdx = 0, ui.final_turn = 0;   /* (Player1 in its place; a match won: kept there) */
        ui.npc_hurt_who = 0;                 /* (a hit's knock-back: over) */
        ui.stage_sway = 0, ui.stage_rng ^= now;
        ui.stage_sway_due = now + sc_art_sway_dwell(&ui.stage_rng);
        ui.stage_walk = !ui.arp && (sc_eng.clash.state == SC_CLASH_IDLE || sc_eng.clash.state == SC_CLASH_DONE)
                      ? (uint8_t)SC_HOME_WALK_DX0 : 0u;   /* (ARP: no Player1) */
        if (ui.stage_walk)                   /* no clash on: Player1 walks in from the right (its walk clip, then its idle) */
            ui.cast[SC_ART_PLAYER1].clip = SC_ART_PLAYER1_WALK,
            ui.stage_walk_t = now + (ui.walk_delay ? APPROACH_WAIT_MS : 0u);
        ui.walk_delay = 0;
        ui.stage_pend = (sc_art_rect){0, SC_ART_MTR1, 240, STAGE_HUD_Y};   /* painted whole, a band a pass */
        ui.vs_up = (uint8_t)vs_on();         /* (the VS bar drawn into those bands) */
    }
    stage_hud();
}

/* A pass draws one band: what is pending first (the whole paint, a camera frame, or the rest of a step too large for
 * one pass); then the camera (a new shot, a move's next frame, a knock-out's fade step); only at rest the next
 * character's step, when due: the others wait, a late one is not caught up, the knocked out and the fading hold */
/* One NPC on the stage at a time: between clashes the venue's, in a clash the one battling. 2 V 1, 3 V 1: the next
 * round's NPC swaps in once side B's round is judged (after Player1's attack and the knock-out, if it won): the music
 * cut as on the walk-up, the old NPC faded out (a knocked-out one: already gone), the new one in, then the round-end
 * NEXT the engine held (SC_CLASH_NEXT_NOW) and the whole mix back as the knobs have it, for side A's volley */
#define APPROACH_LVL 14u                     /* the walk-up's cut, and the swap's (about -32 dB) */
#define SWAP_MS 600u                         /* each fade */
#define SWAP_STEP 2u                         /* ...in dither levels a redraw */
static void approach_post(uint32_t b, uint8_t v);
static void approach_end(void);
static void swap_done(void)
{
    if (sc_eng.next_held) { sc_event e = sc_hud_event(SC_HUD_REPULL); e.d1 = SC_CLASH_NEXT_NOW, e.d2 = 0; clash_send(e); }
    if (ui.approach == 3u) approach_end();
    ui.swap = 0;
}
static int stage_swap_turn(uint32_t now)   /* 1: it drew this pass */
{
    const sc_clash *cl = &sc_eng.clash;
    const sc_art_cam *m = &ui.stage_cam;
    const int live = cl->state != SC_CLASH_IDLE && cl->state != SC_CLASH_DONE;
    const uint8_t want = (uint8_t)(live ? ui.battler % SC_CLASH_CREW : ui.arp ? ui.arp_npc % SC_CLASH_CREW
                                   : ui.lineup ? ui.stage_npc : ui.bg_rand % SC_CLASH_CREW);
    uint32_t b, lvl;
    if (!ui.swap) {
        if (want == ui.stage_npc) return 0;
        if (!live || (cl->round == 0u && cl->state == SC_CLASH_ARMED)) {   /* (no clash, or its start: at once, the stage whole) */
            ui.stage_npc = want;
            return 0;                        /* (stage_bg_sync: placed and painted whole) */
        }
        ui.swap = 1, ui.swap_t = now, ui.swap_lvl = 16;
        if (!ui.approach) {                  /* the music cut, as on the walk-up */
            for (b = SC_ISO_BASS; b < SC_ISO_BANDS; b++) { ui.approach_lvl[b] = ui.eq[b]; approach_post(b, APPROACH_LVL); }
            ui.approach = 3;
        }
    }
    if (!live) { ui.stage_npc = want; swap_done(); return 0; }   /* (aborted) */
    if (ui.swap == 1u && (ui.stage_p1 || m->fade || m->from != m->to)) { ui.swap_t = now; return 0; }   /* the attack, the KO first */
    lvl = (now - ui.swap_t) * 16u / SWAP_MS;
    if (lvl > 16u) lvl = 16u;
    if (ui.swap == 1u) {
        lvl = (m->ko >> ui.stage_npc & 1u) ? 0u : 16u - lvl;   /* (knocked out: gone already) */
        if (!lvl) {                          /* out: the next one on, from nothing */
            ui.stage_npc = want, ui.swap = 2, ui.swap_t = now, ui.swap_lvl = 0;
            return 0;                        /* (stage_bg_sync: placed and painted whole, it unseen) */
        }
    } else if (lvl >= 16u) {
        ui.swap_lvl = 16;
        swap_done();
        stage_pending(sc_art_on_screen(sc_art_box(stage_frame(ui.stage_npc)), sc_art_cam_view(m)));
        return 1;
    }
    if (lvl / SWAP_STEP == ui.swap_lvl / SWAP_STEP) return 0;
    ui.swap_lvl = (uint8_t)lvl;
    stage_pending(sc_art_on_screen(sc_art_box(stage_frame(ui.stage_npc)), sc_art_cam_view(m)));
    return 1;
}
/* The camera's zooms and the bars (the header, its meter, the HUD): their see-through is the backdrop as it stands
 * still, so a zoom would leave it behind. Before a zoom they fade to solid black (BARS_STEP levels each BARS_MS), the
 * zoom held till then; once the camera is back wide and at rest they fade back to their see-through */
#define BARS_MS 35u
#define BARS_STEP 2u
static void header(uint32_t now);
static int bars_turn(uint32_t want, int trick, uint32_t now)   /* 1: a step drawn (the camera held this pass); trick: a
                                                                 * trick's zoom (art.h sc_art_cam_rule): to black at once */
{
    const sc_art_cam *m = &ui.stage_cam;
    const int zw = cam_zoomed(want), zc = cam_zoomed(m->from) || cam_zoomed(m->to);
    uint32_t d = ui.bars_dark;
    if (zw && !zc && d < 16u) d = trick ? 16u : d + BARS_STEP > 16u ? 16u : d + BARS_STEP;
    else if (!zw && !zc && d && !sc_art_trick_cool(&ui.cam_trick, now)) d = d > BARS_STEP ? d - BARS_STEP : 0u;   /* (dark through
                                                    the cooldown: the next trick's zoom needs no step) */
    else return 0;
    if (!trick && now - ui.bars_t < BARS_MS) return zw;   /* (between its steps: a zoom still held; back: the rest goes on) */
    ui.bars_t = now;
    ui.bars_dark = (uint8_t)d;
    header(now);
    stage_hud();
    return 1;
}
/* the match won: Player1 walks left to centre stage (HOME's walk, a stride a step), its face (standing) on the stage's
 * middle, then the close-up centred on it; 1 a step drawn */
#define P1_WALK_PX_MS 70u                    /* its pace: px per second / 1000 * 1000 (8.5 px a SC_HOME_WALK_MS step) */
static int p1_centre_walk(uint32_t now)
{
    const uint32_t i = SC_ART_PLAYER1;
    const sc_art_rect was = stage_box(i, stage_frame(i));
    uint32_t t, pos;
    int32_t dx;
    if (!ui.p1_walk_t) {                     /* its goal: the face's centre (standing) on the stage's middle */
        const sc_art_rect b = sc_art_box(SC_ART_FRAMES + SC_HOME_STANDING);
        const int32_t face = (b.x0 + b.x1) / 2 + SC_ART_P1_FACE_DX;
        ui.p1_goal = (int16_t)(face > SC_ART_W / 2 ? SC_ART_W / 2 - face : 0);
        ui.p1_walk_t = now ? now : 1u;
        if (!ui.p1_goal) { ui.final_turn = 3, ui.final_turn_t = now; return 0; }
        ui.cast[i].clip = SC_ART_PLAYER1_WALK, ui.cast[i].pos = 0;
    }
    t = ms_since(now, ui.p1_walk_t);
    dx = -(int32_t)(t * P1_WALK_PX_MS / 1000u);
    pos = t / SC_HOME_WALK_MS % sc_art_clip_of(i, SC_ART_PLAYER1_WALK)->frame_count;
    if (dx <= ui.p1_goal) {                  /* there: its idle, the turnaround next */
        dx = ui.p1_goal;
        ui.cast[i].clip = SC_ART_IDLE[i], ui.cast[i].pos = 0, ui.cast[i].due = now + stage_step_ms(i);
        ui.final_turn = 3, ui.final_turn_t = now;
    } else if (dx == sc_art_p1_cdx && pos == ui.cast[i].pos)
        return 0;
    else
        ui.cast[i].pos = (uint8_t)pos;
    sc_art_p1_cdx = (int16_t)dx;
    stage_pending(sc_art_on_screen(sc_art_join(was, stage_box(i, stage_frame(i))), sc_art_cam_view(&ui.stage_cam)));
    return 1;
}
/* DUB VISION (ui/dubvis.h): in DUB VERSION, while an echo or a reverb tail rings, the venue melts into a feedback
 * picture behind the NPC. A throw (echo PUSH / HOLD, reverb THROW, a send pushed past its knob: the player's or the
 * NPC's dub) brings it in; it fades as the tail would: the echo's by its repeats (head 1's time, FEEDBACK), the
 * reverb's by its DECAY, at once when either sleeps. A ring flies out at each echo repeat, the reverb sparks and warps,
 * the beat draws a wave. ~20 frames a second, the stage painted whole each (a band a pass); off: no cost */
#define DV_FRAME_MS 33u                      /* (~30 frames a second: 50 before) */
#define HOME_DV_FRAME_MS 66u                 /* HOME's, blended over the clearing (user): a frame's ~30 ms of LCD sends,
                                              * its bands and Player1's between (hw, 8C53AFAA: a blit 5-16 ms a band) */
#define MEGA_DRIFT_PX 3                      /* the zoomed camera's drift: world px, across (half that up and down) */
#define MEGA_DRIFT_X_MS 7000u
#define MEGA_DRIFT_Y_MS 9000u
#define DV_FULL 65536u
static sc_dubvis dvis;                   /* 9.5 KB .bss: DUB VISION's, the map's party light's, ENERGY FX's (one at a time) */
static uint8_t dvis_owner;               /* its user now: 1 DUB VISION, 2 the map, 3 ENERGY FX (another's: begun anew) */
static struct {
    uint32_t e_echo, e_verb;             /* the tails, Q16 of full */
    uint8_t kick_mel;                    /* the kick a melodica note's (HOME: Player1 up first, kept up till it fades) */
    uint32_t e_kick, kick_t;             /* a trick's, a combo's, a melodica note's (HOME, FOREST SOUND: dv_kick), Q16;
                                          * its stamp (held full DV_KICK_HOLD_MS from it) */
    uint32_t at, ring_at, frames;
    uint8_t a, beat, on, seed;           /* the blend 0..32; the clock's beat last seen; up; the venue's colours */
} dv;
static void dv_post(uint16_t *dst, sc_art_rect r) { sc_dv_blend(&dvis, dst, r.x0, r.y0, r.x1, r.y1, dv.a); }
/* FOREST SOUND (DUB VERSION's hidden mode, the whole crew beaten): on HOME's clearing, the three camps' sound systems
 * cut into their cabinets (rects of the venues' own backdrops, cut on the way in: no new art) and stacked anew as one,
 * jumbled, each flying in and locking Voltron-style, bottom up; then the crew fades in round it. Wide: the clearing;
 * zoomed (a trick's, a melodica's), DUB VISION over black fades in as the header and footer go dark (ui.bars_dark).
 * The cut pieces: in the pool (MEGA_PX_BYTES), drawn through the camera. Then the crew takes turns (mega_turn) */
typedef struct { uint8_t v, sx, sy, w, h, dx, dy; int16_t fx, fy; } mega_part;   /* venue, its rect; its place in
                                              * the stack (world = the backdrop's px); where it flies in from */
static const mega_part MEGA_PART[] = {        /* (bottom up: the order they lock in; in from the left or the right
                                              * at their own height, the camera's view kept): a centre tower (bins,
                                              * woofers, the orange cluster, two woofers, the CLASH banner) between two */
    {0, 30, 151, 85, 30, 78, 160, -100, 160}, {1, 15, 92, 26, 58, 52, 132, -60, 132}, {2, 19, 95, 31, 55, 163, 135, 260, 135},
    {0, 30, 124, 85, 27, 78, 133, 260, 133}, {0, 61, 101, 30, 22, 50, 110, -60, 110}, {0, 60, 60, 30, 34, 163, 101, 260, 101},
    {2, 21, 40, 88, 35, 76, 98, -100, 98},    {1, 41, 80, 59, 40, 91, 58, 260, 58},   {1, 45, 22, 50, 28, 96, 30, -60, 30} };
#define MEGA_PARTS (sizeof MEGA_PART / sizeof MEGA_PART[0])
#define MEGA_PX_BYTES 8365u                  /* the pieces' pixels, 4 bpp, (w + 1) / 2 a row */
#define MEGA_STEP_MS 300u                    /* a piece's start after the last's */
#define MEGA_FLY_MS 700u                     /* its flight */
_Static_assert(MEGA_PARTS * MEGA_STEP_MS + MEGA_FLY_MS <= MEGA_IN_MS, "the stack locked before the crew fades in");
static uint8_t mega_px[MEGA_PX_BYTES] PLAT_POOL;
static uint8_t mega_cut_ok, mega_shake;
static void mega_cut(void)               /* the pieces cut from the venues (each unpacked into the backdrop buffer in
                                          * turn: under the smoke-out; HOME's clearing unpacked after, stage_bg_sync) */
{
    uint32_t at = 0;
    mega_cut_ok = 1;
    for (uint32_t v = 0; v < SC_CLASH_BGS; v++) {
        if (!sc_art_unpack_z(home_mem.img, sizeof home_mem.img, &SC_CLASH_BG_PACK[v], SC_CLASH_BG_Z)) mega_cut_ok = 0;
        for (uint32_t k = 0, o = 0; k < MEGA_PARTS; k++) {
            const mega_part *m = &MEGA_PART[k];
            const uint32_t st = (m->w + 1u) / 2u;
            if (m->v == v)
                for (uint32_t y = 0; y < m->h; y++)
                    for (uint32_t x = 0; x < m->w; x++) {
                        const uint32_t c = sc_art_px(home_mem.img + (m->sy + y) * (SC_ART_W / 2u), m->sx + x);
                        uint8_t *d = mega_px + o + y * st + x / 2u;
                        *d = (uint8_t)(x & 1u ? (*d & 0xF0u) | c : (*d & 0x0Fu) | c << 4);
                    }
            o += st * m->h;
            if (v == 0u && k + 1u == MEGA_PARTS) at = o;
        }
    }
    if (at > MEGA_PX_BYTES) mega_cut_ok = 0;
    home_mem.img_ok = 0;                     /* (the clearing next: stage_bg_sync) */
}
static int32_t mega_ease(uint32_t t, uint32_t dur)   /* 0..256 along a fly-in: fast, then settled (a little past: the lock) */
{
    if (t >= dur) return 256;
    const int32_t u = (int32_t)(t * 256u / dur), e = 256 - (256 - u) * (256 - u) / 256;
    return e + (u > 192 ? (256 - u) * (u - 192) / 64 : 0);
}
static int32_t mega_bump(void)           /* the stack on the bass (live): px up */
{
    const uint32_t lv = sc_meter_rms(&sc_eng.bus.post) / 1500u;
    return ui.mega == 2u ? (int32_t)(lv > 3u ? 3u : lv) : 0;
}
#ifdef PLAT_HOST
static uint32_t mega_turns, mega_overlap, mega_kicks;   /* (the host checks: FOREST SOUND's turns passed; a note or trick out of its turn) */
#define MEGA_COUNT(v) ((v)++)
#else
#define MEGA_COUNT(v) ((void)0)
#endif
static int32_t mega_sin(uint32_t p)      /* p a turn in 65536: a sine, -256..256 (parabolic) */
{
    const int32_t x = (int32_t)(p & 0xFFFFu) - 32768, y = x < 0 ? -x : x;   /* (x -32768..32767) */
    return (int32_t)(((int64_t)-x * (32768 - y)) >> 21);
}
static int mega_latch(uint32_t now)      /* FOREST SOUND's frame, once a DUB VISION frame: its clock, the stack's bounce,
                                          * shake and cones, the camera's drift (zoomed). 1: the cones moved */
{
    static uint32_t beat_seen;
    const int8_t cone0 = megaf.cone;
    int32_t a = megaf.cone;
    megaf.t = now - ui.mega_t, megaf.bump = (int8_t)(dv.a ? mega_bump() : 0);   /* (the bass bounce zoomed only: wide,
                                              * a whole repaint a frame, the crew's frames late behind it) */
    megaf.sh = (int8_t)(mega_shake ? (mega_shake & 1u ? 2 : -2) : 0);
    if (mega_shake) mega_shake--;
    if (ui.mega == 2u) a = cone_ring(a, &beat_seen);   /* (the woofers on the beat: the venues' own, cone_turn) */
    else a = 0;
    if (a == CONE_A) MEGA_COUNT(mega_kicks);
    megaf.cone = (int8_t)a;
    sc_art_bg_skip = (uint8_t)(dv.a >= 32u);   /* (zoomed whole: the clearing and stack all under DUB VISION) */
    {   /* the camera's drift, zoomed: slow, sub-pixel, as much as DUB VISION is in (0 wide) */
        const int32_t k = (int32_t)dv.a;
        sc_art_nudge_x16 = mega_sin(now * 65536u / MEGA_DRIFT_X_MS) * MEGA_DRIFT_PX * k / 32 * 256;
        sc_art_nudge_y16 = mega_sin(now * 65536u / MEGA_DRIFT_Y_MS) * MEGA_DRIFT_PX * k / 64 * 256;
    }
    return megaf.cone != cone0;
}
static void mega_cone_paint(void)        /* the stack's cones again (each piece's, their rects joined), wide */
{
    const sc_art_view vw = sc_art_cam_view(&ui.stage_cam);
    for (uint32_t k = 0; k < MEGA_PARTS; k++) {
        const mega_part *m = &MEGA_PART[k];
        sc_art_rect u = {0, 0, 0, 0};
        for (uint32_t q = 0; q < VENUE_CONES[m->v].n; q++) {
            const sc_art_cone *c = &VENUE_CONES[m->v].c[q];
            if (c->x <= m->sx || c->x >= m->sx + m->w || c->y <= m->sy || c->y >= m->sy + m->h) continue;
            const int32_t x = m->dx + c->x - m->sx, y = m->dy + c->y - m->sy - megaf.bump;
            const sc_art_rect w = {x - c->r - 1, y - c->r - 1, x + c->r + 2, y + c->r + 2};
            u = u.x1 > u.x0 ? sc_art_join(u, w) : w;
        }
        if (u.x1 > u.x0) stage_owe(sc_art_on_screen(u, vw));
    }
}
static void mega_post(uint16_t *dst, sc_art_rect r)   /* the stage's band over the clearing: the stack, then DUB VISION
                                              * by the bars' dark (zoomed: all of it, over black) */
{
    const uint32_t t = ui.mega == 1u ? megaf.t : MEGA_IN_MS;
    const int32_t bump = megaf.bump, sh = megaf.sh;
    const sc_art_view vw = sc_art_cam_view(&ui.stage_cam);
    const int32_t ca = megaf.cone;
    if (mega_cut_ok && !sc_art_bg_skip)      /* (zoomed whole: DUB VISION over all of it, nothing under drawn) */
        for (uint32_t k = 0, o = 0; k < MEGA_PARTS; o += (MEGA_PART[k].w + 1u) / 2u * MEGA_PART[k].h, k++) {
            const mega_part *m = &MEGA_PART[k];
            const sc_art_cone *cn = VENUE_CONES[m->v].c;
            const uint32_t ncn = ca ? VENUE_CONES[m->v].n : 0u;
            const uint32_t st = k * MEGA_STEP_MS, stride = (m->w + 1u) / 2u;
            if (t < st) continue;
            const int32_t e = mega_ease(t - st, MEGA_FLY_MS);
            const int32_t wx = m->fx + (m->dx - m->fx) * e / 256 + sh, wy = m->fy + (m->dy - m->fy) * e / 256 - bump;
            sc_art_rect b = sc_art_on_screen((sc_art_rect){wx, wy, wx + m->w, wy + m->h}, vw);
            if (b.x0 < r.x0) b.x0 = r.x0;
            if (b.x1 > r.x1) b.x1 = r.x1;
            if (b.y0 < r.y0) b.y0 = r.y0;
            if (b.y1 > r.y1) b.y1 = r.y1;
            for (int32_t y = b.y0; y < b.y1; y++) {
                const int32_t v = ((vw.y16 + (y - SC_ART_TOP) * vw.step) >> 16) - wy;
                if (v < 0 || v >= m->h) continue;
                const uint8_t *row = mega_px + o + (uint32_t)v * stride;
                uint16_t *d = dst + (y - r.y0) * (r.x1 - r.x0) - r.x0;
                int lens = 0;                /* (a cone over this row: its lens, as the venues' own, cone_turn) */
                for (uint32_t q = 0; q < ncn; q++)
                    lens |= m->sy + v > cn[q].y - cn[q].r && m->sy + v < cn[q].y + cn[q].r;
                for (int32_t x = b.x0; x < b.x1; x++) {
                    const int32_t u = ((vw.x16 + x * vw.step) >> 16) - wx;
                    if (u < 0 || u >= m->w) continue;
                    if (lens) {
                        uint32_t q;
                        for (q = 0; q < ncn; q++) {
                            const int32_t dx = m->sx + u - cn[q].x, dy = m->sy + v - cn[q].y, r2 = (int32_t)cn[q].r * cn[q].r;
                            const int32_t d2 = dx * dx + dy * dy;
                            if (d2 >= r2) continue;
                            const int32_t kk = 256 - ca * (r2 - d2) / r2;
                            const int32_t nu = cn[q].x + (dx * kk + (dx < 0 ? -128 : 128)) / 256 - m->sx;
                            const int32_t nv = cn[q].y + (dy * kk + (dy < 0 ? -128 : 128)) / 256 - m->sy;
                            if (nu >= 0 && nu < m->w && nv >= 0 && nv < m->h) {
                                d[x] = SC_ART_PAL[sc_art_px(mega_px + o + (uint32_t)nv * stride, (uint32_t)nu)];
                                break;
                            }
                        }
                        if (q < ncn) continue;
                    }
                    d[x] = SC_ART_PAL[sc_art_px(row, (uint32_t)u)];
                }
            }
        }
    if (dv.a) sc_dv_mix(&dvis, dst, r.x0, r.y0, r.x1, r.y1, dv.a);
}
static uint32_t mega_bar(void);
static void mega_sync(void);
static void mega_turn(uint32_t now)      /* stage_turn's: FOREST SOUND owed, assembling, its turns */
{
    const sc_clash *cl = &sc_eng.clash;
    if (ui.mega_due && !unl_owed && !note.up && ui.page && !ui.map && !ui.final_up && !smk.on && !ui.arp
        && (cl->state == SC_CLASH_IDLE || cl->state == SC_CLASH_DONE)) {   /* the crew's last beaten, its match's card gone */
        ui.mega_due = 0;
        ui.arp_cur = MEGA_CARD;
        page_go(PAGE_DUB, PG_ARP);
        return;
    }
    if (!ui.mega) return;
    if (ui.mega == 2u && (ui.baton <= MEGA_P1 ? ui.bars_dark : 0u) != mega_slid) {   /* (the slide on: placed again, the
                                              * stage whole: DUB VISION's frame paints it) */
        mega_place();
        ui.stage_pend = (sc_art_rect){0, SC_ART_MTR1, 240, STAGE_HUD_Y};
    }
    if (ui.mega == 2u)                       /* the crew breathing: a change, its box again (old and new) */
        for (uint32_t c = 0; c < SC_ART_CHARS; c++) {
            const uint8_t b = (uint8_t)(music_on() && sc_eng.clock.bpm_x100
                                        ? (sc_eng.clock.tick + c * 3u + SC_PPQN / 4u) / (SC_PPQN / 2u) & 1u : 0u);
            if (b == mega_br[c]) continue;
            const sc_art_rect was = stage_box(c, stage_frame(c));
            mega_br[c] = b;
            mega_place();
            stage_pending(sc_art_on_screen(sc_art_join(was, stage_box(c, stage_frame(c))), sc_art_cam_view(&ui.stage_cam)));
        }
    {   /* Player1's HOME frames: a change, its box again (old and new) */
        static uint32_t seen;
        sc_bob_tick(&ui.home_bob, now);
        const uint32_t f = mega_p1_frame();
        if (f != seen) {
            const sc_art_rect was = seen ? stage_box(SC_ART_PLAYER1, seen) : stage_box(SC_ART_PLAYER1, f);
            stage_pending(sc_art_on_screen(sc_art_join(was, stage_box(SC_ART_PLAYER1, f)), sc_art_cam_view(&ui.stage_cam)));
            seen = f;
        }
    }
    if (ui.mega == 1u) {
        const uint32_t t = now - ui.mega_t;
        static uint16_t landed;              /* (each piece's lock: the stack shaken a moment) */
        if (t < 50u) landed = 0;
        for (uint32_t i = 0; i < MEGA_PARTS; i++)
            if (t >= i * MEGA_STEP_MS + MEGA_FLY_MS && !(landed >> i & 1u)) landed |= (uint16_t)(1u << i), mega_shake = 4;   /* (4 frames)*/
        if (t >= MEGA_IN_MS + MEGA_FADE_MS) {
            ui.mega = 2, ui.mega_bar0 = mega_bar(), ui.mega_n = 0, ui.baton = MEGA_NONE;
            ui.stage_pend = (sc_art_rect){0, SC_ART_MTR1, 240, STAGE_HUD_Y};
        }
        return;                              /* (its frames: DUB VISION's, dv_turn) */
    }
    mega_sync();
}
static uint32_t dv_fade(uint32_t e, uint32_t dt, uint32_t tau)   /* e x (1 - dt / tau), floored */
{
    return dt >= tau ? 0u : (uint32_t)((uint64_t)e * (tau - dt) / tau);
}
static int dv_thrown(void)
{
    const sc_echo *ec = &sc_eng.echo;
    const sc_reverb *rv = &sc_eng.reverb;
    return ec->push || ec->held || rv->thrown || sc_ramp_gain(&ec->send) > ec->send_set + 4096
           || sc_ramp_gain(&rv->send) > rv->send_set + 4096;
}
static int mega_open(void);
static int home_on(void);
static int dv_home_here(void);
#define DV_KICK_HOLD_MS 3000u            /* a kick: DUB VISION on, full, this long (user: 3 s) */
#define DV_KICK_MS 300u                  /* ...then its fade (its tau) */
#define DV_MEGA_KICK 24u                 /* FOREST SOUND wide: a kick's level (of 32: the stack kept behind it) */
static void dv_kick(int mel)             /* a trick, a combo or a melodica note (mel): DUB VISION up (HOME unlocked, FOREST SOUND) */
{
    if (ui.mega || dv_home_here()) dv.e_kick = DV_FULL, dv.kick_t = plat_ms() | 1u, dv.kick_mel |= (uint8_t)!!mel;
}
static int dv_home_here(void)            /* HOME's DUB VISION: FOREST SOUND unlocked (the bonus), the clearing up */
{
    return sc_ok && !ui.page && !ui.map && home_on() && ui.home_up && !smk.on && !intro_on() && mega_open();
}
#define HOME_DV_GAIN 340u                /* HOME: the picture's brightness (Q8: 1.33x, user: more intense) */
#define HOME_DV_LIFT 384u                /* ...the music's level fed it (Q8: 1.5x) */
#define HOME_DV_DOWN 4u                  /* HOME: its fade out, a frame's step (of 32: ~0.25 s) */
static int home_standing(void)           /* HOME: Player1 on its feet (standing's loop, the melodica up or played) */
{
    const uint32_t p = ui.home_pos % SC_HOME_SEQ_LEN;
    return (p >= SC_HOME_STANDING && p < SC_HOME_SITDOWN) || p >= SC_HOME_RAISE;
}
static int home_dv_hold(void)            /* HOME: DUB VISION wanted or up: Player1 kept standing (sat again after it) */
{
    if (dv.kick_mel && !dv.a && !dv.kick_t) dv.kick_mel = 0;   /* (the melodica's over, faded: sat again) */
    return dv_home_here() && dv.kick_mel && (dv.a || dv.kick_t);
}
static void home_dv_post(uint16_t *dst, sc_art_rect r)   /* HOME: the picture over the clearing (its stage rows only) */
{
    const int32_t y0 = r.y0 > SC_ART_TOP ? r.y0 : SC_ART_TOP, y1e = SC_ART_TOP + (int32_t)SC_HOME_BG_H;
    const int32_t y1 = r.y1 < y1e ? r.y1 : y1e;
    if (y0 >= y1) return;
    sc_dv_blend_rows(&dvis, dst + (y0 - r.y0) * (r.x1 - r.x0), r.x0, y0, r.x1, y1, dv.a, SC_ART_TOP, (int32_t)SC_HOME_BG_H);   /* (all
                                              * its rows: the stage's 168 left the last 40 a texel row smeared down) */
}
static void header(uint32_t now);
static void home_dv_look(uint32_t now)   /* VERSION's look on HOME (user): the picture through the clearing, bright texels
                                          * over it, dark ones letting it show (sc_dv_blend's); no fade to black, the bars
                                          * as ever (their rows without it: home_bar_draw_to) */
{
    (void)now;
    sc_home_bg_post = dv.a ? home_dv_post : 0;
}
static sc_art_rect home_wrap;            /* HOME: a whole repaint's top, owed after the rest (home_dv_whole) */
static void home_dv_whole(void)          /* HOME whole, for DUB VISION's frame: on down from a repaint part way, its top after */
{
    const int32_t fb = strip_bot() < SC_ART_TOP + (int32_t)SC_HOME_BG_H ? strip_bot() : SC_ART_TOP + (int32_t)SC_HOME_BG_H;
    const int32_t ft = strip_top() > SC_ART_TOP ? strip_top() : SC_ART_TOP;   /* (the header's foot: it too owed nothing) */
    const sc_art_rect w = {0, ft, 240, fb}, q = ui.home_pend;   /* (down to the footer's top only: the picture is
                                              * not under the footer, so its frames owe the footer nothing: past it, every
                                              * frame redrew the footer whole, its stutter) */
    if (q.y0 < q.y1 && q.y0 > w.y0 && q.y0 < w.y1) {
        const sc_art_rect top = {0, w.y0, 240, q.y0};
        home_wrap = home_wrap.y0 < home_wrap.y1 ? sc_art_join(home_wrap, top) : top;
        ui.home_pend = (sc_art_rect){0, q.y0, 240, w.y1 > q.y1 ? w.y1 : q.y1};
    } else ui.home_pend = w;
}
static void dv_off(void)
{
    if (home_bars_dark) home_bars_dark = 0, ui.redraw = 1, ui.tips_dirty = 1;
    sc_home_bg_skip = 0, sc_home_zoom = 256, sc_home_zoom_cx = -1;
    if (dv.on) dv.on = 0, dv.a = 0, sc_art_bg_post = 0, sc_home_bg_post = 0, dv.e_echo = dv.e_verb = dv.e_kick = dv.kick_t = 0, dv.kick_mel = 0;
    sc_art_bg_skip = 0, sc_art_nudge_x16 = sc_art_nudge_y16 = 0, megaf.cone = 0;   /* (FOREST SOUND's: off with it) */
}
static void dv_turn(uint32_t now)        /* stage_turn's: a frame due, the stage painted whole */
{
    const int home = dv_home_here();         /* (HOME: FOREST SOUND unlocked, the bonus: VERSION's, behind Player1) */
    const int here = home || (sc_ok && ui.page && ui.arp == ARP_DUB && !smk.on);   /* (FOREST SOUND too: its backdrop, whole) */
    const sc_echo *ec = &sc_eng.echo;
    const sc_reverb *rv = &sc_eng.reverb;
    if (!here) { dv_off(); return; }
    if (!dv.on || dvis_owner != 1u) { dv.on = 1, dv.at = now, dv.seed = (uint8_t)(home ? 3u : ui.arp_npc);
                                          sc_dv_init(&dvis, dv.seed); dvis_owner = 1; }   /* (the hue sweep: all colours, user) */
    if (ms_since(now, dv.at) < (home ? HOME_DV_FRAME_MS : DV_FRAME_MS)) return;
    if (home && ui.home_pend.y0 < ui.home_pend.y1) return;   /* (HOME: the last frame sent whole first: one rolled on
                                              * over a part-sent one showed its bands, hw) */
    {
        const uint32_t dt = ms_since(now, dv.at);
        const uint32_t head = (uint32_t)(ec->m / 44.1f) + 1u;   /* head 1's time, ms */
        const int32_t fb = sc_ramp_gain(&ec->fb);               /* Q14 */
        const uint32_t tau_e = fb >= 16000 ? 8000u : head * 16384u / (uint32_t)(16384 - (fb > 0 ? fb : 0)) + 200u;
        const uint32_t tau_r = 400u + rv->par[0] * 30u;
        sc_dv_in in = {0, 0, 0, 0, 0, dv.seed};
        uint32_t want, lv;
        dv.at = now;
        if (dv_thrown()) dv.e_echo = dv.e_verb = DV_FULL;
        else {
            dv.e_echo = ec->asleep ? dv.e_echo / 2u : dv_fade(dv.e_echo, dt, tau_e > 8000u ? 8000u : tau_e);
            dv.e_verb = rv->idle >= rv->idle_n ? dv.e_verb / 2u : dv_fade(dv.e_verb, dt, tau_r);
        }
        if (dv.kick_t && ms_since(now, dv.kick_t) < DV_KICK_HOLD_MS) dv.e_kick = DV_FULL;
        else dv.kick_t = 0, dv.e_kick = dv_fade(dv.e_kick, dt, DV_KICK_MS);
        if (ui.mega) {                       /* (zoomed: over black, bars dark; wide: a kick's, the stack behind it) */
            const uint32_t k = dv.e_kick * DV_MEGA_KICK / DV_FULL;
            want = ui.bars_dark * 2u > k ? ui.bars_dark * 2u : k;
        } else {
            uint32_t e = dv.e_echo > dv.e_verb ? dv.e_echo : dv.e_verb;
            if (dv.e_kick > e) e = dv.e_kick;
            want = e * 32u / DV_FULL;
        }
        {
            const uint8_t was = dv.a;
            if (home && dv.kick_mel && !home_standing()) {   /* (a trick's, a combo's, a throw's: sat, at the FM-1) */  /* HOME: Player1 up first (home_dv_hold: stood up), then the fade in; the
                                              * kick's 3 s from there */
                want = 0;
                if (dv.kick_t) dv.kick_t = now | 1u, dv.e_kick = DV_FULL;
            }
            dv.a = (uint8_t)(ui.mega ? want : want > dv.a ? (dv.a + 8u < want ? dv.a + 8u : want)
                             : home && dv.a > want + HOME_DV_DOWN ? dv.a - HOME_DV_DOWN : want);   /* (HOME: faded out, then sat) */
            if (ui.mega == 2u && !dv.a && !was) {   /* (FOREST SOUND wide: the stage still, nothing to repaint but the
                                              * crew's own boxes and the cones; DUB VISION hidden, held: the time theirs) */
                sc_art_bg_post = mega_post;
                if (mega_latch(now)) mega_cone_paint();
                return;
            }
        }
        if (home) {                          /* HOME's: its scene whole again, in its own bands (home_turn's) */
            if (!dv.a && !sc_home_bg_post) return;   /* (off, and the clearing already repainted clean) */
            {                                /* (HOME's harder, user: a kick drives it as a throw would, the level lifted) */
                const uint32_t ee = dv.e_kick > dv.e_echo ? dv.e_kick : dv.e_echo, ev = dv.e_kick * 3u / 4u > dv.e_verb ? dv.e_kick * 3u / 4u : dv.e_verb;
                in.echo = (uint16_t)(ee >> 8), in.verb = (uint16_t)(ev >> 8);
                lv = sc_meter_rms(&sc_eng.bus.post) * 256u * HOME_DV_LIFT / 6000u / 256u;
                in.level = (uint16_t)(lv > 256u ? 256u : lv);
                if (ee > DV_FULL / 16u && ms_since(now, dv.ring_at) >= (dv.e_kick ? head / 2u + 1u : head))
                    dv.ring_at = now, in.ring = (uint8_t)(ee * 255u / DV_FULL);
            }
            if (sc_eng.cauto.beat != dv.beat) dv.beat = sc_eng.cauto.beat, in.beat = 1;
            dvis.gain = HOME_DV_GAIN;
            sc_dv_step(&dvis, &in);
            dv.frames++;
            home_dv_look(now);
            home_dv_whole();
            return;
        }
        if (!dv.a && !sc_art_bg_post && !ui.mega) return;  /* (off, and the venue already repainted clean) */
        in.echo = (uint16_t)(dv.e_echo >> 8), in.verb = (uint16_t)(dv.e_verb >> 8);
        lv = sc_meter_rms(&sc_eng.bus.post) * 256u / 6000u;
        in.level = (uint16_t)(lv > 256u ? 256u : lv);
        if (dv.e_echo > DV_FULL / 16u && ms_since(now, dv.ring_at) >= head) dv.ring_at = now, in.ring = (uint8_t)(dv.e_echo * 255u / DV_FULL);
        if (sc_eng.cauto.beat != dv.beat) dv.beat = sc_eng.cauto.beat, in.beat = 1;
        sc_dv_step(&dvis, &in);
        dv.frames++;
        sc_art_bg_post = ui.mega ? mega_post : dv.a ? dv_post : 0;  /* (0: this last paint the venue alone again) */
        if (ui.mega) mega_latch(now);        /* (FOREST SOUND's frame latched with it) */
        ui.stage_pend = (sc_art_rect){0, SC_ART_MTR1, 240, STAGE_HUD_Y};
    }
}
/* ENERGY FX (ui/energy.h): the attacks' throws, stomps and speaker waves and the DUBPLATE SLAM drawn as light on
 * DUB VISION's field (its buffers: never both) over the stage, CLASH's (not HOME's, not VERSION's: DUB VISION's own
 * field there, the slam thrown into it). An effect fired (efx_fire) becomes one of these: its path in the world, through
 * the camera each frame. A frame each EN_MS: the field stepped, the light's box (and the last one) repainted, a band a
 * pass. CC 46 >= 64: the old code-drawn effects instead (an A / B) */
#define EN_MS 33u
typedef struct { uint8_t on, type, scr; int16_t x0, y0, x1, y1, px, py; uint32_t t0, dur; } en_fx;
static en_fx enx[SC_EN_MAX];
static struct {
    uint32_t at, frames, slams;
    sc_en_box lit;                           /* the field's lit box now (texels) */
    sc_art_rect was;                         /* ...on the screen last frame (repainted with the new) */
    sc_art_rect pend;                        /* its repaint owed: a band a pass, its own (the stage's steps not held up) */
    uint8_t scheme, live;
} en;
static int en_can(void) { return !sc_eng.fx_old && ui.page && ui.stage && ui.stage_up && !ui.map && !ui.arp && !dv.on; }
static void en_post(uint16_t *dst, sc_art_rect r) { sc_en_add(&dvis, dst, r.x0, r.y0, r.x1, r.y1, en.lit); }
static void en_take(void)                    /* the field ENERGY FX's: dark, its scheme */
{
    if (dvis_owner == 3u) return;
    for (uint32_t k = 0; k < SC_DV_W * SC_DV_H; k++) dvis.px[0][k] = dvis.px[1][k] = 0;
    dvis_owner = 3, en.lit = (sc_en_box){0, 0, 0, 0}, en.was = (sc_art_rect){0, 0, 0, 0};
}
static void en_q4(const en_fx *f, int32_t wx, int32_t wy, int16_t *tx, int16_t *ty)   /* world (or screen) px to texels Q4 */
{
    int32_t sx = wx, sy = wy;
    if (!f->scr) {
        const sc_art_view v = sc_art_cam_view(&ui.stage_cam);
        sx = ((wx << 16) - v.x16) / v.step, sy = SC_ART_TOP + ((wy << 16) - v.y16) / v.step;
    }
    *tx = (int16_t)(sx * 16 / (int32_t)SC_DV_SCALE), *ty = (int16_t)((sy - SC_DV_Y0) * 16 / (int32_t)SC_DV_SCALE);
}
static int en_fire(uint32_t type, uint32_t scheme, int32_t x0, int32_t y0, int32_t x1, int32_t y1, uint32_t ms, int scr)
{
    for (uint32_t i = 0; i < SC_EN_MAX; i++) {
        en_fx *f = &enx[i];
        if (f->on) continue;
        en_take();
        *f = (en_fx){1, (uint8_t)type, (uint8_t)(scr != 0), (int16_t)x0, (int16_t)y0, (int16_t)x1, (int16_t)y1, 0, 0,
                     plat_ms(), ms ? ms : 1u};
        en_q4(f, x0, y0, &f->px, &f->py);
        if (scheme != en.scheme || !en.live) sc_en_palette(dvis.pal, scheme);
        en.scheme = (uint8_t)scheme;
        return (int)i;
    }
    return -1;
}
static int en_from_efx(uint32_t kind, int32_t x0, int32_t y0, int32_t x1, int32_t y1, uint32_t ms)   /* efx_fire's: 1 taken */
{
    const uint32_t who = efx_who;
    const uint32_t sch = who == 0u ? SC_EN_RASTA : SC_EN_LIME + (who - 1u) % 3u;
    if (!en_can()) return 0;
    if (kind == SC_FX_DUBPLATE || kind == SC_FX_BLAST) return en_fire(SC_EN_BOLT, sch, x0, y0, x1, y1, ms, 0) >= 0;
    if (kind == SC_FX_SHOCK) return en_fire(SC_EN_CANNON, SC_EN_BASS, x0, y0, x1, y1, ms, 0) >= 0;
    if (kind == SC_FX_PULSE) return en_fire(SC_EN_PULSE, sch, x0, y0, x1, y1, ms, 0) >= 0;
    return 0;
}
static void en_slam_dv(void)                 /* the slam in VERSION: thrown into DUB VISION's own field (a flash, rings) */
{
    uint8_t *p = dvis.px[dvis.cur];
    for (uint32_t k = 0; k < SC_DV_W * SC_DV_H; k++) if (p[k] < 150u) p[k] = 150u;
    sc_en_ring(p, (int32_t)SC_DV_W * 8, (int32_t)SC_DV_H * 8, 160, 120, 255u);
    sc_en_ring(p, (int32_t)SC_DV_W * 8, (int32_t)SC_DV_H * 8, 320, 240, 255u);
    dv.e_echo = DV_FULL;                     /* (up: its blend in at once) */
}
static void en_turn(uint32_t now)        /* stage_turn's: a frame due, the light's box repainted */
{
    uint32_t i, n = 0;
    sc_en_emit em[SC_EN_MAX];
    if (sc_eng.slams != en.slams) {          /* a DUBPLATE SLAM taken: the stage shocked */
        en.slams = sc_eng.slams;
        if (dv.on && dvis_owner == 1u && !sc_eng.fx_old) en_slam_dv();
        else if (en_can()) en_fire(SC_EN_SLAM, SC_EN_GOLD, 120, SC_ART_TOP + 84, 120, SC_ART_TOP + 84, 900u, 1);
    }
    if (!en_can() || dvis_owner != 3u) {     /* (off the stage, or the field another's: dropped) */
        for (i = 0; i < SC_EN_MAX; i++) enx[i].on = 0;
        if (sc_art_fg_post) sc_art_fg_post = 0;
        en.live = 0, en.lit = (sc_en_box){0, 0, 0, 0}, en.was = en.pend = (sc_art_rect){0, 0, 0, 0};
        return;
    }
    if (en.pend.y0 < en.pend.y1) {          /* the last frame's repaint: a band now */
        const uint32_t t0 = stage_t0();      /* (bands on, BAND_MS a pass) */
        do {
            sc_art_rect r = sc_art_band(en.pend, en.pend.y0);
            en.pend.y0 = r.y1;
            if (scene_clip(&r)) { stage_paint(r); overlays_into(r); cv_blit((uint32_t)r.x0, (uint32_t)r.y0); }
        } while (en.pend.y0 < en.pend.y1 && plat_ms() - t0 < BAND_MS);
        return;                              /* (the next frame once it is all drawn) */
    }
    if (ms_since(now, en.at) < EN_MS) return;
    for (i = 0; i < SC_EN_MAX; i++) {
        en_fx *f = &enx[i];
        if (!f->on) continue;
        {
            const uint32_t age = ms_since(now, f->t0);
            if (age >= f->dur) { f->on = 0; continue; }
            {
                const uint32_t u = age * 256u / f->dur;
                const int32_t e = f->type == SC_EN_BOLT ? (int32_t)u : sc_art_ease((int32_t)u);
                sc_en_emit *m = &em[n++];
                m->type = f->type, m->u = (uint16_t)u, m->age = age, m->px = f->px, m->py = f->py;
                en_q4(f, f->x0 + (f->x1 - f->x0) * e / 256, f->y0 + (f->y1 - f->y0) * e / 256, &m->ex, &m->ey);
                f->px = m->ex, f->py = m->ey;
            }
        }
    }
    en.live = (uint8_t)n;
    if (!n && en.lit.x0 >= en.lit.x1) return;   /* (dark, nothing on: no frame) */
    {
        const uint32_t dt = ms_since(now, en.at);
        en.at = now;
        en.lit = sc_en_step(&dvis, em, n, dt > 1000u ? 1u : (dt + EN_MS / 2u) / EN_MS);
    }
    en.frames++;
    {
        sc_art_rect r = {0, 0, 0, 0};
        if (en.lit.x0 < en.lit.x1)
            r = (sc_art_rect){en.lit.x0 * (int32_t)SC_DV_SCALE, SC_DV_Y0 + en.lit.y0 * (int32_t)SC_DV_SCALE,
                              en.lit.x1 * (int32_t)SC_DV_SCALE, SC_DV_Y0 + en.lit.y1 * (int32_t)SC_DV_SCALE};
        if (r.y0 < SC_ART_TOP) r.y0 = SC_ART_TOP;
        if (r.y1 > (int32_t)SC_ART_HUD_Y) r.y1 = (int32_t)SC_ART_HUD_Y;
        sc_art_fg_post = en.lit.x0 < en.lit.x1 ? en_post : 0;
        {
            const sc_art_rect u = en.was.x0 < en.was.x1 ? (r.x0 < r.x1 && r.y0 < r.y1 ? sc_art_join(en.was, r) : en.was) : r;
            en.was = r.x0 < r.x1 && r.y0 < r.y1 ? r : (sc_art_rect){0, 0, 0, 0};
            if (u.x0 < u.x1 && u.y0 < u.y1) en.pend = u;
        }
    }
}
static void mega_turn(uint32_t now);
static void stage_turn_in(uint32_t now)
{
    uint32_t i, from, k, groove, want;
    const sc_art_clip *c;
    const sc_art_cam *m = &ui.stage_cam;
    const sc_clash *cl = &sc_eng.clash;
    if (!ui.page || !ui.stage || !ui.stage_up) {
        cone_off();
        return;
    }
    {
        static uint32_t pulls0;              /* the pull-ups (SEL's REWIND, taken) since the clash began */
        const uint32_t live = cl->state != SC_CLASH_IDLE && cl->state != SC_CLASH_DONE;
        if (!live) pulls0 = sc_eng.scrub.pulls;
        groove = sc_art_crew_groove(live, cl->side, cl->reloads + (sc_eng.scrub.pulls - pulls0));
    }
    ui.stage_groove = (uint8_t)groove;
    const int side_b = cl->side && cl->state != SC_CLASH_IDLE && cl->state != SC_CLASH_DONE;   /* only the NPC dubbing moves */
    if (ui.stage_pend.y0 < ui.stage_pend.y1) {
        const uint32_t t0 = stage_t0();      /* (bands on, BAND_MS a pass) */
        do stage_band(); while (ui.stage_pend.y0 < ui.stage_pend.y1 && plat_ms() - t0 < BAND_MS);
        if (ui.stage_pend.y0 < ui.stage_pend.y1) return;   /* (all of it drawn: the pass's turn on, a cone's owed
                                              * repaint no pass lost) */
    }
    dv_turn(now);                            /* (DUB VISION's frame: the stage whole, the steps below joined into it) */
    mega_turn(now);                          /* (FOREST SOUND's: its backdrop and stack, its turns) */
    en_turn(now);                            /* (ENERGY FX's frame: its light's box, joined in) */
    cone_turn(now);                          /* (after a pending band: its own repaints whole, at once) */
    if (stage_swap_turn(now))                /* the NPC swap's fade: its step */
        return;
    if (ui.cast[SC_ART_PLAYER1].hit_t && hit_step(&ui.cast[SC_ART_PLAYER1], SC_ART_PLAYER1, 1, now))
        return;                              /* Player1 hit: its knock-back's step (a pass of its own when it moved) */
    if (ui.npc_hurt_who) {                   /* ...the NPC hit by Player1's combo: the same, to the left */
        sc_actor *const a = &ui.cast[(ui.npc_hurt_who - 1u) % SC_ART_CHARS];
        const int moved = hit_step(a, (ui.npc_hurt_who - 1u) % SC_ART_CHARS, -1, now);
        if (!a->hit_t) ui.npc_hurt_who = 0;
        if (moved) return;
    }
    if (ui.stage_walk && cl->state != SC_CLASH_IDLE && cl->state != SC_CLASH_DONE) {   /* the clash on: snap to place */
        const sc_art_rect b = sc_art_box(stage_frame(SC_ART_PLAYER1));
        const int32_t dx = ui.stage_walk;
        ui.stage_walk = 0;
        ui.cast[SC_ART_PLAYER1].clip = SC_ART_IDLE[SC_ART_PLAYER1], ui.cast[SC_ART_PLAYER1].pos = 0;   /* (b: the walk's frame) */
        stage_pending(sc_art_on_screen(sc_art_join(sc_art_shift(b, dx), b), sc_art_cam_view(m)));
        return;
    }
    if (setup_slide_step(now))               /* the match setup sliding: its step */
        return;
    if (cl->wins[0] < ui.stage_wins)         /* a rematch: no attack owed */
        ui.stage_wins = cl->wins[0], ui.stage_p1 = 0;
    else if (cl->wins[0] > ui.stage_wins && !ui.stage_p1 && !m->fade && m->wins == ui.stage_wins)
        ui.stage_wins++, ui.stage_p1 = 1;    /* side A won a round: Player1 attacks, then the knock-out */
    const int live_a = !cl->side && (cl->state == SC_CLASH_PLAYING || cl->state == SC_CLASH_RELOAD);   /* side A's round */
    if (ui.stage_combo && !live_a) {     /* the round over (judged, or side B's): the combo dropped */
        const uint32_t was = stage_frame(SC_ART_PLAYER1);
        ui.stage_combo = 0;
        if (ui.cast[SC_ART_PLAYER1].clip != SC_ART_IDLE[SC_ART_PLAYER1]) {   /* its idle again, a pass of its own */
            ui.cast[SC_ART_PLAYER1].clip = SC_ART_IDLE[SC_ART_PLAYER1], ui.cast[SC_ART_PLAYER1].pos = 0;
            stage_pending(sc_art_on_screen(sc_art_dirty(was, stage_frame(SC_ART_PLAYER1)), sc_art_cam_view(m)));
            return;
        }
    }
    if (!live_a)                             /* outside side A's round: no attack owed */
        ui.stage_tier = ui.atk_tier = 0;
    if (!ui.stage_combo && !ui.stage_p1 && !ui.stage_walk && !m->fade && live_a && m->to == SC_ART_SHOT_WIDE && m->from == m->to
        && ui.cast[SC_ART_PLAYER1].clip == SC_ART_IDLE[SC_ART_PLAYER1] && ui.atk_tier) {
        ui.stage_tier = ui.atk_tier, ui.atk_tier = 0, ui.stage_combo = 1;   /* a popup's attack: the camera on Player1 first */
    }
    if (ui.stage_sway && (cl->side || m->fade || ui.stage_p1 || ui.stage_combo || m->from != m->to
                          || ui.cast[SC_ART_PLAYER1].clip != SC_ART_IDLE[SC_ART_PLAYER1])) {
        const sc_art_rect b = sc_art_box(stage_frame(SC_ART_PLAYER1));   /* footwork stopped: home, a pass of its own */
        const int32_t dx = stage_p1_dx();
        ui.stage_sway = 0;
        ui.stage_sway_due = now + sc_art_sway_dwell(&ui.stage_rng);
        stage_pending(sc_art_on_screen(sc_art_join(sc_art_shift(b, dx), b), sc_art_cam_view(m)));
        return;
    }
    {
        const uint32_t b = ui.battler % SC_CLASH_CREW;
        const int npc_live = ui.arp == ARP_DUB ? npc_dub() : cl->side && (cl->state == SC_CLASH_PLAYING || cl->state == SC_CLASH_RELOAD);
        const int mel = npc_mel_due() || (ui.cast[b].clip >= SC_ART_IDLE[b] + NPC_MEL_UP && (!ui.mega || mega_npc_turn()));   /* (FOREST
                                              * SOUND: lowered out of its turn, no zoom) */
        if (mel && (ui.npc_atk || ui.npc_combo == 1u))
            npc_mel_wins++;                  /* the melodica first: a trick or a combo triggered while it plays, dropped */
        if (!npc_live || mel)                /* outside the NPC's dub (side B's round, ARP's), or its melodica up: no attack owed */
            ui.npc_atk = 0, ui.npc_combo = ui.npc_combo == 2u ? 2u : 0u;   /* (one playing: played out) */
        else if (ui.npc_atk == 2u && !ui.npc_combo && ui.cast[b].clip == SC_ART_IDLE[b])
            ui.npc_atk = 0, ui.npc_combo = 1;   /* a combo: its ATTACK2, wide (Player1 in the shot) */
        if (ui.spot_t && (ms_since(now, ui.spot_t) >= SPOT_MS || (cl->state != SC_CLASH_IDLE && cl->state != SC_CLASH_DONE)))
            ui.spot_t = 0;                   /* the venue's focal point held long enough: the camera back wide */
        if (ui.final_turn == 3u && ui.stage_p1 == 2u) ui.final_turn = 2;   /* Player1's winning turnaround: under way */
        if ((ui.final_turn == 2u && !ui.stage_p1 && !m->fade) || (ui.final_turn > 1u && now - ui.final_turn_t >= FINAL_TURN_MS))
            ui.final_turn = 0;               /* ...played (its standing idle now, a knock-out faded): the close-up */
        /* the trick zoom (art.h sc_art_cam_rule): a trick owed, or playing while zoomed on it, by Player1 (side A's
         * single) or the NPC dubbing (its ATTACK1); a combo owed or playing (either's, a round win's, its throws still
         * landing, Player1's stumble out): wide, a zoom on cancelled */
        const int p1_combo = ui.stage_p1 || (ui.stage_combo && ui.stage_tier > 1u) || ui.atk_tier > 1u;
        const int npc_combo = ui.npc_combo || ui.npc_atk == 2u || (!ui.arp && npc_hit_live());
        const int npc_single = ui.cast[b].clip == SC_ART_IDLE[b] + 1u;   /* (its ATTACK1 playing) */
        const int p1_mel = ui.mega == 2u && ui.baton == MEGA_P1 && mega_p1_frame() >= SC_ART_FRAMES + SC_HOME_PLAYING;   /* (FOREST
                                              * SOUND: Player1's melodica up, zoomed on as an NPC's is) */
        const int32_t who = ui.stage_combo && ui.stage_tier == 1u && (ui.stage_combo == 1u || ui.cam_trick.on) ? (int32_t)SC_ART_PLAYER1
                          : p1_mel ? (int32_t)SC_ART_PLAYER1
                          : (ui.npc_atk == 1u && !ui.npc_combo) || (npc_single && ui.cam_trick.on) || mel ? (int32_t)b : -1;   /* (its
                                              melodica: zoomed on as a trick, up to lowered) */
        const uint32_t rule = sc_art_cam_rule(&ui.cam_trick, who, p1_combo || npc_combo, now);
        const uint32_t hold = ui.final_turn ? (ui.final_turn != 2u || ui.stage_p1 ? SC_ART_HOLD_WIDE : SC_ART_HOLD_NONE)   /* Player1's
                                                 walk to centre stage and its turnaround first, wide */
                            : (ui.final_up || ui.final_hold) && ui.final_who != FINAL_DRAW ? SC_ART_HOLD_FACE + ui.final_who   /* the
                                                 match's winner: close up, kept while the match is over */
                            : ui.spot_t ? SC_ART_HOLD_SPOT : rule;
        const uint32_t side_cam = stage_side_cam();   /* (wide, either side) */
        want = sc_art_cam_want(m, side_cam, hold);
        if (bars_turn(want, hold >= SC_ART_HOLD_BODY && !m->fade && !ui.mega, now))   /* a zoom: the bars to black first (a trick's: at
                                                                          * once); wide again: back, after the cooldown */
            return;
        k = sc_art_cam_tick(&ui.stage_cam, side_cam, cl->wins[0], hold, now);
    }
    if (k == SC_ART_CAM_FRAME) {
        stage_pending((sc_art_rect){0, SC_ART_TOP, 240, STAGE_HUD_Y});
        return;
    }
    if (k == SC_ART_CAM_FADE) {
        stage_pending(sc_art_on_screen(sc_art_box(stage_frame(m->fade - 1u)), sc_art_cam_view(m)));
        return;
    }
    if (m->from != m->to)
        return;
    if (ui.stage_combo == 1u && m->to == want && (want == SC_ART_SHOT_WIDE || want == SC_ART_SHOT_P1) && !m->fade) {   /* the
                                              camera on Player1 (a combo, or a trick in the cooldown: wide), at rest: its attack */
        ui.stage_combo = 2;
        stage_attack(SC_ART_PLAYER1, ui.stage_tier > 1u ? p1_combo_clip() : SC_ART_PLAYER1_ATTACK1, now);
        return;
    }
    if (ui.final_turn == 1u && m->to == SC_ART_SHOT_WIDE && !m->fade) {   /* the match won, wide: to centre stage (its walk) */
        if (p1_centre_walk(now)) return;
    }
    if (ui.stage_p1 == 1u && m->to == SC_ART_SHOT_WIDE && !m->fade && ui.final_turn != 1u) {   /* the camera wide, at rest:
                                                                                             * Player1 attacks */
        ui.stage_p1 = 2;
        stage_attack(SC_ART_PLAYER1, ui.final_turn ? SC_ART_PLAYER1_TURN : p1_combo_clip(), now);   /* (the match won: its
                                                                                       turnaround; a round: a combo) */
        return;
    }
    {
        const uint32_t b = ui.battler % SC_CLASH_CREW;
        const int ready = !(m->ko >> b & 1u) && m->fade != b + 1u && !m->fade && ui.cast[b].clip == SC_ART_IDLE[b]
                          && !(stage_out() >> b & 1u);
        if (npc_mel_due() && ready && m->to == want) {   /* its phrase: the melodica up */
            npc_mel_ups++;
            stage_attack(b, SC_ART_IDLE[b] + NPC_MEL_UP, now);
            return;
        }
        if (ui.npc_combo == 1u && ready && m->to == SC_ART_SHOT_WIDE) {   /* wide, at rest: its ATTACK2 (its combo) */
            ui.npc_combo = 2;
            stage_attack(b, SC_ART_IDLE[b] + 2u, now);
            return;
        }
        if (ui.npc_atk == 1u && !ui.npc_combo && ready && m->to == want && (want == SC_ART_SHOT_WIDE || want == SC_ART_SHOT_KO + b)) {
            ui.npc_atk = 0;                  /* on its full body (in the cooldown: wide): its ATTACK1 (a single) */
            stage_attack(b, SC_ART_IDLE[b] + 1u, now);
            return;
        }
    }
    for (i = 0; i < SC_ART_CHARS; i++) {     /* an NPC held: due at once while off its frame 0, then not at all */
        const int held = i < SC_ART_PLAYER1 && ui.cast[i].clip == SC_ART_IDLE[i] && (!groove || !music_on() || (side_b && i != ui.battler));
        if (i < SC_ART_PLAYER1 && (stage_out() >> i & 1u)) continue;   /* (off the stage: nothing to step) */
        if (i == SC_ART_PLAYER1 && (ui.arp || ui.final_turn == 1u)) continue;   /* (ARP: not on it; walking to centre: its own) */
        if (i == SC_ART_PLAYER1 && ui.stage_walk) {   /* walking in: due when its slide or its step moved (after the NPCs) */
            if ((int32_t)(now - ui.stage_walk_t) >= 0 && (stage_walk_at(now, &k) != ui.stage_walk || k != ui.cast[i].pos))
                break;
            continue;
        }
        if (!(m->ko >> i & 1u) && m->fade != i + 1u && (held ? ui.cast[i].pos != 0u : (int32_t)(now - ui.cast[i].due) >= 0))
            break;
    }
    if (i == SC_ART_CHARS)
        return;
    c = sc_art_clip_of(i, ui.cast[i].clip);
    from = stage_frame(i);
    if (i == SC_ART_PLAYER1 && ui.stage_walk) {   /* walking in (HOME's): slid by the clock, its walk clip's step each
                                                   * SC_HOME_WALK_MS; in place: its idle from frame 0 */
        const int32_t odx = ui.stage_walk;
        ui.stage_walk = (uint8_t)stage_walk_at(now, &k), ui.cast[i].pos = (uint8_t)k;
        if (!ui.stage_walk) {
            ui.cast[i].clip = SC_ART_IDLE[i];
            ui.cast[i].due = now + stage_step_ms(i);
        }
        stage_pending(sc_art_on_screen(sc_art_join(sc_art_shift(sc_art_box(from), odx),
                                                   sc_art_shift(sc_art_box(stage_frame(i)), ui.stage_walk)), sc_art_cam_view(m)));
        return;
    }
    if (i < SC_ART_PLAYER1 && ui.cast[i].clip == SC_ART_IDLE[i] && (!groove || !music_on() || (side_b && i != ui.battler))) {   /* held:
                                                                                  * back on its idle's frame 0 */
        ui.cast[i].clip = SC_ART_IDLE[i], ui.cast[i].pos = 0;
    } else if (i < SC_ART_PLAYER1 && (ui.cast[i].clip == SC_ART_IDLE[i] + NPC_MEL_UP || ui.cast[i].clip == SC_ART_IDLE[i] + NPC_MEL_PLAY)) {
        const int up = ui.cast[i].clip == SC_ART_IDLE[i] + NPC_MEL_UP, on = npc_mel_due() && i == ui.battler % SC_CLASH_CREW;
        if (up && ui.cast[i].pos + 1u < c->frame_count)
            ui.cast[i].pos++;                /* (raising it) */
        else if (!on)                        /* its phrase over (or dropped): lowered */
            ui.cast[i].clip = (uint8_t)(SC_ART_IDLE[i] + NPC_MEL_DOWN), ui.cast[i].pos = 0;
        else if (up)                         /* at its mouth: playing */
            ui.cast[i].clip = (uint8_t)(SC_ART_IDLE[i] + NPC_MEL_PLAY), ui.cast[i].pos = 0;
        else if (npc_mel_sounding())         /* a note: its fingers (a frame a step) */
            ui.cast[i].pos = (uint8_t)((ui.cast[i].pos + 1u) % c->frame_count);
    } else if (ui.cast[i].clip != SC_ART_IDLE[i] && ui.cast[i].clip != SC_ART_PLAYER1_STAND
               && ui.cast[i].pos + 1u >= c->frame_count) {   /* an attack played (Player1's winning turnaround: standing
                                                                * after it, facing out, as HOME's) */
        ui.cast[i].clip = i == SC_ART_PLAYER1 && ui.final_turn ? (uint8_t)SC_ART_PLAYER1_STAND : SC_ART_IDLE[i], ui.cast[i].pos = 0;
        if (i == SC_ART_PLAYER1)
            ui.stage_p1 = ui.stage_combo = 0;   /* (the knock-out it was for, or the camera back, next) */
        else if (ui.npc_combo == 2u)
            ui.npc_combo = 0;                /* (its ATTACK2 played: the camera back on it) */
    } else if (i < SC_ART_PLAYER1 && ui.cast[i].clip == SC_ART_IDLE[i] && sc_eng.clock.bpm_x100) {
        /* an NPC's idle on the song's own grid (the clock's ticks, not a timer's steps): each frame on its tick */
        const uint32_t L = SC_ART_LOOP_BEATS * SC_PPQN, n = c->frame_count, t = sc_eng.clock.tick % L, p = t * n / L;
        const uint32_t tick_ms = 6000000u / (sc_eng.clock.bpm_x100 * SC_PPQN) + 1u, nb = ((p + 1u) * L + n - 1u) / n;
        const int moved = p != ui.cast[i].pos;
        ui.cast[i].pos = (uint8_t)p;
        ui.cast[i].due = now + (nb - t) * tick_ms;
        if (moved)
            stage_pending(sc_art_on_screen(sc_art_join(stage_box(i, from), stage_box(i, stage_frame(i))), sc_art_cam_view(m)));
        return;
    } else {
        ui.cast[i].pos = (uint8_t)((ui.cast[i].pos + 1u) % c->frame_count);
        if (i == SC_ART_PLAYER1) {           /* footwork: a phase a step, at home in the wide shot only */
            const int32_t dx = stage_p1_dx();
            if (ui.stage_sway && (!sc_art_sway_end(ui.stage_sway) || (int32_t)(now - ui.stage_sway_due) >= 0)) {
                ui.stage_sway = (uint8_t)((ui.stage_sway + 1u) % SC_ART_SWAY_PHASES);   /* (held at an end till due) */
                ui.stage_sway_due = now + (!ui.stage_sway ? sc_art_sway_dwell(&ui.stage_rng)    /* home: a random dwell */
                                           : sc_art_sway_hold(&ui.stage_rng));                  /* (used at an end) */
            } else if (SC_ART_SWAY_ON && !ui.stage_sway && !ui.stage_combo && !cl->side && m->to == SC_ART_SHOT_WIDE && !m->fade
                       && (int32_t)(now - ui.stage_sway_due) >= 0) {
                ui.stage_sway = 1;
                ui.stage_sway_due = now + sc_art_sway_hold(&ui.stage_rng);
            }
            sc_actor_due(&ui.cast[i], stage_step_ms(i), now);
            stage_pending(sc_art_on_screen(sc_art_join(sc_art_shift(sc_art_box(from), dx),
                                                       sc_art_shift(sc_art_box(stage_frame(i)), stage_p1_dx())),
                                           sc_art_cam_view(m)));
            p1_atk_fx(now);                  /* (its attack's effects: on its frames) */
            return;
        }
    }
    sc_actor_due(&ui.cast[i], stage_step_ms(i), now);   /* keeps the quarter-frame stagger; after a stall, from now */
    stage_pending(sc_art_on_screen(sc_art_join(stage_box(i, from), stage_box(i, stage_frame(i))), sc_art_cam_view(m)));   /* (off
                                              * the shot: nothing) */
    if (i < SC_ART_PLAYER1) npc_atk_fx(i, now);   /* an attack's effects: on its frames */
}
static void stage_turn(uint32_t now) { stage_pass_t0 = plat_ms(), stage_pass_on = 1; stage_turn_in(now); stage_pass_on = 0; }   /* (one BAND_MS a pass) */

/* the settings line and the last MIDI in (OCT, PRESET, VOL; MIDI IN, the clash), rows y and y + 12 of the canvas */
static void status_lines(int32_t y, uint32_t pct)
{
    char t[SC_STATUS_LEN];
    octave_text(t);
    cv_text(4, y, &FONT_XS, "OCT", C_GRAY);
    cv_text(30, y, &FONT_XS, t, C_HI);
    cv_text(64, y, &FONT_XS, "SYNTH", C_GRAY);
    cv_text(112, y, &FONT_XS, "MELODICA", C_HI);
    if (midi_count) {                        /* the last MIDI message in, and where from */
        static const char *const PORT[NPORTS] = {"USB", "BLE", "TRS"};
        static const char HEX[] = "0123456789ABCDEF";
        uint32_t m = midi_last, b;
        char h[12];
        for (b = 0; b < 3u; b++) {
            uint32_t v = (m >> (8u + 8u * b)) & 0xFFu;
            h[3 * b] = HEX[v >> 4];
            h[3 * b + 1] = HEX[v & 15u];
            h[3 * b + 2] = b < 2u ? ' ' : 0;
        }
        cv_text(4, y + 12, &FONT_XS, "MIDI IN", C_GRAY);
        cv_text(52, y + 12, &FONT_XS, midi_last_port < NPORTS ? PORT[midi_last_port] : "", C_HI);
        cv_text(82, y + 12, &FONT_XS, h, C_WHITE);
    }
    sc_status_clash(t, &sc_eng.clash);       /* the clash: round, side and state */
    cv_text(236 - text_w(&FONT_XS, t), y + 12, &FONT_XS, t, sc_eng.clash.state == SC_CLASH_IDLE ? C_DIM : C_HI);
    cv_text(178, y, &FONT_XS, "VOL", C_GRAY);
    int_text((int32_t)pct, t);
    text_cat(t, "%");
    cv_text(204, y, &FONT_XS, t, C_HI);
}

/* The main page's Home scene (ui/art.h, home_art.h): the redwood clearing and Player1 in it, rows 32..239
 * under the header (which carries the top row's state and the knobs' feedback). Painted whole in bands when it comes up; then Player1
 * steps through its clips (art.h sc_home_next): the walk-in from the right and the turn (once a boot), STANDING once, then
 * held on its first frame in silence,
 * SITDOWN and SITTING while audio plays (sc_engine_audible: a BT / USB stream past its silence gate, or the engine's own),
 * SIT_PUSHBUTTON when touched, standing back up in silence. GLO (settings) and FX put their pages over it. Main loop only. */
static int home_on(void) { return !ui.page; }   /* the top row's banks never leave it */
/* HOME's action popup, fighting-game style (Street Fighter's combo counter and announcer, the look only; engine/gesture.h):
 * drawn over the scene with outlined text, never on Player1's body (x 75..166, from row 82: its pack and smoke reach x 69..182) or the header (a TRICK NEXT /
 * NEXT GO / BPM ARM / CLOCK SET message there stays). Across the top, a slanted banner slides in: the block's icon, the
 * move or combo (a combo: gold edges, a red shadow), its grade (PERFECT! / GOOD / LOOSE); in reggae's red, gold and green. While a chain runs (gesture.h SC_GEST_CHAIN_MS), its
 * HITS (flashing white as each lands) and multiplier on the left; the points won and the total counting up, right */
#define POP_MS 1500u
#define POP_COMBO_MS 2200u
#define POP_SLIDE_MS 160u
#define POP_COUNT_MS 400u
#define POP_FLASH_MS 120u
#define POP_ANIM_MS 40u
#define POP_COOL 0xFFu                   /* ui.pop.timing: a move cooling down (pop_cool), no grade */
static uint8_t pop_ban_home;            /* the banner painted whole at rest since it was shown (a busy loop skips frames) */
enum { POP_BAN = 1, POP_HITS = 2, POP_SCORE = 4 };
static const sc_art_rect POP_R[3] = {{0, 40, 240, 74}, {2, 92, 74, 160}, {166, 92, 240, 148}};
#define POP_VS_DY 31                     /* CLASH: the parts this far down, under the VS bar */
static sc_art_rect pop_r(uint32_t i)
{
    sc_art_rect r = POP_R[i];
    if (ui.page) r.y0 += POP_VS_DY, r.y1 += POP_VS_DY;
    return r;
}
static int pop_scene(void) { return ui.page ? ui.stage_up : ui.home_up && !(ui.tips_vis && tips_big()); }   /* the scene it goes over is up: the stage's or
                                              * HOME's (not under the grown tutorial: held off it) */
static void pop_bg(sc_art_rect r)        /* the scene under it: the canvas starts as what the screen shows */
{
    if (ui.page) {
        stage_paint(r);
        return;
    }
    cv_begin((uint32_t)(r.x1 - r.x0), (uint32_t)(r.y1 - r.y0), C_BLACK);
    sc_home_draw_d(&home_mem, cv_px, r, ui.home_pos, SC_ART_PAL, ui.home_dx);
}
static int pop_part(sc_art_rect r, const sc_art_rect *band)   /* a part's canvas ready: its own, or the band's it meets */
{
    if (!band) {
        pop_bg(r);
        pox = poy = 0;
        return 1;
    }
    if (r.y0 >= band->y1 || r.y1 <= band->y0 || r.x0 >= band->x1 || r.x1 <= band->x0)
        return 0;
    pox = r.x0 - band->x0, poy = r.y0 - band->y0;
    return 1;
}
static void num_text(uint32_t v, char *b)  /* 12,450 */
{
    char t[12];
    uint32_t n = 0, i = 0;
    do { if (n && n % 3u == 0u) t[i++] = ','; t[i++] = (char)('0' + v % 10u); v /= 10u; n++; } while (v && i < 10u);
    while (i) *b++ = t[--i];
    *b = 0;
}
static void pop_rect(int32_t x, int32_t y, int32_t w, int32_t h, uint16_t c) { cv_rect(x + pox, y + poy, w, h, c); }
/* each part up in which, as at now: whole on the screen (band 0), or its share of a scene band in the canvas (band) */
/* a melodica note's popup (MELODICA on, side A): no banner, its grade under the notes' count, the grind's multiplier */
static const char *const MEL_GRADE[SC_SATTA_PEND] = {"MISS", "GRACE", "SCALE", "ROOT 5TH", "SKANK!"};
static void pop_paint(uint32_t which, uint32_t now, const sc_art_rect *band)
{
    static const char *const GRADE[3] = {"PERFECT!", "GOOD", "LOOSE"};
    const uint32_t el = now - ui.pop_t;
    char t[24];
    int32_t x, y;
    if (which & POP_BAN & ui.pop_up) {       /* the banner: slides in from the left, speed lines behind it */
        const sc_art_rect r = pop_r(0);
        const int32_t w = r.x1 - r.x0, dx = el < POP_SLIDE_MS ? -(int32_t)((POP_SLIDE_MS - el) * (uint32_t)w / POP_SLIDE_MS) : 0;
        static const uint16_t BAND[3] = {RASTA_RED, RASTA_GOLD, RASTA_GREEN};
        const uint8_t *ic = SC_GEST_ICON[ui.pop.block & 3u];
        if (!pop_part(r, band)) goto next1;
        for (y = 1; y < 23; y++) {           /* a parallelogram, leaning right: red, gold, green; a black edge (a combo's: gold) */
            const int32_t xl = dx + 4 + (23 - y) / 2, xr = dx + w - 20 + (23 - y) / 2;
            pop_rect(xl - 1, y, xr - xl + 2, 1, ui.pop.combo && (y == 1 || y == 22) ? RASTA_GOLD : C_BLACK);
            if (y > 1 && y < 22)
                pop_rect(xl, y, xr - xl, 1, BAND[(uint32_t)(y - 2) * 3u / 20u]);
        }
        if (dx < 0)
            for (y = 4; y < 22; y += 6)      /* speed lines */
                pop_rect(0, y, dx + w / 3 > 0 ? dx + w / 3 : 0, 1, C_WHITE);
        for (y = 0; y < 8; y++)              /* the block's icon, 2x */
            for (x = 0; x < 8; x++)
                if (ic[y] >> (7 - x) & 1u)
                    pop_rect(dx + 14 + 2 * x, 4 + 2 * y, 2, 2, C_WHITE);
        pop_text(dx + 34, 3, &FONT_B, sc_gest_name(ui.pop.move), C_WHITE, ui.pop.combo ? RASTA_RED : C_BLACK);
        if (!dx && !band) pop_ban_home = 1;  /* a whole frame at rest: no slide frame left under a band's repaint */
        {
            const char *g = ui.pop.timing == POP_COOL ? "COOL DOWN" : GRADE[ui.pop.timing % 3u];
            x = text_w(&FONT_B, g);
            pop_text(dx + w - 12 - x, 19, &FONT_B, g,
                     ui.pop.timing == SC_GT_PERFECT ? RASTA_GOLD : ui.pop.timing == SC_GT_GOOD ? RASTA_GREEN : RGB(170, 170, 180), RASTA_RED);
        }
        if (!band) cv_blit((uint32_t)r.x0, (uint32_t)r.y0);
    }
next1:
    if (which & POP_HITS & ui.pop_up) {      /* N HITS: the count big, white for a moment as a hit lands */
        const sc_art_rect r = pop_r(1);
        if (!pop_part(r, band)) goto next2;
        int_text((int32_t)ui.pop.chain, t);
        x = (r.x1 - r.x0 - text_w(&FONT_L, t)) / 2;
        pop_text(x, 0, &FONT_L, t, el < POP_FLASH_MS ? C_WHITE : RASTA_GOLD, RASTA_RED);
        pop_text_at(TX_CENTRE, (r.x1 - r.x0) / 2, 31, &FONT_B, ui.pop_mel ? MEL_GRADE[(ui.pop_mel - 1u) % SC_SATTA_PEND] : "HITS",
                     ui.pop_mel == 1u + SC_SATTA_SKANK ? RASTA_GOLD : ui.pop_mel == 1u + SC_SATTA_MISS ? RGB(170, 170, 180) : RASTA_GREEN, C_BLACK);
        t[0] = 'x';
        if (ui.pop_mel) {                    /* the grind's multiplier now: x(16 + g) / 16, to the hundredth */
            const uint32_t c = (16u + ui.grind) * 100u / 16u;
            char d[4];
            int_text((int32_t)(c / 100u), t + 1); text_cat(t, ".");
            d[0] = (char)('0' + c / 10u % 10u), d[1] = (char)('0' + c % 10u), d[2] = 0; text_cat(t, d);
        } else {
        int_text((int32_t)(ui.pop.mult / 4u), t + 1);
        if (ui.pop.mult % 4u) { text_cat(t, ui.pop.mult % 4u == 2u ? ".5" : ui.pop.mult % 4u == 1u ? ".25" : ".75"); }
        }
        pop_text_at(TX_CENTRE, (r.x1 - r.x0) / 2, 49, &FONT_B, t, C_WHITE, RASTA_RED);
        if (!band) cv_blit((uint32_t)r.x0, (uint32_t)r.y0);
    }
next2:
    if (which & POP_SCORE & ui.pop_up) {     /* +points, then the total counting up to it */
        const sc_art_rect r = pop_r(2);
        const uint32_t c = el < POP_COUNT_MS ? el : POP_COUNT_MS;
        const int32_t w = r.x1 - r.x0 - 4;
        if (!pop_part(r, band)) return;
        t[0] = '+';
        num_text(ui.pop.points, t + 1);
        pop_text_at(TX_RIGHT, w, 0, &FONT_B, t, RASTA_GOLD, RASTA_RED);
        pop_text_at(TX_RIGHT, w, 19, &FONT_XS, ui.pop_mel ? "MELODICA" : "SCORE", RASTA_GREEN, C_BLACK);
        num_text(ui.score_from + (ui.score_to - ui.score_from) * c / POP_COUNT_MS, t);
        pop_text_at(TX_RIGHT, w, 34, &FONT_B, t, C_WHITE, C_BLACK);
        if (!band) cv_blit((uint32_t)r.x0, (uint32_t)r.y0);
    }
}
static void pop_clear(uint32_t which)    /* parts gone: their rows the scene's again */
{
    uint32_t i;
    for (i = 0; i < 3u; i++)
        if (which & ui.pop_up & 1u << i) {
            pop_bg(pop_r(i));
            cv_blit((uint32_t)pop_r(i).x0, (uint32_t)pop_r(i).y0);
        }
    ui.pop_up &= (uint8_t)~which;
}
/* CLASH's VS bar (under the header, through the clash and its final card): Player1's points and the NPC dubbing's,
 * over the whole clash, the side playing edged in gold; the final card: the winner's name over the stage's foot */
static const sc_art_rect VS_R = {0, HDR_SCENE_H, 240, HDR_SCENE_H + 31};   /* the names, then the plates under them */
static const sc_art_rect FIN_R = {0, 136, 240, 196};
#define FINAL_MS 10000u
static int vs_on(void) { return ui.page && !ui.arp && ui.stage_up && (sc_eng.clash.state != SC_CLASH_IDLE || ui.final_up); }
static uint8_t vs_turn_drawn;               /* (the host checks: the name drawn big: 1 Player1's, 2 the NPC's, 0 none) */
static void vs_draw(const sc_art_rect *band)   /* the bar, whole on the screen (band 0) or its share of a band */
{
    const sc_clash *cl = &sc_eng.clash;
    const int live = cl->state == SC_CLASH_ARMED || cl->state == SC_CLASH_PLAYING || cl->state == SC_CLASH_RELOAD;
    char t[16];
    int32_t y;
    if (!pop_part(VS_R, band))
        return;
    for (y = 11; y < 29; y++) {              /* two plates leaning in to the badge, each on its character's side of the
                                              * stage: the NPC's green on the left, Player1's (DUB-1) red on the right */
        const int32_t k = (y - 11) / 3;
        const int a = live && !cl->side, b = live && cl->side;
        pop_rect(2 + k, y, 98, 1, y == 11 || y == 28 ? (b ? RASTA_GOLD : C_BLACK) : RGB(0, 92, 36));
        pop_rect(140 - k, y, 98, 1, y == 11 || y == 28 ? (a ? RASTA_GOLD : C_BLACK) : RGB(120, 14, 24));
    }
    {   /* each name over its plate's outer end; the side whose turn it is (a clash on): bigger and bolder (FONT_B, white,
         * its plate gold-edged), the other's dimmed; no clash on: both alike */
        const int a = live && !cl->side, b = live && cl->side;
        const char *nb = NPC_NAME[ui.battler % SC_ART_CHARS], *na = NPC_NAME[SC_ART_PLAYER1];
        pop_text(4, b ? -2 : 0, b ? &FONT_B : &FONT_XS, nb, b ? C_WHITE : a ? C_GRAY : RASTA_GOLD, C_BLACK);
        pop_text_at(TX_RIGHT, 234, a ? -2 : 0, a ? &FONT_B : &FONT_XS, na, a ? C_WHITE : b ? C_GRAY : RASTA_GOLD, C_BLACK);
        vs_turn_drawn = (uint8_t)(a ? 1u : b ? 2u : 0u);
    }
    num_text(ui.match_score[1], t);          /* the NPC's (side B's) score */
    pop_text_at(TX_RIGHT, 96, 11, &FONT_B, t, C_WHITE, C_BLACK);
    num_text(ui.match_score[0], t);          /* Player1's (side A's) */
    pop_text(146, 11, &FONT_B, t, C_WHITE, C_BLACK);
    pop_text_at(TX_CENTRE, 120, 11, &FONT_B, "VS", RASTA_GOLD, RASTA_RED);
    if (!band) cv_blit((uint32_t)VS_R.x0, (uint32_t)VS_R.y0);
}
static void final_draw(const sc_art_rect *band)   /* the winner's card */
{
    const char *n = ui.final_who == FINAL_DRAW ? "DRAW" : NPC_NAME[ui.final_who % SC_ART_CHARS];
    const felucca_font_t *f = text_w(&FONT_L, n) <= 232 ? &FONT_L : &FONT_B;
    const char *w = ui.final_who == FINAL_DRAW ? "NO WINNER" : "WINS!";
    if (!pop_part(FIN_R, band))
        return;
    pop_text_at(TX_CENTRE, 120, 0, f, n, RASTA_GOLD, RASTA_RED);
    pop_text_at(TX_CENTRE, 120, 36, &FONT_B, w, C_WHITE, RASTA_GREEN);
    if (!band) cv_blit((uint32_t)FIN_R.x0, (uint32_t)FIN_R.y0);
}
static void vs_paint(void)               /* the bar repainted (a score, the side, the NPC changed), or gone */
{
    if (!ui.page || !ui.stage_up)
        return;
    if (vs_on())
        vs_draw(0), ui.vs_up = 1;
    else if (ui.vs_up) {
        ui.vs_up = 0;
        pop_bg(VS_R);
        cv_blit((uint32_t)VS_R.x0, (uint32_t)VS_R.y0);
    }
}
static void hi_score_save(void);
static void hi_record(uint32_t pts)      /* a clash's score at its end (won, ended, or at CONTINUE?): the high score raised */
{
    if (pts > hi_score) {
        hi_score = set.hiscore = pts;
        hi_score_save();                     /* written now, between rounds */
    }
}
#define CONT_MS 10000u                    /* CONTINUE?: this long to answer (a count from 9), then the clash ends */
static void cont_draw(const sc_art_rect *band)   /* CONTINUE? and its count; PLAY YES  SEL NO */
{
    char t[16] = "CONTINUE? ";
    t[10] = (char)('0' + ui.cont_n % 10u), t[11] = 0;
    const felucca_font_t *f = text_w(&FONT_L, t) <= 232 ? &FONT_L : &FONT_B;
    if (!pop_part(FIN_R, band))
        return;
    pop_text_at(TX_CENTRE, 120, 0, f, t, RASTA_GOLD, RASTA_RED);
    pop_text_at(TX_CENTRE, 120, 36, &FONT_B, "PLAY YES   SEL NO", C_WHITE, RASTA_GREEN);
    if (!band) cv_blit((uint32_t)FIN_R.x0, (uint32_t)FIN_R.y0);
}
static void cont_show(void)              /* the card (re)drawn, or taken off */
{
    if (!(ui.page && ui.stage_up)) return;
    if (ui.cont_up) { pop_clear(POP_BAN | POP_HITS | POP_SCORE); cont_draw(0); }
    else { pop_bg(FIN_R); cv_blit((uint32_t)FIN_R.x0, (uint32_t)FIN_R.y0); }
}
static void cont_answer(int yes)         /* CONTINUE? answered: 10 more rounds (the knock-outs kept), or the clash ended */
{
    sc_event e = sc_hud_event(SC_HUD_START);
    if (ui.cont_sent) return;
    ui.cont_sent = 1;
    if (!yes) e.d1 = SC_CLASH_END, e.d2 = 0;
    clash_send(e);
    app_say("CLASH", yes ? "CONTINUE" : "OVER");
}
static void cont_turn(const sc_clash *cl, uint8_t seen, uint32_t now)   /* each pass: asked, counted down, answered */
{
    if (cl->state == SC_CLASH_CONT && seen != SC_CLASH_CONT) {   /* asked: the score so far counts (a game over's) */
        hi_record(ui.match_score[0]);
        ui.cont_up = 1, ui.cont_t = now, ui.cont_n = 9, ui.cont_sent = 0;
        cont_show();
    } else if (cl->state != SC_CLASH_CONT && seen == SC_CLASH_CONT) {   /* answered (or abandoned) */
        ui.cont_up = 0;
        cont_show();
        if (cl->state == SC_CLASH_ARMED) {   /* continued: the VS bar from 0 (the score counted already), knock-outs kept */
            ui.match_score[0] = ui.match_score[1] = 0;
            vs_paint();
        }
    } else if (cl->state == SC_CLASH_CONT) {
        const uint32_t el = now - ui.cont_t, n = el >= CONT_MS ? 0u : 9u - el / 1000u;
        if (n != ui.cont_n) { ui.cont_n = (uint8_t)n; cont_show(); }
        if (el >= CONT_MS) cont_answer(0);   /* (no answer: the clash over) */
    }
}
/* The match setup (CLASH, between clashes; an arcade's): a card over the stage, dimmed under it, two rows: FORMAT
 * (1 V 1 .. 3 V 1: Player1 alone against that many NPCs, drawn at random, none twice) and SONGS (1..10: a song a pair
 * of rounds, the cap CONTINUE? is asked at). Volleys stay 16 bars (longer, a song can turn over in side B's turn). SEL the next row, OCT- / OCT+ its
 * value, PLAY the clash on with them (clash.h SC_CLASH_SETUP, then START). Up on the page's entry (the air horn's) and
 * at PLAY between clashes; its keys ignored at first, so the press that came in (or cut the horn) never starts it */
enum { SETUP_FORMAT, SETUP_SONGS, SETUP_DIFF, SETUP_ROWS };   /* (the melodica's grind no row: always on, CLASH's normal play) */
#define SETUP_GUARD_MS 400u
static const sc_art_rect SET_R = {12, 72, 228, 170};    /* (three rows; at rest the screen's middle, under the VS bar) */
static const char *const SETUP_ROW[SETUP_ROWS] = {"FORMAT", "SONGS", "LEVEL"};
static void pop_dim(sc_art_rect r, const sc_art_rect *band)   /* the canvas under part r dimmed as under the bars */
{
    const sc_art_rect c = band ? *band : r;
    const int32_t x0 = r.x0 > c.x0 ? r.x0 : c.x0, x1 = r.x1 < c.x1 ? r.x1 : c.x1;
    const int32_t y0 = r.y0 > c.y0 ? r.y0 : c.y0, y1 = r.y1 < c.y1 ? r.y1 : c.y1;
    for (int32_t y = y0; y < y1; y++)
        for (int32_t x = x0; x < x1; x++) {
            uint16_t *p = &cv_px[(uint32_t)(y - c.y0) * cv_w + (uint32_t)(x - c.x0)];
            *p = sc_art_dim1(*p, DIM_CLASH);
        }
}
/* the FORMAT's locks (the map's: map_host): 1 V 1 always, 2 V 1 once 2 NPCs are beaten (a round's KO each: pb_unlock,
 * kept over a restart), 3 V 1 once all 3 are */
static uint32_t npc_beaten_n(void) { return (pb_unlock & 1u) + (pb_unlock >> 1 & 1u) + (pb_unlock >> 2 & 1u); }
static uint32_t setup_crew_max(void)
{
    const uint32_t n = npc_beaten_n();
    if (!map_host) return SC_CLASH_CREW;
    return n >= SC_CLASH_CREW ? SC_CLASH_CREW : n >= 2u ? 2u : 1u;
}
static int militant_open(void) { return !map_host || npc_beaten_n() >= SC_CLASH_CREW; }   /* (MILITANT: all 3 KO'd) */
static void setup_val(uint32_t row, char *v)   /* a row's value as shown */
{
    v[0] = 0;
    if (row == SETUP_DIFF) { text_cat(v, ui.militant ? "MILITANT" : "CHILL"); return; }
    if (row == SETUP_FORMAT) { v[0] = (char)('0' + ui.setup_crew); v[1] = 0; text_cat(v, " V 1"); return; }
    int_text((int32_t)ui.setup_songs, v);
}
static sc_art_rect setup_rect(void)      /* the card where it is (SET_R at rest) */
{
    sc_art_rect r = SET_R;
    if (ui.setup_slide) r.y0 = ui.setup_y, r.y1 = ui.setup_y + (SET_R.y1 - SET_R.y0);
    return r;
}
static void setup_draw(const sc_art_rect *band)
{
    const sc_art_rect R = setup_rect();
    const int32_t w = R.x1 - R.x0, h = R.y1 - R.y0;
    char v[16];
    if (!pop_part(R, band))
        return;
    pop_dim(R, band);
    pop_rect(0, 0, w, 1, RASTA_GOLD), pop_rect(0, h - 1, w, 1, RASTA_GOLD);   /* the card's gold edge */
    pop_rect(0, 0, 1, h, RASTA_GOLD), pop_rect(w - 1, 0, 1, h, RASTA_GOLD);
    pop_text_at(TX_CENTRE, w / 2, 3, &FONT_B, "MATCH SETUP", RASTA_GOLD, RASTA_RED);
    for (uint32_t i = 0; i < SETUP_ROWS; i++) {
        const int on = i == ui.setup_row;
        const int32_t y = 26 + 17 * (int32_t)i;
        setup_val(i, v);
        pop_text(10, y, &FONT_B, SETUP_ROW[i], on ? RASTA_GOLD : C_GRAY, C_BLACK);
        if (on) pop_text_at(TX_RIGHT, w - 8, y, &FONT_B, ">", RASTA_GOLD, C_BLACK);
        pop_text_at(TX_RIGHT, w - 22, y, &FONT_B, v, on ? C_WHITE : C_GRAY, on ? RASTA_GREEN : C_BLACK);
    }
    {                                        /* the keys; on FORMAT at its lock, what opens the next */
        const uint32_t hi = setup_crew_max();
        const int lk = ui.setup_row == SETUP_FORMAT && ui.setup_crew >= hi && hi < SC_CLASH_CREW,
                  lm = ui.setup_row == SETUP_DIFF && !militant_open();
        pop_text_at(TX_CENTRE, w / 2, h - 15, &FONT_XS, lm ? "MILITANT LOCKED: KO ALL 3" : !lk ? "SEL ROW  OCT -/+  PLAY GO"
                    : hi < 2u ? "2 V 1 LOCKED: KO 2 NPCS" : "3 V 1 LOCKED: KO ALL 3", lk || lm ? RASTA_GOLD : C_WHITE, C_BLACK);
    }
    if (!band) cv_blit((uint32_t)R.x0, (uint32_t)R.y0);
}
/* the card slides: in, dropped from above the stage's top under gravity, its foot hitting the footer's top, bounced back
 * up to the middle with a jiggle (a damped spring) as it stops short; out off the stage's foot (PLAY GO: the clash starts),
 * eased in; each step the stage's bands under its last and new places repainted (stage_turn) */
#define SETUP_SLIDE_MS 450u              /* out */
#define SETUP_FALL_MS 340u               /* in: its fall to the footer ... */
#define SETUP_SETTLE_MS 620u             /* ... then its bounce back up and jiggle */
static const int16_t SETUP_JIG[32] = {1000, 832, 612, 377, 155, -33, -174, -264, -305, -304, -270, -215, -150, -83, -22, 27, 62, 82, 89, 84, 72, 55, 35, 17, 1, -12, -20, -25, -25, -23, -19, 0};   /* e^-6.5t cos(2pi 2.6 t), x1000, each 20 ms */
static uint32_t setup_slide_ms(void) { return ui.setup_slide == 1u ? SETUP_FALL_MS + SETUP_SETTLE_MS : SETUP_SLIDE_MS; }
static int32_t setup_slide_y(uint32_t now)   /* the card's top now, by its slide */
{
    const int32_t h = SET_R.y1 - SET_R.y0, el = (int32_t)(now - ui.setup_st);
    if (ui.setup_slide == 1u) {
        const int32_t y_hit = (int32_t)STAGE_HUD_Y - h, y_top = (int32_t)SC_ART_MTR1 - h, F = (int32_t)SETUP_FALL_MS;
        if (el < F)                          /* falling: gathering speed (gravity, t squared) */
            return y_top + (y_hit - y_top) * el * el / (F * F);
        {                                    /* the hit: up from the footer, past the middle, back, a jiggle dying away */
            const int32_t e = el - F, i = e / 20, f = e % 20;
            if (i >= 31) return SET_R.y0;
            return SET_R.y0 + (y_hit - SET_R.y0) * (SETUP_JIG[i] * (20 - f) + SETUP_JIG[i + 1] * f) / 20000;
        }
    }
    {
        const int32_t T = (int32_t)SETUP_SLIDE_MS, t = el > T ? T : el;
        return SET_R.y0 + (STAGE_HUD_Y - SET_R.y0) * t * t / (T * T);   /* out: eased in (gathering speed) */
    }
}
static void setup_slide_start(uint32_t dir, uint32_t now)
{
    ui.setup_slide = (uint8_t)dir, ui.setup_st = now;
    ui.setup_y = (int16_t)setup_slide_y(now);
}
#define SETUP_STEP_MS 30u                /* a step at most this often (about 33 a second) */
static int setup_slide_step(uint32_t now)   /* stage_turn: the slide's next step (1: a band owed, the pass spent) */
{
    static uint32_t slid;
    sc_art_rect a, b;
    int32_t y;
    if (!ui.setup_slide) return 0;
    a = setup_rect();
    y = setup_slide_y(now);
    if (now - ui.setup_st >= setup_slide_ms()) {   /* there: at rest (in), or off the stage (out) */
        const int in = ui.setup_slide == 1u;
        ui.setup_slide = 0;
        stage_pending(in ? sc_art_join(a, SET_R) : a);   /* (in: drawn at rest; out: its last place cleared) */
        return 1;
    }
    if (y == ui.setup_y || now - slid < SETUP_STEP_MS) return 0;   /* (the cast's steps get their passes between) */
    slid = now;
    ui.setup_y = (int16_t)y;
    b = setup_rect();
    stage_pending(sc_art_join(a, b));
    return 1;
}
static void setup_show(void)             /* the card (re)drawn, or taken off */
{
    if (!(ui.page && ui.stage_up)) return;
    if (ui.setup_slide) return;              /* (sliding: its steps draw it, as it is now) */
    if (ui.setup_up) { pop_clear(POP_BAN | POP_HITS | POP_SCORE); setup_draw(0); }
    else { pop_bg(SET_R); cv_blit((uint32_t)SET_R.x0, (uint32_t)SET_R.y0); }
}
static void final_end(void);
static void final_off(void)
{
    ui.final_hold = 0, ui.final_turn = 0;    /* the card and the winner's close-up gone (Player1 back on its idle) */
    if (ui.cast[SC_ART_PLAYER1].clip == SC_ART_PLAYER1_STAND || sc_art_p1_cdx) {   /* (back in its place, on its idle) */
        const sc_art_rect was = stage_box(SC_ART_PLAYER1, stage_frame(SC_ART_PLAYER1));
        ui.cast[SC_ART_PLAYER1].clip = SC_ART_IDLE[SC_ART_PLAYER1], ui.cast[SC_ART_PLAYER1].pos = 0;
        sc_art_p1_cdx = 0, ui.p1_walk_t = 0;
        if (ui.page && ui.stage && ui.stage_up)
            stage_pending(sc_art_on_screen(sc_art_join(was, stage_box(SC_ART_PLAYER1, stage_frame(SC_ART_PLAYER1))),
                                           sc_art_cam_view(&ui.stage_cam)));
    }
    final_end();
}
static void setup_open(uint32_t now)
{
    final_off();                             /* (the last clash's card off: this one in its place, the camera wide) */
    ui.lineup = 0;                           /* (the whole crew back on the stage) */
    ui.setup_up = 1, ui.setup_t = now, ui.setup_row = SETUP_FORMAT;
    if (ui.setup_crew > setup_crew_max()) ui.setup_crew = (uint8_t)setup_crew_max();   /* (a lock: within it) */
    ui.setup_slide = 0;
    if (ui.page && ui.stage_up) { pop_clear(POP_BAN | POP_HITS | POP_SCORE); setup_slide_start(1u, now); }   /* (down from
                                              * the top; the stage not yet drawn: there at once, in its paint) */
    else setup_show();
    app_say("MATCH SETUP", "PLAY: GO");
}
/* CLASH's walk-up (the page entered): the sound system heard from afar, its kick alone. The EQ's BASS, MIDS and TOPS
 * drop to APPROACH_LVL (about -32 dB; SUB as set: the kick's sub through), on the engine only (the knobs and the
 * record keep theirs). Player1's walk-in starts APPROACH_WAIT_MS late; APPROACH_SETUP_MS after it is in place the
 * match setup comes up (approach 2). The cut holds through all of it and PLAY GO's countdown (3, 2, 1 on the
 * beat): round 1's start (GO) drops the whole mix back in, as the knobs have it now; leaving the page (HOME) too */
#define APPROACH_SETUP_MS 2500u
#define APPROACH_MAX_MS 20000u               /* (never stuck ducked: the walk never drawn) */
static void approach_post(uint32_t b, uint8_t v)
{
    if (ui.approach_lvl[b] == v) return;
    ui.approach_lvl[b] = v;
    fx_cc_quiet((uint8_t)(SC_CC_ISO_LVL + b), v);
}
static void approach_begin(uint32_t now)
{
    uint32_t b;
    ui.approach = 1, ui.approach_t = now, ui.walk_delay = 1, ui.setup_due = 0, ui.lineup = 0;
    ui.stage_up = 0;                         /* (the walk-in from its start) */
    for (b = SC_ISO_BASS; b < SC_ISO_BANDS; b++) { ui.approach_lvl[b] = ui.eq[b]; approach_post(b, APPROACH_LVL); }
}
static void approach_end(void)           /* the mix as the knobs have it */
{
    uint32_t b;
    if (!ui.approach) return;
    ui.approach = 0;
    for (b = SC_ISO_BASS; b < SC_ISO_BANDS; b++) approach_post(b, ui.eq[b]);
}
static void approach_turn(uint32_t now)  /* each pass */
{
    const sc_clash *cl = &sc_eng.clash;
    const int idle = cl->state == SC_CLASH_IDLE || cl->state == SC_CLASH_DONE;
    if (ui.approach) {
        if (!ui.page || (!idle && cl->state != SC_CLASH_ARMED)) { approach_end(); ui.setup_due = 0; }   /* round 1 on
                                              * (the countdown's GO), or HOME: the whole mix as the knobs have it */
        else if (!idle) ui.setup_due = 0;    /* (counting down: held) */
        else if (ui.approach == 1u && ui.stage_up && !ui.stage_walk) {   /* in place: still cut, the setup to come */
            ui.approach = 2u;
            ui.setup_due = (now + APPROACH_SETUP_MS) | 1u;
        } else if (ui.approach == 1u && now - ui.approach_t > APPROACH_MAX_MS) {   /* the walk never drawn */
            approach_end(); ui.setup_due = 0;
        }
    }
    if (ui.setup_due && (!ui.page || ui.map || !idle || ui.setup_up)) ui.setup_due = 0;
    else if (ui.setup_due && (int32_t)(now - ui.setup_due) >= 0) { ui.setup_due = 0; setup_open(now); }
}
static void setup_go(void)               /* PLAY: the NPCs drawn, the setup to the clash, the clash started */
{
    static uint32_t rng;
    uint8_t pick[SC_CLASH_CREW], mask = 0;
    uint32_t i;
    sc_event e = sc_hud_event(SC_HUD_START);
    if (sc_evq_room(&sc_keys_q) < 2u) { app_say("CLASH", "BUSY"); return; }   /* both or neither */
    rng ^= plat_ms() * 2654435761u | 1u;
    for (i = 0; i < SC_CLASH_CREW; i++) pick[i] = (uint8_t)i;
    i = 0;
    if (ui.camp) {                           /* a camp's: its own NPC always in, the rest drawn */
        const uint32_t c = (ui.camp - 1u) % SC_CLASH_CREW;
        pick[c] = 0, pick[0] = (uint8_t)c;
        mask = (uint8_t)(1u << c), i = 1;
    }
    for (; i < ui.setup_crew; i++) {         /* a partial shuffle: setup_crew of them, none twice */
        const uint32_t j = i + sc_art_rand(&rng) % (SC_CLASH_CREW - i);
        const uint8_t t = pick[i];
        pick[i] = pick[j], pick[j] = t;
        mask |= (uint8_t)(1u << pick[i]);
    }
    ui.npc_in = mask;                        /* (they battle in the stage's order: the Speaker, the Selector, the MC) */
    ui.lineup = 1;                           /* (only they on the stage, till the next setup) */
    e.d1 = SC_CLASH_SETUP, e.d2 = (uint8_t)(sc_clash_setup_arg(ui.setup_crew, ui.setup_songs) | (ui.militant ? SC_CLASH_SETUP_MILITANT : 0u));   /* (MILITANT: 32-bar
                                              * volleys, a song each) */
    clash_send(e);
    clash_post(SC_HUD_START);
    ui.setup_up = 0;
    setup_slide_start(2u, plat_ms());        /* (off down the screen as the clash starts) */
    app_say("CLASH", "GO");
}
static int setup_button(uint32_t k, uint32_t now)   /* 1: the card's key (taken, or ignored while the card is new) */
{
    char v[16];
    if (k != B_PLAY && k != B_SEL && k != B_OCTDN && k != B_OCTUP)
        return 0;
    if (now - ui.setup_t < SETUP_GUARD_MS)
        return 1;
    if (k == B_PLAY) { setup_go(); return 1; }
    if (k == B_SEL) ui.setup_row = (uint8_t)((ui.setup_row + 1u) % SETUP_ROWS);
    else if (ui.setup_row == SETUP_DIFF) {   /* OCT+ MILITANT (once open), OCT- CHILL */
        if (k == B_OCTUP && !militant_open()) {
            app_say("MILITANT LOCKED", "KO ALL 3 NPCS");
            setup_show();
            return 1;
        }
        ui.militant = (uint8_t)(k == B_OCTUP);
        if (ui.militant && map_host && !militant_told) note_militant();   /* (its rules, the first time a boot) */
    } else {
        uint8_t *p = ui.setup_row == SETUP_FORMAT ? &ui.setup_crew : &ui.setup_songs;
        const int n = (int)*p + (k == B_OCTUP ? 1 : -1);
        const int hi = ui.setup_row == SETUP_FORMAT ? (int)setup_crew_max() : (int)SC_CLASH_SONGS_MAX;
        if (ui.setup_row == SETUP_FORMAT && n > hi && n <= (int)SC_CLASH_CREW) {   /* past the locks: said, kept */
            app_say(n == 2 ? "2 V 1 LOCKED" : "3 V 1 LOCKED", n == 2 ? "KO 2 NPCS FIRST" : "KO ALL 3 NPCS");
            setup_show();
            return 1;
        }
        *p = (uint8_t)(n < 1 ? 1 : n > hi ? hi : n);
    }
    setup_val(ui.setup_row, v);
    app_say(SETUP_ROW[ui.setup_row], v);
    setup_show();
    if (note.up) note_paint();               /* (MILITANT's rules: over the card) */
    return 1;
}
static void setup_turn(const sc_clash *cl)   /* each pass: the card off once a clash runs (MIDI's START too), or off the page */
{
    if (!ui.page || ui.arp || ui.map) ui.setup_slide = 0;   /* (off the page, ARP's or the map: no slide owed) */
    if (ui.setup_up && (!ui.page || ui.arp || ui.map || (cl->state != SC_CLASH_IDLE && cl->state != SC_CLASH_DONE))) {
        ui.setup_up = 0;
        if (ui.page && !ui.arp && !ui.map) setup_slide_start(2u, plat_ms());   /* (MIDI's START: off down the screen too) */
    }
}
static void final_begin(const sc_clash *cl, uint32_t now)   /* the clash over: won (DONE), or stopped with points on the bar */
{
    if (cl->state != SC_CLASH_DONE && !ui.match_score[0] && !ui.match_score[1])
        return;
    ui.final_who = (uint8_t)(cl->over == 1u || ui.match_score[0] > ui.match_score[1] ? SC_ART_PLAYER1
                             : ui.match_score[1] > ui.match_score[0] ? ui.battler : FINAL_DRAW);
    ui.final_up = 1, ui.final_t = now | 1u, ui.final_hold = 1;
    ui.final_turn = 0;
    if (ui.final_who == SC_ART_PLAYER1) {    /* Player1 won: its turnaround (HOME's) wide, back to its standing idle, then
                                              * the close-up on its face (the round win's own attack: that one) */
        if (ui.stage_combo == 1u) ui.stage_combo = 0;
        if (ui.stage_p1 == 2u) {             /* (the round win's turnaround begun: after the walk instead) */
            const sc_art_rect was = stage_box(SC_ART_PLAYER1, stage_frame(SC_ART_PLAYER1));
            ui.cast[SC_ART_PLAYER1].clip = SC_ART_IDLE[SC_ART_PLAYER1], ui.cast[SC_ART_PLAYER1].pos = 0, ui.stage_p1 = 1;
            if (ui.page && ui.stage && ui.stage_up)
                stage_pending(sc_art_on_screen(sc_art_join(was, stage_box(SC_ART_PLAYER1, stage_frame(SC_ART_PLAYER1))),
                                               sc_art_cam_view(&ui.stage_cam)));
        }
        if (!ui.stage_p1 && cl->wins[0] <= ui.stage_wins) ui.stage_p1 = 1;
        ui.final_turn = 1, ui.final_turn_t = now, ui.p1_walk_t = 0;   /* (to centre stage first: FINAL_TURN_MS from its end) */
    } else if (ui.final_who != FINAL_DRAW) { /* (an NPC's close-up now: a round win's attack not yet begun, dropped) */
        if (ui.stage_p1 == 1u) ui.stage_p1 = 0;
        if (ui.stage_combo == 1u) ui.stage_combo = 0;
    }
    if (cl->state == SC_CLASH_DONE) {        /* won or ended: the high score (an abandoned clash, IDLE: never); a camp's:
                                              * its sound system on the map from now on */
        hi_record(ui.match_score[0]);
        if (ui.camp) pb_camp_played(ui.camp);
        if (unl_owed) unl_t = now | 1u;      /* (its unlocks: the map, once the winner's been seen) */
    }
    if (ui.page && ui.stage_up) {
        pop_clear(POP_BAN | POP_HITS | POP_SCORE);   /* (the last trick's popup off the card) */
        final_draw(0);
    } else
        ui.pop_up = 0;
}
static void final_end(void)
{
    if (!ui.final_up)
        return;
    ui.final_up = 0;
    if (ui.page && ui.stage_up) {
        pop_bg(FIN_R);
        cv_blit((uint32_t)FIN_R.x0, (uint32_t)FIN_R.y0);
    }
    vs_paint();
}
/* Effect objects (fx_art.h: records, blasts, sparks; their art apart from the characters' clips): one fired from a
 * point to another over a time (eased), its frames looped at its kind's pace, mirrored or not. A world effect is in the
 * stage's world (CLASH, through the camera, over the cast: stage_paint); a screen effect an overlay over either scene's
 * bands (HOME too: efx_band). Each step that moves it or turns its frame repaints its old box and its new one at once
 * (efx_paint_now: the scene, the overlays, in bands), and its last box as it ends. Main loop only */
typedef struct { uint8_t on, kind, flip, screen; int16_t x0, y0, x1, y1; uint32_t t0, dur; sc_art_fx_at cur; sc_art_rect at; } fx_obj;
static fx_obj fxo[SC_ART_FX_MAX];
static void efx_where(fx_obj *o, uint32_t now)   /* its frame and anchor at now */
{
    const uint32_t el = ms_since(now, o->t0), u = el >= o->dur ? 256u : el * 256u / o->dur;   /* (its stamp plat_ms(): may
                                                    be ahead of the pass's now, never read as long past) */
    const int32_t e = sc_art_ease((int32_t)u);
    const sc_fx_kind *k = &SC_FX_KIND[o->kind % SC_FX_KINDS];
    o->cur.f = (uint8_t)(k->first + el / k->ms % k->n);
    o->cur.flip = o->flip;
    o->cur.x = (int16_t)(o->x0 + (o->x1 - o->x0) * e / 256);
    o->cur.y = (int16_t)(o->y0 + (o->y1 - o->y0) * e / 256);
}
static sc_art_rect efx_box(const fx_obj *o)   /* its box on the screen (x0 >= x1: off it) */
{
    sc_art_rect b = sc_art_fx_box(&o->cur);
    if (!o->screen) return sc_art_on_screen(b, sc_art_cam_view(&ui.stage_cam));
    b.x0 = sc_art_clamp(b.x0, 0, 240), b.x1 = sc_art_clamp(b.x1, 0, 240);
    b.y0 = sc_art_clamp(b.y0, 0, 240), b.y1 = sc_art_clamp(b.y1, 0, 240);
    if (b.y0 >= b.y1) b.x1 = b.x0;
    return b;
}
static int efx_up(const fx_obj *o) { return o->on && (o->screen ? pop_scene() : ui.page && ui.stage_up); }
static void efx_paint_now(sc_art_rect r)  /* the scene's rect r repainted at once, its overlays over it, in bands */
{
    if (r.x0 >= r.x1 || r.y0 >= r.y1 || !pop_scene()) return;
    for (int32_t y = r.y0; y < r.y1;) {
        sc_art_rect b = sc_art_band(r, y);
        y = b.y1;
        if (!scene_clip(&b)) continue;
        pop_bg(b);
        overlays_into(b);
        cv_blit((uint32_t)b.x0, (uint32_t)b.y0);
    }
}
/* an effect of kind (fx_art.h SC_FX_*) from world (x0, y0) to (x1, y1) over ms, mirrored (flip), a screen effect
 * (screen: over HOME or the stage, unmoved by the camera) or a world one; its slot, -1 all busy */
static int efx_fire(uint32_t kind, int32_t x0, int32_t y0, int32_t x1, int32_t y1, uint32_t ms, int flip, int screen)
{
    if (!screen && en_from_efx(kind, x0, y0, x1, y1, ms)) return 0;   /* (ENERGY FX's: light, not the old drawing) */
    for (uint32_t i = 0; i < SC_ART_FX_MAX; i++) {
        fx_obj *o = &fxo[i];
        if (o->on) continue;
        *o = (fx_obj){1, (uint8_t)(kind % SC_FX_KINDS), (uint8_t)(flip != 0), (uint8_t)(screen != 0), (int16_t)x0, (int16_t)y0,
                      (int16_t)x1, (int16_t)y1, plat_ms(), ms ? ms : 1u, {0, 0, 0, 0}, {0, 0, 0, 0}};
        efx_where(o, o->t0);
        o->at = efx_up(o) ? efx_box(o) : (sc_art_rect){0, 0, 0, 0};
        efx_paint_now(o->at);
        return (int)i;
    }
    return -1;
}
static void efx_turn(uint32_t now)        /* each pass: each effect moved on, repainted where it changed; ended */
{
    npc_hit_turn(now);                       /* (a throw landed: its spark, first) */
    for (uint32_t i = 0; i < SC_ART_FX_MAX; i++) {
        fx_obj *o = &fxo[i];
        if (!o->on) continue;
        if (ms_since(now, o->t0) >= o->dur) { o->on = 0; if (pop_scene()) efx_paint_now(o->at); continue; }
        const sc_art_fx_at was = o->cur;
        efx_where(o, now);
        if (!efx_up(o)) { o->at = (sc_art_rect){0, 0, 0, 0}; continue; }   /* (its scene not up: shown when it is) */
        if (was.f == o->cur.f && was.x == o->cur.x && was.y == o->cur.y && o->at.x0 < o->at.x1) continue;
        const sc_art_rect nb = efx_box(o);
        const sc_art_rect r = o->at.x0 < o->at.x1 ? (nb.x0 < nb.x1 ? sc_art_join(o->at, nb) : o->at) : nb;
        o->at = nb;
        efx_paint_now(r);
        if (!o->screen) {                    /* (gone off the world's edge, its last box cleared: over; out of a zoom's
                                              * shot alone it goes on) */
            const sc_art_rect w = sc_art_fx_box(&o->cur);
            if (w.x1 <= 0 || w.x0 >= SC_ART_W) { o->on = 0; o->at = (sc_art_rect){0, 0, 0, 0}; }
        }
    }
}
static void efx_scene(sc_art_scene *sc)   /* the world effects into a stage scene */
{
    for (uint32_t i = 0; i < SC_ART_FX_MAX; i++)
        if (fxo[i].on && !fxo[i].screen && sc->nfx < SC_ART_FX_MAX) sc->fx[sc->nfx++] = fxo[i].cur;
}
static void efx_band(const sc_art_rect *b)   /* the screen effects over a band (an overlay) */
{
    if (!b) return;
    for (uint32_t i = 0; i < SC_ART_FX_MAX; i++)
        if (efx_up(&fxo[i]) && fxo[i].screen) sc_art_fx_v(cv_px, *b, &fxo[i].cur, 0, SC_ART_TOP, 0);
}
static uint32_t efx_count(void) { uint32_t n = 0; for (uint32_t i = 0; i < SC_ART_FX_MAX; i++) n += fxo[i].on; return n; }
/* overlays: what a scene's bands carry on top of them, in order, each drawing its share of a band (a part it doesn't
 * meet: nothing); stage-only ones only on the clash page. A new card or popup: its row here */
static void pop_band(const sc_art_rect *b) { if (ui.pop_up) pop_paint(ui.pop_up, plat_ms(), b); }
/* MILITANT's fumble (THPS's bail): a side's melodica run, its last note with no trick after it within MEL_FUMBLE_MS:
 * the chain dropped, none of its points counted (taken off the side's), its grind gone; FUMBLE! and the points lost
 * in red, falling off the screen. The NPC's too (now and then it lets one go: npc_phrase_end) */
#define MEL_FUMBLE_MS 3000u
#define FUMBLE_MS 900u
static sc_art_rect fumble_r(void)
{
    sc_art_rect r = pop_r(2);
    r.y1 = r.y0 + 110 > STAGE_HUD_Y ? STAGE_HUD_Y : r.y0 + 110;
    return r;
}
static void fumble_draw(uint32_t now, const sc_art_rect *band)   /* its fall now: whole (band 0) or a band's share */
{
    const sc_art_rect r = fumble_r();
    const uint32_t el = now - ui.fumble_t < FUMBLE_MS ? now - ui.fumble_t : FUMBLE_MS;
    const int32_t dy = (int32_t)(el * el / 7000u), w = r.x1 - r.x0 - 4;   /* (falling faster: ~115 px at the end) */
    char t[16];
    if (!pop_part(r, band)) return;
    t[0] = '-';
    num_text(ui.fumble_pts, t + 1);
    pop_text_at(TX_RIGHT, w, dy, &FONT_B, "FUMBLE!", RASTA_RED, C_BLACK);
    pop_text_at(TX_RIGHT, w, dy + 19, &FONT_B, t, RGB(255, 60, 60), C_BLACK);
    if (!band) cv_blit((uint32_t)r.x0, (uint32_t)r.y0);
}
static void fumble_band(const sc_art_rect *b) { if (ui.fumble_t) fumble_draw(plat_ms(), b); }
static int fumble_live(void) { return ui.militant && ui.page && !ui.arp && !ui.map && clash_live(); }
static void fumble_turn(uint32_t now)    /* each pass: a fumble due (the side playing's chain dropped), its fall drawn */
{
    const uint32_t sd = sc_eng.clash.side & 1u;
    if (!fumble_live()) ui.fb_last[0] = ui.fb_last[1] = 0;
    ui.fb_last[sd ^ 1u] = 0;                 /* (the other side's run: ended with its round) */
    if (ui.fb_last[sd] && now - ui.fb_last[sd] >= MEL_FUMBLE_MS) {
        const uint32_t p = ui.fb_pts[sd];
        ui.fb_last[sd] = 0, ui.fb_pts[sd] = 0;
        if (sd) ui.npc_grind = 0, npc_gest.chain = 0;
        else ui.grind = ui.grind_run = 0, sc_gest_st.chain = 0;   /* (the chain gone: the next trick HITS 1) */
        ui.clash_score[sd] = ui.clash_score[sd] > p ? ui.clash_score[sd] - p : 0u;
        ui.match_score[sd] = ui.match_score[sd] > p ? ui.match_score[sd] - p : 0u;
        ui.score_from = ui.score_to = ui.match_score[sd];
        vs_paint();
        chain_fumbles[sd]++;
        app_say("FUMBLE!", sd ? NPC_NAME[ui.battler % SC_ART_CHARS] : "CHAIN DROPPED");
        if (pop_scene()) {
            pop_clear(POP_HITS | POP_SCORE);
            ui.fumble_pts = p, ui.fumble_t = now | 1u;
            fumble_draw(now, 0);
        }
        return;
    }
    if (!ui.fumble_t) return;
    if (!pop_scene() || now - ui.fumble_t >= FUMBLE_MS) {   /* over: its rows the scene's again */
        ui.fumble_t = 0;
        if (pop_scene()) { const sc_art_rect r = fumble_r(); pop_bg(r); cv_blit((uint32_t)r.x0, (uint32_t)r.y0); }
        return;
    }
    {
        static uint32_t at;
        if (now - at < POP_ANIM_MS) return;
        at = now;
        pop_bg(fumble_r());
        fumble_draw(now, 0);
    }
}
static void vs_band(const sc_art_rect *b) { if (ui.vs_up) vs_draw(b); }
static void final_band(const sc_art_rect *b) { if (ui.final_up) final_draw(b); }
static void cont_band(const sc_art_rect *b) { if (ui.cont_up) cont_draw(b); }
static void setup_band(const sc_art_rect *b) { if (ui.setup_up || ui.setup_slide == 2u) setup_draw(b); }
/* the match's countdown (the engine's count_left, read only: its beats, its blips): 3, 2, 1 big at the stage's
 * centre, then GO! as round 1 starts, COUNT_GO_MS */
#define COUNT_GO_MS 700u
static const sc_art_rect COUNT_R = {60, 96, 180, 140};
static void count_draw(const sc_art_rect *band)
{
    static const uint16_t C[5] = {0, RASTA_GREEN, RASTA_GOLD, RASTA_RED, C_WHITE};
    char t[4] = {0};
    if (!pop_part(COUNT_R, band)) return;
    if (ui.count_up == 4u) t[0] = 'G', t[1] = 'O', t[2] = '!';
    else t[0] = (char)('0' + ui.count_up);
    text_fx_at(TX_CENTRE, (COUNT_R.x1 - COUNT_R.x0) / 2 + pox, 6 + poy, &FONT_L, t, C[ui.count_up % 5u], C_BLACK, C_BLACK,
               TX_SHADOW | TX_THICK);
    if (!band) cv_blit((uint32_t)COUNT_R.x0, (uint32_t)COUNT_R.y0);
}
static void count_band(const sc_art_rect *b) { if (ui.count_up) count_draw(b); }
static void count_turn(uint32_t now)     /* each pass: the count as the engine has it (display state only) */
{
    const uint8_t left = sc_eng.count_left;
    uint8_t want = ui.count_up;
    if (left) want = left;
    else if (ui.count_up && ui.count_up != 4u)
        want = sc_eng.clash.state == SC_CLASH_PLAYING ? 4u : 0u;   /* round 1 on: GO!; an abort: gone */
    else if (ui.count_up == 4u && now - ui.count_t >= COUNT_GO_MS) want = 0;
    if (!ui.page || !ui.stage_up) { ui.count_up = left ? left : 0; return; }   /* (off the page: nothing to draw) */
    if (want == ui.count_up) return;
    if (want == 4u) ui.count_t = now;
    ui.count_up = want;
    pop_bg(COUNT_R);                         /* the stage under it, every overlay (the count's own too, as it is now) */
    overlays_into(COUNT_R);
    cv_blit((uint32_t)COUNT_R.x0, (uint32_t)COUNT_R.y0);
}
static const struct { uint8_t stage; void (*draw)(const sc_art_rect *band); } OVERLAY[] = {
    {0, efx_band}, {0, pop_band}, {1, fumble_band}, {1, vs_band}, {1, final_band}, {1, cont_band}, {1, setup_band}, {1, count_band}, {0, note_band}};
static void overlays_into(sc_art_rect band)
{
    for (uint32_t i = 0; i < sizeof OVERLAY / sizeof OVERLAY[0]; i++)
        if (!OVERLAY[i].stage || ui.page) OVERLAY[i].draw(&band);
}
static void pop_cool(uint8_t move, uint32_t now)   /* the banner: the move, COOL DOWN in grey where its grade goes */
{
    ui.pop.move = move;                      /* (the chain's HITS and points as they were: those parts may still be up) */
    ui.pop.block = sc_gest_block(move);
    ui.pop.timing = POP_COOL;
    ui.pop.combo = 0;
    ui.pop_until = now + POP_MS;
    ui.pop_up |= POP_BAN;
    ui.pop_t = now;
    ui.score_from = ui.score_to;             /* (a score still up: no count again) */
    pop_ban_home = 0;
    if (pop_scene())
        pop_paint(POP_BAN, now, 0);
    if (ann_on()) {
        char t[40] = "";
        text_cat(t, sc_gest_name(move));
        text_cat(t, " COOL DOWN");
        ann_say(t, 0, ANN_NOW);
    }
}
static void pop_show(const sc_gest_hit *h, uint32_t now)
{
    sc_gest_hit cash;
    if (!ui.arp && !ui.map && (ui.page ? !(sc_eng.clash.side & 1u) : 1) && ui.grind && h->points) {
                                              /* MELODICA: side A's grind (or HOME's) cashed in on this hit (its points as the
                                              * rules gave them: cap, halving); HOME's chain score takes the extra too */
        const uint32_t p = sc_satta_grind_pts(h->points, ui.grind);
        if (!ui.page) sc_gest_st.score += p - h->points;
        char t[12];
        cash = *h, cash.points = (uint16_t)(p > 0xFFFFu ? 0xFFFFu : p), h = &cash;
        t[0] = 'X'; t[1] = 0; int_text((int32_t)(16u + ui.grind) * 100 / 16, t + 1); text_cat(t, "%");
        app_say("MELODICA GRIND", t);
        ui.grind = 0, ui.grind_run = 0, grind_cashed++;
    } else if (ui.page && !ui.arp && !ui.map && (sc_eng.clash.side & 1u) && ui.npc_grind && h->points) {
        const uint32_t p = sc_satta_grind_pts(h->points, ui.npc_grind);   /* the NPC's grind: cashed on its trick alike */
        cash = *h, cash.points = (uint16_t)(p > 0xFFFFu ? 0xFFFFu : p), h = &cash;
        ui.npc_grind = 0;
    }
    if (ui.page && !ui.arp && !ui.map) {     /* a side's chain: its points so far (MILITANT's fumble's to lose), a trick
                                              * last (landed: none owed) */
        const uint32_t sd = sc_eng.clash.side & 1u;
        if (h->chain <= 1u && !ui.fb_last[sd]) ui.fb_pts[sd] = 0;
        ui.fb_pts[sd] += h->points, ui.fb_last[sd] = 0;
    }
    ui.pop_mel = 0;                          /* (a trick's popup: its own banner and HITS) */
    const uint32_t shown = ui.score_from + (ui.score_to - ui.score_from) * ((now - ui.pop_t) < POP_COUNT_MS ? now - ui.pop_t : POP_COUNT_MS) / POP_COUNT_MS;
    if (!((ui.pop_up & POP_BAN) && ui.pop.combo && !h->combo)) {   /* a combo up: its banner not covered by a single */
        ui.pop = *h;
        ui.pop_until = now + (h->combo ? POP_COMBO_MS : POP_MS);
        ui.pop_up |= POP_BAN;
        pop_ban_home = 0;                    /* (the slide: painted on until a frame lands it home) */
    } else {
        ui.pop.chain = h->chain, ui.pop.mult = h->mult, ui.pop.points = h->points;
    }
    ui.pop_t = now;
    if (ui.page) {                           /* CLASH: the side's points this pair of rounds, adding up */
        const uint32_t side = sc_eng.clash.side & 1u;
        ui.score_from = ui.match_score[side];
        ui.clash_score[side] += h->points;
        ui.match_score[side] += h->points;
        ui.score_to = ui.match_score[side];
        vs_paint();
        if (side)                            /* the NPC dubbing attacks: a combo its ATTACK2 (one owed kept: the bigger) */
            ui.npc_atk = h->combo ? 2u : ui.npc_atk ? ui.npc_atk : 1u;
        if (!side) {                         /* Player1 attacks: a single Attack1, a combo bigger (the WHEEL the biggest) */
            const uint8_t t = (uint8_t)(!h->combo ? 1u : h->move == SC_GM_WHEEL ? 3u : 2u);
            if (ui.stage_combo == 1u && t > ui.stage_tier) ui.stage_tier = t;   /* still zooming in: the bigger attack */
            else if ((!ui.stage_combo || t > ui.stage_tier) && t > ui.atk_tier) ui.atk_tier = t;   /* (one under way: only a bigger) */
        }
    } else {
        ui.score_from = h->chain > 1u ? shown : 0u;   /* HOME: a new chain's score counts up from 0 */
        ui.score_to = sc_gest_st.score;
    }
    ui.chain_until = now + SC_GEST_CHAIN_MS;
    if (ui.arp && (ui.pop_up & POP_SCORE)) pop_clear(POP_SCORE);   /* (DUB VERSION: freeform, no score shown, nor one left up) */
    ui.pop_up |= (ui.arp ? 0u : POP_SCORE) | (h->chain >= 2u ? POP_HITS : 0u);
    ui.pop_anim = now + POP_ANIM_MS;
    if (pop_scene())
        pop_paint(POP_BAN | POP_HITS | POP_SCORE, now, 0);
    if (ann_on() && (int32_t)(now - ui.msg_until) >= 0) {   /* (a header message still being read: not cut off) */
        char t[40] = "";
        text_cat(t, sc_gest_name(h->move));
        if (h->chain >= 2u) { char n[6]; text_cat(t, " "); int_text((int32_t)h->chain, n); text_cat(t, n); text_cat(t, " HITS"); }
        ann_say(t, 0, ANN_NOW);
    }
}

static uint32_t grind_pts_total;         /* (the host checks: the points the melodica's notes scored) */
static void fb_note(uint32_t sd, const sc_gest *g, uint32_t pts, uint32_t now)   /* a side's melodica note: on its chain
                                              * (a new chain, none up), a trick owed after it (MILITANT) */
{
    if (!ui.fb_last[sd] && (!g->chain || now - g->chain_t > SC_GEST_CHAIN_MS)) ui.fb_pts[sd] = 0;
    ui.fb_pts[sd] += pts, ui.fb_last[sd] = now | 1u;
}
static void mel_pop(uint8_t gr, uint32_t now)   /* a melodica note judged in side A (MELODICA on): its points (THPS's grind:
                                              * as it builds, at the chain's multiplier) on the score, and the popup
                                              * (down with the score text, no banner: the notes' count, its grade, the
                                              * chain's multiplier; +points, MELODICA, the total counting up); a miss shows the chain halved. A grace: nothing */
{
    const uint32_t pts = sc_satta_grind_note_pts(gr, ui.grind);
    const uint32_t shown = ui.score_from + (ui.score_to - ui.score_from) * ((now - ui.pop_t) < POP_COUNT_MS ? now - ui.pop_t : POP_COUNT_MS) / POP_COUNT_MS;
    if (gr == SC_SATTA_GRACE || gr >= SC_SATTA_PEND) return;
    if (ui.page) fb_note(0, &sc_gest_st, pts, now);
    if ((ui.pop_up & POP_BAN) && !ui.pop_mel && (int32_t)(now - ui.pop_until) < 0) {   /* a trick's banner up: kept, the
                                              * score alone counts (the chain shows on the next note's) */
        ui.score_from = shown;
        if (ui.page) ui.clash_score[0] += pts, ui.match_score[0] += pts, ui.score_to = ui.match_score[0];
        else sc_gest_st.score += pts, ui.score_to = sc_gest_st.score;
        grind_pts_total += pts;
        if (pts) vs_paint();
        return;
    }
    if (ui.pop_up & POP_BAN) pop_clear(POP_BAN);   /* (a trick's, done: down with the score text alone) */
    ui.pop = (sc_gest_hit){0, 1u, 0, 0, ui.grind_run, 4, 0, 0, (uint16_t)pts};
    ui.pop_mel = (uint8_t)(gr + 1u);
    ui.pop_until = now + POP_MS;
    ui.pop_up |= POP_HITS | POP_SCORE;
    ui.pop_t = now;
    ui.score_from = shown;
    if (ui.page) ui.clash_score[0] += pts, ui.match_score[0] += pts, ui.score_to = ui.match_score[0];
    else sc_gest_st.score += pts, ui.score_to = sc_gest_st.score;   /* (HOME: the chain's score, as its tricks') */
    ui.chain_until = now + (sc_gest_st.chain ? SC_GEST_CHAIN_MS : POP_MS);   /* (a linked chain: its HITS kept up) */
    grind_pts_total += pts;
    vs_paint();
}
static int clash_live(void)              /* the clash page in a round (playing or pulled up) */
{
    return ui.page && (sc_eng.clash.state == SC_CLASH_PLAYING || sc_eng.clash.state == SC_CLASH_RELOAD);
}
static int npc_on(void)                  /* side B's round in CLASH: its NPC's tricks */
{
    return sc_ok && clash_live() && sc_eng.clash.side;
}
static int music_on(void);
static int npc_dub(void)                 /* an NPC's tricks played: side B's round, or ARP's dub once its venue is shown and
                                          * the music plays (none: it stands on its key frame, waiting; a trick under way
                                          * cut short, its knobs back) */
{
    return npc_on() || (sc_ok && ui.arp == ARP_DUB && ui.stage_up && !smk.on && !ui.spot_t && music_on()
                        && (!ui.mega || mega_npc_turn()));   /* (FOREST SOUND: its turn's NPC only) */
}
/* DUB SATTA (satta.h), main loop: the ear on in ARP's dub (DUB VERSION or DUB SATTA) with BT / USB the source, else no
 * work at all (nor in the render); frozen by the BT pause (music_on: at once, as ARP's NPC) and SEL's pull-up (the
 * render adds the scrub / REWIND duck, the backspin, a drop, the smoke). The NPC's melodica: a phrase (a skank groove
 * or a solo, 1-2 bars) composed at its call's start, played on the 16th grid: DUB SATTA's call-and-response (its call
 * bars; the player answers, judged), DUB VERSION's now and then (about one bar start in six). Paused or frozen: its
 * notes let go at once and the phrase dropped (none resumed or fired across the freeze) */
#define SAT_NOTES 6u
static struct { uint32_t step, rng, ph_at, next; uint8_t ph_on; sc_satta_phrase ph; uint8_t note[SAT_NOTES]; uint32_t off[SAT_NOTES]; uint32_t sig, hdr_at;     uint32_t shift;                      /* the beat lock's shift (ticks) the phrase plays on */
} satn;
static uint32_t mega_bar(void)           /* the bar now, on DUB SATTA's bar lines (its phrases') */
{
    const uint32_t tick = sc_eng.clock.tick;
    return (tick >= satn.shift ? tick - satn.shift : 0u) / (SC_PPQN * 4u);
}
static void mega_sync(void)              /* FOREST SOUND's turn as the bars stand now (whoever asks first: none stale):
                                          * TUBBY-BOT, ARK-201, PROF-SCI, Player1, MEGA_TURN_BARS each from the first
                                          * bar line; no music, Player1's */
{
    if (ui.mega != 2u) return;
    const uint32_t b = mega_bar();
    if (b != ui.mega_bar0) ui.mega_bar0 = b, ui.mega_n++;
    const uint8_t want = !music_on() ? (uint8_t)MEGA_P1 : !ui.mega_n ? (uint8_t)MEGA_NONE
                       : (uint8_t)((ui.mega_n - 1u) / MEGA_TURN_BARS % 4u);
    if (want == ui.baton) return;
    ui.baton = want, MEGA_COUNT(mega_turns);
    if (want < SC_CLASH_CREW) ui.battler = want;   /* (its tricks, its phrases' style) */
    hdr_owed = 1;
    if (want == MEGA_P1) app_say("DUB-1", "YOUR TURN");
    else if (want < SC_CLASH_CREW) app_say(NPC_NAME[want], "STEPPING UP");
}
static int mega_npc_turn(void) { mega_sync(); return ui.mega == 2u && ui.baton < SC_CLASH_CREW; }
static uint32_t mega_bars_left(void)     /* the turn's bars still to come, this one's included */
{
    mega_sync();
    return ui.mega_n ? MEGA_TURN_BARS - (ui.mega_n - 1u) % MEGA_TURN_BARS : 0u;
}
static uint32_t satta_npc_notes;             /* the NPC's melodica notes played (the host checks) */
static void satta_offs(uint32_t tick, int all)
{
    for (uint32_t k = 0; k < SAT_NOTES; k++)
        if (satn.note[k] && (all || (int32_t)(tick - satn.off[k]) >= 0)) { key_post(SC_EV_NOTE_OFF, satn.note[k], 0); satn.note[k] = 0; }
}
static void npc_phrase_end(void);
static void npc_mel_note(uint32_t now)   /* CLASH: the NPC's melodica note (in key, composed so): its grind, scored on side B */
{
    const uint32_t pts = sc_satta_grind_note_pts(SC_SATTA_SCALE, ui.npc_grind);
    ui.npc_grind = sc_satta_grind(ui.npc_grind, SC_SATTA_SCALE);
    fb_note(1, &npc_gest, pts, now);
    ui.npc_note_t = now | 1u;
    ui.clash_score[1] += pts, ui.match_score[1] += pts, npc_mel_pts += pts;
    if (pts) vs_paint();
}
static int npc_mel_clash(void) { return ui.page && !ui.arp && !ui.map && npc_on(); }   /* CLASH's side B: its melodica too */
#define NPC_GATE_MS 3000u                /* side B: the NPC's melodica first, this long after its last note */
static int p1_gated(uint32_t now)
{
    if (ui.mega) return ui.baton != MEGA_P1;   /* FOREST SOUND: Player1's keys its turn's only */
    if (!npc_mel_clash()) { ui.npc_note_t = 0; return 0; }
    return ui.npc_note_t && now - ui.npc_note_t < NPC_GATE_MS;
}
static int npc_mel_due(void) { return (ui.arp == ARP_DUB || npc_mel_clash()) && satn.ph_on; }
static int npc_mel_sounding(void)
{
    for (uint32_t k = 0; k < SAT_NOTES; k++)
        if (satn.note[k]) return 1;
    return 0;
}
/* The ear on the CLASH page too (the same one, satta.c), only while its MELODICA or its key guide is on: the grind's
 * judge and the guide's key. The grind (satta.h sc_satta_grind): side A's round alone (the player's knobs, its tricks
 * scored), from 0 at each side, page, abort, and at a freeze that is not a trick's own (a dropped tune, the smoke, the
 * BT pause: a REWIND scrub, the backspin and SEL's pull-up are tricks, the grind kept for them to cash in) */
static int clash_ear(void) { return ui.page && !ui.arp && !ui.map && 1; }
static int home_ear(void) { return !ui.page && !ui.arp && !ui.map; }   /* HOME: the ear on (its grind; its key guide if on) */
static int grind_live(void)              /* the melodica's grind: CLASH's side A with MELODICA on, or HOME (practice, no NPC) */
{
    return sc_ok && !ui.arp && !ui.map && (ui.page ? clash_live() && !sc_eng.clash.side : !smk.on);
}
/* the NPC's beat lock: the song's beats where the clock's are not (BPM sync matches the tempo, not the phase). Each
 * strong onset (bpm.c's, through clkauto) binned by its tick in the clock's beat, the bins decaying: their peak (with
 * its neighbours) the song's beat; the NPC's 16th grid shifted onto it (its skanks on the song's off-beats). Too few
 * onsets yet: no shift */
#define BEAT_BINS (SC_PPQN / 2u)            /* (two ticks a bin) */
static uint16_t beat_bin[BEAT_BINS];
static uint32_t beat_seen, beat_shift, beat_mass;
static void beat_phase_poll(uint32_t tick)
{
    const uint32_t n = sc_eng.cauto.onsets;
    (void)tick;
    if (n == beat_seen) return;
    beat_seen = n;
    if (!music_on()) return;
    {
        uint32_t i, best = 0, bv = 0;
        for (i = 0; i < BEAT_BINS; i++) beat_bin[i] = (uint16_t)(beat_bin[i] - (beat_bin[i] >> 5));   /* (~32 onsets' memory) */
        i = sc_eng.cauto.onset_tick % SC_PPQN / 2u;
        beat_bin[i] = (uint16_t)(beat_bin[i] + 256u > 0xFFFFu ? 0xFFFFu : beat_bin[i] + 256u);
        if (beat_mass < 64u) beat_mass++;
        for (i = 0; i < BEAT_BINS; i++) {
            const uint32_t v = 2u * beat_bin[i] + beat_bin[(i + 1u) % BEAT_BINS] + beat_bin[(i + BEAT_BINS - 1u) % BEAT_BINS];
            if (v > bv) bv = v, best = i;
        }
        beat_shift = beat_mass >= 16u ? best * 2u : 0u;
    }
}
static void guide_turn(int dub)          /* the key guide: the held key's keys lit at the mid level (input: plat_lights_mid) */
{
    const int on = sat.on && (dub ? ui.guide_dub : ui.arp == ARP_OFF && ui.page && !ui.map ? ui.guide_clash : home_ear() && ui.guide_home);
    uint32_t pcs, k, m = 0;
    if (!on) { sat_guide = (sc_satta_guide){0, 0, 0}; guide_keys = 0; return; }
    pcs = sc_satta_guide_step(&sat_guide, &sat, plat_ms());
    for (k = 0; pcs && k < NKEYS; k++)      /* key k: MIDI 53 + k + the octave's */
        if (pcs >> ((uint32_t)(53 + (int32_t)k + 12 * set.octave + 120) % 12u) & 1u) m |= 1u << k;
    guide_keys = m;
}
static void satta_turn(void)
{
    const int dub = sc_ok && ui.arp == ARP_DUB, ear = dub || (sc_ok && (clash_ear() || home_ear()));
    const uint32_t tick = sc_eng.clock.tick;
    beat_phase_poll(tick);
    if (!satn.ph_on) satn.shift = beat_shift;   /* (moved between phrases only: none skipped or played twice) */
    const uint32_t st = (tick >= satn.shift ? tick - satn.shift : 0u) / (SC_PPQN / 4u);
    sc_satta_hit h;
    sat.on = (uint8_t)(ear && sc_engine_source(&sc_eng) != SC_SRC_SYNTH);
    sat.hold_app = (uint8_t)((ear && !music_on() ? SC_SATTA_H_PAUSE : 0u) | (ui.sel_pull ? SC_SATTA_H_PULL : 0u));
    if (!grind_live() || ((sat.hold_eng | sat.hold_app) & (SC_SATTA_H_DROP | SC_SATTA_H_SMOKE | SC_SATTA_H_PAUSE))) ui.grind = ui.grind_run = 0;
    guide_turn(dub);
    {
        MON_T0();
        sc_satta_step(&sat);
        MON_MAX(sat);
        sc_btin_feed_poll(&sc_bt_feed, SC_BTIN_CPU0);   /* (the BT ring fed after the YIN) */
        MON_FEED();
    }
#if defined(APP_MON) && !defined(PLAT_HOST)
    mon.hold |= sat.hold_eng | sat.hold_app;
#endif
    {   /* the header's readout moved: the header again */
        const uint32_t sig = sat.locked | (uint32_t)sat.root << 1 | (uint32_t)sat.fam << 5 | (uint32_t)(sat.conf / 10u) << 8
                             | (uint32_t)sat.frozen << 16 | (uint32_t)(sat.bass & 0x7F) << 17 | (sat.pts & 0xFFu) << 24;
        if (dub && sig != satn.sig && plat_ms() - satn.hdr_at >= 500u) {   /* (at most twice a second: a header is ~13 ms) */
            satn.sig = sig; hdr_owed = 1; satn.hdr_at = plat_ms();
#if defined(APP_MON) && !defined(PLAT_HOST)
            mon.redraws++;
#endif
        }
    }
    if (!npc_mel_clash()) ui.npc_grind = 0;
    if (!((dub && npc_dub()) || npc_mel_clash()) || sat.frozen || !sat.locked) { satta_offs(tick, 1); satn.ph_on = 0; return; }   /* (the phrase dropped) */
    satta_offs(tick, 0);
    if (st == satn.step) return;
    satn.step = st;
    if (!satn.rng) satn.rng = plat_ms() | 1u;
    {
        const uint8_t style = (uint8_t)((ui.arp && !ui.mega ? ui.arp_npc : ui.battler) % SC_SATTA_NSTYLE);
        if (satn.ph_on && st - satn.ph_at >= satn.ph.bars * 16u) satn.ph_on = 0, npc_phrase_end();   /* (played out: a breath till the next) */
        if (!satn.ph_on && st % 16u == 0u) {     /* a bar line: DUB SATTA's call starts; DUB VERSION's spot now and then */
            const uint32_t r = (satn.rng = satn.rng * 1664525u + 1013904223u) >> 24;
            static const uint8_t SKANK_PCT[SC_SATTA_NSTYLE] = {70, 50, 40};   /* (a skank's share: TUBBY-BOT's most) */
            if (ui.satta ? (int32_t)(st - satn.next) >= 0 : (npc_mel_force || r < (ui.mega ? 192u : npc_mel_clash() && ui.militant ? 77u : 43u))) {   /* (DUB SATTA: a call, then
                                              * the player's answer as long; MILITANT's NPC: more often) */
                const uint8_t kind = (r * 100u >> 8) % 100u < SKANK_PCT[style] ? SC_SATTA_PH_SKANK : SC_SATTA_PH_SOLO;
                npc_mel_force = 0;
                satn.ph_on = (uint8_t)sc_satta_compose(&sat, style, kind, &satn.rng, &satn.ph);
                if (ui.mega && satn.ph_on && satn.ph.bars > mega_bars_left()) satn.ph_on = 0;   /* (FOREST SOUND: one that
                                              * would run past its turn not begun: the next one's space left clear) */
                satn.ph_at = st;
                satn.next = st + 32u * satn.ph.bars;
            }
        }
        if (!satn.ph_on) return;
        while (sc_evq_room(&sc_keys_q) >= 8u && sc_satta_play(&sat, &satn.ph, st - satn.ph_at, &h))
            for (uint32_t i = 0; i < h.n; i++) {
                uint32_t k;
                for (k = 0; k < SAT_NOTES; k++)   /* (the same note sounding: let go first, so its off never cuts the new one) */
                    if (satn.note[k] == h.note[i]) { key_post(SC_EV_NOTE_OFF, satn.note[k], 0); satn.note[k] = 0; }
                for (k = 0; k < SAT_NOTES && satn.note[k]; k++) {}
                if (k == SAT_NOTES) break;
                key_post(SC_EV_NOTE_ON, h.note[i], h.vel);
                satn.note[k] = h.note[i];
                satn.off[k] = tick + (h.flags & SC_SATTA_F_STACC ? SC_PPQN / 8u                     /* crisp: half a 16th */
                                      : h.flags & SC_SATTA_F_LEGATO ? h.len16 * (SC_PPQN / 4u) + 1u  /* slurred: into the next */
                                      : h.len16 * (SC_PPQN / 4u) - 1u);
                satta_npc_notes++;
                if (ui.mega && !mega_npc_turn()) MEGA_COUNT(mega_overlap);
                if (npc_mel_clash()) npc_mel_note(plat_ms());
            }
    }
}
static void satta_key(int32_t note, int on)   /* the player's key in DUB SATTA, CLASH's side A with MELODICA on, or HOME:
                                              * judged against the held key (CLASH's and HOME's: into the grind) */
{
    const int dub = ui.satta && ui.arp == ARP_DUB, grind = grind_live() && sat.on;
    if (on && ui.mega && ui.baton != MEGA_P1) MEGA_COUNT(mega_overlap);   /* (FOREST SOUND: a key out of Player1's turn) */
    if (on) dv_kick(1);                       /* (a melodica note: HOME's, FOREST SOUND's DUB VISION) */
    const int counter = npc_mel_clash() && sat.on && !p1_gated(plat_ms());   /* side B, the NPC not playing: a counter */
    uint8_t gr;
    if ((!dub && !grind && !counter) || note < 0 || note > 127) return;
    gr = on ? sc_satta_note_on(&sat, (uint8_t)note, plat_ms()) : sc_satta_note_off(&sat, (uint8_t)note, plat_ms());
    if (counter && gr != SC_SATTA_PEND) {    /* its points (no grind: base) off the NPC's (at 0 at least; the round's
                                              * judge as ever) */
        const uint32_t p = gr == SC_SATTA_GRACE ? 0u : sc_satta_grind_note_pts(gr, 0);
        ui.clash_score[1] = ui.clash_score[1] > p ? ui.clash_score[1] - p : 0u;
        ui.match_score[1] = ui.match_score[1] > p ? ui.match_score[1] - p : 0u;
        p1_counter_pts += p;
        if (p) vs_paint();
        return;
    }
    if (grind && gr != SC_SATTA_PEND) {
        ui.grind = sc_satta_grind(ui.grind, gr);
        ui.grind_run = (uint8_t)(gr == SC_SATTA_MISS ? 0u : ui.grind_run + (gr != SC_SATTA_GRACE && ui.grind_run < 99u));
        grind_notes++;
        if (gr != SC_SATTA_MISS && gr != SC_SATTA_GRACE && sc_gest_st.chain) {   /* THPS's link: an in-key note keeps the
                                              * trick chain alive (the next trick or combo within SC_GEST_CHAIN_MS of it:
                                              * HITS + 1, the multiplier on); a wrong note does not (the grind halved) */
            sc_gest_st.chain_t = plat_ms();
            chain_links++;
        }
        mel_pop(gr, plat_ms());
    }
}
static int gest_on(void)                 /* the player's tricks read: HOME (practice), or side A's round in CLASH */
{
    return sc_ok && (home_on() || (clash_live() && !sc_eng.clash.side));
}
static void gest_echo(void)              /* CHOP THROW's echo: the longest head on (ms) and INTENSITY (PUSH's while held) */
{
    const sc_echo *e = &sc_eng.echo;
    const float k = e->heads & 4u ? SC_ECHO_HEAD3 : e->heads & 2u ? SC_ECHO_HEAD2 : e->heads & 1u ? 1.0f : 0.0f;
    const int32_t fb = e->push && e->fb_set < SC_ECHO_FB_PUSH ? SC_ECHO_FB_PUSH : e->fb_set;
    sc_gest_echo(&sc_gest_st, (uint32_t)(sc_echo_target(e) * k * (1000.0f / SC_ECHO_FS)), (uint32_t)fb);
}
static void tdrop_ask(void)              /* TUBBY DROP read (gesture.h): the engine asked (it gates, holds and restores) */
{
    if (sc_gest_tdrop_req(&sc_gest_st)) {
        sc_event e = sc_hud_event(SC_HUD_REPULL);
        e.d1 = SC_CLASH_TUBBY; e.d2 = 0;
        clash_send(e);
    }
}
static void gest_cc(uint8_t cc, uint8_t v)  /* a local FX CC (its tick: the clock's now) */
{
    if (gest_on() && !fx_applying) {         /* (the player's moves only: a saved kill posted at boot is no DROP-OUT) */
        gest_echo();
        sc_gest_siren(&sc_gest_st, ui.sr_rate != SC_SIREN_MANUAL ? 0u   /* SIREN CHOP: the switches that bend it now */
                      : sc_siren_both_switches(ui.sr_mode) ? SC_SIREN_MAN_DOWN | SC_SIREN_MAN_UP : SC_SIREN_MAN_UP);
        sc_gest_bar(&sc_gest_st, sc_eng.cauto.beat, sc_eng.clock.bpm_x100);
        sc_gest_cc(&sc_gest_st, cc, v, plat_ms(), sc_eng.cauto.tick_in_beat);
        tdrop_ask();
    }
}
static void clash_judge(uint32_t now)    /* CLASH: a new pair of rounds scores from 0; JUDGE: the higher score wins */
{
    static uint8_t seen = 0xFFu;
    static uint32_t round_seen = UINT32_MAX;
    const sc_clash *cl = &sc_eng.clash;
    const uint32_t rk = (uint32_t)cl->round << 1 | cl->side;
    if (cl->state == SC_CLASH_PLAYING && rk != round_seen) {   /* a round under way: the tricks' uses this round from 0, CLASH's rules */
        round_seen = rk;
        sc_gest_round(&sc_gest_st, 1);
        sc_gest_round(&npc_gest, 1);
    } else if (cl->state == SC_CLASH_IDLE || cl->state == SC_CLASH_DONE)
        round_seen = UINT32_MAX;
    {                                        /* side A won the round: the NPC who lost it is out (not the next in order) */
        static uint8_t wins_seen;
        if (cl->wins[0] < wins_seen || cl->state == SC_CLASH_IDLE) ui.npc_ko = 0;   /* a new clash: the crew back */
        else if (cl->wins[0] > wins_seen) {
            ui.npc_ko |= (uint8_t)(1u << (ui.battler % SC_CLASH_CREW));   /* (still its NPC) */
            npc_lost(ui.battler % SC_CLASH_CREW);   /* ...its preset unlocked in the bank (written now); the crew's last:
                                              * FOREST SOUND owed */
        }
        wins_seen = cl->wins[0];
        ui.stage_cam.want_ko = ui.npc_ko;
    }
    npc_fx_turn(cl);
    if (cl->state != SC_CLASH_IDLE && cl->state != SC_CLASH_DONE && npc_battler(cl) != ui.battler) {
        ui.battler = (uint8_t)npc_battler(cl);   /* the next NPC up: the bar's name */
        vs_paint();
    }
    cont_turn(cl, seen, now);
    setup_turn(cl);
    if (cl->state != seen) {
        if ((cl->state == SC_CLASH_ARMED || cl->state == SC_CLASH_PLAYING) && !cl->side && seen != SC_CLASH_RELOAD && seen != SC_CLASH_PLAYING)
            ui.clash_score[0] = ui.clash_score[1] = 0;
        if (cl->state == SC_CLASH_JUDGE)
            ui.judge_t = now, ui.judge_sent = 0;
        if ((cl->state == SC_CLASH_ARMED || cl->state == SC_CLASH_PLAYING) && (seen == SC_CLASH_IDLE || seen == SC_CLASH_DONE || seen == 0xFFu)) {
            ui.match_score[0] = ui.match_score[1] = 0;   /* a new clash: the VS bar from 0, the last one's card gone */
            final_off();
        }
        if ((cl->state == SC_CLASH_DONE || cl->state == SC_CLASH_IDLE) && seen != 0xFFu && seen != SC_CLASH_IDLE && seen != SC_CLASH_DONE)
            final_begin(cl, now);            /* the clash over (won, or stopped): the winner's card, its face close up */
        seen = cl->state;
        vs_paint();
    }
    {
        static uint8_t side_seen;            /* the turn passed (side A <-> B, the state kept): the bar's big name moves */
        if (cl->side != side_seen) { side_seen = cl->side; vs_paint(); }
    }
    if (ui.final_up && now - ui.final_t >= FINAL_MS)
        final_end();
    /* the scores judge at once (no verdict by hand: JUDGE only passes through); equal, 0 - 0 too: a draw */
    if (cl->state == SC_CLASH_JUDGE && !ui.judge_sent) {
        uint32_t w = ui.clash_score[0] > ui.clash_score[1] ? 0u : ui.clash_score[1] > ui.clash_score[0] ? 1u : 2u;
#ifdef PLAT_HOST
        if (judge_host) w = judge_host - 1u;   /* (the host's scripts: a set verdict, "judge N") */
#endif
        ui.judge_sent = 1;
        clash_send(sc_hud_event((uint8_t)(SC_HUD_WIN_A + w)));
    }
}
static void gest_turn(uint32_t now)      /* each pass: MIDI's CCs read, a hit shown, the popup animated and ended */
{
    static uint8_t was;
    static uint32_t td_seen;
    sc_gest_hit h;
    if (sc_eng.tubby.fires != td_seen) {     /* TUBBY DROP taken by the engine: the combo lands (scored as the others) */
        td_seen = sc_eng.tubby.fires;
        if (gest_on()) {
            sc_gest_bar(&sc_gest_st, sc_eng.cauto.beat, sc_eng.clock.bpm_x100);
            (void)sc_gest_special(&sc_gest_st, SC_GM_TUBBY_DROP, now, sc_eng.cauto.tick_in_beat);
        }
    }
    while (gest_r != gest_w) {
        const uint32_t e = gest_ring[gest_r % GEST_RING];
        gest_r++;
        ui.touch_t = now | 1u;               /* a MIDI FX CC: HOME's Player1 pushes too */
        if (gest_on()) {
            gest_echo();
            sc_gest_bar(&sc_gest_st, (uint8_t)(e >> 24), sc_eng.clock.bpm_x100);
            sc_gest_cc(&sc_gest_st, (uint8_t)e, (uint8_t)(e >> 8), now, (uint8_t)(e >> 16));
            tdrop_ask();
        }
    }
    if (sc_ok) {
        npc_turn(now);                       /* (before the judge: a trick cut short gives its knobs back first) */
        satta_turn();
        clash_judge(now);
    }
    stage_bg_sync();
    approach_turn(plat_ms());
    count_turn(plat_ms());
    if (!npc_on())                           /* the NPC's moves shown in side B's round only: ARP's dub's (its own reading, never
                                              * shown) dropped, not popped on HOME later as if Player1's (a METRIC FLIP once) */
        while (sc_gest_take(&npc_gest, &h)) {}
    if (!gest_on() && !npc_on() && !(ui.page && ui.pop_up)) {   /* out of HOME and side A's round: forgotten (a knob's value is new when it comes back) */
        if (was) { sc_gest_init(&sc_gest_st); ui.score_from = ui.score_to = 0; }
        was = 0;
        ui.pop_up = 0;
        return;
    }
    was = 1;
    if (sc_gest_take(&sc_gest_st, &h) || sc_gest_take(&npc_gest, &h)) {
        pop_show(&h, now);
        dv_kick(0);                          /* (a trick, a combo: HOME's, FOREST SOUND's DUB VISION) */
        callout_post(sc_gest_callout(h.move), h.move >= SC_GM_SINGLES);   /* a combo's line every time (forced) */
    }
    fumble_turn(now);
    if (sc_gest_st.cooled) {                 /* a move repeated too often: not scored for 15 s (said once, in the banner) */
        pop_cool(sc_gest_st.cooled, now);
        sc_gest_st.cooled = 0;
    }
    if (!ui.pop_up || !pop_scene())
        return;
    if ((ui.pop_up & POP_BAN) && (int32_t)(now - ui.pop_until) >= 0)
        pop_clear(POP_BAN);
    if ((ui.pop_up & (POP_HITS | POP_SCORE)) && (int32_t)(now - ui.chain_until) >= 0 && (int32_t)(now - ui.pop_until) >= 0)
        pop_clear(POP_HITS | POP_SCORE);
    if ((int32_t)(now - ui.pop_anim) >= 0 && now - ui.pop_t <= POP_COUNT_MS + POP_ANIM_MS) {   /* the slide, the flash, the count */
        const uint32_t el = now - ui.pop_t;
        pop_paint((el <= POP_SLIDE_MS + POP_ANIM_MS || !pop_ban_home ? POP_BAN : 0u) | (el <= POP_FLASH_MS + POP_ANIM_MS ? POP_HITS : 0u) | POP_SCORE, now, 0);
        ui.pop_anim = now + POP_ANIM_MS;
    }
}
#define HOME_WHOLE_PX 28800u             /* a step's box drawn whole in one pass, in canvas-sized bands (as BOOT's: no
                                            half-drawn figure, the top of it the new frame and the rest the old: a jitter) */
static void home_band_n(uint32_t px)     /* the next band of what is pending, at most px */
{
    sc_art_rect r = ui.home_pend;
    const int32_t w = r.x1 - r.x0, n = w > 0 && (int32_t)px / w > 0 ? (int32_t)px / w : 1;
    if (r.y1 > r.y0 + n) r.y1 = r.y0 + n;
    ui.home_pend.y0 = r.y1;
    if (r.y1 >= ui.home_pend.y1) {
        ui.home_whole = 1;
        if (home_wrap.y0 < home_wrap.y1) ui.home_pend = home_wrap, home_wrap = (sc_art_rect){0, 0, 0, 0};   /* (its top, owed) */
    }
    if (!scene_clip(&r)) return;             /* (the header's and the footer's rows: theirs, owed) */
    cv_begin((uint32_t)(r.x1 - r.x0), (uint32_t)(r.y1 - r.y0), C_BLACK);
    sc_home_draw_d(&home_mem, cv_px, r, ui.home_pos, SC_ART_PAL, ui.home_dx);
    overlays_into(r);                        /* the popup's parts stay on top of the scene's bands */
    cv_blit((uint32_t)r.x0, (uint32_t)r.y0);
}
static void home_band(void) { home_band_n(SC_ART_REDRAW_PX); }   /* (the whole scene: a band a pass) */
static uint32_t home_pass_t0;             /* home_turn's pass start: its band loops share one BAND_MS */
static uint8_t home_pass_on;              /* (set: home_pass_t0 the pass's; t0 | 1 ran 1 ms ahead, review) */
static void home_whole(void)             /* (BAND_MS of it now, the rest home_turn's next passes) */
{
    const sc_art_rect q = ui.home_pend;
    const uint32_t t0 = home_pass_on ? home_pass_t0 : plat_ms(), big = (uint32_t)((q.x1 - q.x0) * (q.y1 - q.y0)) > ATOMIC_PX;
    const uint32_t px = dv.a ? SC_ART_REDRAW_PX : HOME_WHOLE_PX;   /* (DUB VISION over the backdrop, blended: a big band's
                                              * cost ran a pass past BAND_MS, the BT ring starved: hw, 80-110 ms passes) */
    while (ui.home_pend.y0 < ui.home_pend.y1 && (!big || plat_ms() - t0 < BAND_MS)) home_band_n(px);
}
static void home_step(uint32_t pos, uint32_t now)   /* Player1 to step pos: its dirty box, the first band now */
{
    const int32_t dx = sc_home_walk_dx(pos, 0u);
    const sc_art_rect box = sc_art_join(sc_home_box_d(ui.home_pos, ui.home_dx), sc_home_box_d(pos, dx));
    ui.home_pos = (uint8_t)(pos % SC_HOME_SEQ_LEN), ui.home_dx = (int16_t)dx, ui.home_step_t = now;
    ui.home_due = now + SC_HOME_FRAME_MS;
    if (ui.home_pend.y0 < ui.home_pend.y1) {  /* (a repaint under way, DUB VISION's: Player1's frame whole now, on its
                                              * own, the repaint left as it was: joined to it, its head waited passes
                                              * behind the bands, cut off, hw) */
        const sc_art_rect q = ui.home_pend, w = home_wrap;
        const uint8_t wh = ui.home_whole;
        ui.home_pend = box, home_wrap = (sc_art_rect){0, 0, 0, 0};
        while (ui.home_pend.y0 < ui.home_pend.y1) home_band_n(HOME_WHOLE_PX);
        ui.home_pend = q, home_wrap = w, ui.home_whole = wh;
        return;
    }
    ui.home_pend = box;
    home_whole();
}
#define HOME_TOUCH_MS 1000u
#define HOME_KEYS_MS 1000u                /* the keys let go this long: Player1 lowers the melodica */
static void home_turn_in(uint32_t now)      /* each pass: a pending band, or Player1's next step (art.h sc_home_next) */
{
    if (!home_on() || !ui.home_up)
        return;
    if (dv_home_here() || dv.on) dv_turn(now);   /* DUB VISION's frame (FOREST SOUND unlocked), due: the scene whole,
                                              * rolled on from a repaint part way (home_dv_whole: Player1's keys'
                                              * repaints never hold its frames back) */
    home_pass_t0 = plat_ms(), home_pass_on = 1;   /* (one BAND_MS for the pass: its two loops each had one, 60-80 ms passes, hw) */
    if (ui.home_pend.y0 < ui.home_pend.y1) {
        do home_band(); while (ui.home_pend.y0 < ui.home_pend.y1 && plat_ms() - home_pass_t0 < BAND_MS);
    }
    if (ui.home_pend.y0 >= ui.home_pend.y1 || dv.a) {   /* (DUB VISION's frames whole, back to back: Player1's steps on
                                              * all the same, joined into them: it stands, it plays) */
                                               /* the tempo: the engine clock's (the audio's under BPM SYNC FOLLOW / AUTO) */
        const int aud = music_on() && !home_dv_hold(), tch = ui.touch_t && now - ui.touch_t < HOME_TOUCH_MS;   /* (DUB VISION: stood, as in silence) */
        const int kys = ui.keys || (ui.keys_t && now - ui.keys_t < HOME_KEYS_MS);   /* the keys played: the melodica */
        const uint32_t loop = sc_home_loop_at(ui.home_pos, sc_eng.clock.tick, aud, tch || kys);
        sc_bob_tick(&ui.home_bob, now);
        if (ui.home_pos >= SC_HOME_PLAYING && kys) {   /* playing: the frame the notes' bob is on (not a clock) */
            if (SC_HOME_PLAYING + ui.home_bob.f != ui.home_pos) home_step(SC_HOME_PLAYING + ui.home_bob.f, now);
            return;
        }
        if (ui.home_pos < SC_HOME_TURNAROUND && (int32_t)(now - ui.home_due) < 0) {   /* the walk-in: slid a pixel or so a pass */
            const int32_t dx = sc_home_walk_dx(ui.home_pos, now - ui.home_step_t);
            if (dx != ui.home_dx) {
                ui.home_pend = sc_art_join(sc_home_box_d(ui.home_pos, ui.home_dx), sc_home_box_d(ui.home_pos, dx));
                ui.home_dx = (int16_t)dx;
                home_whole();
            }
        }
        if (loop < SC_HOME_SEQ_LEN) {        /* a loop playing on: its step on the beat */
            if (loop != ui.home_pos)
                home_step(loop, now);
        } else if ((int32_t)(now - ui.home_due) >= 0) {
            const uint32_t to = sc_home_next_k(ui.home_pos, aud, tch, kys, &ui.home_held);
            if (to != ui.home_pos)
                home_step(to, now);
            ui.home_due = now + sc_home_due_idle(ui.home_pos, sc_eng.clock.bpm_x100, aud);   /* (the walk-in, the idle: their own pace) */
        }
    }
}
static void home_turn(uint32_t now) { home_turn_in(now); home_pass_on = 0; }   /* (its pass's budget done with) */
static void home_draw(uint32_t now)       /* the scene fills the screen under the header (its state up there) */
{
    if (!ui.home_up) {                       /* the walk-in's first step (after it, STANDING), painted whole, a band a pass */
        ui.home_up = 1;
        ui.home_pos = ui.home_walked ? (uint8_t)SC_HOME_STANDING : 0u;
        ui.home_held = ui.home_walked;       /* (back to HOME: into STANDING's loop, its first loop counted done) */
        ui.home_walked = 1;
        ui.home_whole = 0;
        ui.home_due = now + SC_HOME_FRAME_MS;
        ui.home_step_t = now, ui.home_dx = (int16_t)sc_home_walk_dx(ui.home_pos, 0u);
        ui.home_pend = (sc_art_rect){0, SC_ART_TOP, 240, SC_ART_TOP + (int32_t)SC_HOME_BG_H};
        header(now);                         /* (draw() drew it before the scene was up: black under it; now its sky) */
        home_band();
    }
}

/* ------------------------------------------------------------ the opening scene --- */
/* Once a power-on, after the boot screen (app_splash: black, BOOT's backdrop unpacked): the forest lit from the left
 * fades in from black (IN_FADE), then the scene starts: Player1 walks in
 * from the bottom left, off the screen, to its centre (WALK_NE), turns to face us (TURN_W), stands two loops (IDLE:
 * HOME's STANDING), raises the melodica (RAISE) and plays the theme facing the trees (PLAY looped; ui/boot_theme.h on
 * the melodica, as its keys play it). Its last note done: an iris closes on Player1, black, then the title: DUB and
 * CLASH slammed in (a flash, the screen shaken), a shine across them, READY PLAYER 1 (the clash page's callout) and
 * PRESS ANY BUTTON, waiting, on black, with a stripe of reggae's red, gold and green under the name. A button: HOME wiped in from the right, its walk-in from there. A button during the scene
 * jumps to the title; during the title's slam, to READY. The keys play as ever. The host simulator starts it only on
 * "intro" (the tests' boot: HOME at once). Drawn from home_mem (BOOT's backdrop and clip; the title's masks in the
 * clip buffer), full-screen frames in bands of 120 rows. */
#include "ui/boot_theme.h"
enum { IN_OFF, IN_FADE, IN_WALK, IN_TURN, IN_IDLE, IN_RAISE, IN_PLAY, IN_IRIS, IN_BLACK, IN_TITLE, IN_READY, IN_WIPE };
#define IN_AX 120                /* Player1's anchor at the centre (its 192 px canvas's centre: the feet ~58 px under it) */
#define IN_AY 150
#define IN_AX0 (-62)             /* ...and off the screen at the bottom left, the walk's first */
#define IN_AY0 256
#define IN_WALK_STEPS 24u
#ifndef IN_FLIP
#define IN_FLIP 0                /* 1: Player1 mirrored in the whole scene (art.h sc_art_mirror_x), his path too */
#endif
#define IN_X(x) (IN_FLIP ? 240 - (x) : (x))   /* an anchor's column, mirrored with him */
#define IN_FADE_MS 900u
#define IN_IRIS_MS 900u
#define IN_BLACK_MS 450u
#define IN_TAIL_MS 700u          /* the theme's last event to the iris (the melodica's release) */
#define IN_WIPE_MS 480u
#define IN_GLIDE_MS 16u          /* the walk's glide: its anchor moved at most this often */
#define IN_FRAME_MS 30u          /* a full-screen frame at most this often (iris, title, wipe) */
#define TL_P 3                   /* the title's outline: 2 px black, then 1 px red (mask px) */
#define TL_LAND 260u             /* a word's slam: from 4x to its size, ms */
#define TL_IN1 420u              /* CLASH's start (DUB's at 0) */
#define TL_SHINE 1050u
#define TL_SHINE_MS 520u
#define TL_READY 1650u
#define TL_SETTLE 1900u
#define TL_SHINE_EVERY 3200u     /* READY: the shine again */
static const uint16_t IN_STEP_MS[IN_PLAY + 1] = {0, 0, 110, 120, 220, 150, 120};
static const uint8_t IN_FIRST[IN_PLAY + 1] = {0, SC_BOOT_WALK_NE, SC_BOOT_WALK_NE, SC_BOOT_TURN_W, SC_BOOT_IDLE, SC_BOOT_RAISE, SC_BOOT_PLAY};
static const uint8_t IN_STEPS[IN_PLAY + 1] = {0, 1, IN_WALK_STEPS, 5, 8, 5, 9};   /* (IDLE: two loops of 4; PLAY loops) */
static const uint8_t IN_LOOP[IN_PLAY + 1] = {1, 1, 5, 5, 4, 5, 9};
typedef struct { int16_t w, h; uint16_t off; int32_t s, cy; } tl_word;   /* a mask (home_mem.clip + off), its size (q8), centre row */
static struct {
    uint8_t ph, k, f, said;      /* phase; its step; the frame shown (SC_BOOT_FRAME); READY's callout posted */
    uint8_t held[16];            /* the theme's notes sounding */
    uint16_t th_i;               /* the theme's next event */
    int32_t ax, ay, edge, iris;  /* the anchor; the wipe's edge (HOME right of it); the iris's radius */
    sc_bob bob;                  /* PLAY's bob, on the theme's notes (art.h) */
    uint32_t cr_t0, cr_drawn, cr_tf;   /* the opening credits (PLAY's start; their last frame; its time into them) */
    uint16_t cr_len;             /* ...their length: done before the theme's last note */
    uint8_t cr_on;               /* ...running (their band redrawn each frame; 2: a last, clean one owed) */
    uint32_t t0, due, th_t, drawn;   /* the phase's start; the next step; the next event's time; the last full frame */
    tl_word w[2];
    uint16_t lut[2][80];         /* a word's fill colour by mask row (panel order) */
    int32_t ready_y, press_y, logo_y0, logo_y1;
    tl_word st;                  /* the version stamp's mask (st_init), its centre (cy; cx ST_CX) */
    uint32_t st_t0, said_t;      /* ...its slam's start (0: not yet); READY's callout posted */
    uint8_t st_heard, st_hit;    /* ...READY's voice heard; its landing's thud sent */
} in;

static void intro_notes_off(void)
{
    for (uint32_t n = 0; n < 128u; n++)
        if (in.held[n >> 3] >> (n & 7u) & 1u) key_post(SC_EV_NOTE_OFF, (int32_t)n, 0);
    memset(in.held, 0, sizeof in.held);
}
static void intro_paint(sc_art_rect r, int iris, const uint16_t *pal);
static void intro_bob(uint32_t now)     /* PLAY's frame to the bob's, its box redrawn */
{
    (void)now;
    const sc_art_rect was = sc_boot_box_f(in.f, in.ax, in.ay, IN_FLIP);
    in.k = in.bob.f, in.f = (uint8_t)(SC_BOOT_PLAY + in.bob.f);
    intro_paint(sc_art_join(was, sc_boot_box_f(in.f, in.ax, in.ay, IN_FLIP)), 0, SC_ART_PAL);
}
static void intro_theme(uint32_t now)   /* the theme's events that are due, to the melodica (as its keys post them) */
{
    while (in.th_i < SC_THEME_LEN && (int32_t)(now - in.th_t) >= 0) {
        const sc_theme_ev *e = &SC_THEME[in.th_i];
        const uint8_t n = e->note & 127u, bit = (uint8_t)(1u << (n & 7u));
        if (e->type == 0x90u) {
            key_post(SC_EV_NOTE_ON, n, e->val); in.held[n >> 3] |= bit;
            if (sc_bob_note(&in.bob, now)) intro_bob(now);   /* the head bobs on the note */
        }
        else if (e->type == 0x80u) { key_post(SC_EV_NOTE_OFF, n, 0); in.held[n >> 3] &= (uint8_t)~bit; }
        else if (e->type == 0xA0u) key_post(SC_EV_POLY_AT, n, e->val);
        if (++in.th_i < SC_THEME_LEN) in.th_t += SC_THEME[in.th_i].dt;
    }
}
#define IN_MOUTH_DX 15           /* the iris's target: Player1's mouth (the melodica's mouthpiece), from the anchor */
#define IN_MOUTH_DY 2
static void intro_iris_rows(sc_art_rect b)   /* the band's pixels outside the iris to black */
{
    const int32_t cx = in.ax + (IN_FLIP ? -IN_MOUTH_DX : IN_MOUTH_DX), cy = in.ay + IN_MOUTH_DY, r2 = in.iris * in.iris, w = b.x1 - b.x0;
    for (int32_t y = b.y0; y < b.y1; y++) {
        uint16_t *row = cv_px + (y - b.y0) * w;
        const int32_t dy = y - cy, q = r2 - dy * dy;
        const int32_t h = q > 0 ? (int32_t)fm_sqrtf((float)q) : -1;
        for (int32_t x = b.x0; x < b.x1; x++)
            if (x < cx - h || x > cx + h) row[x - b.x0] = 0;
    }
}
/* The opening credits, over the melodica's theme (IN_PLAY), at the bottom of the forest: "a four2oh music production"
 * slides in from the right (eased: fast, then settling), leaving room under it; "github.com/imijes" slides in below it;
 * both hold, then drift off to the left (eased in: gathering speed), gone before the theme's last note (cr_len). The
 * names glow (cr_glow: a pale gold face in an orange, then amber halo), the rest white, outlined. Drawn into the
 * scene's own bands (intro_paint), their rows redrawn whole each frame while they move: no buffer */
#define CR_Y1 196                 /* the lines' tops */
#define CR_Y2 (CR_Y1 + 19)
#define CR_BAND_Y0 (CR_Y1 - 5)
#define CR_BAND_Y1 (CR_Y2 + 22 > 240 ? 240 : CR_Y2 + 22)
#define CR_FRAME_MS 20u              /* (50 a second while they move: no step over ~8 px) */
static const char *const CR_SEG[2][3] = {{"a ", "four2oh music", " production"}, {"github.com/", "imijes", ""}};
static uint32_t cr_theme_last_on(void)   /* the theme's last note-on, ms after PLAY's start */
{
    uint32_t t = 0, last = 0;
    for (uint32_t i = 0; i < SC_THEME_LEN; i++) { t += SC_THEME[i].dt; if (SC_THEME[i].type == 0x90u) last = t; }
    return last;
}
static void cr_glow(int32_t x, int32_t y, const felucca_font_t *f, const char *s)   /* a name, glowing */
{
    static const int8_t R2[4][2] = {{-2, 0}, {2, 0}, {0, -2}, {0, 2}};   /* a slight glow: a hint of amber out, */
    static const int8_t R1[8][2] = {{-1, -1}, {0, -1}, {1, -1}, {-1, 0}, {1, 0}, {-1, 1}, {0, 1}, {1, 1}};
    for (uint32_t i = 0; i < 4u; i++) cv_text(x + R2[i][0], y + R2[i][1], f, s, RGB(96, 40, 0));
    for (uint32_t i = 0; i < 8u; i++) cv_text(x + R1[i][0], y + R1[i][1], f, s, RGB(214, 112, 16));   /* orange in, */
    cv_text(x, y, f, s, RGB(255, 226, 130));                                                         /* a gold face */
}
static int32_t cr_line_w(uint32_t l)
{
    return text_w(&FONT_B, CR_SEG[l][0]) + text_w(&FONT_B, CR_SEG[l][1]) + text_w(&FONT_B, CR_SEG[l][2]);
}
static int32_t cr_x(uint32_t l, uint32_t t)   /* line l's left edge at t ms into the credits (>= 240: not in yet) */
{
    const uint32_t S = in.cr_len, a = l ? S * 21u / 100u : 0u, in_len = S * 19u / 100u, out0 = S * 60u / 100u;
    const int32_t w = cr_line_w(l), home = (240 - w) / 2;
    if (t < a) return 240;
    if (t < a + in_len) { const int32_t q = 256 - sc_art_ease((int32_t)((t - a) * 256u / in_len)); return home + (240 - home) * q / 256; }
    if (t < out0) return home;
    const int32_t u = t >= S ? 256 : (int32_t)((t - out0) * 256u / (S - out0));
    return home - (home + w + 4) * (u * u >> 8) / 256;   /* (eased in: drifting, then away) */
}
static void cr_draw(sc_art_rect b)        /* the credits over band b of the canvas */
{
    if (in.cr_on != 1u || b.y1 <= CR_BAND_Y0 || b.y0 >= CR_BAND_Y1) return;
    const uint32_t t = in.cr_tf;          /* (the frame's time: Player1's box redrawn between frames matches the band) */
    for (uint32_t l = 0; l < 2u; l++) {
        int32_t x = cr_x(l, t) - b.x0;
        const int32_t y = (l ? CR_Y2 : CR_Y1) - b.y0;
        if (x >= b.x1 - b.x0) continue;
        for (uint32_t k = 0; k < 3u; k++) {
            const char *s = CR_SEG[l][k];
            if (!*s) continue;
            if (k == 1u) cr_glow(x, y, &FONT_B, s);
            else text_fx(x, y, &FONT_B, s, C_WHITE, C_BLACK, 0, 0);
            x += text_w(&FONT_B, s);
        }
    }
}
static void intro_paint(sc_art_rect r, int iris, const uint16_t *pal)   /* the scene in r (clipped to the screen), in bands */
{
    if (r.x0 < 0) r.x0 = 0;
    if (r.y0 < 0) r.y0 = 0;
    if (r.x1 > 240) r.x1 = 240;
    if (r.y1 > 240) r.y1 = 240;
    if (r.x0 >= r.x1 || r.y0 >= r.y1) return;
    const int32_t w = r.x1 - r.x0, hb = 28800 / w > 120 ? 120 : 28800 / w;
    for (int32_t y = r.y0; y < r.y1; y += hb) {
        const sc_art_rect b = {r.x0, y, r.x1, y + hb < r.y1 ? y + hb : r.y1};
        cv_begin((uint32_t)w, (uint32_t)(b.y1 - b.y0), C_BLACK);
        sc_boot_draw_f(&home_mem, cv_px, b, in.f, in.ax, in.ay, pal, IN_FLIP);
        cr_draw(b);                          /* (the opening credits over it, while they run) */
        if (iris) intro_iris_rows(b);
        cv_blit((uint32_t)b.x0, (uint32_t)b.y0);
    }
}
static void intro_pose(uint32_t now)    /* the step's frame and anchor (the walk's: by the clock, a pixel or so a pass) */
{
    in.f = (uint8_t)(IN_FIRST[in.ph] + in.k % IN_LOOP[in.ph]);
    if (in.ph <= IN_WALK) {              /* (the fade: the walk's first, off the screen) */
        const int32_t len = (int32_t)((IN_WALK_STEPS - 1u) * IN_STEP_MS[IN_WALK]);
        const uint32_t in_step = in.ph == IN_WALK ? now - (in.due - IN_STEP_MS[IN_WALK]) : 0u;
        int32_t prog = (int32_t)(in.k * IN_STEP_MS[IN_WALK] + (in_step < IN_STEP_MS[IN_WALK] ? in_step : IN_STEP_MS[IN_WALK]));
        if (prog > len) prog = len;
        in.ax = IN_X(IN_AX0 + (IN_AX - IN_AX0) * prog / len);
        in.ay = IN_AY0 + (IN_AY - IN_AY0) * prog / len;
    } else
        in.ax = IN_X(IN_AX), in.ay = IN_AY;
}

/* the title: each word FONT_L's, as a mask (0 clear, 1 the red ring, 2 the black outline, 3 the fill, 4 its top
 * edge, lit), drawn scaled (q8) through its centre */
/* The version stamp (APP_VERSION), as the title's words are made and drawn: a mask in the clip buffer (after the
 * words'), drawn scaled (q8) and turned through its centre, slammed from 4x to its size (eased: landing fast) in the
 * top right corner, over DUB's corner a little, after READY PLAYER 1's callout (its voice, then the air horn: both
 * over; none heard: ST_WAIT_MS on); landed, the STAMP sfx (engine SC_CLASH_STAMP) and the screen shaken a moment. The mask: 1 the ink (a box, the
 * two lines: VERSION, small, and the number, larger, each justified to both edges), 0 bare; the ink speckled (a rubber stamp's: a hash knocks out a few pixels, more on the box) */
#define ST_PAD 4                 /* the text's margin inside the box */
#define ST_BOX 2                 /* the box's line */
#define ST_GAP 3                 /* between its lines */
#define ST_GLOW 2                /* the glow round its ink, px (as the credits': two rings) */
#define ST_IN 4u                 /* a mask pixel's flag: inside the box (its low bits: 1 ink, 2, 3 the glow's rings) */
#define ST_DARK 170u             /* the box's inside: what is under it darkened this much (/256) */
#define ST_ASPECT 100            /* its text's width at least this x its height, /64 (a rectangle) */
#define ST_CX 202                /* the stamp's centre: the top right corner, over DUB's corner a little */
#define ST_CY 44
#define ST_W 68                  /* its width landed, px (its size, q8, from the mask's: in.st.s) */
#define ST_COS 253               /* its turn, q8: about 8 degrees (cos, sin; more breaks its small type) */
#define ST_SIN 36
#define ST_LAND 200u             /* the slam, ms */
#define ST_SHAKE 180u            /* ...the shake after it */
#define ST_WAIT_MS 2600u         /* READY's callout not heard (muted): the stamp this long after it */
#define ST_CAP_MS 8000u          /* ...and never later than this */
static int32_t st_line(const felucca_font_t *f, const char *t, int32_t x0, int32_t y0, int32_t w, int draw)
{   /* a stamp line justified to both edges (x0..x0 + w): its glyphs' gaps share what is left over; its width natural
     * (each glyph and a pixel apart) when not drawn */
    int32_t n = 0, g = 0, k = 0;
    for (const char *c = t; *c; c++) { const char one[2] = {*c, 0}; g += text_w(f, one); n++; }
    if (!draw) return g + (n - 1);
    for (int32_t x = 0; *t; t++, k++) {
        const char one[2] = {*t, 0};
        cv_text(x0 + x + (n > 1 ? (w - g) * k / (n - 1) : (w - g) / 2), y0, f, one, C_WHITE);
        x += text_w(f, one);
    }
    return w;
}
static void st_init(uint32_t off)
{
    const char *v = APP_VERSION;
    if (*v == 'v' || *v == 'V') v++;         /* (the number alone: the word over it says what it is) */
    static const char WORD[] = "VERSION";
    const int32_t yb = FONT_XS.h;            /* the canvas: VERSION's line, then the number's */
    const int32_t ch = FONT_XS.h + FONT_B.h + 1;
    int32_t tw = st_line(&FONT_B, v, 0, 0, 0, 0) + 1, w1 = st_line(&FONT_XS, WORD, 0, 0, 0, 0);
    if (w1 > tw) tw = w1;
    in.st.w = 0;
    if (tw > 200) return;
    for (int pass = 0; pass < 2; pass++) {   /* (1: the width again, once the lines' inked rows are known) */
        cv_begin((uint32_t)tw, (uint32_t)ch, C_BLACK);
        st_line(&FONT_XS, WORD, 0, 0, tw, 1);           /* VERSION, small, edge to edge */
        st_line(&FONT_B, v, 0, yb, tw - 1, 1);          /* ...the number under it, larger, edge to edge (bold: +1) */
        int32_t r0[2] = {ch, ch}, r1[2] = {-1, -1};     /* each line's inked rows (the fonts' blank ones trimmed) */
        for (int32_t y = 0; y < ch; y++)
            for (int32_t x = 0; x < tw; x++)
                if ((swap16(cv_px[y * tw + x]) >> 5 & 63u) >= 28u) {
                    const int l = y >= yb;
                    if (y < r0[l]) r0[l] = y;
                    if (y > r1[l]) r1[l] = y;
                }
        if (r1[0] < 0 || r1[1] < 0) return;
        const int32_t h0 = r1[0] - r0[0] + 1, h1 = r1[1] - r0[1] + 1, th = h0 + ST_GAP + h1;
        if (!pass && tw < th * ST_ASPECT / 64) { tw = th * ST_ASPECT / 64; continue; }   /* a rectangle, never a square */
        const int32_t bw = tw + 2 * (ST_PAD + ST_BOX), bh = th + 2 * (ST_PAD + ST_BOX);   /* the box */
        const int32_t mw = bw + 2 * ST_GLOW, mh = bh + 2 * ST_GLOW;   /* ...and the glow's reach round it */
        if (off + (uint32_t)(mw * mh) > sizeof home_mem.clip) return;
        uint8_t *m = home_mem.clip + off;
        memset(m, 0, (size_t)(mw * mh));
        for (int32_t y = 0; y < bh; y++)
            for (int32_t x = 0; x < bw; x++) {
                const int box = x < ST_BOX || y < ST_BOX || x >= bw - ST_BOX || y >= bh - ST_BOX;
                const int32_t tx = x - ST_PAD - ST_BOX, my = y - ST_PAD - ST_BOX;
                const int l = my >= h0 + ST_GAP;             /* the number's line */
                const int32_t ty = l ? r0[1] + my - h0 - ST_GAP : my < h0 ? r0[0] + my : -1;
                int ink = box;               /* the number's strokes thickened a pixel right (a stamp's: bold, still clear) */
                for (int32_t k = 0; k < (l ? 2 : 1) && !ink; k++) {
                    const int32_t ax = tx - k;
                    ink = my >= 0 && ty >= 0 && ax >= 0 && ax < tw && ty < ch && (swap16(cv_px[ty * tw + ax]) >> 5 & 63u) >= 28u;
                }
                const uint32_t hsh = ((uint32_t)x * 73856093u ^ (uint32_t)y * 19349663u) * 2654435761u >> 24;   /* the speckle */
                m[(y + ST_GLOW) * mw + x + ST_GLOW] = (uint8_t)(ST_IN | (ink && hsh >= (box ? 40u : l ? 6u : 0u)));
            }
        for (int32_t y = 0; y < mh; y++)     /* the glow: within a pixel of the ink, then two (a square reach) */
            for (int32_t x = 0; x < mw; x++) {
                uint8_t *p = &m[y * mw + x];
                if ((*p & 3u) == 1u) continue;
                uint32_t best = 9;
                for (int32_t dy = -ST_GLOW; dy <= ST_GLOW; dy++)
                    for (int32_t dx = -ST_GLOW; dx <= ST_GLOW; dx++) {
                        const int32_t ax = x + dx, ay = y + dy;
                        if (ax < 0 || ay < 0 || ax >= mw || ay >= mh || (m[ay * mw + ax] & 3u) != 1u) continue;
                        const uint32_t d = (uint32_t)(dx < 0 ? -dx : dx) > (uint32_t)(dy < 0 ? -dy : dy) ? (uint32_t)(dx < 0 ? -dx : dx) : (uint32_t)(dy < 0 ? -dy : dy);
                        if (d < best) best = d;
                    }
                if (best <= (uint32_t)ST_GLOW) *p = (uint8_t)((*p & ST_IN) | (best == 1u ? 2u : 3u));
            }
        in.st.w = (int16_t)mw, in.st.h = (int16_t)mh, in.st.off = (uint16_t)off, in.st.s = (ST_W << 8) / mw, in.st.cy = ST_CY;
        return;
    }
}
static void st_paint(int32_t y, int32_t h, int32_t dx, int32_t dy)   /* the stamp over canvas rows y..y+h (if slammed) */
{
    if (!in.st_t0 || !in.st.w) return;
    const uint32_t el = plat_ms() - in.st_t0;
    const int32_t e = el >= ST_LAND ? 256 : (int32_t)(el * 256u / ST_LAND), q = 256 - e;
    const int32_t s = in.st.s + (3 * in.st.s * (q * q >> 8) >> 8);   /* 4x down to its size, landing fast (the words' curve) */
    const int32_t inv = (256 << 8) / s, cx = ST_CX + dx, cy = ST_CY + dy, R = (in.st.w + in.st.h) * s / 512 + 2;
    const uint8_t *m = home_mem.clip + in.st.off;
    const uint16_t INK = RGB(255, 92, 72), GLOW1 = RGB(200, 16, 28), GLOW2 = RGB(84, 0, 8);   /* (as the credits': a hot
                                              * face in a red, then a deep red halo) */
    for (int32_t r = 0; r < h; r++) {
        const int32_t sy = y + r - cy;
        if (sy < -R || sy > R) continue;
        uint16_t *row = cv_px + r * 240;
        for (int32_t x = cx - R < 0 ? 0 : cx - R; x <= cx + R && x < 240; x++) {
            const int32_t sx = x - cx;   /* the screen point back through the turn and the scale, into the mask */
            const int32_t u = (((sx * ST_COS + sy * ST_SIN) >> 8) * inv >> 8) + in.st.w / 2;
            const int32_t v = (((sy * ST_COS - sx * ST_SIN) >> 8) * inv >> 8) + in.st.h / 2;
            if ((uint32_t)u >= (uint32_t)in.st.w || (uint32_t)v >= (uint32_t)in.st.h) continue;
            const uint32_t k = m[v * in.st.w + u];
            if (!k) continue;
            uint16_t c = swap16(row[x]);
            if (k & ST_IN) c = smk_mix(c, 0, ST_DARK);   /* the box's inside: what is under it darkened (the ink kept clear) */
            c = (k & 3u) == 1u ? INK : (k & 3u) == 2u ? smk_mix(c, GLOW1, 200u) : (k & 3u) == 3u ? smk_mix(c, GLOW2, 150u) : c;
            row[x] = swap16(c);
        }
    }
}
static void title_init(void)
{
    static const char *const WORD[2] = {"DUB", "CLASH"};
    uint32_t off = 0;
    for (uint32_t i = 0; i < 2u; i++) {
        const int32_t tw = text_w(&APP_BIG_FONT, WORD[i]) + 4, th = APP_BIG_FONT.h + 4;
        int32_t x0 = tw, y0 = th, x1 = -1, y1 = -1, x, y;
        cv_begin((uint32_t)tw, (uint32_t)th, C_BLACK);
        cv_text(2, 2, &APP_BIG_FONT, WORD[i], C_WHITE);
        for (y = 0; y < th; y++)
            for (x = 0; x < tw; x++)
                if ((swap16(cv_px[y * tw + x]) >> 5 & 63u) >= 32u) {
                    if (x < x0) x0 = x;
                    if (x > x1) x1 = x;
                    if (y < y0) y0 = y;
                    if (y > y1) y1 = y;
                }
        if (x1 < 0) { in.w[i].w = 0; continue; }
        const int32_t mw = x1 - x0 + 1 + 2 * TL_P, mh = y1 - y0 + 1 + 2 * TL_P;
        uint8_t *m = home_mem.clip + off;
        if (off + (uint32_t)(mw * mh) > sizeof home_mem.clip || mh > 80) { in.w[i].w = 0; continue; }
        memset(m, 0, (size_t)(mw * mh));
        for (y = y0; y <= y1; y++)
            for (x = x0; x <= x1; x++)
                if ((swap16(cv_px[y * tw + x]) >> 5 & 63u) >= 32u) m[(y - y0 + TL_P) * mw + x - x0 + TL_P] = 3;
        for (y = 0; y < mh; y++)              /* the outline: black within 2, red at 3 (a rounded reach) */
            for (x = 0; x < mw; x++) {
                if (m[y * mw + x] >= 3u) { if (y && m[(y - 1) * mw + x] < 3u) m[y * mw + x] = 4; continue; }
                int32_t best = 99;
                for (int32_t dy = -TL_P; dy <= TL_P; dy++)
                    for (int32_t dx = -TL_P; dx <= TL_P; dx++) {
                        const int32_t yy = y + dy, xx = x + dx, d = dx * dx + dy * dy;
                        if (yy >= 0 && yy < mh && xx >= 0 && xx < mw && m[yy * mw + xx] >= 3u && d < best) best = d;
                    }
                m[y * mw + x] = best <= 5 ? 2u : best <= 10 ? 1u : 0u;
            }
        in.w[i].w = (int16_t)mw, in.w[i].h = (int16_t)mh, in.w[i].off = (uint16_t)off;
        off += (uint32_t)(mw * mh);
        for (y = 0; y < mh && y < 80; y++) {  /* the fill: pale gold at the top, orange, red at the foot */
            const int32_t u = (y - TL_P) * 256 / (mh - 2 * TL_P > 1 ? mh - 2 * TL_P : 1), v = u < 0 ? 0 : u > 255 ? 255 : u;
            int32_t r, g, b;
            if (v < 120) r = 255, g = 248 - (248 - 196) * v / 120, b = 150 - 150 * v / 120;
            else r = 255 - 40 * (v - 120) / 135, g = 196 - 170 * (v - 120) / 135, b = 24 * (v - 120) / 135;
            in.lut[i][y] = swap16(RGB(r, g, b));
        }
    }
    home_mem.clip_at = 0;                    /* (the clip buffer is the masks' now) */
    const int32_t cw = in.w[1].w ? in.w[1].w : 1;
    in.w[1].s = (224 << 8) / cw;             /* CLASH across the screen; DUB as large */
    in.w[0].s = in.w[1].s;
    const int32_t hd = in.w[0].h * in.w[0].s >> 8, hc = in.w[1].h * in.w[1].s >> 8, top = 28;   /* (under the high score's line) */
    in.w[0].cy = top + hd / 2;
    in.w[1].cy = top + hd - (TL_P * in.w[1].s >> 8) + hc / 2;
    in.logo_y0 = top;
    in.logo_y1 = top + hd + hc;
    in.ready_y = in.logo_y1 + 14;
    in.press_y = in.ready_y + FONT_B.h + 10;
    st_init(off);
}
static void title_text(int32_t x, int32_t y, const felucca_font_t *f, const char *s, uint16_t c)   /* outlined in black, 2 px */
{
    text_fx(x, y, f, s, c, C_BLACK, 0, TX_THICK);
}
static void title_text_c(int32_t y, const felucca_font_t *f, const char *s, uint16_t c) { text_fx_at(TX_CENTRE, 120, y, f, s, c, C_BLACK, 0, TX_THICK); }
/* the title at t ms (shine: ms into a shine, or past it), rows y0..y1 of the screen */
static void title_paint(uint32_t t, uint32_t shine, int32_t y0, int32_t y1)
{
    static const uint32_t LAND[2] = {TL_LAND, TL_IN1 + TL_LAND};
    const uint16_t RING = swap16(RGB(210, 0, 40)), LIT = swap16(RGB(255, 255, 230)), SHINE = 0xFFFFu;
    int32_t dx = 0, dy = 0;
    int flash = 0;
    for (uint32_t i = 0; i < 2u; i++)
        if (t >= LAND[i] && t < LAND[i] + TL_LAND) {   /* landed: a flash, then the screen shaken, dying away */
            const int32_t amp = 6 * (int32_t)(LAND[i] + TL_LAND - t) / (int32_t)TL_LAND;
            flash |= t < LAND[i] + 50u;
            dx = ((int32_t)(t / 30u * 7u % 3u) - 1) * amp, dy = ((int32_t)(t / 30u * 5u % 3u) - 1) * amp;
        }
    if (in.st_t0) {                          /* the stamp landed: a small shake, dying away */
        const uint32_t el = plat_ms() - in.st_t0;
        if (el >= ST_LAND && el < ST_LAND + ST_SHAKE) {
            const int32_t amp = 3 * (int32_t)(ST_LAND + ST_SHAKE - el) / (int32_t)ST_SHAKE;
            dx = ((int32_t)(el / 30u * 7u % 3u) - 1) * amp, dy = ((int32_t)(el / 30u * 5u % 3u) - 1) * amp;
        }
    }
    for (int32_t y = y0; y < y1; y += 120) {
        const int32_t h = y + 120 < y1 ? 120 : y1 - y;
        cv_begin(240, (uint32_t)h, flash ? C_WHITE : C_BLACK);
        for (uint32_t i = 0; i < 2u; i++) {
            const tl_word *w = &in.w[i];
            const uint32_t t_in = i ? TL_IN1 : 0u;
            if (!w->w || t < t_in) continue;
            const int32_t e = t >= t_in + TL_LAND ? 256 : (int32_t)((t - t_in) * 256u / TL_LAND), q = 256 - e;
            const int32_t s = w->s + (3 * w->s * (q * q >> 8) >> 8);   /* 4x down to 1x, landing fast */
            const int32_t step = (256 << 16) / s, cx = 120 + dx, cy = w->cy + dy;
            const uint8_t *m = home_mem.clip + w->off;
            const int32_t sp = shine < TL_SHINE_MS ? (int32_t)shine * (w->w + w->h + 12) / (int32_t)TL_SHINE_MS - w->h - 6 : -999;
            for (int32_t r = 0; r < h; r++) {
                const int32_t my = (((y + r - cy) * step) >> 16) + w->h / 2;
                if (my < 0 || my >= w->h) continue;
                uint16_t *row = cv_px + r * 240;
                const uint8_t *mr = m + my * w->w;
                int32_t mx_q = (0 - cx) * step + (w->w / 2 << 16);
                for (int32_t x = 0; x < 240; x++, mx_q += step) {
                    const int32_t mx = mx_q >> 16;
                    if (mx_q < 0 || mx >= w->w) continue;
                    const uint32_t v = mr[mx];
                    if (!v) continue;
                    if (v >= 3u && mx + (w->h - my) >= sp && mx + (w->h - my) < sp + 6) row[x] = SHINE;
                    else row[x] = v == 1u ? RING : v == 2u ? 0u : v == 4u ? LIT : in.lut[i][my];
                }
            }
        }
        if (t >= TL_READY) {
            const int32_t sy = in.logo_y1 + 3 - y;   /* the stripe under the name: red, gold, green */
            cv_rect(50, sy, 140, 2, RGB(200, 20, 40));
            cv_rect(50, sy + 2, 140, 2, RGB(240, 190, 20));
            cv_rect(50, sy + 4, 140, 2, RGB(20, 150, 60));
            static const char READY[] = "READY PLAYER 1", PRESS[] = "PRESS ANY BUTTON";
            char hs[16];                     /* the high score, one line centred over the name (arcade style): its label,
                                              * then the number, their feet level; clear of DUB at any size */
            num_text(hi_score, hs);
            const int32_t wl = text_w(&FONT_XS, "HI SCORE"), wn = text_w(&FONT_B, hs), hx = (240 - wl - 6 - wn) / 2;
            title_text(hx, 4 + FONT_B.h - FONT_XS.h - 1 - y, &FONT_XS, "HI SCORE", RASTA_GOLD);
            title_text(hx + wl + 6, 4 - y, &FONT_B, hs, C_WHITE);
            title_text_c(in.ready_y - y, &FONT_B, READY, C_WHITE);
            if (!(in.ph == IN_READY && in.k)) title_text_c(in.press_y - y, &FONT_B, PRESS, RGB(255, 210, 40));
        }
        st_paint(y, h, dx, dy);              /* (the version stamp, on top) */
        cv_blit(0, (uint32_t)y);
    }
}

static void intro_go(uint32_t ph, uint32_t now)
{
    in.ph = (uint8_t)ph, in.k = 0, in.t0 = now, in.due = now + (ph <= IN_PLAY ? IN_STEP_MS[ph] : 0u), in.drawn = now - IN_FRAME_MS;
    if (ph >= IN_WALK && ph <= IN_PLAY) {
        const sc_art_rect was = sc_boot_box_f(in.f, in.ax, in.ay, IN_FLIP);
        intro_pose(now);
        intro_paint(sc_art_join(was, sc_boot_box_f(in.f, in.ax, in.ay, IN_FLIP)), 0, SC_ART_PAL);
    }
    if (ph == IN_PLAY) {
        in.th_i = 0; in.th_t = now + SC_THEME[0].dt; memset(&in.bob, 0, sizeof in.bob);
        const uint32_t last = cr_theme_last_on();   /* the credits: done 200 ms before the theme's last note */
        in.cr_len = (uint16_t)(last > 1200u ? last - 200u : 1000u); in.cr_t0 = now; in.cr_tf = 0; in.cr_drawn = now - CR_FRAME_MS; in.cr_on = 1;
    } else in.cr_on = 0;
    if (ph == IN_BLACK) { intro_notes_off(); lcd_fill(0, 0, 240, 240, C_BLACK); }
    if (ph == IN_TITLE) title_init();
    if (ph == IN_WIPE) in.edge = 240;
}
static void intro_start(uint32_t now)   /* from black: the backdrop fades in (intro_frame), then the walk */
{
    in.ph = IN_FADE, in.k = 0, in.said = 0, in.t0 = now, in.drawn = now - IN_FRAME_MS;
    memset(in.held, 0, sizeof in.held);
    intro_pose(now);
    lcd_fill(0, 0, 240, 240, C_BLACK);
}
static void intro_fade(uint32_t a)      /* the scene whole, its colours at a / 256 of their own */
{
    uint16_t pal[16];
    sc_art_dim(pal, SC_ART_PAL, a);
    intro_paint((sc_art_rect){0, 0, 240, 240}, 0, pal);
}
static void intro_wipe_strip(int32_t x0, int32_t x1)   /* HOME in columns x0..x1 (its sky dimmed), the edge's bar at x0 */
{
    if (x1 > 240) x1 = 240;
    if (x0 < 0) x0 = 0;
    if (x0 >= x1) return;
    for (int32_t y = 0; y < 240; y += 120) {
        const sc_art_rect r = {x0, y, x1, y + 120};
        cv_begin((uint32_t)(x1 - x0), 120, C_BLACK);
        sc_home_draw_d(&home_mem, cv_px, r, 0, SC_ART_PAL, SC_HOME_WALK_DX0);   /* (the walk-in's first: at its edge) */
        if (!y) sc_home_sky(&home_mem, cv_px, (sc_art_rect){x0, 0, x1, (int32_t)SC_HOME_SKY_H}, scene_dim_pal());
        if (x0 > 0) cv_rect(0, 0, 3, 120, RGB(255, 210, 40));
        cv_blit((uint32_t)x0, (uint32_t)y);
    }
}
static int intro_button(void)           /* a button while it runs: on to the title, to READY, or HOME */
{
    const uint32_t now = plat_ms();
    if (in.ph <= IN_IRIS) intro_go(IN_BLACK, now - IN_BLACK_MS / 2u);
    else if (in.ph == IN_TITLE) in.t0 = now - TL_SETTLE;
    else if (in.ph == IN_READY) intro_go(IN_WIPE, now);
    return 1;
}
static int intro_on(void) { return in.ph != IN_OFF; }
static void intro_frame(uint32_t now)
{
    const uint32_t t = now - in.t0;
    if (in.ph == IN_FADE) {                  /* from black, eased in; whole, the walk starts */
        if (now - in.drawn < IN_FRAME_MS) return;
        in.drawn = now;
        if (t >= IN_FADE_MS) { intro_paint((sc_art_rect){0, 0, 240, 240}, 0, SC_ART_PAL); intro_go(IN_WALK, now); return; }
        const uint32_t e = t * 256u / IN_FADE_MS;
        intro_fade(e * e >> 8);
        return;
    }
    if (in.ph >= IN_WALK && in.ph < IN_PLAY && (int32_t)(now - in.due) >= 0) {   /* the scene: Player1's next step, its box redrawn */
        const sc_art_rect was = sc_boot_box_f(in.f, in.ax, in.ay, IN_FLIP);
        in.due = now + IN_STEP_MS[in.ph];
        if (in.ph < IN_PLAY && in.k + 1u >= IN_STEPS[in.ph]) { intro_go(in.ph + 1u, now); return; }
        in.k = (uint8_t)(in.ph == IN_PLAY ? (in.k + 1u) % IN_STEPS[IN_PLAY] : in.k + 1u);
        intro_pose(now);
        intro_paint(sc_art_join(was, sc_boot_box_f(in.f, in.ax, in.ay, IN_FLIP)), 0, SC_ART_PAL);
    } else if (in.ph == IN_WALK && now - in.drawn >= IN_GLIDE_MS) {   /* between steps: the walk glides on */
        const sc_art_rect was = sc_boot_box_f(in.f, in.ax, in.ay, IN_FLIP);
        const int32_t ax = in.ax, ay = in.ay;
        in.drawn = now;
        intro_pose(now);
        if (in.ax != ax || in.ay != ay) intro_paint(sc_art_join(was, sc_boot_box_f(in.f, in.ax, in.ay, IN_FLIP)), 0, SC_ART_PAL);
    }
    if (in.ph == IN_PLAY) {                  /* the theme's notes, the head bobbing on them (art.h sc_bob) */
        if (in.cr_on == 1u && now - in.cr_drawn >= CR_FRAME_MS) {   /* the credits moving: their band again */
            in.cr_drawn = now; in.cr_tf = now - in.cr_t0;
            if (now - in.cr_t0 >= (uint32_t)in.cr_len + CR_FRAME_MS) in.cr_on = 2;   /* (gone: one last, clean) */
            intro_paint((sc_art_rect){0, CR_BAND_Y0, 240, CR_BAND_Y1}, 0, SC_ART_PAL);
            if (in.cr_on == 2u) in.cr_on = 0;
        }
        intro_theme(now);
        if (sc_bob_tick(&in.bob, now)) intro_bob(now);
        if (in.th_i >= SC_THEME_LEN && (int32_t)(now - in.th_t) >= (int32_t)IN_TAIL_MS) { in.ph = IN_IRIS; in.t0 = now; }
        return;
    }
    if (in.ph == IN_IRIS) {
        if (now - in.drawn < IN_FRAME_MS) return;
        in.drawn = now;
        if (t >= IN_IRIS_MS) { intro_go(IN_BLACK, now); return; }
        const int32_t q = 256 - (int32_t)(t * 256u / IN_IRIS_MS);
        in.iris = 176 * (q * q >> 8) >> 8;   /* fast, then slowing onto Player1 */
        if (sc_bob_tick(&in.bob, now)) in.k = in.bob.f, in.f = (uint8_t)(SC_BOOT_PLAY + in.bob.f);   /* (the last note's bob, settling) */
        intro_paint((sc_art_rect){0, 0, 240, 240}, 1, SC_ART_PAL);
    } else if (in.ph == IN_BLACK) {
        if (t >= IN_BLACK_MS) intro_go(IN_TITLE, now);
    } else if (in.ph == IN_TITLE) {
        if (now - in.drawn < IN_FRAME_MS) return;
        in.drawn = now;
        if (t >= TL_READY && !in.said) { in.said = 1; in.said_t = now; in.st_t0 = 0; in.st_heard = in.st_hit = 0; callout_post(SC_CALL_READY, 1); }
        title_paint(t > TL_SETTLE ? TL_SETTLE : t, t - TL_SHINE, 0, 240);
        if (t >= TL_SETTLE) { in.ph = IN_READY; in.t0 = now; in.k = 0; }
    } else if (in.ph == IN_READY) {      /* PRESS ANY BUTTON blinking; the shine now and then */
        const uint32_t blink = t / 500u & 1u, sh = t % TL_SHINE_EVERY;
        if (in.said && !in.st_t0) {          /* the version stamp: once READY's callout is over, its voice and its air
                                              * horn after it (pending, talking, the gap, the horn); none heard (muted):
                                              * ST_WAIT_MS on; at most ST_CAP_MS */
            const int talk = sc_eng.co_id == SC_CALL_READY || !sc_speech_quiet(&sc_eng.speech) || sc_eng.co_then
                             || !sc_sfx_quiet(&sc_eng.cue_sfx);
            in.st_heard |= (uint8_t)talk;
            if ((in.st_heard && !talk) || (!in.st_heard && now - in.said_t >= ST_WAIT_MS) || now - in.said_t >= ST_CAP_MS) {
                in.st_t0 = now; in.drawn = now - IN_FRAME_MS;
            }
        }
        if (in.st_t0 && now - in.st_t0 < ST_LAND + ST_SHAKE + IN_FRAME_MS) {   /* slamming, shaking: whole frames */
            if (now - in.drawn >= IN_FRAME_MS) { in.drawn = now; title_paint(TL_SETTLE, TL_SHINE_MS, 0, 240); }
            if (!in.st_hit && now - in.st_t0 >= ST_LAND) {   /* landed: its thud */
                in.st_hit = 1;
                sc_event e = sc_hud_event(SC_HUD_REPULL); e.d1 = SC_CLASH_STAMP; e.d2 = 0; clash_send(e);
            }
            return;
        }
        if (sh < TL_SHINE_MS + IN_FRAME_MS && t >= TL_SHINE_EVERY && now - in.drawn >= IN_FRAME_MS) {
            in.drawn = now;
            title_paint(TL_SETTLE, sh, in.logo_y0 - 4, in.logo_y1 + 4);
        }
        if (blink != in.k) { in.k = (uint8_t)blink; title_paint(TL_SETTLE, TL_SHINE_MS, in.press_y - 4, in.press_y + FONT_B.h + 6); }
    } else if (in.ph == IN_WIPE) {
        if (now - in.drawn < 16u) return;
        in.drawn = now;
        const int32_t e = t >= IN_WIPE_MS ? 256 : (int32_t)(t * 256u / IN_WIPE_MS), q = 256 - e;
        const int32_t edge = (240 * (q * q >> 8)) >> 8;   /* fast off the right, slowing to the left edge */
        intro_wipe_strip(edge, in.edge + 3);
        in.edge = edge;
        if (e >= 256) {                      /* HOME: painted whole as ever (its header, the walk-in from here) */
            in.ph = IN_OFF;
            ui.home_up = 0;
            ui.redraw = 1;
        }
    }
}

/* ARP: the NPCs' own dub sessions, each unlocked by beating it in CLASH (pb_unlock, as its preset). ARP_PICK: a black
 * arcade PLAYER SELECT, the whole roster on a turning carousel (faces close up; a locked one a silhouette), SELECT or
 * OCT- / OCT+ turning it, PLAY picking. ARP_DUB: that NPC alone on its own venue (its focal point first, then wide),
 * its stock preset on the knobs, dubbing the BT music with its tricks as in side B's volley (npc_turn) but freeform:
 * no rounds, no bar limit, no score. The knobs stay the player's (a tweak is the NPC's setting till ARP is left; SAVE
 * keeps it in a player's slot). ARP again: the select; HOME: HOME; SEQ: CLASH (each through the smoke-out) */
#define ARP_ROSTER (SC_CLASH_CREW + 1u)        /* the roster: every NPC (a new one: its art, preset, tricks, venue),
                                              * then FOREST SOUND (MEGA_CARD: Player1's face; the whole crew beaten) */
#define ARP_CAR_Y 40                         /* the carousel's rows (screen), below the header */
#define ARP_CAR_H 120
#define ARP_FOOT_Y (ARP_CAR_Y + ARP_CAR_H)   /* ...then the name and the keys */
#define ARP_CARD 92                          /* the front card's side (px); the others smaller with their depth */
#define ARP_FACE_W 50                        /* the art's px across a card's face */
#define ARP_TREE_X 150                       /* FOREST SOUND's card: HOME's clearing from here, ARP_TREE_W square (a redwood) */
#define ARP_TREE_Y 30
#define ARP_TREE_W 90
#define ARP_RX 78                            /* the carousel's radius (px) */
#define ARP_SPIN_MS 33u
#define ARP_BLINK_MS 450u
#define ARP_SIL RGB(58, 52, 84)              /* a locked NPC's silhouette */
static const int8_t ARP_FACE[ARP_ROSTER][2] = {{19, -23}, {19, -23}, {19, -19}, {0, -30}};   /* each face's centre from its idle
                                              * frame 0's centre, art px (a new NPC: its own) */
static uint16_t arp_dim(uint16_t c, uint32_t lvl)   /* a UI colour (RGB) dimmed: the art's dim, its bytes the other way */
{
    c = (uint16_t)(c >> 8 | c << 8);
    c = sc_art_dim1(c, lvl);
    return (uint16_t)(c >> 8 | c << 8);
}
static int mega_open(void) { return (pb_unlock & 7u) == 7u; }   /* FOREST SOUND: the whole crew beaten (CHILL or MILITANT) */
static int arp_open(uint32_t n) { return n % ARP_ROSTER == MEGA_CARD ? mega_open() : pb_unlock >> (n % ARP_ROSTER) & 1u; }
static int arp_any(void) { return (pb_unlock & ((1u << SC_CLASH_CREW) - 1u)) != 0; }
static const char *arp_name(uint32_t n) { return n % ARP_ROSTER == MEGA_CARD ? "FOREST SOUND" : NPC_NAME[n % SC_ART_CHARS]; }
static void arp_said(void) { app_say(ui.satta || ui.mega ? "DUB VERSION" : "ARP", ui.mega ? "FOREST SOUND" : ui.arp == ARP_DUB ? NPC_NAME[ui.arp_npc % SC_ART_CHARS] : "PICK SELECTOR"); }
static int32_t arp_sin(int32_t a)            /* a: 1024 a turn; Q14 (Bhaskara's) */
{
    int32_t sg = 1, x;
    a &= 1023;
    if (a >= 512) a -= 512, sg = -1;
    x = a * (512 - a);
    return sg * (int32_t)(((int64_t)x << 18) / (5 * 262144 - 4 * x));
}
static int32_t arp_wrap(int32_t d)           /* a turn's difference, Q8 NPCs, the short way round */
{
    const int32_t n = (int32_t)ARP_ROSTER * 256;
    d %= n;
    if (d >= n / 2) d -= n;
    if (d < -n / 2) d += n;
    return d;
}
static void arp_card(int32_t cx, int32_t cy, int32_t side, uint32_t n, uint32_t lvl, int front)   /* into the canvas */
{
    const int open = arp_open(n);
    const uint32_t f = sc_art_frame_of(n, SC_ART_IDLE[n], 0);
    const sc_art_frame a = sc_art_frame_at(f);
    const uint16_t edge = arp_dim(front ? (open ? RASTA_GOLD : RASTA_RED) : RGB(120, 116, 136), lvl);
    const int32_t x0 = cx - side / 2, y0 = cy - side / 2, in = side - 4;
    const int32_t fu = a.w / 2 + ARP_FACE[n][0], fv = a.h / 2 + ARP_FACE[n][1], stride = (a.w + 1) / 2;
    uint16_t pal[16];
    int32_t x, y;
    for (x = 0; x < 16; x++)                 /* (the canvas holds the art's byte order: a UI colour swapped in) */
        pal[x] = sc_art_dim1(open ? SC_ART_PAL[x] : (uint16_t)(ARP_SIL >> 8 | ARP_SIL << 8), lvl);
    cv_rect(x0, y0, side, side, edge);
    cv_rect(x0 + 2, y0 + 2, in, in, arp_dim(open ? RGB(26, 22, 40) : RGB(8, 6, 12), lvl));
    if (in <= 0) return;
    if (n == MEGA_CARD) {                    /* FOREST SOUND's: a photo of a redwood (HOME's clearing, its right-hand trunk
                                              * in the light: no art of its own); locked, in the dark */
        if (home_mem.img_ok != 1u)
            home_mem.img_ok = sc_art_unpack(home_mem.img, sizeof home_mem.img, &SC_HOME_PACK[0]) ? 1u : 0u;
        if (home_mem.img_ok != 1u) return;
        for (x = 0; x < 16; x++) pal[x] = sc_art_dim1(SC_ART_PAL[x], open ? lvl : lvl / 4u);
        for (y = 0; y < in; y++) {
            const int32_t sy = y0 + 2 + y, v = ARP_TREE_Y + y * ARP_TREE_W / in;
            if (sy < 0 || sy >= ARP_CAR_H) continue;
            uint16_t *d = cv_px + sy * 240;
            for (x = 0; x < in; x++) {
                const int32_t sx = x0 + 2 + x, u = ARP_TREE_X + x * ARP_TREE_W / in;
                if (sx >= 0 && sx < 240) d[sx] = pal[sc_art_px(home_mem.img + v * (SC_ART_W / 2), (uint32_t)u)];
            }
        }
    } else if (sc_art_slot_px) {
        const uint8_t *px = sc_art_slot_px + SC_ART_SLOT[n] + a.off;
        const sc_art_lay l = sc_art_lay_of(f);   /* (its backpack under it) */
        for (y = 0; y < in; y++) {
            const int32_t sy = y0 + 2 + y, v = fv + (y - in / 2) * ARP_FACE_W / in;
            if (sy < 0 || sy >= ARP_CAR_H || v < 0 || v >= a.h) continue;
            uint16_t *d = cv_px + sy * 240;
            for (x = 0; x < in; x++) {
                const int32_t sx = x0 + 2 + x, u = fu + (x - in / 2) * ARP_FACE_W / in;
                uint32_t c;
                if (sx < 0 || sx >= 240 || u < 0 || u >= a.w) continue;
                c = sc_art_lay_px(px + v * stride, &l, (uint32_t)u, (uint32_t)v);
                if (c) d[sx] = pal[c];
            }
        }
    }
    if (!open && side >= 40)                 /* a locked one: who? */
        text_fx_at(TX_CENTRE, cx, cy - 14, side >= 72 ? &FONT_L : &FONT_B, "?", arp_dim(RGB(200, 196, 220), lvl), C_BLACK, C_BLACK, 0);
}
static void arp_carousel(void)           /* the roster round the carousel, the back first, onto the screen */
{
    uint8_t fr[SC_ART_CHARS];
    int32_t co[ARP_ROSTER], sn[ARP_ROSTER];
    uint32_t ord[ARP_ROSTER], i, k;
    for (i = 0; i < SC_ART_CHARS; i++) fr[i] = (uint8_t)sc_art_frame_of(i, SC_ART_IDLE[i], 0);
    stage_load(fr);                          /* (each one's idle frame in its slot: the faces) */
    cv_begin(240, ARP_CAR_H, C_BLACK);
    for (i = 0; i < 64u; i++)                /* the carousel's floor: a ring of lights */
        cv_rect(120 + (ARP_RX + 18) * arp_sin((int32_t)i * 16) / 16384 - 1, 104 + 9 * arp_sin((int32_t)i * 16 + 256) / 16384, 2, 2,
                i & 1u ? RASTA_RED : RGB(90, 70, 10));
    for (i = 0; i < ARP_ROSTER; i++) {
        const int32_t ang = arp_wrap((int32_t)i * 256 - ui.arp_pos) * 1024 / ((int32_t)ARP_ROSTER * 256);
        sn[i] = arp_sin(ang), co[i] = arp_sin(ang + 256);
        for (k = i; k && co[ord[k - 1u]] > co[i]; k--) ord[k] = ord[k - 1u];   /* (by depth: the back first) */
        ord[k] = i;
    }
    for (k = 0; k < ARP_ROSTER; k++) {
        const uint32_t n = ord[k];
        const int32_t q = 128 + (co[n] + 16384) * 128 / 32768;   /* Q8: 0.5 at the back, 1 at the front */
        arp_card(120 + ARP_RX * sn[n] / 16384, 54 - (16384 - co[n]) * 12 / 32768, ARP_CARD * q / 256, n,
                 (uint32_t)(64 + (q - 128) * 192 / 128), n == ui.arp_cur && ui.arp_pos == (int16_t)(ui.arp_cur * 256));
    }
    cv_blit(0, ARP_CAR_Y);
}
static void arp_foot(uint32_t now)       /* the name under the front card, its state, the keys */
{
    const uint32_t n = ui.arp_cur % ARP_ROSTER;
    const int open = arp_open(n), on = (now / ARP_BLINK_MS & 1u) == 0;
    cv_begin(240, 240 - ARP_FOOT_Y, C_BLACK);
    text_fx_at(TX_CENTRE, 120, 2, n == MEGA_CARD && open ? &FONT_B : &FONT_L, open ? arp_name(n) : "? ? ?", open ? RASTA_GOLD : C_GRAY, C_BLACK, RASTA_RED, POP_TX);
    if (open && on) text_fx_at(TX_CENTRE, 120, 34, &FONT_B, "PRESS PLAY", C_WHITE, C_BLACK, RASTA_RED, POP_TX);
    else if (!open) text_fx_at(TX_CENTRE, 120, 34, &FONT_B, "LOCKED", RASTA_RED, C_BLACK, C_BLACK, POP_TX);
    {
        const char *k = open ? "SELECT TURN  PLAY DUB  ARP EXIT" : n == MEGA_CARD ? "BEAT THE WHOLE CREW TO UNLOCK" : "BEAT IT IN CLASH TO UNLOCK";
        cv_text(120 - text_w(&FONT_XS, k) / 2, 60, &FONT_XS, k, C_GRAY);
    }
    cv_blit(0, ARP_FOOT_Y);
}
static void arp_draw(uint32_t now)       /* the select, whole (the header drawn) */
{
    const int32_t h = (int32_t)hdr_h();
    if (h < ARP_CAR_Y) lcd_fill(0, h, 240, ARP_CAR_Y - h, C_BLACK);
    arp_carousel();
    arp_foot(now);
}
static void arp_turn(uint32_t now)       /* each pass on the select: the carousel turning, PRESS PLAY blinking */
{
    static uint32_t blink;
    if (ui.arp != ARP_PICK || smk.on || ui.pb) return;
    const int32_t d = arp_wrap((int32_t)ui.arp_cur * 256 - ui.arp_pos);
    if (d && now - ui.arp_t >= ARP_SPIN_MS) {   /* eased: a third of the way a step, at least 24 */
        int32_t st = d / 3;
        if (st > -24 && st < 24) st = d > 0 ? (d < 24 ? d : 24) : (d > -24 ? d : -24);
        ui.arp_pos = (int16_t)((ui.arp_pos + st + (int32_t)ARP_ROSTER * 256) % ((int32_t)ARP_ROSTER * 256));
        ui.arp_t = now;
        arp_carousel();
    }
    if (now / ARP_BLINK_MS != blink) { blink = now / ARP_BLINK_MS; arp_foot(now); }
}
static void arp_step(int32_t d)          /* the carousel turned d NPCs (SELECT, OCT- / OCT+) */
{
    const int32_t n = (int32_t)ARP_ROSTER;
    ui.arp_cur = (uint8_t)((((int32_t)ui.arp_cur + d) % n + n) % n);
    app_say(arp_open(ui.arp_cur) ? arp_name(ui.arp_cur) : "? ? ?", arp_open(ui.arp_cur) ? "PLAY: DUB" : "LOCKED");
}
static void arp_choose(void)             /* PLAY: the NPC at the front, to its venue (locked: said) */
{
    if (!arp_open(ui.arp_cur)) { app_say("LOCKED", ui.arp_cur == MEGA_CARD ? "BEAT THE WHOLE CREW" : "BEAT IT IN CLASH"); return; }
    ui.arp_npc = (uint8_t)(ui.arp_cur % SC_CLASH_CREW);
    page_go(PAGE_DUB, PG_ARP);
}

/* The Redwoods map (HOME's SEQ; map_host): an overworld in the sequoias, drawn in code (no art: SC_ART_BYTES full).
 * HOME's clearing and the crew's camps on one trail; Player1 (the stage's WALK clip, shrunk, stepped at a sprint) runs
 * between them: OCT- / OCT+ (SEL: on) a node along, PLAY its CLASH (through the smoke-out, on that NPC's own venue,
 * its match setup: the camp's NPC always in, 2 V 1 / 3 V 1 by setup_crew_max), or HOME at HOME. Each camp a mini
 * sound system, its cones pumping on the beat while the music plays (music_on); a beaten NPC's camp flies gold.
 * Painted whole once (under the smoke), then only the rows that change: Player1's, a cone's. No pool, no RAM code */
#define MAP_Y 40                             /* the map's rows: under the header, over the keys' line */
#define MAP_Y1 (MAP_Y + (int32_t)SC_MAP_H)   /* (226) */
#define MAP_BAND 48                          /* rows a canvas at most */
#define MAP_NODES (1u + SC_CLASH_CREW)       /* HOME, then each NPC's camp (node n: NPC n - 1) */
#define MAP_STEP_MS 33u                      /* the walk: a frame and MAP_RUN_PX a step (~120 px a second) */
#define MAP_RUN_PX 4
#define MAP_TURN_PX 3                        /* ...its SOUTH walk turned: the trail this far east / west ahead */
#define MAP_WALK_MS 99u                      /* ...Tiny PLAYER1's walk frame each (8 a cycle) */
#define MAP_IMG_TAG 9u                       /* home_mem.img_ok: the map's backdrop (ui/map_art.h) in its buffer */
#define MAP_HOME 0u                          /* the trail's first node */
#define MAP_PLAYED 4u                        /* pb_unlock's bits 4..6: camp n played (a whole match, won or lost) */
/* The Redwoods map (V2: PixelLab's backdrop, ui/map_art.h): HOME's clearing at the bottom, CAMP 1 (green), CAMP 2
 * (yellow), CAMP 3 (red) up the painted trail. Each camp opens once the NPC before it is beaten (CAMP 1 always); its
 * sound system shows by its marker once a whole match was played there (won or lost), bouncing on the beat.
 * Tiny PLAYER1 walks the trail: its NORTH walk going up the map, its SOUTH walk going down (mirrored heading right) */
static uint8_t map_pulse;                /* (the beat's first phase: the stacks 1 px down) */
static uint8_t map_boom;                 /* the beat's phase, 1..MAP_BOOM_N (0: no music): the stacks' ground rings */
#define MAP_BOOM_N 6u
#define MAP_DV_MS 50u                        /* the party light's frame (DUB VISION's field, its 9.5 KB shared: never both) */
#define MAP_GLOW_RX 38
#define MAP_GLOW_RY 27
static uint8_t map_dv_on, map_dv_a, map_dv_beat;   /* the field begun; its blend 0..32; the clock's beat last seen */
static uint32_t map_dv_at;
static const int8_t MAP_SHAKE[1u + MAP_BOOM_N][2] = { {0,0}, {0,1}, {1,1}, {-1,0}, {1,0}, {0,0}, {0,0} };   /* the bass:
                                              * a stack's shake, by the beat's phase (x, y px) */
static uint32_t map_pumps;                /* (the host checks: the sound systems' beat changes) */
static const char *map_name(uint32_t n)
{
    if (n >= MAP_NODES) return "ON THE TRAIL";
    return n == MAP_HOME ? "HOME" : NPC_NAME[(n - 1u) % SC_ART_CHARS];
}
static int map_ko(uint32_t n) { return n != MAP_HOME && (pb_unlock >> ((n - 1u) % SC_CLASH_CREW) & 1u); }
static int map_open(uint32_t n) { return n <= 1u || map_ko(n - 1u); }   /* camp n: the NPC before it beaten */
static int map_played(uint32_t n)   /* a whole match played there (or its NPC KO'd: played, a save from before the bits) */
{ return n != MAP_HOME && (map_ko(n) || (pb_unlock >> (MAP_PLAYED + (n - 1u) % SC_CLASH_CREW) & 1u)); }
static void map_said(void)
{
    if (ui.map_at == MAP_HOME) app_say("REDWOODS", "OCT+: TO THE CAMPS");
    else app_say(map_name(ui.map_at), map_ko(ui.map_at) ? "KO'D  PLAY: CLASH" : "PLAY: CLASH");
}
static int32_t map_len(int32_t dx, int32_t dy)   /* about the distance (max + min / 2, within ~12 %) */
{
    if (dx < 0) dx = -dx;
    if (dy < 0) dy = -dy;
    return dx > dy ? dx + dy / 2 : dy + dx / 2;
}
static int32_t map_leg_len(uint32_t s)   /* leg s (node s to s + 1) along its points */
{
    int32_t l = 0;
    for (uint32_t k = SC_MAP_LEG[s]; k < SC_MAP_LEG[s + 1u]; k++)
        l += map_len(SC_MAP_PT[k + 1u][0] - SC_MAP_PT[k][0], SC_MAP_PT[k + 1u][1] - SC_MAP_PT[k][1]);
    return l;
}
static void map_leg_at(uint32_t s, int32_t d, int32_t *x, int32_t *y)   /* d px along leg s (screen px) */
{
    uint32_t k;
    for (k = SC_MAP_LEG[s]; k < SC_MAP_LEG[s + 1u]; k++) {
        const int32_t ax = SC_MAP_PT[k][0], ay = SC_MAP_PT[k][1], bx = SC_MAP_PT[k + 1u][0], by = SC_MAP_PT[k + 1u][1];
        const int32_t l = map_len(bx - ax, by - ay);
        if (d <= l) { *x = ax + (bx - ax) * d / (l ? l : 1), *y = MAP_Y + ay + (by - ay) * d / (l ? l : 1); return; }
        d -= l;
    }
    *x = SC_MAP_PT[k][0], *y = MAP_Y + SC_MAP_PT[k][1];
}
static void map_where(int32_t *x, int32_t *y)   /* Player1's feet now: map_q of the way from map_from to map_at */
{
    const uint32_t a = ui.map_from % MAP_NODES, b = ui.map_at % MAP_NODES;
    if (a == b || ui.map_q >= 256u) { *x = SC_MAP_MARK[b][0], *y = MAP_Y + SC_MAP_MARK[b][1]; return; }
    {
        const uint32_t s = a < b ? a : b;
        const int32_t q = a < b ? (int32_t)ui.map_q : 256 - (int32_t)ui.map_q;   /* (along the leg, low node first) */
        map_leg_at(s, q * map_leg_len(s) / 256, x, y);
    }
}
static void map_heading(int32_t *dx, int32_t *dy)   /* where the walk is going now (screen px a few steps on) */
{
    int32_t x0, y0, x1, y1;
    const uint16_t q = ui.map_q;
    map_where(&x0, &y0);
    ui.map_q = (uint16_t)(q + 20u > 256u ? 256u : q + 20u);
    map_where(&x1, &y1);
    ui.map_q = q;
    *dx = x1 - x0, *dy = y1 - y0;
}
static void map_spr_px(uint32_t id, int32_t x0, int32_t y0, int flip, int32_t by0, int32_t h)   /* a sprite, its top left
                                              * at screen (x0, y0), into the band's rows by0.. (index 0 clear) */
{
    const sc_map_spr *sp = &SC_MAP_SPR[id % SC_MAP_SPRS];
    const uint16_t *pal = SC_MAP_SPAL[sp->pal];
    const uint8_t *px = SC_MAP_SPX + sp->off;
    const int32_t w = sp->w, stride = (w + 1) / 2;
    for (int32_t v = 0; v < sp->h; v++) {
        const int32_t sy = y0 + v - by0;
        if (sy < 0 || sy >= h) continue;
        uint16_t *d = cv_px + sy * 240;
        for (int32_t u = 0; u < w; u++) {
            const int32_t sx = x0 + (flip ? w - 1 - u : u);
            const uint32_t c = sc_art_px(px + v * stride, (uint32_t)u);
            if (c && sx >= 0 && sx < 240) d[sx] = pal[c];
        }
    }
}
static uint8_t map_p1_west;               /* Tiny PLAYER1's SOUTH walk mirrored (facing south-west): kept till the trail
                                          * clearly turns (no flip on each wiggle) */
static void map_spr_sil(uint32_t id, int32_t x0, int32_t y0, int32_t by0, int32_t h, uint16_t c)   /* a sprite's
                                              * silhouette, one colour (its outline: drawn under it, 1 px each way) */
{
    const sc_map_spr *sp = &SC_MAP_SPR[id % SC_MAP_SPRS];
    const uint8_t *px = SC_MAP_SPX + sp->off;
    const int32_t w = sp->w, stride = (w + 1) / 2;
    c = swap16(c);                           /* (the canvas: the LCD's byte order) */
    for (int32_t v = 0; v < sp->h; v++) {
        const int32_t sy = y0 + v - by0;
        if (sy < 0 || sy >= h) continue;
        for (int32_t u = 0; u < w; u++)
            if (sc_art_px(px + v * stride, (uint32_t)u) && x0 + u >= 0 && x0 + u < 240) cv_px[sy * 240 + x0 + u] = c;
    }
}
static void map_p1_at(int32_t X, int32_t Y, uint32_t *id, int *flip)   /* Tiny PLAYER1's frame now, feet at (X, Y): up the
                                          * trail its NORTH walk (straight up, never mirrored: the curves by sliding), down
                                          * it its SOUTH walk (facing south-east as drawn; mirrored heading west) */
{
    int32_t dx, dy;
    (void)X, (void)Y;
    *flip = 0;
    if (!ui.map_step) { *id = SC_MAP_P1_STAND; map_p1_west = 0; return; }
    {
        const uint32_t f = plat_ms() / MAP_WALK_MS % 8u;
        if (ui.map_at > ui.map_from) { *id = SC_MAP_P1_NORTH + f; return; }
        map_heading(&dx, &dy);
        if (dx <= -MAP_TURN_PX) map_p1_west = 1;
        else if (dx >= MAP_TURN_PX) map_p1_west = 0;
        *id = SC_MAP_P1_SOUTH + f, *flip = map_p1_west;
    }
}
static void map_camp_box(uint32_t n, int32_t *x0, int32_t *y0)   /* camp n's sound system: CAMP 1, 2 left of their
                                              * markers, CAMP 3 above its (top left, screen px; on the beat 1 px down) */
{
    const sc_map_spr *sp = &SC_MAP_SPR[SC_MAP_CAMP + (n - 1u) % SC_CLASH_CREW];
    const int32_t mx = SC_MAP_MARK[n][0], my = MAP_Y + SC_MAP_MARK[n][1];
    if (n == 3u) *x0 = mx - sp->w / 2, *y0 = my - 5 - sp->h;
    else *x0 = mx - 3 - sp->w, *y0 = my - 9 - sp->h;    /* (up in the clearing, off the cliff, clear of the marker) */
    *x0 += MAP_SHAKE[map_boom][0], *y0 += MAP_SHAKE[map_boom][1];
}
static int map_img(void)                 /* the backdrop in home_mem's buffer (unpacked once while the map is up) */
{
    static uint8_t bad;
    if (home_mem.img_ok != MAP_IMG_TAG && !bad) {
        const int ok = sc_art_unpack_z(home_mem.img, sizeof home_mem.img, &SC_MAP_PACK, SC_MAP_Z);
        home_mem.img_ok = ok ? MAP_IMG_TAG : 0u;
        if (!ok) bad = 1;
    }
    return home_mem.img_ok == MAP_IMG_TAG;
}
static int32_t map_cx0, map_cx1 = 240;   /* map_rows: the columns sent (the rest drawn, not sent): a camp's light its own */
static void map_rows(int32_t y0, int32_t y1)   /* screen rows y0..y1 of the map, painted (bands of MAP_BAND) */
{
    int32_t px, py;
    const int img = map_img();
    if (y0 < MAP_Y) y0 = MAP_Y;
    if (y1 > MAP_Y1) y1 = MAP_Y1;
    if (y0 >= y1) return;
    map_where(&px, &py);
    for (; y0 < y1; y0 += MAP_BAND) {
        const int32_t h = y1 - y0 < MAP_BAND ? y1 - y0 : MAP_BAND;
        cv_begin(240, (uint32_t)h, C_BLACK);
        if (img)
            for (int32_t r = 0; r < h; r++) {    /* the backdrop's rows, its own colours */
                const uint8_t *row = home_mem.img + (uint32_t)(y0 + r - MAP_Y) * (SC_MAP_W / 2u);
                uint16_t *d = cv_px + r * 240;
                for (uint32_t x = 0; x < SC_MAP_W; x += 2u) {
                    d[x] = SC_MAP_PAL[row[x >> 1] >> 4];
                    d[x + 1u] = SC_MAP_PAL[row[x >> 1] & 15u];
                }
            }
        for (uint32_t n = 1; n < MAP_NODES; n++)   /* the camps played: their sound systems */
            if (map_played(n)) {
                int32_t x, y;
                const uint32_t id = SC_MAP_CAMP + (n - 1u) % SC_CLASH_CREW;
                map_camp_box(n, &x, &y);
                sc_dv_glow(&dvis, cv_px, y0, h, x - MAP_SHAKE[map_boom][0] + SC_MAP_SPR[id].w / 2,
                           y - MAP_SHAKE[map_boom][1] + SC_MAP_SPR[id].h / 2, MAP_GLOW_RX, MAP_GLOW_RY, map_dv_a, n * 85u);
                map_spr_sil(id, x - 1, y, y0, h, RGB(8, 6, 12));   /* (its outline: off the forest) */
                map_spr_sil(id, x + 1, y, y0, h, RGB(8, 6, 12));
                map_spr_sil(id, x, y - 1, y0, h, RGB(8, 6, 12));
                map_spr_sil(id, x, y + 1, y0, h, RGB(8, 6, 12));
                map_spr_px(id, x, y, 0, y0, h);
            }
        {
            uint32_t id;
            int fl;
            map_p1_at(px, py, &id, &fl);
            {
                const sc_map_spr *sp = &SC_MAP_SPR[id];
                const int32_t x = fl ? px - (sp->dx + sp->w) : px + sp->dx;
                map_spr_px(id, x, py + sp->dy, fl, y0, h);
            }
        }
        { const sc_art_rect b = {0, y0, 240, y0 + h}; note_band(&b); }   /* (a popup over it) */
        if (map_cx0 > 0 || map_cx1 < 240) {  /* (the columns packed down the canvas, in place: the LCD's sends the cost,
                                              * a frame of three camps' full rows ran passes to 98 ms, hw) */
            const uint32_t w = (uint32_t)(map_cx1 - map_cx0);
            for (int32_t q = 0; q < h; q++) {   /* (forward, a row's each to no later than itself: no memmove, not linked) */
                uint16_t *d = cv_px + (uint32_t)q * w; const uint16_t *sp = cv_px + q * 240 + map_cx0;
                for (uint32_t i = 0; i < w; i++) d[i] = sp[i];
            }
            cv_w = w;
            cv_blit((uint32_t)map_cx0, (uint32_t)y0);
        } else cv_blit(0, (uint32_t)y0);
    }
}
static void map_p1_rows(int32_t *y0, int32_t *y1)   /* the rows Player1 takes now */
{
    int32_t x, y;
    map_where(&x, &y);
    *y0 = y - 64, *y1 = y + 4;
}
static void map_draw(void)               /* the map, whole (the header drawn) */
{
    const int32_t h = (int32_t)hdr_h();
    if (map_drawn == (uint8_t)h && !smk.on) return;   /* (a redraw's other asks: the header alone, drawn; a whole map a
                                              * redraw, 66 ms, every pass for a minute, hw: its own strips move it) */
    map_drawn = smk.on ? 0u : (uint8_t)h;
    if (h < MAP_Y) lcd_fill(0, (uint32_t)h, 240, (uint32_t)(MAP_Y - h), C_BLACK);
    map_rows(MAP_Y, MAP_Y1);
    cv_begin(240, 240 - MAP_Y1, C_BLACK);
    cv_text(120 - text_w(&FONT_XS, "OCT -/+ WALK  PLAY ENTER  HOME BACK") / 2, 1, &FONT_XS, "OCT -/+ WALK  PLAY ENTER  HOME BACK", C_GRAY);
    cv_blit(0, MAP_Y1);
}
static void map_move(int32_t d)          /* OCT- / OCT+: to the next node along the trail (a locked camp: said) */
{
    const int32_t to = (int32_t)ui.map_at + d;
    if (ui.map_step || to < 0 || to >= (int32_t)MAP_NODES) return;   /* (walking: once there; the trail's ends) */
    if (!map_open((uint32_t)to)) {
        char t[32] = "KO ";
        text_cat(t, map_name((uint32_t)to - 1u));
        text_cat(t, " FIRST");
        app_say("CAMP LOCKED", t);
        return;
    }
    ui.map_from = ui.map_at, ui.map_at = (uint8_t)to;
    ui.map_q = 0, ui.map_step = 1, ui.map_t = plat_ms();
    hdr_owed = 1;
}
static void map_choose(void)             /* PLAY: the node's (walking: not yet) */
{
    if (ui.map_step) return;
    if (ui.map_at == MAP_HOME) { page_go(PAGE_HOME, PG_HOME); return; }
    ui.camp = ui.map_at;                     /* (camp n: NPC n - 1, its venue and its setup) */
    page_go(PAGE_CLASH, PG_TOGGLE);
}
static const sc_art_rect NOTE_R = {14, 40, 226, 196};
#define NOTE_TRIP_MS 4500u                   /* a defeat's match over: the winner's card this long, then to the map */
static void note_band(const sc_art_rect *band)   /* the popup: its share of a scene's band (0: whole, now) */
{
    if (!note.up) return;
    const int32_t w = NOTE_R.x1 - NOTE_R.x0, h = NOTE_R.y1 - NOTE_R.y0;
    if (band) {
        if (!pop_part(NOTE_R, band)) return;
    } else return;
    pop_rect(0, 0, w, h, note.kind == 2u ? RASTA_RED : RASTA_GOLD);
    pop_rect(2, 2, w - 4, h - 4, RGB(14, 10, 26));
    pop_text_at(TX_CENTRE, w / 2, 6, &FONT_B, note.title, RASTA_GOLD, RASTA_RED);
    for (uint32_t i = 0; i < NOTE_LN && note.ln[i][0]; i++) {
        const felucca_font_t *f = text_w(&FONT_B, note.ln[i]) <= w - 12 ? &FONT_B : &FONT_XS;
        pop_text_at(TX_CENTRE, w / 2, 30 + (int32_t)i * 17, f, note.ln[i], C_WHITE, C_BLACK);
    }
    pop_text_at(TX_CENTRE, w / 2, h - 15, &FONT_XS, "PLAY: OK", C_GRAY, C_BLACK);
}
static void note_paint(void)             /* the popup's rect again, in the scene's own bands (it, or what was under it) */
{
    if (ui.map) map_rows(NOTE_R.y0, NOTE_R.y1);
    else if (ui.page && ui.stage && ui.stage_up) stage_pending(NOTE_R);
    else if (!ui.page && home_on() && ui.home_up) {
        ui.home_pend = ui.home_pend.y0 < ui.home_pend.y1 ? sc_art_join(ui.home_pend, NOTE_R) : NOTE_R;
        home_whole();
    } else ui.redraw = 1;
}
static void note_open(uint8_t kind, const char *title)
{
    memset(&note, 0, sizeof note);
    note.kind = kind;
    text_cat(note.title, title);
}
static void note_line(uint32_t i, const char *a, const char *b)
{
    if (i >= NOTE_LN) return;
    note.ln[i][0] = 0;
    text_cat(note.ln[i], a);
    if (b) text_cat(note.ln[i], b);
}
static void note_show(void)
{
    char t[sizeof note.title + NOTE_LN * (sizeof note.ln[0] + 2u)] = "";   /* (all of it: the title, each line) */
    note.up = 1;
    note_paint();
    text_cat(t, note.title);
    for (uint32_t i = 0; i < NOTE_LN && note.ln[i][0]; i++) { text_cat(t, ". "); text_cat(t, note.ln[i]); }
    if (ann_on()) ann_say(t, 0, ANN_NOW);
    app_say(note.title, note.ln[0]);
}
static void note_unlock(void)            /* the unlocks owed: their popup */
{
    const char *n = NPC_NAME[unl_npc % SC_ART_CHARS];
    uint32_t i = 0;
    note_open(1, "UNLOCKED!");
    if (unl_owed & UNL_PRESET) note_line(i++, n, " PRESET"), note_line(i++, n, " ON DUB VERSION");
    if (unl_owed & UNL_CAMP) note_line(i++, NPC_NAME[(unl_npc + 1u) % SC_ART_CHARS], " CAMP OPEN");
    if (unl_owed & UNL_2V1) note_line(i++, "2 V 1 MATCHES", 0);
    if (unl_owed & UNL_3V1) note_line(i++, "3 V 1 MATCHES", 0);
    if (unl_owed & UNL_MILITANT) note_line(i++, "MILITANT LEVEL", 0);
    if (unl_owed & UNL_FOREST) note_line(i++, "FOREST SOUND AND", 0), note_line(i++, "DUB VISION ON HOME", 0);
    unl_owed = 0, unl_t = 0;
    note_show();
}
static void note_militant(void)          /* MILITANT's rules: short */
{
    militant_told = 1;
    note_open(2, "MILITANT");
    note_line(0, "THE NPCS PLAY TOUGHER.", 0);
    note_line(1, "LIT KEYS GRIND YOUR", 0);
    note_line(2, "MULTIPLIER UP: A TRICK", 0);
    note_line(3, "CASHES IT IN.", 0);
    note_line(4, "NO TRICK IN 3 SECONDS:", 0);
    note_line(5, "FUMBLE! THE CHAIN DROPS.", 0);
    note_show();
}
static int note_button(uint32_t k)       /* 1: taken (the popup's own) */
{
    if (k != B_PLAY && k != B_HOME) return 1;   /* (the rest wait: nothing behind it runs) */
    note.up = 0;
    note_paint();
    if (ui.mega_due && note.kind == 1u && !unl_owed) {   /* the crew's last: FOREST SOUND's assembly now */
        ui.mega_due = 0;
        ui.arp_cur = MEGA_CARD;
        page_go(PAGE_DUB, PG_ARP);
    }
    if (note.kind == 2u) setup_show();       /* (the card under it again) */
    return 1;
}
static void note_turn(uint32_t now)      /* each pass: a defeat's unlocks, to the map and its popup */
{
    const sc_clash *cl = &sc_eng.clash;
    if (!unl_owed || note.up || smk.on || ui.pb || intro_on()) return;
    if (ui.map || (!ui.page && home_on() && ui.home_up)) { note_unlock(); return; }
    if (unl_t && ui.page && !ui.arp && (cl->state == SC_CLASH_IDLE || cl->state == SC_CLASH_DONE)
        && now - unl_t >= NOTE_TRIP_MS) {
        unl_t = 0;
        page_go(PAGE_MAP, PG_MAP);           /* (the smoke-out back to the map: its popup there) */
    }
}
static void map_turn(uint32_t now)       /* each pass on the map: Player1's walk, the sound systems on the beat */
{
    if (!ui.map) { map_dv_on = 0, map_dv_a = 0; return; }   /* (the field VERSION's again: begun anew here) */
    if (smk.on || ui.pb) return;
    if (ui.map_step && now - ui.map_t >= MAP_STEP_MS) {
        int32_t a0, a1, b0, b1;
        const uint32_t a = ui.map_from % MAP_NODES, b = ui.map_at % MAP_NODES, s = a < b ? a : b;
        const int32_t l = map_leg_len(s);
        const uint32_t q = ui.map_q + (uint32_t)(MAP_RUN_PX * 256 / (l > 0 ? l : 1));
        map_p1_rows(&a0, &a1);
        ui.map_t = now;
        if (q >= 256u) { ui.map_q = 256u, ui.map_step = 0; hdr_owed = 1; map_said(); }
        else ui.map_q = (uint16_t)q, ui.map_step = (uint8_t)(ui.map_step % 250u + 1u);
        map_p1_rows(&b0, &b1);
        map_rows(a0 < b0 ? a0 : b0, a1 > b1 ? a1 : b1);
        return;                              /* (a pass a paint) */
    }
    {                                        /* the party: the stacks shake on the bass (the beat's phases), the light
                                              * round them DUB VISION's field (MAP_DV_MS a frame), up while the music
                                              * plays, fading once it stops */
        const uint8_t b = (uint8_t)(music_on() ? 1u + sc_eng.clock.tick % SC_PPQN * MAP_BOOM_N / SC_PPQN : 0u);
        uint32_t any = 0;
        for (uint32_t n = 1; n < MAP_NODES; n++) any |= (uint32_t)map_played(n);
        if (b == 1u && map_boom != 1u) map_pumps++;
        if (!any || (!b && !map_dv_a && !map_boom)) { map_boom = b; return; }
        if (!map_dv_on || dvis_owner != 2u) { map_dv_on = 1, map_dv_at = now; sc_dv_init(&dvis, 3u); dvis_owner = 2; }
        if (ms_since(now, map_dv_at) < MAP_DV_MS && b == map_boom) return;
        if (ms_since(now, map_dv_at) >= MAP_DV_MS) {
            sc_dv_in in = {0, 0, 0, 0, 0, 3u};
            const uint32_t lv = sc_meter_rms(&sc_eng.bus.post) * 256u / 6000u;
            const int thrown = dv_thrown();
            map_dv_at = now;
            in.level = (uint16_t)(lv > 256u ? 256u : lv);
            in.echo = (uint16_t)(thrown ? 220u : 120u), in.verb = (uint16_t)(thrown ? 256u : 128u + in.level / 2u);
            {                                /* the clock's beat (each, the music on): a ring out, the wave */
                const uint8_t bt = (uint8_t)(sc_eng.clock.tick / SC_PPQN);
                if (b && bt != map_dv_beat) map_dv_beat = bt, in.beat = 1, in.ring = 255u;
            }
            if (b) map_dv_a = (uint8_t)(map_dv_a + 4u < 32u ? map_dv_a + 4u : 32u);
            else map_dv_a = (uint8_t)(map_dv_a > 3u ? map_dv_a - 3u : 0u);
            sc_dv_step(&dvis, &in);
        }
        map_boom = b, map_pulse = (uint8_t)(b == 1u);
        for (uint32_t n = 1; n < MAP_NODES; n++)
            if (map_played(n)) {
                int32_t x, y;
                const int32_t sh = SC_MAP_SPR[SC_MAP_CAMP + (n - 1u) % SC_CLASH_CREW].h;
                const int32_t sw = SC_MAP_SPR[SC_MAP_CAMP + (n - 1u) % SC_CLASH_CREW].w;
                map_camp_box(n, &x, &y);
                {                            /* (its light's box and the sprite's, the shake's and outline's px round) */
                    const int32_t c = x + sw / 2, rx = MAP_GLOW_RX > sw / 2 ? MAP_GLOW_RX : sw / 2;
                    map_cx0 = c - rx - 4 < 0 ? 0 : (c - rx - 4) & ~1;
                    map_cx1 = c + rx + 5 > 240 ? 240 : c + rx + 5;
                }
                map_rows(y + sh / 2 - MAP_GLOW_RY - 2, y + sh / 2 + MAP_GLOW_RY + 3);
                map_cx0 = 0, map_cx1 = 240;
            }
    }
}

static void draw(void)
{
    char t[SC_STATUS_LEN];               /* >= 24: the status lines and the rest */
    uint32_t i, now = plat_ms(), pct = plat_master() * 100u / 4096u;
    static const uint8_t WK[16] = PLAT_WHITE_KEYS, BK[11] = PLAT_BLACK_KEYS;
    header(now);
    if (ui.pb) {                             /* the preset bank over either page (the scene painted whole after it) */
        ui.stage_up = ui.home_up = 0, map_drawn = 0;        /* (the header over its rows: SAVE's own) */
        pb_draw();
        return;
    }
    if (ui.arp == ARP_PICK) {                /* ARP's player select: the whole screen its own */
        ui.stage_up = ui.home_up = 0, map_drawn = 0;
        arp_draw(now);
        return;
    }
    if (ui.map) {                            /* the Redwoods map: the whole screen its own */
        ui.stage_up = ui.home_up = 0;
        map_draw();
        return;
    }
    if (ui.page && ui.stage) {
        ui.home_up = 0;
        stage_draw(now);
        return;
    }
    if (home_on()) {
        ui.stage_up = 0;
        home_draw(now);
        return;
    }
    if (ui.stage_up || ui.home_up) {         /* the art gone: rows 32..35 are no other view's */
        ui.stage_up = ui.home_up = 0;
        lcd_fill(0, SC_ART_MTR1, 240, 36 - SC_ART_MTR1, C_BLACK);
    }
    cv_begin(240, 144, C_BLACK);
    if (ui.page) {                           /* the clash page: round, phase and its progress, limits, slot, buttons */
        const sc_clash *c = &sc_eng.clash;
        uint32_t den, at = sc_hud_progress(c, sc_eng.clock.tick, &den), allowed = sc_hud_allowed(c);
        sc_hud_title(t, c);
        cv_text(10, 0, &FONT_B, t, C_WHITE);
        if (10 + text_w(&FONT_B, t) + 8 + text_w(&FONT_XS, "SEQ EXIT") <= 230)   /* the grid is full (ARP NXT) */
            cv_text(230 - text_w(&FONT_XS, "SEQ EXIT"), 4, &FONT_XS, "SEQ EXIT", C_GRAY);
        sc_hud_phase(t, c, sc_eng.clock.tick);
        cv_text(10, 22, &FONT_B, t, c->state == SC_CLASH_IDLE ? C_GRAY : C_HI);
        cv_rect(10, 46, 220, 6, C_LINE);
        if (den)
            cv_rect(10, 46, (int32_t)(den > 0xFFFFFFu ? at / (den / 220u) : 220u * at / den), 6, C_HI);   /* at <= den */
        sc_hud_limits(t, c);
        cv_text(10, 58, &FONT_XS, t, C_WHITE);
        sc_hud_refusals(t, c);
        cv_text(10, 84, &FONT_XS, t, C_HI);
        for (i = 0; i < SC_HUD_ACTIONS; i++)
            cell(4 + (int32_t)(i % 4u) * 58, 102 + (int32_t)(i / 4u) * 21, 56, HUD_LABEL[i],
                 (allowed >> i & 1u) || (ui.btn >> HUD_BTN[i] & 1u));
        cv_blit(0, 36);
    } else {
    /* the buttons, 4 to a row, lit while held; the encoders and their counts, lit for a moment after a turn */
    for (i = 0; i < NB; i++)
        cell(4 + (int32_t)(i % 4u) * 58, (int32_t)(i / 4u) * 21, 56, BTN_NAME[i], (ui.btn >> i) & 1u);
    for (i = 0; i < NE; i++) {
        int32_t x = 4 + (int32_t)(i % 4u) * 58, y = 88 + (int32_t)(i / 4u) * 28;
        int lit = ui.turned_at[i] && now - ui.turned_at[i] < 300u;
        cv_text(x, y, &FONT_XS, ENC_NAME[i], lit ? C_HI : C_GRAY);
        int_text(ui.turns[i], t);
        cv_text(x, y + 13, &FONT_XS, t, lit ? C_WHITE : C_DIM);
    }
    sc_status_channels(t, &sc_router);       /* the free slot after K4: the channels, the clash's counts */
    cv_text(236 - text_w(&FONT_XS, t), 116, &FONT_XS, t, C_GRAY);
    sc_status_counts(t, &sc_eng.clash);
    cv_text(236 - text_w(&FONT_XS, t), 129, &FONT_XS, t, C_WHITE);
    cv_blit(0, 36);
    }
    /* the keys, black above white: a held key fills to its velocity (amber), its pressure over that (white) */
    cv_begin(240, 60, C_BLACK);
    for (i = 0; i < 16u; i++)
        key_cell(4 + (int32_t)i * 14, 14, 13, 14, WK[i], C_DIM);
    for (i = 0; i < 11u; i++) {
        static const uint8_t AT[11] = {0, 1, 2, 4, 5, 7, 8, 9, 11, 12, 14};   /* the white key each one follows */
        key_cell(4 + (int32_t)AT[i] * 14 + 8, 0, 11, 12, BK[i], C_LINE);
    }
    status_lines(36, pct);
    cv_blit(0, 180);
}

/* SAVE's knobs (settings_t.fx): their defaults, a check, the UI's values to and from the record, and every one posted
 * to the engine as its CC (at power-on and when the computer writes the settings) */
typedef __typeof__(set.fx) fx_rec_t;
/* the record's siren beyond its byte (sir: TUNE, MODE's low 2 bits, RATE, SYNC): MODE's high bits in live's bits 5-6,
 * FINE + 21 (XOR 21: a spare 0 reads as centred) in g_have's bits 1-6 (bit 0 its globals flag) */
static uint32_t rec_sr_mode(const fx_rec_t *f) { return ((f->sir ^ SIR_DEF) >> 2 & 3u) | (f->live >> 5 & 3u) << 2; }
static int32_t rec_sr_fine(const fx_rec_t *f) { return (int32_t)((f->g_have >> 1) ^ 21u) - 21; }
/* a MIDI channel in a record's byte (< 128, as fx_rec_ok wants): 0..15 itself, OMNI 16, OFF 17 */
static uint8_t pb_chan_enc(uint8_t c) { return c == SC_CHAN_OMNI ? 16u : c == SC_CHAN_OFF ? 17u : c; }
static uint8_t pb_chan_dec(uint8_t c) { return c == 16u ? SC_CHAN_OMNI : c == 17u ? SC_CHAN_OFF : c; }
static void glob_snap_to(fx_rec_t *f)    /* the panel's globals (OCTAVE, GLO's channels, BPM SYNC) into a record */
{
    uint32_t t;
    f->g_have |= 1u;                     /* (bits 1-6: the siren's FINE, rec_sr_fine) */
    f->g_oct = (uint8_t)(set.octave + 2);
    for (t = 0; t < 4u; t++) f->g_chan[t] = pb_chan_enc(set.chan[t]);
    f->g_fchan = pb_chan_enc(set.follow_chan); f->g_ftrack = set.follow_track;
    f->g_sync = set.sync3;
}
static uint8_t glob_owe;                 /* a LOAD's globals set, their events still to post (pb_frame: the queue's room) */
#define GLOB_EVENTS (SC_TRACK_COUNT + 1u + 3u)   /* route_post, bpm_sync_post */
static void glob_apply(const fx_rec_t *f)   /* a record's globals (if it has them) into the settings; posted soon */
{
    uint32_t t;
    if (!G_HAVE(f)) return;
    set.octave = (int8_t)((int32_t)f->g_oct - 2);
    for (t = 0; t < 4u; t++) set.chan[t] = pb_chan_dec(f->g_chan[t]);
    set.follow_chan = pb_chan_dec(f->g_fchan); set.follow_track = f->g_ftrack;
    set.sync3 = f->g_sync;
    set_dirty = 1;
    glob_owe = 1;
}
static void fx_defaults_to(fx_rec_t *f)
{
    memset(f, 0, sizeof *f);
    memcpy(f->fxv, FX_INIT, sizeof f->fxv);
    f->bp[0][1] = f->bp[1][1] = f->mx_echo = f->rv_lvl = 64u;
    memset(f->eq, 64, sizeof f->eq);
    f->mx_ext = f->mx_int = f->siren_lvl = 127u;   /* (the siren at unity: siren.h's default) */
    f->sw_q = f->sw_f = f->se_in = f->se_sp = 64u;  /* (the engine's own defaults: sweep.c, echo.c) */
    f->se_wow = 13u;                     /* (echo.c's WOBBLE DEPTH 0.1; WOW / FLUTTER 64, XOR 64: 0) */
}
static void fx_defaults(void) { fx_defaults_to(&set.fx); }
static int fx_rec_ok(const fx_rec_t *f)   /* every knob in its range (a damaged record never reaches the engine) */
{
    const uint8_t *b = (const uint8_t *)f;
    for (uint32_t i = 0; i < sizeof *f; i++) if (b[i] > 127u) return 0;
    return f->se_mode < SC_ECHO_MODES && f->rv_type < SC_RV_NTYPE && f->sw_mode < 3u && f->mute_mode < 3u
        && f->vc < 2u && f->se_sync < SC_ECHO_NSYNC && f->live < 96u && ((f->g_have >> 1) ^ 21u) < 42u && mel_rec_ok(f->mel)
        && (f->sir ^ SIR_DEF) < 128u && ((f->sir ^ SIR_DEF) & 3u) < SC_SIREN_TUNES && rec_sr_mode(f) < SC_SIREN_MODES
        && (!G_HAVE(f) || (f->g_oct <= 4u && f->g_chan[0] <= 17u && f->g_chan[1] <= 17u
                           && f->g_chan[2] <= 17u && f->g_chan[3] <= 17u && f->g_fchan <= 17u && f->g_fchan != 16u
                           && f->g_ftrack < SC_TRACK_COUNT && f->g_sync <= 3u && f->g_sync != 2u));
}
static int fx_ok(void) { return fx_rec_ok(&set.fx); }
static void fx_snap_to(fx_rec_t *f)     /* the UI's knobs into a record */
{
    memcpy(f->fxv, ui.fxv, sizeof f->fxv);
    f->se_mode = ui.se_mode; f->rv_type = ui.rv_type;
    memcpy(f->bp, ui.bp, sizeof f->bp);
    f->se_send = ui.se_send; f->rv_send = ui.rv_send;
    f->mx_ext = ui.mx_ext; f->mx_echo = ui.mx_echo; f->rv_lvl = ui.rv_lvl;
    f->siren_lvl = ui.siren_lvl; f->mx_int = ui.mx_int;
    f->sir = (uint8_t)((ui.sr_tune | (ui.sr_mode & 3u) << 2 | ui.sr_rate << 4 | ui.sr_sync << 6) ^ SIR_DEF);
    memcpy(f->hpf, ui.hpf, sizeof f->hpf); memcpy(f->eq, ui.eq, sizeof f->eq);
    f->sw_mode = ui.sw_mode; f->sw_q = ui.sw_q; f->sw_f = ui.sw_f;
    f->mute_mode = ui.mute_mode; f->vc = ui.vc;
    f->tilt64 = ui.se_tilt ^ 64u; f->wowa64 = ui.se_wowa ^ 64u; f->flut64 = ui.se_flut ^ 64u;
    f->se_in = ui.se_in; f->se_sp = ui.se_sp; f->se_wow = ui.se_wow; f->se_sync = ui.se_sync; f->space = ui.space;
    f->live = (uint8_t)((sc_eng.pre.kill & 15u) | (sc_eng.echo.held ? 16u : 0u) | (ui.sr_mode >> 2) << 5);   /* (as heard: the engine's) */
    for (uint32_t i = 0; i < 4u; i++) f->mel[i] = mel_rec(i);
    f->g_have = (uint8_t)(((uint32_t)(ui.sr_fine + 21) ^ 21u) << 1);
    glob_snap_to(f);
}
static void fx_snap(void) { fx_snap_to(&set.fx); }   /* ...the saved one's (SAVE) */
static int fx_unsaved(void)              /* a knob moved since the record was saved or loaded: SAVE lit */
{
    const settings_t was = set;
    int d;
    fx_snap();
    d = memcmp(&was.fx, &set.fx, sizeof set.fx) != 0;
    set.fx = was.fx;
    return d;
}
/* a record's knobs into the UI, each that differs from the record the engine has (from) posted as its CC */
static void fx_apply_(const fx_rec_t *to, const fx_rec_t *from);
static void fx_apply(const fx_rec_t *to, const fx_rec_t *from)   /* a record posted: the knobs, never a gesture */
{
    fx_applying = 1;
    fx_apply_(to, from);
    fx_applying = 0;
}
static void fx_apply_(const fx_rec_t *to, const fx_rec_t *from)
{
    uint32_t i;
    memcpy(ui.fxv, to->fxv, sizeof ui.fxv);
    ui.se_mode = to->se_mode; ui.rv_type = to->rv_type;
    memcpy(ui.bp, to->bp, sizeof ui.bp);
    ui.se_send = to->se_send; ui.rv_send = to->rv_send;
    ui.mx_ext = to->mx_ext; ui.mx_echo = to->mx_echo; ui.rv_lvl = to->rv_lvl;
    ui.siren_lvl = to->siren_lvl; ui.mx_int = to->mx_int;
    ui.sr_tune = (to->sir ^ SIR_DEF) & 3u; ui.sr_mode = (uint8_t)rec_sr_mode(to); ui.sr_fine = (int8_t)rec_sr_fine(to); ui.sr_rate = (to->sir ^ SIR_DEF) >> 4 & 3u; ui.sr_sync = (to->sir ^ SIR_DEF) >> 6 & 1u;
    for (i = 0; i < SIR_PRES; i++)           /* (a siren preset's panel: PRESET goes on from it) */
        if (SIR_PRE[i].tune == ui.sr_tune && SIR_PRE[i].mode == ui.sr_mode && SIR_PRE[i].rate == ui.sr_rate
            && SIR_PRE[i].sync == ui.sr_sync && SIR_PRE[i].fine == ui.sr_fine) ui.sr_pre = (uint8_t)i;
    memcpy(ui.hpf, to->hpf, sizeof ui.hpf); memcpy(ui.eq, to->eq, sizeof ui.eq);
    ui.sw_mode = to->sw_mode; ui.sw_q = to->sw_q; ui.sw_f = to->sw_f;
    ui.mute_mode = to->mute_mode; ui.vc = to->vc;
    ui.se_tilt = to->tilt64 ^ 64u; ui.se_wowa = to->wowa64 ^ 64u; ui.se_flut = to->flut64 ^ 64u;
    ui.se_in = to->se_in; ui.se_sp = to->se_sp; ui.se_wow = to->se_wow; ui.se_sync = to->se_sync; ui.space = to->space;
    if (G_HAVE(to))                          /* the melodica (GLO SYNTH), a global: the player's records alone (an NPC's
                                              * leaves the player's instrument as it is); all four posted (4 events) */
        { ui.mel_v = (uint8_t)(to->mel[SC_MELO_BREATH] >> SC_MELO_V_SHIFT);
          for (i = 0; i < 4u; i++) ui.mel[i] = mel_unrec(to->mel, i);
          for (i = 0; i < 4u; i++) mel_post(i);
          mel_pre_match(); }
#define FX_POST(cc, v, dv) do { if ((v) != (dv)) fx_cc((uint8_t)(cc), (uint8_t)(v)); } while (0)
    FX_POST(SC_CC_SPACE, ui.space, from->space);   /* (SPACE adds on top of the knobs posted after it: either order lands the same) */
    for (i = 0; i < FX_CTLS; i++) if (FX_CTL[i].cc != SC_CC_ECHO_VOL) FX_POST(FX_CTL[i].cc, ui.fxv[i], from->fxv[i]);   /* (ECHO K4: mx_echo's) */
    FX_POST(SC_CC_ECHO_MODE, sc_echo_mode_cc(ui.se_mode), sc_echo_mode_cc(from->se_mode));
    FX_POST(SC_CC_REVERB_TYPE, (ui.rv_type * 128u + 64u) / SC_RV_NTYPE, (from->rv_type * 128u + 64u) / SC_RV_NTYPE);
    FX_POST(SC_CC_ECHO_BPQ, ui.bp[0][0], from->bp[0][0]); FX_POST(SC_CC_ECHO_BPF, ui.bp[0][1], from->bp[0][1]);
    FX_POST(SC_CC_REVERB_BPQ, ui.bp[1][0], from->bp[1][0]); FX_POST(SC_CC_REVERB_BPF, ui.bp[1][1], from->bp[1][1]);
    FX_POST(SC_CC_ECHO_SEND, ui.se_send, from->se_send); FX_POST(SC_CC_REVERB_SEND, ui.rv_send, from->rv_send);
    FX_POST(SC_CC_EXT_LEVEL, ui.mx_ext, from->mx_ext); FX_POST(SC_CC_ECHO_VOL, ui.mx_echo, from->mx_echo);
    FX_POST(SC_CC_REVERB_LEVEL, ui.rv_lvl, from->rv_lvl); FX_POST(SC_CC_DSIREN_LEVEL, ui.siren_lvl, from->siren_lvl);
    FX_POST(SC_CC_INT_LEVEL, ui.mx_int, from->mx_int);
    FX_POST(SC_CC_SIREN_TUNE, sir_tune_cc(ui.sr_tune, ui.sr_fine), sir_tune_cc((from->sir ^ SIR_DEF) & 3u, rec_sr_fine(from)));
    FX_POST(SC_CC_SIREN_MODE, sir_mode_cc(ui.sr_mode), sir_mode_cc(rec_sr_mode(from)));
    FX_POST(SC_CC_SIREN_RATE, sir_rate_cc(ui.sr_rate, ui.sr_sync), sir_rate_cc((from->sir ^ SIR_DEF) >> 4 & 3u, (from->sir ^ SIR_DEF) >> 6 & 1u));
    FX_POST(SC_CC_HPF, ui.hpf[0], from->hpf[0]); FX_POST(SC_CC_SPRING_HPF, ui.hpf[1], from->hpf[1]);
    for (i = 0; i < SC_ISO_BANDS; i++) FX_POST(SC_CC_ISO_LVL + i, ui.eq[i], from->eq[i]);
    FX_POST(SC_CC_SWEEP_Q, ui.sw_q, from->sw_q); FX_POST(SC_CC_SWEEP_FREQ, ui.sw_f, from->sw_f);
    FX_POST(SC_CC_SWEEP_MODE, ui.sw_mode * 64u - (ui.sw_mode == 2u), from->sw_mode * 64u - (from->sw_mode == 2u));
    FX_POST(SC_CC_ISO_MODE, ui.mute_mode * 64u - (ui.mute_mode == 2u), from->mute_mode * 64u - (from->mute_mode == 2u));
    FX_POST(SC_CC_VCANCEL, ui.vc ? 127u : 0u, from->vc ? 127u : 0u);
    if (!to->mute_mode)                  /* the kills as kept (momentary, the panel's mode: a press each, held) */
        for (i = 0; i < SC_ISO_BANDS; i++)
            FX_POST(SC_CC_ISO_SUB + i, (to->live >> i & 1u) ? 127u : 0u, (from->live >> i & 1u) ? 127u : 0u);
    FX_POST(SC_CC_ECHO_HOLD, (to->live & 16u) ? 127u : 0u, (from->live & 16u) ? 127u : 0u);
    FX_POST(SC_CC_ECHO_BASS, 127u - ui.se_tilt, 127u - (from->tilt64 ^ 64u)); FX_POST(SC_CC_ECHO_TREBLE, ui.se_tilt, from->tilt64 ^ 64u);
    FX_POST(SC_CC_ECHO_INPUT, ui.se_in, from->se_in); FX_POST(SC_CC_ECHO_SPRING, ui.se_sp, from->se_sp);
    FX_POST(SC_CC_ECHO_DEPTH, ui.se_wow, from->se_wow);
    FX_POST(SC_CC_ECHO_WOW_AMT, ui.se_wowa, from->wowa64 ^ 64u); FX_POST(SC_CC_ECHO_FLUT_AMT, ui.se_flut, from->flut64 ^ 64u); FX_POST(SC_CC_ECHO_SYNC, sync_cc(ui.se_sync), sync_cc(from->se_sync));
#undef FX_POST
}
static void fx_load(void)                /* the saved record's knobs (the engine at its defaults: only those off them posted) */
{
    fx_rec_t d;
    fx_defaults_to(&d);
    fx_apply(&set.fx, &d);
}
/* CLASH's presets: side B's NPC brings its own preamp + FX (the one facing side A: its wins so far, each NPC in turn);
 * side A's round, and the clash's end, the player's saved record again. A switch posts only what differs from the
 * knobs as they are, after the held / momentary ones let go (kills, PUSH, HOLD, THROW, the siren). Main loop only */
enum { NPC_SPEAKER, NPC_SELECTOR, NPC_MC, NPC_PRESETS };
/* The NPCs' presets (read-only, in flash: never the player's record): every knob SAVE keeps, set in each studio's style.
 * fxv: ECHO RATE, INTENS, FEEDBACK, (VOLUME: mx_echo), MULTI-HEAD, SATURATION, SPRING DRIP, SPRING DECAY; REVERB DECAY,
 * TONE, INPUT TONE, K4; PHASER STAGES, RATE, DEPTH, FEEDBACK. eq: sub, bass, mids, tops (64 unity). The echo's loop
 * (INTENS x FEEDBACK) stays under unity; the levels trimmed where the EQ lifts the low end (headroom). Each resting
 * value leaves its NPC's tricks their throw (gesture.c's thresholds over it). EXT LEVEL (the music in) 88 for all three
 * (2026-12-28: the player's ear, the music under the dub). */
typedef struct { uint8_t fxv[FX_CTLS], se_mode, rv_type, se_send, rv_send, mx_ext, mx_int, mx_echo, rv_lvl, siren_lvl,
                 hpf[2], eq[4], sw_q, se_in, se_sp, se_wow, se_sync, space, tilt, wowa, flut; } npc_rec;
static const npc_rec NPC_REC[NPC_PRESETS] = {
    /* NPC_PRESET_TUBBY_BOX: King Tubby's engineers: the sub and bass up, the big HPF resting low; one tape head, a
     * quarter, almost no wobble, its throws loud and long (return 92, INTENS 74 with SPACE 24's lift: ~82 % of unity,
     * one head); the spring short but heard, its send high-passed out of the bass; no phaser. The EQ leans the mix on
     * the low end (SUB / BASS +3.4 dB, MIDS -5.1, TOPS 0) so its drop-outs and slams take a big share away (and the
     * mids' cut keeps the level, the meter, where it was) */
    {{60, 74, 60, 0, 56, 60, 72, 52, 50, 56, 60, 0, 0, 64, 0, 0}, 1, SC_RV_SPRING, 54, 52, 88, 116, 92, 76, 96,
     {12, 36}, {100, 100, 56, 64}, 64, 58, 56, 8, SC_ECHO_D4, 24, 56, 56, 52},
    /* NPC_PRESET_ARK_201: Lee Perry's Black Ark: the Space Echo on every head with its spring, driven and saturated,
     * dark and murky, wobbling on the dotted eighth; the long spring wash; the Bi-Phase always turning, slow. All three
     * heads sum in phase at the loop's comb peaks (x 3): INTENS 40, FEEDBACK 48, MULTI-HEAD 24, SPACE 8 rest it at ~86 %
     * of unity (sc_echo_loop_pct; 58 / 56 / 72 was ~180 %: it swelled at once). Its RUNAWAY trick lifts it past, briefly */
    {{52, 40, 48, 0, 24, 72, 84, 84, 72, 48, 52, 0, 64, 36, 60, 28}, 10, SC_RV_SPRING, 86, 78, 88, 116, 84, 80, 90,
     {20, 24}, {70, 92, 84, 78}, 64, 82, 80, 46, SC_ECHO_D8D, 8, 46, 84, 76},
    /* NPC_PRESET_PROF_SCI: Mad Professor's Ariwa / U-Sound: clean and hi-fi, bright mids and tops; the digital-era
     * multi-tap (heads 2 + 3, no spring) on the eighth, little tape; a bright plate; the flanger set deep and quick; the
     * siren up front; the filter bank's Q set for its sweeps. Its two heads sum at the comb peaks (x 2): INTENS 40,
     * FEEDBACK 48, MULTI-HEAD 40 with SPACE 32's lift rest it at ~82 % of unity (48 / 52 / 64 was ~116 %); the
     * flanger's feedback low (clean, no ringing) */
    {{70, 40, 48, 0, 40, 40, 48, 60, 70, 80, 76, 0, 96, 80, 68, 20}, 3, SC_RV_PLATE, 64, 44, 88, 124, 76, 70, 112,
     {26, 40}, {64, 84, 96, 92}, 80, 66, 40, 14, SC_ECHO_D8, 32, 78, 40, 40},
};
static void npc_preset(uint32_t n, fx_rec_t *f)
{
    const npc_rec *r = &NPC_REC[n % NPC_PRESETS];
    fx_defaults_to(f);
    memcpy(f->fxv, r->fxv, sizeof f->fxv);
    f->fxv[3] = FX_INIT[3];                  /* (ECHO K4: the MIXER's ECHO LEVEL, mx_echo's) */
    f->se_mode = r->se_mode; f->rv_type = r->rv_type; f->se_send = r->se_send; f->rv_send = r->rv_send;
    f->mx_ext = r->mx_ext; f->mx_int = r->mx_int; f->mx_echo = r->mx_echo; f->rv_lvl = r->rv_lvl; f->siren_lvl = r->siren_lvl;
    memcpy(f->hpf, r->hpf, sizeof f->hpf); memcpy(f->eq, r->eq, sizeof f->eq);
    f->sw_q = r->sw_q; f->se_in = r->se_in; f->se_sp = r->se_sp; f->se_wow = r->se_wow; f->se_sync = r->se_sync;
    f->space = r->space; f->tilt64 = r->tilt ^ 64u; f->wowa64 = r->wowa ^ 64u; f->flut64 = r->flut ^ 64u;
}
static void fx_let_go(void)              /* the held and momentary FX released (a preset switch) */
{
    uint32_t b;
    for (b = 0; b < SC_ISO_BANDS; b++) fx_cc((uint8_t)(SC_CC_ISO_SUB + b), 0);
    fx_cc(SC_CC_ECHO_PUSH, 0); fx_cc(SC_CC_REVERB_THROW, 0); fx_cc(SC_CC_DSIREN, 0);
    if (sc_eng.echo.held) fx_cc(SC_CC_ECHO_HOLD, 0);
    ui.se_push = 0;
    ui.siren = ui.sr_man = 0;                /* (a latched siren off; its release let the manual switches go) */
}
#define FX_SWITCH_EVENTS 64u              /* the most a switch posts: fx_let_go's 8 and fx_apply's 56 (kills, HOLD, the siren's 3) */
_Static_assert(FX_SWITCH_EVENTS <= SC_EVQ_LEN, "a preset switch fits the keys' queue");
static void fx_switch_to(const fx_rec_t *to)   /* the knobs as they are -> to */
{
    fx_rec_t cur;
    fx_snap_to(&cur);
    fx_let_go();
    cur.live &= 0x60u;                   /* (let go: no kill, no HOLD; the siren's MODE kept) */
    fx_apply(to, &cur);
    ui.redraw = 1;
}
/* ------------------------------------------------------------ the preset bank --- */
/* The Dub Preamp preset bank (OBJ_PRESETS): PB_SLOTS slots of every knob SAVE keeps (fx_rec_t) and a name. Slots
 * 0..PB_USER-1 the player's (stored); the last PB_NPCS the NPCs' (NPC_REC, in flash: read-only), each locked until its
 * NPC is beaten in a clash (a round lost: npc_ko), then loadable and copyable into a player's slot. The record: a
 * header (magic, version, its own and each preset's size as written, the player's slots written) and the presets; one
 * whose presets are shorter (an older version) keeps their fields and fills the rest from pb_defaults (pb_fill, the
 * one defaults helper), a longer one (a newer firmware's) keeps what this one knows. With no bank (the first boot on
 * it) the one saved preset (settings_t.fx) is slot 0, the bank in RAM until its first write (nothing written at boot).
 * The unlocks are kept twice (the header and settings_t.npc_unlock) and only ever added to: a reset, a computer's
 * write or a migration never locks one again. settings_t.fx stays the active slot's knobs (what boots, as before).
 * A recall is fx_switch_to's diffed CCs (as side B's handover); store writes from the main loop only: SAVE's hold
 * and the bank's STORE / NAME / COPY / ERASE at once (as SAVE always did), a LOAD's or an unlock's at a quiet moment
 * (pb_frame: no clash round, nothing sounding) or with the next save. Main loop only. */
#define PB_MAGIC 0x42504344u             /* "DCPB" */
#define PB_VERSION 1u                    /* one more when pb_preset grows (fields appended only: pb_fill fills them) */
#define PB_HDR 16u
typedef struct { char name[PB_NAME_N]; fx_rec_t fx; } pb_preset;
typedef struct {
    uint32_t magic;
    uint16_t version, rec_size;          /* the layout's version; each preset's bytes, as written */
    uint8_t hdr_len, nslots;             /* the header's bytes (PB_HDR); the player's slots written (PB_USER) */
    uint8_t active, unlock;              /* the active slot (0..PB_SLOTS-1); the NPCs unlocked, a bit each */
    uint32_t used;                       /* the player's slots holding a preset, a bit each */
    pb_preset p[PB_USER];
} pbank_t;
_Static_assert(offsetof(pbank_t, p) == PB_HDR && sizeof(pb_preset) == PB_NAME_N + sizeof(fx_rec_t), "the bank's header, a preset: no padding");
#define PB_BYTES (PB_HDR + PB_USER * (uint32_t)sizeof(pb_preset))   /* the record as written (not pbank_t's padding) */
_Static_assert(PB_BYTES <= sizeof(pbank_t) && sizeof(pbank_t) <= PLAT_STORE_MAX && PB_USER <= 32u && PB_NPCS == NPC_PRESETS, "the bank fits a store object; used's bits; the NPCs' slots");
enum { PB_BROWSE = 1, PB_NAME, PB_COPY, PB_CONFIRM };
enum { PB_OP_STORE = 1, PB_OP_ERASE };
enum { PB_OWE_BANK = 1, PB_OWE_SET = 2 };
static pbank_t pb;
static uint8_t pb_load_to;               /* a LOAD waiting for the keys queue's room (1 + its slot) */
static uint8_t pb_from_ver, pb_migrated, pb_reset;   /* the last load: its version (0 none), made from the settings, refused */
static uint32_t pb_filled, pb_ro_refused, pb_lock_refused, pb_loads;   /* ...its slots filled; refusals; LOADs done */
static const char *const PB_NPC_NAME[PB_NPCS] = {"TUBBY-BOT", "ARK-201", "PROF-SCI"};   /* (NPC_SPEAKER, _SELECTOR, _MC) */
static const char PB_CH[] = " ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-.!#/";   /* NAME's letters, in K2's order */
#define PB_NCH (sizeof PB_CH - 1u)

static int pb_npc(uint32_t s) { return s >= PB_USER; }
static int pb_open(uint32_t s) { return !pb_npc(s) || (pb_unlock >> (s - PB_USER) & 1u); }   /* loadable */
static int pb_used(uint32_t s) { return pb_npc(s) || (pb.used >> s & 1u); }
static uint32_t pb_ch(char c)            /* c's place in PB_CH (0, the space, for any other) */
{
    uint32_t i;
    for (i = 0; i < PB_NCH && PB_CH[i] != c; i++)
        ;
    return i < PB_NCH ? i : 0u;
}
static void pb_name_put(char *d, const char *t)   /* a name from t: its first PB_NAME_N letters (PB_CH's), the rest 0s */
{
    uint32_t i;
    for (i = 0; i < PB_NAME_N; i++, t += *t != 0)
        d[i] = *t ? PB_CH[pb_ch(*t >= 'a' && *t <= 'z' ? (char)(*t - 32) : *t)] : 0;
    for (i = PB_NAME_N; i-- > 0 && (d[i] == ' ' || !d[i]);)   /* (its spaces at the end left off) */
        d[i] = 0;
}
static uint32_t pb_cursor(void) { return ui.pb == PB_COPY ? ui.pb_to : ui.pb_cur; }
static uint32_t pb_active_slot(void) { return pb.active; }
static void pb_num(uint32_t s, char *t) { t[0] = (char)('0' + (s + 1u) / 10u); t[1] = (char)('0' + (s + 1u) % 10u); t[2] = 0; }
static void pb_name_of(uint32_t s, char *t)   /* slot s's name as shown (PB_NAME_N + 1): the NPC's, its own, or none */
{
    if (pb_npc(s)) { t[0] = 0; text_cat(t, PB_NPC_NAME[s - PB_USER]); return; }
    memcpy(t, pb.p[s].name, PB_NAME_N);
    t[PB_NAME_N] = 0;
    if (!t[0]) { t[0] = 0; text_cat(t, pb_used(s) ? "SLOT " : "EMPTY"); if (pb_used(s)) pb_num(s, t + 5); }
}
static void pb_defaults(pb_preset *p)    /* an empty slot: no name, the knobs' defaults */
{
    memset(p->name, 0, sizeof p->name);
    fx_defaults_to(&p->fx);
}
static void pb_fill(pb_preset *p, uint32_t have)   /* a preset's first `have` bytes kept, the rest pb_defaults' */
{
    pb_preset d;
    if (have >= sizeof *p) return;
    pb_defaults(&d);
    memcpy((uint8_t *)p + have, (const uint8_t *)&d + have, sizeof *p - have);
}
static void pb_get(uint32_t s, pb_preset *o)   /* slot s's preset (an NPC's from flash) */
{
    if (!pb_npc(s)) { *o = pb.p[s]; return; }
    pb_name_put(o->name, PB_NPC_NAME[s - PB_USER]);
    npc_preset(s - PB_USER, &o->fx);
}
static void pb_head(void)                /* the header as this firmware writes it */
{
    pb.magic = PB_MAGIC; pb.version = PB_VERSION; pb.rec_size = (uint16_t)sizeof(pb_preset);
    pb.hdr_len = PB_HDR; pb.nslots = PB_USER;
}
/* the presets the firmware ships with, slots 01 and 02 of a fresh bank (the player's like any other: STORE, NAME,
 * ERASE over them): WET and DRY, simple, good for testing. As a bank's version-1 presets (73 B: the name, then
 * fx_rec_t as it was; pb_fill fills any field added since), taken from the author's FM-1 (2026-12-26) */
#define PB_SHIP_N 2u
#define PB_SHIP_REC 73u
static const uint8_t PB_SHIP[PB_SHIP_N][PB_SHIP_REC] = {
    {0x57,0x45,0x54,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x50,0x18,0x40,0x00,0x40,0x40,0x7f,0x7f,0x20,0x7c,0x7f,0x00,0x40,
     0x00,0x00,0x06,0x04,0x00,0x14,0x00,0x40,0x7f,0x7f,0x7f,0x7f,0x4f,0x7f,0x37,0x40,0x48,0x40,0x40,0x2c,0x40,0x00,0x40,0x40,
     0x00,0x00,0x40,0x7f,0x0d,0x03,0x7f,0x00,0x78,0x00,0x04,0x01,0x03,0x71,0x10,0x09,0x11,0x11,0x11,0x00,0x00,0x00,0x00,0x11,
     0x00},
    {0x44,0x52,0x59,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x50,0x18,0x40,0x00,0x40,0x40,0x7f,0x7f,0x20,0x7c,0x7f,0x00,0x40,
     0x00,0x00,0x06,0x04,0x00,0x14,0x00,0x40,0x00,0x00,0x7f,0x7f,0x4f,0x7f,0x37,0x40,0x48,0x40,0x40,0x2c,0x40,0x00,0x40,0x40,
     0x00,0x00,0x40,0x7f,0x0d,0x03,0x7f,0x00,0x78,0x00,0x04,0x01,0x03,0x71,0x10,0x09,0x11,0x11,0x11,0x00,0x00,0x00,0x00,0x11,
     0x00}};
_Static_assert(PB_SHIP_REC <= sizeof(pb_preset) && PB_SHIP_N + 1u <= PB_USER, "the shipped presets: a bank's presets");
/* the bank made anew. A fresh install (no settings saved): WET and DRY in slots 01 and 02, WET the active one (on
 * the knobs: settings_t.fx, posted at boot by fx_load). An older firmware's state (its settings' one saved preset, no
 * bank yet): that preset slot 01 as PLAYER 1, the active one, as before (the player's own first) */
#ifdef PLAT_HOST
static uint8_t pb_ship_on;               /* the host's scripts: off (each boots as a fresh unit on the defaults), on by
                                          * "pbank fresh" (presets.txt) */
#else
static const uint8_t pb_ship_on = 1;
#endif
static void pb_fresh(void)
{
    uint32_t i;
    memset(&pb, 0, sizeof pb);
    pb_head();
    for (i = 0; i < PB_USER; i++) pb_defaults(&pb.p[i]);
    if (plat_store_size(OBJ_SETTINGS) > 0 || !pb_ship_on) {
        pb.p[0].fx = set.fx;
        pb_name_put(pb.p[0].name, "PLAYER 1");
        pb.used = 1u;
        return;
    }
    for (i = 0; i < PB_SHIP_N; i++) {
        memcpy(&pb.p[i], PB_SHIP[i], PB_SHIP_REC);
        pb_fill(&pb.p[i], PB_SHIP_REC);
        if (fx_rec_ok(&pb.p[i].fx)) pb.used |= 1u << i;
        else pb_defaults(&pb.p[i]);          /* (never: the test checks them) */
    }
    if (pb.used & 1u) set.fx = pb.p[0].fx;   /* WET on the knobs, slot 01 active */
}
static void pb_move(void *d, const void *f, uint32_t n)   /* n bytes, d and f overlapping either way (no libc memmove here) */
{
    uint8_t *o = (uint8_t *)d;
    const uint8_t *i = (const uint8_t *)f;
    if (o < i) while (n--) *o++ = *i++;
    else while (n--) o[n] = i[n];
}
static void pb_load(void)                /* the bank from the store; with none (or one it cannot read) made anew */
{
    const int sz = plat_store_size(OBJ_PRESETS);
    uint32_t i, rs, hl, ns, keep;
    int n = sz > 0 && (uint32_t)sz <= sizeof pb ? plat_store_load(OBJ_PRESETS, &pb, sizeof pb) : -1;
    pb_from_ver = 0; pb_migrated = 0; pb_reset = 0; pb_filled = 0;
    rs = pb.rec_size; hl = pb.hdr_len; ns = pb.nslots;
    if (n < (int)PB_HDR || pb.magic != PB_MAGIC || hl < PB_HDR || !rs || !ns || (uint32_t)n != hl + ns * rs
        || (hl > PB_HDR && rs < sizeof(pb_preset))) {   /* (a newer header with shorter presets: not a layout of ours) */
        pb_reset = sz > 0;                   /* none saved yet is the migration, not a warning (as the settings') */
        pb_migrated = !pb_reset;
        pb_fresh();
        pb_unlock |= set.npc_unlock;
        return;
    }
    pb_from_ver = (uint8_t)(pb.version ? pb.version : 1u);
    keep = rs < sizeof(pb_preset) ? rs : (uint32_t)sizeof(pb_preset);
    if (ns > PB_USER) ns = PB_USER;          /* (a newer bank's extra slots left) */
    if (rs < sizeof(pb_preset)) {            /* each moved up, the last first (none overwritten unread) */
        for (i = ns; i-- > 0;) {
            pb_move(&pb.p[i], (const uint8_t *)&pb + hl + i * rs, keep);
            pb_fill(&pb.p[i], keep);
        }
        pb_filled = ns;
    } else if (rs > sizeof(pb_preset) || hl > PB_HDR)   /* each moved down, the first first */
        for (i = 0; i < ns; i++)
            pb_move(&pb.p[i], (const uint8_t *)&pb + hl + i * rs, keep);
    pb.used &= ns >= 32u ? 0xFFFFFFFFu : (1u << ns) - 1u;
    for (i = 0; i < PB_USER; i++) {          /* the rest empty; a damaged preset emptied (never on the engine) */
        if (i >= ns || !fx_rec_ok(&pb.p[i].fx)) { pb_defaults(&pb.p[i]); pb.used &= ~(1u << i); }
        {                                    /* a name of other letters: those spaces */
            char t[PB_NAME_N + 1u];
            memcpy(t, pb.p[i].name, PB_NAME_N);
            t[PB_NAME_N] = 0;
            pb_name_put(pb.p[i].name, t);
        }
    }
    pb_unlock |= pb.unlock | set.npc_unlock;
    if (pb.active >= PB_SLOTS || !pb_open(pb.active)) pb.active = 0;
    pb_head();
}
static uint8_t backup_held;              /* a backup streams (app_backup_hold): writes owed, not made */
static int pb_commit(uint32_t what)      /* the bank and / or the settings written now, with whatever else is owed: 0 ok */
{
    int bad = 0;
    what |= pb_owe;
    if (backup_held) { pb_owe = (uint8_t)what; return 0; }   /* (written when the backup ends: the quiet-moment write) */
    pb.unlock = pb_unlock;
    set.npc_unlock = pb_unlock;
    if (what & PB_OWE_BANK) bad |= plat_store_save(OBJ_PRESETS, &pb, PB_BYTES) != 0;
    if (what & PB_OWE_SET) {
        if (plat_store_save(OBJ_SETTINGS, &set, sizeof set) == 0) set_dirty = 0;
        else bad = 1;
    }
    pb_owe = bad ? (uint8_t)what : 0u;       /* (a failed write still owed: tried again later) */
    return bad ? -1 : 0;
}
static void hi_score_save(void)          /* the high score written now (the clash over) */
{
    if (pb_commit(PB_OWE_SET)) app_say("SAVE", "FAILED");   /* (failed: still owed, tried again later) */
}
static const char PB_LOCKED[] = "LOCKED";   /* a locked slot's refusal: its line already says it (pb_say_slot) */
static void pb_say_slot(const char *a, uint32_t s)   /* "05 NAME" after a */
{
    char t[24], n[PB_NAME_N + 6u];
    pb_num(s, t);
    text_cat(t, " ");
    pb_name_of(s, n);
    text_cat(t, n);
    if (pb_npc(s) && !pb_open(s) && a != PB_LOCKED) text_cat(t, " LOCKED");   /* (not "LOCKED 30 X LOCKED") */
    app_say(a, t);
}
static void npc_lost(uint32_t n)         /* NPC n lost a round (CHILL or MILITANT): unlocked; the whole crew's last one: FOREST
                                          * SOUND's assembly owed (mega_turn: once the match is over, its card gone) */
{
    const uint32_t before = pb_unlock & 7u;
    pb_npc_beaten(n);
    if (before != 7u && (pb_unlock & 7u) == 7u) ui.mega_due = 1;
    if (map_host && before != (pb_unlock & 7u)) {   /* new: its popup owed (on the map, once the match is over) */
        const uint32_t k = npc_beaten_n();
        unl_npc = (uint8_t)(n % SC_CLASH_CREW);
        unl_owed |= (uint8_t)(UNL_PRESET
                              | (k == 2u ? UNL_2V1 : 0u) | (k >= SC_CLASH_CREW ? UNL_3V1 | UNL_MILITANT | UNL_FOREST : 0u));
        if (n + 2u <= SC_CLASH_CREW) unl_owed |= UNL_CAMP;   /* (camp n + 2: open now, NPC n beaten) */
    }
}
static void pb_npc_beaten(uint32_t n)    /* NPC n lost a round: its preset unlocked (in RAM now: the map, ARP); its backdrop
                                          * CLASH's between clashes from now on (set.clash_bg). Both owed, written at a quiet
                                          * moment (pb_frame: the smoke-out's swap, or the music stopped): a flash write
                                          * mid-song stalls the chip (the audio crackled, the lights flickered) */
{
    const uint8_t b = (uint8_t)(1u << (n % PB_NPCS));
    const int bg = set.clash_bg != n % SC_CLASH_CREW;
    set.clash_bg = (uint8_t)(n % SC_CLASH_CREW);
    if (pb_unlock & b) {
        if (bg) pb_owe |= PB_OWE_SET;
        return;
    }
    pb_unlock |= b;
    pb_owe |= PB_OWE_BANK | PB_OWE_SET;
    pb_say_slot("PRESET UNLOCKED", PB_USER + n % PB_NPCS);
}
static void pb_camp_played(uint32_t n)   /* a whole match at camp n: its sound system on the map from now on (owed, as
                                          * pb_npc_beaten's: written at a quiet moment) */
{
    const uint8_t b = (uint8_t)(1u << (MAP_PLAYED + (n - 1u) % SC_CLASH_CREW));
    if (n == MAP_HOME || n >= MAP_NODES || (pb_unlock & b)) return;
    pb_unlock |= b;
    pb_owe |= PB_OWE_BANK | PB_OWE_SET;
}
static int pb_relock(void)               /* every NPC unbeaten again, both copies written now (the test hooks: APP_RELOCK,
                                          * "pbank relock"): the map's 2 V 1 / 3 V 1 locks, ARP's select, the NPC presets */
{
    pb_unlock = 0, pb.unlock = 0, set.npc_unlock = 0;
    if (pb.active >= PB_USER) pb.active = 0;  /* (an NPC's slot active: locked again, the player's first) */
    return pb_commit(PB_OWE_BANK | PB_OWE_SET);
}
static void pb_recall(uint32_t s)        /* slot s's knobs on the engine (diffed), the active slot from now on */
{
    pb_preset p;
    if (sc_evq_room(&sc_keys_q) < FX_SWITCH_EVENTS) { pb_load_to = (uint8_t)(s + 1u); return; }   /* (whole, or later) */
    pb_load_to = 0;
    pb_get(s, &p);
    fx_switch_to(&p.fx);
    glob_apply(&p.fx);                       /* (a record without them leaves OCTAVE, WAVE, GLO, BPM SYNC as they are) */
    pb.active = (uint8_t)s;
    set.fx = p.fx;                           /* (SAVE unlit: the knobs are the slot's) */
    if (!G_HAVE(&set.fx)) glob_snap_to(&set.fx);
    if (pb_commit(PB_OWE_BANK | PB_OWE_SET)) app_say("SAVE", "FAILED");   /* now: the music rarely stops (a brief dropout) */
    pb_loads++;
    pb_say_slot("LOADED", s);
}
static int pb_store(uint32_t s)          /* the knobs into the player's slot s, the active one from now on: written now */
{
    pb_preset *p = &pb.p[s];
    fx_snap_to(&p->fx);
    pb.used |= 1u << s;
    pb.active = (uint8_t)s;
    set.fx = p->fx;
    if (pb_commit(PB_OWE_BANK | PB_OWE_SET)) { app_say("SAVE", "FAILED"); return -1; }
    pb_say_slot("SAVED", s);
    return 0;
}
static void pb_copy(uint32_t from, uint32_t to)   /* a slot (a player's, an unlocked NPC's) into a player's slot */
{
    pb_get(from, &pb.p[to]);
    pb.used |= 1u << to;
    if (pb_commit(PB_OWE_BANK)) { app_say("COPY", "FAILED"); return; }
    pb_say_slot("COPIED", to);
}
static void pb_erase(uint32_t s)
{
    pb_defaults(&pb.p[s]);
    pb.used &= ~(1u << s);
    if (pb_commit(PB_OWE_BANK)) { app_say("ERASE", "FAILED"); return; }
    pb_say_slot("ERASED", s);
}
static void pb_close(void)
{
    ui.pb = 0;
    ui.redraw = 1;
}
static void pb_cursor_say(void) { pb_say_slot(ui.pb_cur == pb.active ? "SLOT ACTIVE" : "SLOT", ui.pb_cur); }
static int pb_ro(uint32_t s)             /* an NPC's slot: never written (said); 1 refused */
{
    if (!pb_npc(s)) return 0;
    pb_ro_refused++;
    app_say("READ ONLY", PB_NPC_NAME[s - PB_USER]);
    return 1;
}
static void save_hold(int locked)        /* SAVE held a second: the knobs into the active slot, at once */
{
    if (locked) { save_refused++; app_say("SAVE LOCKED", "NPC'S SET"); return; }   /* (side B: the NPC's knobs) */
    if (pb_ro(pb.active)) return;
    (void)pb_store(pb.active);
    if (ui.pb) ui.pb_cur = pb.active;
    ui.redraw = 1;
}
static void save_tap(int locked)         /* SAVE tapped: the bank opened (NAME: its name kept), or shut */
{
    if (locked) { save_refused++; app_say("SAVE LOCKED", "NPC'S SET"); return; }
    if (ui.pb == PB_NAME) { (void)pb_button(B_EDIT); return; }
    if (ui.pb) { pb_close(); app_say("PRESETS", "CLOSED"); return; }
    ui.pb = PB_BROWSE;
    ui.pb_cur = pb.active;
    ui.redraw = 1;
    pb_cursor_say();
}
static int pb_button(uint32_t k)         /* the bank up, a button: 1 its own (done); 0 the bank shut, the button its own */
{
    const uint32_t s = ui.pb_cur;
    ui.redraw = 1;
    if (ui.pb == PB_CONFIRM) {               /* PLAY: yes; any other button: no */
        ui.pb = PB_BROWSE;
        if (k != B_PLAY) { app_say("CANCELLED", ""); return 1; }
        if (ui.pb_op == PB_OP_STORE) (void)pb_store(s); else pb_erase(s);
        return 1;
    }
    if (ui.pb == PB_COPY) {                  /* PLAY: copied to the slot picked; HOME or another: back */
        ui.pb = PB_BROWSE;
        if (k == B_PLAY) pb_copy(s, ui.pb_to); else app_say("COPY", "CANCELLED");
        return 1;
    }
    if (ui.pb == PB_NAME) {                  /* EDIT / PLAY: kept; OCT-: cleared from the cursor on; HOME: back */
        if (k == B_EDIT || k == B_PLAY) {
            char t[PB_NAME_N + 1u];
            memcpy(t, ui.pb_name, PB_NAME_N); t[PB_NAME_N] = 0;
            pb_name_put(pb.p[s].name, t);
            ui.pb = PB_BROWSE;
            if (pb_commit(PB_OWE_BANK)) app_say("NAME", "FAILED"); else pb_say_slot("NAMED", s);
        } else if (k == B_OCTDN) {
            memset(ui.pb_name + ui.pb_pos, ' ', PB_NAME_N - ui.pb_pos);
            app_say("NAME", "CLEARED");
        } else if (k == B_HOME) {
            ui.pb = PB_BROWSE;
            app_say("NAME", "CANCELLED");
        } else
            return 1;                        /* (the rest wait: the name is being made) */
        return 1;
    }
    if (k == B_PLAY) {                       /* LOAD */
        if (!pb_open(s)) { pb_lock_refused++; pb_say_slot(PB_LOCKED, s); }
        else if (!pb_used(s)) app_say("EMPTY", "NOTHING TO LOAD");
        else pb_recall(s);
    } else if (k == B_REC) {                 /* STORE: the knobs here (a used slot not the active one: asked first) */
        if (pb_ro(s)) return 1;
        if (pb_used(s) && s != pb.active) { ui.pb = PB_CONFIRM; ui.pb_op = PB_OP_STORE; pb_say_slot("OVERWRITE? PLAY", s); }
        else (void)pb_store(s);
    } else if (k == B_ARP) {                 /* COPY: to a player's slot (PRESET picks it) */
        if (!pb_open(s)) { pb_lock_refused++; pb_say_slot(PB_LOCKED, s); return 1; }
        if (!pb_used(s)) { app_say("EMPTY", "NOTHING TO COPY"); return 1; }
        ui.pb = PB_COPY;
        ui.pb_to = (uint8_t)(pb_npc(s) ? 0u : s);
        while (ui.pb_to < PB_USER - 1u && (pb.used >> ui.pb_to & 1u)) ui.pb_to++;   /* (the first empty from there) */
        pb_say_slot("COPY TO", ui.pb_to);
    } else if (k == B_EDIT) {                /* NAME */
        if (pb_ro(s)) return 1;
        ui.pb = PB_NAME;
        ui.pb_pos = 0;
        memset(ui.pb_name, ' ', PB_NAME_N);
        for (uint32_t i = 0; i < PB_NAME_N && pb.p[s].name[i]; i++) ui.pb_name[i] = pb.p[s].name[i];
        app_say("NAME", "K1 MOVES K2 LETTER");
    } else if (k == B_OCTDN) {               /* ERASE (asked first) */
        if (pb_ro(s)) return 1;
        if (!pb_used(s)) { app_say("EMPTY", ""); return 1; }
        ui.pb = PB_CONFIRM; ui.pb_op = PB_OP_ERASE;
        pb_say_slot("ERASE? PLAY", s);
    } else if (k == B_HOME) {
        pb_close();
        app_say("PRESETS", "CLOSED");
    } else if (k == B_OCTUP) {
        ;                                    /* (spare) */
    } else {
        pb_close();
        return 0;
    }
    return 1;
}
static int pb_turn(uint32_t k, int32_t e)   /* the bank up, an encoder: 1 its own */
{
    const int nav = k == EN_SELECT || k == EN_PRESET || k == EN_ALGO;
    if (ui.pb == PB_NAME && (k == EN_K1 || k == EN_ALGO)) {   /* the letter the cursor is on */
        char t[4] = {0};
        ui.pb_pos = (uint8_t)sc_art_clamp((int32_t)ui.pb_pos + e, 0, PB_NAME_N - 1);
        int_text(ui.pb_pos + 1, t);
        app_say("LETTER", t);
        return 1;
    }
    if (ui.pb == PB_NAME && (k == EN_K2 || k == EN_PRESET)) {   /* ...its letter (PB_CH's, round) */
        char t[2];
        const int32_t c = ((int32_t)pb_ch(ui.pb_name[ui.pb_pos]) + e % (int32_t)PB_NCH + (int32_t)PB_NCH) % (int32_t)PB_NCH;
        ui.pb_name[ui.pb_pos] = PB_CH[c];
        t[0] = PB_CH[c] == ' ' ? '_' : PB_CH[c]; t[1] = 0;
        app_say("LETTER", t);
        return 1;
    }
    if (ui.pb == PB_NAME) return k != EN_K3 && k != EN_K4 ? 1 : 0;
    if (!nav) return 0;                      /* (K1..K4: the knobs' bank, as before) */
    if (ui.pb == PB_COPY) {
        ui.pb_to = (uint8_t)sc_art_clamp((int32_t)ui.pb_to + e, 0, PB_USER - 1);
        pb_say_slot("COPY TO", ui.pb_to);
    } else if (ui.pb == PB_BROWSE) {
        ui.pb_cur = (uint8_t)sc_art_clamp((int32_t)ui.pb_cur + e, 0, PB_SLOTS - 1);
        pb_cursor_say();
    }
    return 1;
}
static void pb_frame(void)               /* each frame: a LOAD waiting for room; the store's due at a quiet moment */
{
    static uint32_t next;
    const sc_clash *cl = &sc_eng.clash;
    const uint32_t now = plat_ms();
    if (pb_load_to) {
        if (sc_ok && (ui.npc_fx || npc_on()) && !ui.arp) pb_load_to = 0;   /* (side B began: the NPC's knobs) */
        else pb_recall(pb_load_to - 1u);
    }
    if (glob_owe && !pb_load_to && sc_evq_room(&sc_keys_q) >= GLOB_EVENTS) {   /* a LOAD's globals on the engine */
        glob_owe = 0;
        route_post(); bpm_sync_post(set.sync3 ^ 3u);
        ui.redraw = 1;
    }
    if (pb_owe && (int32_t)(now - next) >= 0 && (cl->state == SC_CLASH_IDLE || cl->state == SC_CLASH_DONE)
        && !music_on() && !smk.on && !app_file_busy()) {   /* (the music stopped: no stall heard; else the smoke's swap) */
        next = now + 5000u;                  /* (a failed write: tried again in 5 s) */
        (void)pb_commit(0);
    }
}
static void pb_draw(void)                /* the bank: 8 slots round the cursor, the active one marked; its buttons */
{
    char t[32], n[PB_NAME_N + 6u];
    uint32_t i, top = ui.pb_cur > 3u ? ui.pb_cur - 3u : 0u;
    if (top > PB_SLOTS - 8u) top = PB_SLOTS - 8u;
    cv_begin(240, 144, C_BLACK);             /* (its mode, the slot and the active one: the header's) */
    for (i = 0; i < 8u; i++) {
        const uint32_t s = top + i, y = 6u + i * 15u;
        const int cur = s == (ui.pb == PB_COPY ? ui.pb_to : ui.pb_cur), lock = !pb_open(s);
        const uint16_t fg = cur ? C_BLACK : lock || !pb_used(s) ? C_DIM : C_WHITE;
        if (cur) cv_rect(4, (int32_t)y, 232, 15, C_HI);
        pb_num(s, t);
        cv_text(8, (int32_t)y, &FONT_XS, t, fg);
        if (ui.pb == PB_NAME && s == ui.pb_cur) {   /* the name being made, its letter underlined */
            memcpy(n, ui.pb_name, PB_NAME_N); n[PB_NAME_N] = 0;
            cv_text(30, (int32_t)y, &FONT_XS, n, fg);
            { char c[2] = {n[ui.pb_pos], 0}; n[ui.pb_pos] = 0;
              cv_rect(30 + text_w(&FONT_XS, n), (int32_t)y + 13, c[0] == ' ' ? 4 : text_w(&FONT_XS, c), 2, C_BLACK); }
        } else {
            pb_name_of(s, n);
            cv_text(30, (int32_t)y, &FONT_XS, n, fg);
        }
        cv_text(232 - text_w(&FONT_XS, lock ? "LOCKED" : pb_npc(s) ? "NPC" : s == pb.active ? "ACTIVE" : ""), (int32_t)y, &FONT_XS,
                lock ? "LOCKED" : pb_npc(s) ? "NPC" : s == pb.active ? "ACTIVE" : "", fg);
    }
    cv_blit(0, HDR_SCENE_H);
    cv_begin(240, 240 - HDR_SCENE_H - 144, C_BLACK);
    if (ui.pb == PB_NAME) {
        cv_text(8, 4, &FONT_XS, "K1 MOVE  K2 LETTER  OCT- CLEAR", C_GRAY);
        cv_text(8, 22, &FONT_XS, "EDIT / SAVE KEEP  HOME CANCEL", C_GRAY);
    } else if (ui.pb == PB_COPY) {
        cv_text(8, 4, &FONT_XS, "PRESET PICKS THE SLOT", C_GRAY);
        cv_text(8, 22, &FONT_XS, "PLAY COPY  ANY OTHER CANCEL", C_GRAY);
    } else if (ui.pb == PB_CONFIRM) {
        cv_text(8, 4, &FONT_XS, ui.pb_op == PB_OP_STORE ? "OVERWRITE THIS SLOT?" : "ERASE THIS SLOT?", C_HI);
        cv_text(8, 22, &FONT_XS, "PLAY YES  ANY OTHER NO", C_GRAY);
    } else {
        cv_text(8, 4, &FONT_XS, "PLAY LOAD  REC STORE  ARP COPY", C_GRAY);
        cv_text(8, 22, &FONT_XS, "EDIT NAME  OCT- ERASE  SAVE EXIT", C_GRAY);
        cv_text(8, 40, &FONT_XS, "HOLD SAVE: SAVE TO ACTIVE", C_DIM);
    }
    cv_blit(0, HDR_SCENE_H + 144u);
}

/* The tutorial (BOOT TIPS, GLO GLOBAL's K1, default ON): once a boot, on HOME after Player1's one STANDING loop
 * (held on its first frame; or sat, the music already on), no round on: a footer slides up over the scene's bottom
 * rows (the clash page's HUD band, the scene dimmed under it as there). It reads the context, never the player: its
 * stage only goes forward, CONNECT (pair a phone as a speaker) until the BT link is up, MUSIC (a playlist, then play)
 * until the stream is heard: the compact footer, a line typed on, OCT+ the stage's next page (round), OCT- closes it
 * (slid down). Then DUB: the footer grown up to the header's foot at once (TIPS_PB: a scene or a mode a page, in the
 * header's value font, FONT_B; drawn in two bands, only as the gate flips or the page turns, the scene under it still
 * and HOME's popups held off it); OCT+ next, OCT- back, past either end closed. The tricks are the smoke-outs' to
 * teach (smk_tip), not repeated here. The rest of the panel plays on under it.
 * Leaving HOME (SEQ, a round, the preset bank) closes it at once. Main loop only; flash for the lines. */
#define TIPS_TYPE_MS 30u
#define TIPS_SLIDE_MS 250u
enum { TIPS_CONNECT, TIPS_MUSIC, TIPS_DUB, TIPS_STAGES };
typedef struct { const char *title, *txt; } tips_page;
static const tips_page TIPS_P0[] = {
#ifdef APP_BT_RECEIVER
    {"1  CONNECT YOUR PHONE", "PHONE: TURN BLUETOOTH ON"}, {"1  CONNECT YOUR PHONE", "PAIR IT WITH DUB CLASH"},
    {"1  CONNECT YOUR PHONE", "WAITING FOR YOUR PHONE..."},
#else
    {"1  CONNECT AUDIO", "USB AUDIO IN FROM A COMPUTER"}, {"1  CONNECT AUDIO", "WAITING FOR AUDIO..."},
#endif
};
static const tips_page TIPS_P1[] = {
    {"2  CUE UP THE MUSIC", "CONNECTED! OPEN A MUSIC APP"}, {"2  CUE UP THE MUSIC", "MAKE A PLAYLIST TO DUB OUT"},
    {"2  CUE UP THE MUSIC", "READY? HIT PLAY ON IT"},
};
static const tips_page TIPS_P2[] = {   /* the smoke-outs' tips (smk_tip_paint): every single, then the combos, the banks
                                          * jumbled; the last (SEQ's) left out there */
    {"ENV  DROP-OUT", "K1 KILLS THE SUB, THEN BACK IN"},     {"LFO  SIREN STAB", "TAP LFO ON THE BEAT"},
    {"EDIT SENDS  ECHO THROW", "K1 UP FAST, THEN DOWN"},     {"SEL  PULL-UP", "HOLD SEL: REWIND THE TUNE"},
    {"FX PHASER  PHASER SWEEP", "TURN K3 DEPTH UP"},         {"ENV  SLAM BACK", "K2 KILL, THEN BACK ON THE 1"},
    {"COMBO  TUBBY SPECIAL", "DROP-OUT, THROW, BACK IN"},     {"FX ECHO  TAPE GLIDE", "K1 RATE: SWING IT FAST"},
    {"EDIT SENDS  SPRING SPLASH", "K2 UP FAST, THEN DOWN"},  {"COMBO  SOUND SYS WHEEL", "SIREN STAB, THEN PULL-UP"},
    {"ENV  HPF SWEEP", "PRESET UP FAST: ECHO HPF"},          {"FX ECHO  FREEZE DROP", "OCT+ HOLD, THEN OCT+ AGAIN"},
    {"COMBO  BLACK ARK SPIRAL", "ECHO THROW, THEN PHASER"},  {"COMBO  DEAD-AIR AMBUSH", "KILL, FREEZE DROP, BACK IN"},
    {"FX ECHO  FEEDBACK SWELL", "K2 INTENSITY UP, QUICK"},      {"COMBO  TUBBY QA", "TUBBY SPECIAL, THEN SPLASH"},
    {"COMBO  METRIC FLIP", "GLIDE, FREEZE DROP, GLIDE"},     {"COMBO  ONE-DROP HAMMER", "KILL, THROW, SPLASH, SIREN"},
    {"COMBO  BERLIN DUB CLOUD", "BLACK ARK, THEN SLAM BACK"}, {"COMBO  HALF-TIME", "GLIDE, KILL, SLAM, GLIDE"},
    {"COMBO  BLACK ARK SWELL", "SPLASH, KILL, SLAM, THROW"}, {"COMBO  VERSION ARCH", "TUBBY, SLOW: 12 S OR MORE"},
    {"SEQ  THE DUB ARENA", "READY? CLASH THE CREW"},
};
#define TIPS_LINES 7
typedef struct { const char *title, *ln[TIPS_LINES]; } tips_bpage;
static const tips_bpage TIPS_PB[] = {   /* DUB: the story first (TIPS_STORY_N pages: FOREST SOUND, the old crew,
                                          * DUB-1, the quest), then HOW TO PLAY if the player asks (OCT+ on the story's
                                          * last; HOME there: playing). A point a string, '|' its line breaks, '^' a
                                          * centred name (lime: FOREST SOUND's), '*' round a name in a line (the
                                          * header's PULL-UP's red shadow); 7 lines a page at most; no trick recipes (the smoke-outs') */
    {"WELCOME TO DUB CLASH", {"LONG AGO, ONE GREAT|SOUND SYSTEM PLAYED|IN THE REDWOODS:", "^FOREST SOUND", "A STORM CUT THE POWER,|AND THE CREW SPLIT INTO|THREE SOUND SYSTEMS."}},
    {"THE OLD CREW", {"EACH RUNS ITS OWN CAMP:", "*TUBBY-BOT*: HEAVY|DUBPLATES, BOOMING BASS.", "*ARK-201*: DEEP ECHO AND|SPARKLING TREBLE.", "*PROF-SCI*: BASS THAT|ROLLS LIKE THUNDER."}},
    {"MEET DUB-1", {"YOU ARE *DUB-1*, LAST ROBOT|BUILT FOR FOREST SOUND.", "YOU HAVE A SPEAKER STACK|ON YOUR BACK, A MELODICA,|AND AN FM-1 DUB PREAMP|MIXER."}},
    {"YOUR QUEST", {"OUT-DUB THE OLD CREW IN|SOUNDCLASHES: THE CROWD|CHEERS FOR THE BEST DUB.", "WIN THEM ALL BACK, AND|FOREST SOUND RISES AGAIN!", "OCT+: LEARN HOW TO PLAY.", "HOME: START DUBBING NOW."}},
    {"HOW TO DUB", {"DUB IS REGGAE REMIXED|LIVE, AS IT PLAYS.", "DROP A PART OUT, THEN|BRING IT BACK IN.", "SEND SOUNDS INTO THE|ECHO, LEAVE SPACE, AND|CHANGE THINGS ON THE 1."}},
    {"TRICKS AND CHAINS", {"FX, SEL, ENV AND LFO|GIVE THE KNOBS NEW JOBS.", "NAMED DUB MOVES ARE|TRICKS: THEY SCORE.", "DO THEM QUICKLY IN A ROW|TO RAISE YOUR MULTIPLIER.", "THE SMOKE TEACHES TRICKS."}},
    {"THE MELODICA", {"PLAY THE LIT KEYS: A|GRIND THAT GROWS YOUR|MULTIPLIER.", "YOUR NEXT TRICK CASHES|IT IN AS POINTS.", "WRONG NOTES CUT IT|IN HALF."}},
    {"THE MAP AND MATCHES", {"SEQ OPENS THE MAP. OCT+|AND OCT- WALK THE TRAIL.", "PLAY AT A CAMP: A MATCH|CARD DROPS. SEL PICKS A|LINE, OCT CHANGES IT,|PLAY STARTS.", "HOLD HOME TO QUIT."}},
    {"A MATCH", {"SIDE A: YOU DUB.", "SIDE B: THEY DUB. EACH TIME|THEY PLAY MELODICA, YOURS|LOCKS FOR 3 SECONDS. PLAY|YOURS IN THEIR GAPS TO|TAKE POINTS.", "MOST POINTS WINS."}},
    {"WINNING", {"EACH WIN OPENS THE NEXT|CAMP, AND THAT CREW CAN|DUB WITH YOU ON ARP.", "WIN ALL 3 FOR MILITANT:|TOUGHER, AND NOTES WITH|NO TRICK IN 3 SECONDS|LOSE YOUR CHAIN."}},
    {"SAVE AND SETTINGS", {"HOLD SAVE TO KEEP YOUR|SETTINGS. TAP: PRESETS.", "TIPS OFF: GLO 4 TIMES,|FIRST KNOB, HOLD SAVE.", "HAVE FUN DUBBING!"}},
};
#define TIPS_STORY_N 4u
#define TIPS_LIME RGB(150, 255, 40)            /* FOREST SOUND's name on the story's first page (ENERGY FX's lime) */
#define TIPS_PB_N (sizeof TIPS_PB / sizeof TIPS_PB[0])
static const struct { const tips_page *p; uint8_t n; } TIPS_ST[TIPS_STAGES] = {
    {TIPS_P0, sizeof TIPS_P0 / sizeof TIPS_P0[0]}, {TIPS_P1, sizeof TIPS_P1 / sizeof TIPS_P1[0]},
    {0, (uint8_t)TIPS_PB_N},
};
_Static_assert(TIPS_PB_N <= 99u, "the footer's count is two digits");
static const tips_page *tips_cur(void) { return &TIPS_ST[ui.tips_stage].p[ui.tips_pg]; }   /* (compact stages only) */
static int tips_big(void) { return ui.tips_stage == TIPS_DUB; }   /* the gate passed: grown to the header (HOME only) */
static uint32_t tips_hmax(void) { return tips_big() ? 240u - hdr_h() : (uint32_t)TIPS_H; }
static void hint_off(void) { if (!set.tips_off) app_say("BOOT TIPS", "OFF IN GLOBAL"); }
static void tips_show(uint32_t pg, uint32_t now)   /* the stage's page pg up: typed on from now; to a screen reader, whole */
{
    ui.tips_pg = (uint8_t)pg;
    ui.tips_at = now;
    ui.tips_chars = 0;
    ui.tips_dirty = 1;
    if (ann_on()) ann_say(tips_big() ? TIPS_PB[ui.tips_pg % TIPS_PB_N].title : tips_cur()->txt, 0, 0);
}
static uint32_t tips_sense(void)         /* the stage the context is at: the music heard, else a link, else none */
{
    if (sc_ok && sc_engine_stream_audible(&sc_eng)) return TIPS_DUB;
#ifdef APP_BT_RECEIVER
    if (plat_bt_receiver_connected()) return TIPS_MUSIC;
#endif
    return sc_eng.usb_live ? TIPS_MUSIC : TIPS_CONNECT;
}
static uint32_t tips_slid(uint32_t now)   /* the slide's rows by now: up while open, down after a close */
{
    const uint32_t d = now - ui.tips_slide_at, k = d >= TIPS_SLIDE_MS ? (uint32_t)TIPS_H : d * (uint32_t)TIPS_H / TIPS_SLIDE_MS;
    if (tips_big()) return ui.tips ? tips_hmax() : 0u;   /* (grown, closed: at once, the rows painted once) */
    return ui.tips ? k : (uint32_t)TIPS_H - k;
}
static void tips_slide(uint32_t now)     /* a slide from where the footer is now (half way: as far back) */
{
    const uint32_t k = ui.tips ? ui.tips_vis : (uint32_t)TIPS_H - ui.tips_vis;
    ui.tips_slide_at = now - k * TIPS_SLIDE_MS / (uint32_t)TIPS_H;
}
static void tips_close(void)             /* slid down (HOME on the screen), else gone at once */
{
    if (!ui.tips) return;
    ui.tips = 0;
    if (ui.home_up && home_on() && !ui.pb) tips_slide(plat_ms());
    else ui.tips_vis = 0;
}
static int tips_oct_fx(void) { return !ui.glo && (ui.fx == FX_ECHO || ui.fx == FX_REVERB); }   /* OCT's the FX's here */
static int tips_button(uint32_t k)       /* the tutorial up, a button: 1 its own (OCT- / OCT+); 0 the button's own */
{
    if (k == B_HOME && tips_big()) { tips_close(); hint_off(); return 1; }   /* HOME: closed (its own press taken) */
    if (tips_oct_fx()) return 0;         /* (FX ECHO's PUSH / HOLD, REVERB's THROW: the lessons need them) */
    if (tips_big()) {                        /* OCT+ next, OCT- back; past either end: closed */
        if (k == B_OCTUP && ui.tips_pg + 1u < TIPS_PB_N) { tips_show(ui.tips_pg + 1u, plat_ms()); return 1; }
        if (k == B_OCTDN && ui.tips_pg) { tips_show(ui.tips_pg - 1u, plat_ms()); return 1; }
        if (k == B_OCTUP || k == B_OCTDN) { tips_close(); hint_off(); return 1; }
        return 0;
    }
    if (k == B_OCTDN) { tips_close(); hint_off(); return 1; }
    if (k == B_OCTUP) { tips_show((ui.tips_pg + 1u) % TIPS_ST[ui.tips_stage].n, plat_ms()); return 1; }
    return 0;
}
static int tips_round(void) { return sc_eng.clash.state != SC_CLASH_IDLE && sc_eng.clash.state != SC_CLASH_DONE; }
#define TIPS_LN_X 20                     /* the grown pages' points: indented past their bullets, */
#define TIPS_LN_Y 34                     /* from here, */
#define TIPS_LN_DY 18                    /* a line's pitch, */
#define TIPS_PT_DY 4                     /* and a gap after a point (each point its own) */
#define TIPS_BAND 100                    /* the grown panel in bands this tall (the canvas: 144 rows at most) */
static uint32_t tips_big_paints;         /* (the host checks: the grown panel's paints, each its two bands) */
static void tips_paint_big(void)         /* the grown panel: the scene still and dimmed, the page's title, count, lines, keys */
{
    const tips_bpage *b = &TIPS_PB[ui.tips_pg % TIPS_PB_N];
    const int32_t y0 = 240 - (int32_t)ui.tips_vis, h = ui.tips_vis;
    const int fx = tips_oct_fx();
    char n[8], m[4];
    {                                        /* the count in its part: the story's, or HOW TO PLAY's */
        const uint32_t st = ui.tips_pg < TIPS_STORY_N, at = st ? ui.tips_pg : ui.tips_pg - TIPS_STORY_N;
        int_text((int32_t)at + 1, n); text_cat(n, "/");
        int_text((int32_t)(st ? TIPS_STORY_N : TIPS_PB_N - TIPS_STORY_N), m); text_cat(n, m);
    }
    ui.tips_dirty = 0;
    ui.tips_octfx = (uint8_t)fx;
    tips_big_paints++;
    for (int32_t by = 0; by < h; by += TIPS_BAND) {
        const int32_t bh = h - by < TIPS_BAND ? h - by : TIPS_BAND;
        cv_begin(240, (uint32_t)bh, C_BLACK);
        home_bar_draw((sc_art_rect){0, y0 + by, 240, y0 + by + bh});
        pox = 0, poy = -by;
        pop_text_at(TX_LEFT, 8, 6, &FONT_B, b->title, RASTA_GOLD, RASTA_RED);
        pop_text_at(TX_RIGHT, 232, 10, &FONT_XS, n, C_GRAY, C_BLACK);
        {
            int32_t y = TIPS_LN_Y;
            for (uint32_t i = 0; i < TIPS_LINES && b->ln[i]; i++, y += TIPS_PT_DY) {   /* a point: a gold bullet on its
                                              * first line, its next lines under its text (no bullet), a gap after */
                const char *l = b->ln[i];
                if (*l == '^') {                 /* a name: centred, no bullet, lime (FOREST SOUND's green), shadowed */
                    pop_text_at(TX_CENTRE, 120, y, &FONT_B, l + 1, TIPS_LIME, RGB(30, 110, 0));
                    y += TIPS_LN_DY;
                    continue;
                }
                pop_rect(9, y + 5, 5, 5, C_BLACK), pop_rect(10, y + 6, 3, 3, RASTA_GOLD);
                for (;;) {
                    char t[32];
                    uint32_t n = 0;
                    while (l[n] && l[n] != '|' && n < sizeof t - 1u) t[n] = l[n], n++;
                    t[n] = 0;
                    {                    /* (its parts: a '*' name in the header's PULL-UP's red shadow) */
                        int32_t x = TIPS_LN_X;
                        uint32_t a = 0, name = 0;
                        while (t[a]) {
                            char p[32];
                            uint32_t k = 0;
                            while (t[a] && t[a] != '*') p[k++] = t[a++];
                            p[k] = 0;
                            if (k) x = pop_text_at(TX_LEFT, x, y, &FONT_B, p, C_WHITE, name ? RASTA_RED : C_BLACK);
                            if (t[a] == '*') a++, name ^= 1u;
                        }
                    }
                    if (l[n] != '|') break;
                    l += n + 1u, y += TIPS_LN_DY;
                }
                y += TIPS_LN_DY;
            }
        }
        pop_text_at(TX_CENTRE, 120, h - 16, &FONT_XS, fx ? "OCT IS FX ON THIS BANK   HOME CLOSE"
                    : !ui.tips_pg ? "OCT+ NEXT   HOME CLOSE" : ui.tips_pg + 1u == TIPS_STORY_N ? "OCT+ HOW TO PLAY   HOME PLAY"
                    : ui.tips_pg + 1u >= TIPS_PB_N ? "OCT- BACK   HOME CLOSE"
                    : "OCT- BACK   OCT+ NEXT   HOME CLOSE", ui.tips_pg + 1u == TIPS_STORY_N ? RASTA_GOLD : C_GRAY, C_BLACK);
        pox = poy = 0;
        cv_blit(0, (uint32_t)(y0 + by));
    }
}
static void tips_paint(uint32_t now)     /* the footer's rows shown: the scene dimmed, the title and the count, the line, the keys */
{
    if (tips_big()) {
        if (bars_hidden()) return;           /* (the smoke up: owed, painted after it) */
        if (ui.tips_vis) tips_paint_big(); else ui.tips_dirty = 0;
        return;
    }
    char n[8], m[4], s[32];
    const tips_page *h = tips_cur();
    const int32_t y0 = 240 - ui.tips_vis;
    const int32_t dt = (int32_t)(now - ui.tips_at);
    uint32_t k = dt > 0 ? (uint32_t)dt / TIPS_TYPE_MS : 0u, i;
    for (i = 0; h->txt[i] && i < sizeof s - 1u && i < k; i++) s[i] = h->txt[i];
    s[i] = 0;
    ui.tips_chars = (uint8_t)i;
    if (bars_hidden()) return;               /* (the smoke up: HOME's scene to the bottom; owed, painted after it) */
    ui.tips_dirty = 0;
    if (!ui.tips_vis) return;
    cv_begin(240, ui.tips_vis, C_BLACK);
    home_bar_draw((sc_art_rect){0, y0, 240, 240});
    cv_text(8, 2, &FONT_XS, h->title, C_HI);
    int_text((int32_t)ui.tips_pg + 1, n); text_cat(n, "/"); int_text((int32_t)TIPS_ST[ui.tips_stage].n, m); text_cat(n, m);
    cv_text(232 - text_w(&FONT_XS, n), 2, &FONT_XS, n, C_GRAY);
    cv_text(8, 15, &FONT_XS, s, C_WHITE);
    ui.tips_octfx = (uint8_t)tips_oct_fx();
    cv_text(8, 28, &FONT_XS, ui.tips_octfx ? "OCT IS FX ON THIS BANK" : "OCT+ NEXT   OCT- CLOSE", C_DIM);
    cv_blit(0, (uint32_t)y0);
}
static void tips_frame(uint32_t now)     /* each frame: opened once a boot when Player1 has settled; sensed, slid, typed */
{
    if (ui.tips || ui.tips_vis) {
        uint32_t v;
        if (!home_on() || ui.pb || tips_round()) { ui.tips = 0; ui.tips_vis = 0; return; }   /* (the scene gone: no slide) */
        if (ui.tips) {
            const uint32_t st = tips_sense();
            if (st > ui.tips_stage) { ui.tips_stage = (uint8_t)st; tips_show(0, now); }
        }
        if (ui.tips && (uint8_t)tips_oct_fx() != ui.tips_octfx) ui.tips_dirty = 1;   /* (the keys' line follows the bank) */
        if ((v = tips_slid(now)) != ui.tips_vis) {
            if (v < ui.tips_vis && ui.home_up) {   /* (sliding down: the rows it left back to the scene) */
                const sc_art_rect f = {0, 240 - ui.tips_vis, 240, 240 - (int32_t)v};
                ui.home_pend = ui.home_pend.y0 < ui.home_pend.y1 ? sc_art_join(ui.home_pend, f) : f;
            }
            ui.tips_vis = (uint8_t)v;
            ui.tips_dirty = 1;
        }
        if (ui.home_up && (ui.tips_dirty || (ui.tips && !tips_big() && ui.tips_chars < 31u && tips_cur()->txt[ui.tips_chars]
                                              && (int32_t)(now - ui.tips_at) > 0
                                              && (now - ui.tips_at) / TIPS_TYPE_MS > ui.tips_chars)))
            tips_paint(now);
        return;
    }
    if (ui.tips_done) return;
    if (set.tips_off || tips_round()) { ui.tips_done = 1; return; }   /* (off, or a round on: not this boot) */
    if (!home_on() || !ui.home_up || ui.pb || ui.glo || ui.pop_up) return;   /* (waits for HOME, the scene, no popup) */
    if (!ui.home_held && ui.home_pos < SC_HOME_SITDOWN) return;   /* (Player1's one STANDING loop not done yet) */
    ui.tips_done = 1;
    ui.tips = 1;
    ui.tips_vis = 0;
    ui.tips_stage = (uint8_t)tips_sense();
    tips_slide(now);
    app_say("BOOT TIPS", "OCT+ NEXT");
    tips_show(0, tips_big() ? now : now + TIPS_SLIDE_MS);   /* (typed on once it is up) */
}
static int32_t tips_widest(void)         /* (the host's check: every line fits the footer; a title beside its count) */
{
    int32_t w = 0, x;
    uint32_t s, i;
    for (s = 0; s < TIPS_STAGES; s++)
        for (i = 0; TIPS_ST[s].p && i < TIPS_ST[s].n; i++) {
            if ((x = 8 + text_w(&FONT_XS, TIPS_ST[s].p[i].txt)) > w) w = x;
            if ((x = 8 + text_w(&FONT_XS, TIPS_ST[s].p[i].title) + 8 + text_w(&FONT_XS, "23/23")) > w) w = x;
        }
    for (i = 0; i < TIPS_PB_N; i++) {        /* the grown pages: FONT_B as drawn (its outline and gaps) */
        if ((x = 8 + text_fx_w(&FONT_B, TIPS_PB[i].title, POP_TX) + 8 + text_w(&FONT_XS, "23/23")) > w) w = x;
        for (s = 0; s < TIPS_LINES && TIPS_PB[i].ln[s]; s++)
            for (const char *l = TIPS_PB[i].ln[s]; *l; ) {   /* (each of a point's lines) */
                char t[32];
                uint32_t n = 0;
                while (l[n] && l[n] != '|' && n < sizeof t - 1u) t[n] = l[n], n++;
                t[n] = 0;
                if ((x = TIPS_LN_X + text_fx_w(&FONT_B, t, POP_TX)) > w) w = x;
                l += n + (l[n] == '|');
            }
    }
    return w;
}

/* side B's NPC this volley: the crew standing (side A's wins knock them out in order) in turn, a pair of volleys each */
static uint32_t npc_battler(const sc_clash *cl)   /* the round's NPC: the standing ones in turn, a round each */
{
    uint32_t st[SC_CLASH_CREW], n = 0, i;
    for (i = 0; i < SC_CLASH_CREW; i++)      /* (the clash's own: its setup's draw) */
        if ((ui.npc_in >> i & 1u) && !(ui.npc_ko >> i & 1u)) st[n++] = i;
    if (!n) return SC_CLASH_CREW - 1u;       /* (all knocked out: the clash is over) */
    return st[((uint32_t)cl->round >> (cl->cfg.chain ? 1 : 0)) % n];
}
_Static_assert(SC_ART_SPEAKER == NPC_SPEAKER && SC_ART_SELECTOR == NPC_SELECTOR && SC_ART_MC == NPC_MC && SC_CLASH_CREW == NPC_PRESETS,
               "the NPCs: the stage's, the presets', the clash's crew");
static void npc_fx_turn(const sc_clash *cl)   /* the knobs: side B's NPC preset from its turn on; side A's, the clash over: the player's saved */
{
    const uint8_t want = ui.arp == ARP_DUB ? (ui.mega ? (mega_npc_turn() ? (uint8_t)(1u + ui.baton) : 0u)   /* FOREST SOUND: the turn's
                                             * NPC's; Player1's turn (or none): the player's */
                                              : (uint8_t)(1u + ui.arp_npc % SC_CLASH_CREW))   /* ARP: its NPC's, stock */
                       : ui.arp == ARP_PICK ? (smk.on ? ui.npc_fx   /* its select: the NPC at the front auditioned (locked: the
                                             * player's), once the smoke has cleared (a switch under it redrew the
                                             * header and footer between its frames: a flicker) */
                                              : arp_open(ui.arp_cur) && ui.arp_cur < SC_CLASH_CREW ? (uint8_t)(1u + ui.arp_cur % SC_CLASH_CREW) : 0u)
                       : cl->state != SC_CLASH_IDLE && cl->state != SC_CLASH_DONE && cl->side
                       ? (uint8_t)(1u + npc_battler(cl)) : 0u;
    static fx_rec_t p1;                  /* the player's knobs as side B found them (RAM; SAVE's record untouched) */
    static uint8_t p1_held;
    fx_rec_t f;
    if (want == ui.npc_fx)
        return;
    if (sc_evq_room(&sc_keys_q) < FX_SWITCH_EVENTS)
        return;                              /* the whole switch at once or not yet: none of its CCs dropped */
    if (want && !ui.npc_fx) { fx_snap_to(&p1); p1_held = 1; }   /* (before any NPC knob: the player's as they were) */
    if (want) npc_preset(want - 1u, &f); else { f = p1_held ? p1 : set.fx; p1_held = 0; }
    fx_switch_to(&f);
    ui.npc_fx = want;
}
/* Side B's NPC dubbing: its tricks played on the knobs (heard, as the player's) and read by its own detector (npc_gest,
 * CLASH's rules), its popups scoring for side B. A trick: steps a number of clock ticks apart, started on a beat, each
 * a little off the grid (the NPC's feel); one every bar or two. Each NPC has its own: the Speaker the takeaways, the
 * Selector the echo, the MC the siren and the spring. A knob a trick moves goes back to the NPC's setting after it, and
 * at once when the round ends mid-trick. Main loop only. */
enum { NS_ABS, NS_REL, NS_BASE, NS_QUIET, NS_PULL };   /* a value; the knob's setting + v; the setting; read, not posted;
                                                      * the pull-up itself (BT rewind + backspin, as SEL's) */
typedef struct { uint8_t dt, cc, kind; int8_t v; } npc_step;
typedef struct { uint8_t move, beat, n; npc_step s[8]; } npc_trick;   /* move: what it lands as (SC_GM_*); beat: the bar's
                                                                        * beat it starts on (0: 1; 4 the next); s[0].dt its offset */
#define T_(dt, cc, k, v) {dt, SC_CC_##cc, NS_##k, v}
#define T_SUB(dt, v)  T_(dt, ISO_SUB, ABS, v)
#define T_BASS(dt, v) T_(dt, ISO_BASS, ABS, v)
#define T_PUSH(dt, v) T_(dt, ECHO_PUSH, ABS, v)
#define T_RT(dt, v)   T_(dt, REVERB_THROW, ABS, v)
#define T_SIR(dt, v)  T_(dt, DSIREN, ABS, v)
#define T_RISE(cc, a, b, c) T_(0, cc, BASE, 0), T_(3, cc, REL, a), T_(3, cc, REL, b), T_(24, cc, BASE, c)
/* the pools (gesture.h's catalog: the technique each lands as, its beat; combos last), one NPC's after another */
static const npc_trick NPC_TRICK[] = {
    /* TUBBY-BOT (the Speaker: rig, sub) */
    {SC_GM_DROPOUT, 0, 2, {T_SUB(0, 127), T_SUB(48, 0)}},                                         /* #1 DROP-OUT (2 beats) */
    {SC_GM_ECHO_THROW, 2, 2, {T_PUSH(0, 127), T_PUSH(24, 0)}},                                     /* #2 ECHO THROW (a beat in) */
    {SC_GM_HPF_SWEEP, 3, 5, {T_(0, HPF, BASE, 0), T_(3, HPF, REL, 32), T_(3, HPF, REL, 64), T_(3, HPF, REL, 96),
         T_(48, HPF, BASE, 0)}},                                                                  /* #5 HPF SWEEP (held 2 beats) */
    {SC_GM_SLAM_BACK, 3, 2, {T_BASS(0, 127), T_BASS(48, 0)}},                                      /* #9 VERSION SLAM (on 1) */
    {SC_GM_DROPOUT, 1, 3, {T_(0, EXT_LEVEL, BASE, 0), T_(1, EXT_LEVEL, ABS, 0), T_(24, EXT_LEVEL, BASE, 0)}},   /* #12 GHOST SKANK */
    {SC_GM_SLAM_BACK, 0, 4, {T_(0, ISO_MIDS, ABS, 127), T_(0, ISO_TOPS, ABS, 127), T_(192, ISO_MIDS, ABS, 0),
         T_(0, ISO_TOPS, ABS, 0)}},                                                               /* #18 VERSION BREAK (2 bars) */
    {SC_GM_DROPOUT, 0, 4, {T_PUSH(0, 127), T_PUSH(6, 0), T_SUB(66, 127), T_SUB(12, 0)}},          /* #21 CALL AND RESPONSE */
    {SC_GM_DROPOUT, 0, 4, {T_PUSH(0, 127), T_PUSH(6, 0), T_SUB(42, 127), T_SUB(6, 0)}},           /* #22 SUB-DUCK (on 3) */
    {SC_GM_ECHO_THROW, 0, 4, {T_(0, ISO_LVL + 1u, REL, -24), T_PUSH(0, 127), T_PUSH(12, 0),
         T_(24, ISO_LVL + 1u, BASE, 0)}},                     /* #29 LOW-END GHOSTING (a stub: lands as an ECHO THROW) */
    {SC_GM_SPRING_SPLASH, 2, 4, {T_PUSH(0, 127), T_PUSH(12, 0), T_RT(12, 127), T_RT(12, 0)}},     /* #35 CROSS-FEEDBACK */
    {SC_GM_SLAM_BACK, 0, 2, {T_SUB(0, 127), T_SUB(48, 0)}},                                       /* #43 ONE-DROP ACCENT */
    {SC_GM_TUBBY, 4, 4, {T_BASS(0, 127), T_PUSH(12, 127), T_PUSH(12, 0), T_BASS(12, 0)}},          /* TUBBY SPECIAL */
    {SC_GM_VERSION, 0, 4, {T_BASS(0, 127), T_PUSH(96, 127), T_PUSH(12, 0), T_BASS(92, 0)}},        /* VERSION ARCH */
    {SC_GM_TUBBY_QA, 0, 6, {T_BASS(0, 127), T_PUSH(12, 127), T_PUSH(12, 0), T_BASS(12, 0), T_RT(36, 127), T_RT(12, 0)}},   /* TUBBY QA */
    {SC_GM_ONE_DROP, 0, 8, {T_SUB(0, 127), T_PUSH(48, 127), T_PUSH(4, 0), T_RT(4, 127), T_RT(4, 0), T_SIR(12, 127),
         T_SIR(6, 0), T_SUB(18, 0)}},                                                             /* ONE-DROP HAMMER */
    /* ARK-201 (the Selector: mixer, tape) */
    {SC_GM_TAPE_GLIDE, 2, 4, {T_(0, ECHO_RATE, BASE, 0), T_(2, ECHO_RATE, REL, 20), T_(2, ECHO_RATE, REL, 40),
         T_(24, ECHO_RATE, BASE, 0)}},                                                            /* #3 TAPE RATE GLIDE */
    {SC_GM_SPRING_SPLASH, 1, 2, {T_RT(0, 127), T_RT(12, 0)}},                                     /* #4 SPRING SPLASH */
    {SC_GM_FREEZE_DROP, 2, 2, {T_(0, ECHO_HOLD, ABS, 127), T_(24, ECHO_HOLD, ABS, 0)}},           /* #6 INFINITE FREEZE (off on 4) */
    {SC_GM_PHASER_SWEEP, 1, 4, {T_RISE(PHASER_DEPTH, 24, 48, 0)}},                               /* #8 PHASER DRIFT */
    {SC_GM_FB_SWELL, 2, 4, {T_RISE(ECHO_FB, 24, 44, 0)}},                                        /* #11 RUNAWAY DUB */
    {SC_GM_TAPE_GLIDE, 3, 4, {T_(0, ECHO_RATE, BASE, 0), T_(2, ECHO_RATE, REL, -20), T_(2, ECHO_RATE, REL, -40),
         T_(24, ECHO_RATE, BASE, 0)}},                                                            /* #16 TAPE-STOP (on 4) */
    {SC_GM_SPRING_SPLASH, 1, 3, {T_(0, REVERB_DECAY, BASE, 0), T_(2, REVERB_DECAY, REL, 60), T_(12, REVERB_DECAY, BASE, 0)}},   /* #17 SPRING KICK */
    {SC_GM_FB_SWELL, 0, 4, {T_RISE(ECHO_SAT, 24, 48, 0)}},                                       /* #24 SATURATION RIDE */
    {SC_GM_SPRING_SPLASH, 2, 3, {T_(0, REVERB_DECAY, BASE, 0), T_(2, REVERB_DECAY, REL, 60), T_(36, REVERB_DECAY, BASE, 0)}},   /* #31 SWELL-IN */
    {SC_GM_DROPOUT, 2, 4, {T_PUSH(0, 127), T_PUSH(4, 0), T_BASS(6, 127), T_BASS(12, 0)}},          /* #33 MICRO-FRAGMENT */
    {SC_GM_FB_SWELL, 0, 6, {T_(0, ISO_MIDS, ABS, 127), T_(6, ECHO_FB, BASE, 0), T_(3, ECHO_FB, REL, 24), T_(3, ECHO_FB, REL, 44),
         T_(36, ECHO_FB, BASE, 0), T_(12, ISO_MIDS, ABS, 0)}},                                     /* #34 SUB DRONE */
    {SC_GM_FB_SWELL, 2, 4, {T_RISE(ECHO_INPUT, 24, 48, 0)}},                                     /* #44 BUS OVERDRIVE */
    {SC_GM_BLACK_ARK, 4, 6, {T_PUSH(0, 127), T_PUSH(12, 0), T_(12, ECHO_RATE, BASE, 0), T_(2, ECHO_RATE, REL, 20),
         T_(2, ECHO_RATE, REL, 40), T_(24, ECHO_RATE, BASE, 0)}},                                  /* BLACK ARK SPIRAL */
    {SC_GM_DEAD_AIR, 2, 4, {T_BASS(0, 127), T_(6, ECHO_HOLD, ABS, 127), T_(18, ECHO_HOLD, ABS, 0), T_BASS(24, 0)}},   /* DEAD-AIR AMBUSH */
    {SC_GM_ARK_SWELL, 2, 6, {T_RT(0, 127), T_RT(12, 0), T_BASS(6, 127), T_BASS(30, 0), T_PUSH(48, 127), T_PUSH(6, 0)}},   /* BLACK ARK SWELL */
    {SC_GM_BERLIN, 4, 8, {T_PUSH(0, 127), T_PUSH(12, 0), T_(12, ECHO_RATE, BASE, 0), T_(2, ECHO_RATE, REL, 20),
         T_(2, ECHO_RATE, REL, 40), T_(24, ECHO_RATE, BASE, 0), T_SUB(6, 127), T_SUB(12, 0)}},     /* BERLIN DUB CLOUD */
    /* PROF-SCI (the MC: mic, siren) */
    {SC_GM_SIREN_STAB, 0, 2, {T_SIR(0, 127), T_SIR(6, 0)}},                                       /* #7 SIREN STAB */
    {SC_GM_TAPE_GLIDE, 1, 3, {T_(0, ECHO_SYNC, BASE, 0), T_(2, ECHO_SYNC, REL, 20), T_(24, ECHO_SYNC, BASE, 0)}},   /* #13 STEPPERS DRIVE */
    {SC_GM_PHASER_SWEEP, 2, 4, {T_RISE(PHASER_DEPTH, 24, 48, 0)}},                               /* #14 PHASER WASHOUT */
    {SC_GM_PULL_UP, 0, 2, {T_(0, REWIND, QUIET, 127), T_(2, REWIND, QUIET, 0)}},                   /* #15 PULL-UP */
    {SC_GM_TAPE_GLIDE, 0, 6, {T_PUSH(0, 127), T_PUSH(12, 0), T_(170, ECHO_RATE, BASE, 0), T_(2, ECHO_RATE, REL, 20),
         T_(2, ECHO_RATE, REL, 40), T_(24, ECHO_RATE, BASE, 0)}},              /* #19 PANNING THROW (past BLACK ARK's window) */
    {SC_GM_DROPOUT, 0, 2, {T_SUB(12, 127), T_SUB(6, 0)}},                                         /* #20 MICRO-STUTTER (the &) */
    {SC_GM_TAPE_GLIDE, 2, 3, {T_(0, ECHO_SYNC, BASE, 0), T_(2, ECHO_SYNC, REL, 36), T_(24, ECHO_SYNC, BASE, 0)}},   /* #26 POLY DELAY SHIFT */
    {SC_GM_DROPOUT, 3, 2, {T_BASS(0, 127), T_BASS(24, 0)}},                                       /* #27 DEAD-AIR DROP (on 4) */
    {SC_GM_PHASER_SWEEP, 1, 6, {T_(0, SWEEP_MODE, ABS, 64), T_RISE(SWEEP_FREQ, 24, 48, 0), T_(0, SWEEP_MODE, ABS, 0)}},   /* #28 FILTER-BANK */
    {SC_GM_SLAM_BACK, 2, 7, {T_BASS(0, 127), T_(6, HPF, BASE, 0), T_(2, HPF, REL, 24), T_(2, HPF, REL, 44), T_(2, HPF, REL, 64),
         T_BASS(36, 0), T_(0, HPF, BASE, 0)}},                                                     /* #30 STASH AND REVEAL */
    {SC_GM_TAPE_GLIDE, 1, 4, {T_(0, ECHO_RATE, BASE, 0), T_(2, ECHO_RATE, REL, -16), T_(2, ECHO_RATE, REL, -32),
         T_(24, ECHO_RATE, BASE, 0)}},                                                            /* #32 POCKET SHIFT */
    {SC_GM_ECHO_THROW, 0, 6, {T_(0, HPF, BASE, 0), T_(2, HPF, REL, 30), T_(2, HPF, REL, 56), T_(16, HPF, BASE, 0),
         T_PUSH(4, 127), T_PUSH(12, 0)}},                                                         /* #36 ACCENT INVERSION */
    {SC_GM_TAPE_GLIDE, 0, 3, {T_(0, ECHO_SYNC, BASE, 0), T_(2, ECHO_SYNC, REL, 36), T_(24, ECHO_SYNC, BASE, 0)}},   /* #37 HALF-TIME DROP */
    {SC_GM_DROPOUT, 0, 6, {T_(0, ISO_MIDS, ABS, 127), T_(12, ISO_MIDS, ABS, 0), T_(0, ISO_TOPS, ABS, 127), T_(12, ISO_TOPS, ABS, 0),
         T_(0, ISO_MIDS, ABS, 127), T_(12, ISO_MIDS, ABS, 0)}},                                    /* #38 KILL-MELODY */
    {SC_GM_ECHO_THROW, 0, 2, {T_PUSH(0, 127), T_PUSH(4, 0)}},                                     /* #39 SUB-PULSE STUTTER */
    {SC_GM_FB_SWELL, 0, 6, {T_PUSH(0, 127), T_PUSH(12, 0), T_(170, ECHO_WOW_AMT, BASE, 0), T_(3, ECHO_WOW_AMT, REL, 24),
         T_(3, ECHO_WOW_AMT, REL, 48), T_(24, ECHO_WOW_AMT, BASE, 0)}},                            /* #40 DUB TECHNO TAIL */
    {SC_GM_PHASER_SWEEP, 2, 4, {T_RISE(PHASER_RATE, 24, 48, 0)}},                                /* #41 COMB-FILTER JET */
    {SC_GM_SIREN_STAB, 0, 4, {T_PUSH(0, 127), T_PUSH(6, 0), T_SIR(18, 127), T_SIR(6, 0)}},        /* #42 SIREN ANSWER (on 2) */
    {SC_GM_TAPE_GLIDE, 1, 4, {T_(0, ECHO_HEADS, BASE, 0), T_(2, ECHO_HEADS, REL, 32), T_(12, ECHO_HEADS, REL, 64),
         T_(24, ECHO_HEADS, BASE, 0)}},                                                           /* #45 MULTI-HEAD GALLOP */
    {SC_GM_SLAM_BACK, 3, 4, {T_BASS(0, 127), T_SIR(6, 127), T_SIR(6, 0), T_BASS(12, 0)}},          /* #46 DUBPLATE TAG */
    {SC_GM_WHEEL, 3, 4, {T_SIR(0, 127), T_SIR(6, 0), T_(18, REWIND, PULL, 127), T_(2, REWIND, QUIET, 0)}},    /* SOUND SYSTEM WHEEL (a real pull-up) */
    {SC_GM_METRIC_FLIP, 2, 6, {T_(0, ECHO_RATE, BASE, 0), T_(2, ECHO_RATE, REL, -20), T_(2, ECHO_RATE, REL, -40),
         T_(20, ECHO_HOLD, ABS, 127), T_(72, ECHO_HOLD, ABS, 0), T_(24, ECHO_RATE, BASE, 0)}},     /* METRIC FLIP */
    {SC_GM_HALF_TIME, 0, 6, {T_(0, ECHO_RATE, BASE, 0), T_(2, ECHO_RATE, REL, 20), T_(2, ECHO_RATE, REL, 40),
         T_(20, ISO_MIDS, ABS, 127), T_(12, ISO_MIDS, ABS, 0), T_(60, ECHO_RATE, BASE, 0)}},       /* HALF-TIME ANCHOR */
};
#undef T_RISE
#undef T_SIR
#undef T_RT
#undef T_PUSH
#undef T_BASS
#undef T_SUB
#undef T_
static const uint8_t NPC_POOL[NPC_PRESETS][2] = {{0, 15}, {15, 16}, {31, 23}};   /* each NPC's: first, count */
_Static_assert(sizeof NPC_TRICK / sizeof NPC_TRICK[0] == 54u, "the pools: 15 + 16 + 23 tricks");
static struct { const npc_trick *t; uint8_t i, who, heads0, pulled; uint32_t at, next, rng; } npc;
static uint8_t npc_base(uint8_t cc)      /* the knob's setting (the NPC's preset on the knobs: the UI's) */
{
    uint32_t i;
    for (i = 0; i < FX_CTLS; i++) if (FX_CTL[i].cc == cc) return ui.fxv[i];
    if (cc >= SC_CC_ISO_LVL && cc < SC_CC_ISO_LVL + SC_ISO_BANDS) return ui.eq[cc - SC_CC_ISO_LVL];
    switch (cc) {
    case SC_CC_HPF: return ui.hpf[0];
    case SC_CC_EXT_LEVEL: return ui.mx_ext;
    case SC_CC_INT_LEVEL: return ui.mx_int;
    case SC_CC_ECHO_INPUT: return ui.se_in;
    case SC_CC_ECHO_DEPTH: return ui.se_wow;
    case SC_CC_ECHO_WOW_AMT: return ui.se_wowa;
    case SC_CC_SWEEP_FREQ: return ui.sw_f;
    case SC_CC_ECHO_SYNC: return sync_cc(ui.se_sync);
    case SC_CC_ECHO_HEADS: return (uint8_t)(npc.heads0 << 4 | 8u);   /* (the mode's, as the trick found them) */
    default: return 64u;
    }
}
static void npc_post(const npc_step *st, uint32_t now)
{
    int32_t v = st->kind == NS_ABS || st->kind == NS_QUIET || st->kind == NS_PULL ? st->v + (st->v < 0 ? 256 : 0)
              : st->kind == NS_REL ? npc_base(st->cc) + st->v : npc_base(st->cc);
    v = v < 0 ? 0 : v > 127 ? 127 : v;
    if (st->kind == NS_PULL) {               /* the pull-up: the BT tune rewound and the backspin, as SEL's (trick_fire) */
        sc_event e = sc_hud_event(SC_HUD_REPULL);
        e.d1 = SC_CLASH_REWIND; e.d2 = 0;
        clash_send(e);
        npc.pulled = 1;
    } else if (st->kind != NS_QUIET) {
        if (st->cc == SC_CC_ECHO_RATE) rate_free(now);   /* (the NPC's rate heard too, as the player's) */
        fx_cc_quiet(st->cc, (uint8_t)v);     /* (the NPC's moves, never read as Player1's: npc_gest scores them) */
    }
    sc_gest_bar(&npc_gest, sc_eng.cauto.beat, sc_eng.clock.bpm_x100);
    sc_gest_cc(&npc_gest, st->cc, (uint8_t)v, now, sc_eng.cauto.tick_in_beat);
}
static void npc_stop(void)               /* a trick cut short: its knobs back, its holds let go */
{
    uint32_t k;
    npc.pulled = 0;
    if (!npc.t) return;
    for (k = npc.i; k < npc.t->n; k++)
        if (npc.t->s[k].kind == NS_BASE || (npc.t->s[k].kind == NS_ABS && !npc.t->s[k].v)) fx_cc_quiet(npc.t->s[k].cc, npc.t->s[k].kind == NS_BASE ? npc_base(npc.t->s[k].cc) : 0u);
    npc.t = 0;
}
static sc_ride npc_ride;
static uint32_t npc_rides;                /* rides fired (the host checks) */
static uint32_t npc_tricks;               /* tricks played through (the host checks) */
static void npc_ride_down(void)          /* the meter red too long: the trick cut short, the echo under self-feedback */
{
    const uint32_t h = sc_eng.echo.heads, n = (h & 1u) + (h >> 1 & 1u) + (h >> 2 & 1u);
    uint8_t cap;
    npc_stop();                              /* (its knobs back first: the setting is what gets ridden) */
    if (ui.fxv[2] > 56u) { ui.fxv[2] = 56u; fx_cc_quiet(FX_CTL[2].cc, 56u); }   /* FEEDBACK x 0.94 at most */
    cap = sc_echo_intens_for(sc_ride_pct(&npc_ride), n, ui.fxv[2], ui.fxv[4]);
    if (ui.fxv[1] > cap) { ui.fxv[1] = cap; fx_cc_quiet(FX_CTL[1].cc, cap); }  /* INTENS: the NPC's setting itself (later tricks ride on it) */
    if (ui.space) { ui.space = 0; fx_cc_quiet(SC_CC_SPACE, 0); }
    npc_rides++;
    ui.redraw = 1;
    app_say("ECHO RIDE", NPC_NAME[ui.battler % NPC_PRESETS]);
}
static void npc_turn(uint32_t now)
{
    const uint32_t tick = sc_eng.clock.tick;
    if (!npc_dub() || ui.npc_fx != 1u + ui.battler) {   /* (its preset on the knobs first) */
        npc_stop();
        npc.next = 0;
        sc_ride_reset(&npc_ride, now);
        return;
    }
    if (sc_ride_poll(&npc_ride, sc_mon.colour == SC_MTR_RED, now) && sc_evq_room(&sc_keys_q) >= 3u + 8u) {
        npc_ride_down();                     /* (and a bar before its next trick: the room to hear it settle) */
        npc.next = tick + SC_CLASH_BAR;
        return;
    }
    if (!npc.rng) npc.rng = now | 1u;
    if (!npc.next) npc.next = tick + SC_PPQN * 2u;   /* a couple of beats in, the first */
    if (!npc.t) {
        if ((int32_t)(tick - npc.next) < 0) return;
        if (ui.mega && mega_bars_left() <= 1u) return;   /* (FOREST SOUND: none begun in its turn's last bar) */
        if (ui.mega && !mega_npc_turn()) MEGA_COUNT(mega_overlap);
        {
            const uint8_t *pool = NPC_POOL[ui.battler % NPC_PRESETS];
            const uint32_t nb = pool[1];
            uint32_t k, at = sc_art_rand(&npc.rng), best = pool[0] + at % nb;
            for (k = 0; k < nb; k++) {       /* (CLASH's cap: a move's repeats score half, the fourth nothing) */
                const uint32_t c = pool[0] + (at + k) % nb;
                if (npc_gest.uses[NPC_TRICK[c].move] < npc_gest.uses[NPC_TRICK[best].move]) best = c;
            }
            npc.t = &NPC_TRICK[best];
            if (ui.arp)                      /* (ARP, FOREST SOUND: no popups; a trick or a combo, its ATTACK1 alike: no Player1 to
                                              * throw at, no wide combo) */
                ui.npc_atk = 1u;
        }
        npc.i = 0;
        npc.heads0 = sc_eng.echo.heads;
        npc.at = (tick / SC_PPQN + 1u) * SC_PPQN;    /* the next beat (or the bar's beat the trick wants), a little late */
        if (npc.t->beat < 4u) npc.at += ((npc.t->beat - (sc_eng.cauto.beat + 1u)) & 3u) * SC_PPQN;
        npc.at += sc_art_rand(&npc.rng) % 4u + npc.t->s[0].dt;
    }
    while (npc.t && (int32_t)(tick - npc.at) >= 0) {
        npc_post(&npc.t->s[npc.i], now);
        if (++npc.i >= npc.t->n) {
            npc.t = 0, npc_tricks++;         /* done: the next in a bar or two (after a pull-up, two or three: the
                                              * rewind and its backspin heard out, the tune back in) */
            npc.next = ui.militant && !ui.arp ? tick + SC_CLASH_BAR * (npc.pulled ? 3u : 2u) / 3u + sc_art_rand(&npc.rng) % (SC_CLASH_BAR / 2u)
                                              /* (MILITANT: sooner) */
                       : tick + SC_CLASH_BAR * (npc.pulled ? 2u : 1u) + sc_art_rand(&npc.rng) % SC_CLASH_BAR;
            npc.pulled = 0;
        } else
            npc.at += npc.t->s[npc.i].dt + sc_art_rand(&npc.rng) % 3u;
    }
}
static uint32_t npc_fumble_rolls;         /* (the host checks: phrases MILITANT's NPC let go untricked) */
static void npc_phrase_end(void)         /* CLASH: its melodica's phrase played out: a trick after it to land the chain;
                                              * MILITANT's NPC now and then fumbles it (a trick late, past MEL_FUMBLE_MS) */
{
    const uint32_t tick = sc_eng.clock.tick;
    if (!npc_mel_clash() || npc.t) return;
    if (ui.militant && sc_art_rand(&npc.rng) % 100u < 30u) {
        npc.next = tick + (uint32_t)((uint64_t)(MEL_FUMBLE_MS + 900u) * sc_eng.clock.bpm_x100 * SC_PPQN / 6000000u);
        npc_fumble_rolls++;
    } else
        npc.next = tick + SC_PPQN / 2u;      /* (half a beat: in time) */
}
_Static_assert(FX_CTLS == 16u, "settings_t.fx.fxv: FX_CTL's ten (a new knob: a new record version)");

void app_ui_init(void)
{
    touch_on(1);                             /* velocity and pressure: the keys' readings on */
#ifndef PLAT_HOST
    static uint8_t booted;
    if (!booted) intro_start(plat_ms());     /* power-on: the opening scene (a restore's screen again: not) */
    booted = 1;
#endif
    if (!intro_on()) lcd_fill(0, 0, 240, 240, C_BLACK);
    ui.home_up = ui.stage_up = 0;            /* (the scene painted whole again: after a restore's screen, not black) */
    fx_load();                               /* the knobs as saved (or their defaults), posted to the engine */
    bpm_sync_post(set.sync3 ^ 3u);           /* the BPM SYNC as saved (a fresh install: AUTO) */
    ui.redraw = 1;
}

#ifdef PLAT_HOST
static sc_btin_tone sc_bt_tone;          /* the host simulator's A2DP stand-in: a tone paced at 44.1 frames per ms */
static uint8_t sc_bt_tone_on;
static uint32_t sc_bt_tone_ms, sc_bt_tone_rem;
#endif
static void btin_poll(void)              /* main loop (CPU0): the CPU2 state first, then the feed if CPU0 owns it */
{
#ifdef PLAT_HOST
    if (sc_bt_tone_on) {
        uint32_t now = plat_ms(), ms = now - sc_bt_tone_ms;
        sc_bt_tone_ms = now;
        sc_bt_tone_rem += (ms > 1000u ? 1000u : ms) * 441u;
        sc_btin_tone_pace(&sc_bt_tone, sc_bt_tone_rem / 10u);
        sc_bt_tone_rem %= 10u;
    }
#endif
    sc_cpu2_poll(&sc_cpu2_st);           /* the same thread as the CPU0 feed: no handoff inside a write */
#if defined(APP_MON) && !defined(PLAT_HOST)
    { const uint32_t f = sc_bt.wr - sc_bt.rd; if (!mon.fill_min || f + 1u < mon.fill_min) mon.fill_min = f + 1u; }   /* (+1: 0 none yet) */
#endif
    sc_btin_feed_poll(&sc_bt_feed, SC_BTIN_CPU0);
    MON_FEED();
#if defined(APP_MON) && !defined(PLAT_HOST)
    if (!mon.busy && plat_ms() - mon.at >= 500u) {   /* a report: the window's values taken, its maxima reset */
        uint32_t lp[3] = {0, 0, 0};
#ifdef APP_BT_RECEIVER
        plat_bt_receiver_lost_parts(lp);
#endif
        uint32_t v[MON_N] = {sc_cpu.now[0], sc_cpu.now[1], sc_cpu.x, sc_bt.underruns, sc_bt.overruns, sc_eng.dry_clips,
            sc_eng.bus.clips, sc_eng.bus.post_clips, sc_eng.pre.clamps, mon.gap, mon.sat, mon.drw, mon.hdr,
            mon.hold | (uint32_t)sat.on << 6 | (uint32_t)sat.locked << 7 | (uint32_t)ui.arp << 8 | (uint32_t)ui.satta << 10,
            mon.worst_id | mon.redraws << 4, mon.worst, lp[0], lp[1], lp[2], mon.fill_min ? (mon.fill_min - 1u) * 10u / 441u : 0u,
            mon.ld, mon.art, mon.blit, art_prof[0] / 100u, art_prof[1] / 100u, art_prof[2] / 100u, art_prof[3], art_prof[4], art_prof[5], art_cnt[0], mon.pass_max, mon.out_max};   /* (23-25 the smoke frame's overlay, whole, header: 0.1 ms; 30-31 the longest pass, the longest out of it: 0.1 ms) */

        if (fx_bench.left) { fx_bench.left--; for (uint32_t q = 0; q < 6u; q++) v[23u + q] = fx_bench.ns[q]; }   /* (16-18 counters; 19 the ring's lowest, 0.1 ms; 20-22 the stage band's parts, us) */
        for (uint32_t k = 0; k < MON_N; k++) mon.v[k] = v[k] > 16383u ? (k <= 8u || (k >= 16u && k <= 18u) ? v[k] & 16383u : 16383u) : v[k];
        mon.gap = mon.sat = mon.drw = mon.hdr = mon.hold = mon.redraws = mon.worst = mon.worst_id = 0;
        mon.fill_min = mon.ld = mon.art = mon.blit = mon.pass_max = mon.out_max = 0;
        for (uint32_t k = 0; k < 6u; k++) art_prof[k] = 0;
        art_cnt[0] = art_cnt[1] = art_cnt[2] = 0;
        if (!fx_bench.done && plat_ms() > 4000u) {   /* (once, at boot: each effect kind's 4 frames whole into the canvas,
                                                      * ns a px; its next 20 reports carry them in the art slots 0-5) */
            for (uint32_t q = 0; q < SC_FX_KINDS; q++) {
                uint32_t px = 0, t = 0;
                for (uint32_t f = SC_FX_KIND[q].first; f < SC_FX_KIND[q].first + 4u && f < SC_FX_FRAMES; f++) {
                    const sc_art_fx_at e = {(uint8_t)f, 0, 120, 120};
                    const sc_art_rect b = sc_art_fx_box(&e), r = {b.x0, SC_ART_TOP + b.y0, b.x1, SC_ART_TOP + b.y1};
                    const uint32_t t0 = fm1_ticks();
                    sc_art_fx_v(cv_px, r, &e, 0, 0, 0);
                    t += fm1_ticks() - t0; px += (uint32_t)((b.x1 - b.x0) * (b.y1 - b.y0));
                }
                fx_bench.ns[q] = px ? (uint32_t)((uint64_t)t * 1000u / 24u / px) : 0u;
            }
            fx_bench.done = 1; fx_bench.left = 20;
        }
        mon.at = plat_ms(); mon.i = 0; mon.busy = 1;
    }
    while (mon.busy && plat_midi_out_room(TO_USB) >= 8u) {   /* 2 messages a value, 4 values a pass at most */
        const uint32_t k = mon.i;
        plat_midi_send(0x0Bu | 0xBFu << 8 | (16u + k) << 16 | (mon.v[k] >> 7 & 127u) << 24, TO_USB);
        plat_midi_send(0x0Bu | 0xBFu << 8 | (48u + k) << 16 | (mon.v[k] & 127u) << 24, TO_USB);
        if (++mon.i >= MON_N) { mon.busy = 0; break; }
        if ((mon.i & 3u) == 0u) break;
    }
#endif
    {   /* v2 source state: the computer's USB audio (usb_audio_out) is live while GLO GLOBAL's USB AUDIO IN is on, the
         * computer has a stream open and its frames still arrive (checked each 250 ms). Live, it is routed in through the
         * preamp + FX (usbroute.h; CC 3 posted each check, so a panic reopens it) and outranks the Bluetooth stream
         * (engine/handoff.h): no NEXT to the phone while it plays. OFF, it is not heard at all (usbr.mute) and Bluetooth
         * stays the source: the FM-1 can be recorded over USB while the phone plays over Bluetooth. Main loop only */
        static uint32_t usb_ms, usb_frames;
        uint32_t now = plat_ms();
        if (now - usb_ms >= 250u) {
            plat_usb_audio_stats_t us;
            plat_usb_audio_stats(&us);
            usb_ms = now;
            const int live = !set.usb_off && us.out_alt && us.out_frames != usb_frames;
            sc_event ev = {0, SC_EV_CC, 0, SC_PORT_LOCAL, SC_CC_USB_ROUTE, live ? 127u : 0u, SC_TRACK_CLASH};
            sc_engine_usb_in(&sc_eng, live);
            sc_evq_push(&sc_keys_q, &ev);
            usb_frames = us.out_frames;
        }
    }
#ifdef APP_BT_RECEIVER
    {   /* the A2DP sink (tools/rx_build.sh): on once the radio takes it, discoverable while no source is connected.
         * Main loop only: pairing, signalling and link-key saves never touch the render */
        static uint8_t rx_on;
        static uint32_t rx_try_ms;
        uint32_t now = plat_ms();
        if (!rx_on && now - rx_try_ms >= 1000u) {
            rx_try_ms = now;
            rx_on = plat_bt_receiver_on(1) == 0;
        }
        bt_transport_sync();                 /* (also the host simulator's stand-in source) */
        bt_handoff_sync();                   /* v2: a gated turn-handoff NEXT, if the engine asked */
        bt_scrub_sync();                     /* v2 slice 3: BACK, or the REWIND hold's press / refresh / release */
        if (rx_on) {
            int conn = plat_bt_receiver_connected(), pairing = plat_bt_receiver_pairing();
            if (!conn && !pairing)
                plat_bt_receiver_pair(1);
            else if (conn && pairing)
                plat_bt_receiver_pair(0);
        }
    }
#endif
}
#if defined(APP_BT_RECEIVER) && defined(PLAT_HOST)
/* the receiver build's host simulator (tools/rx_build.sh --host): no radio. The sink stays off, so the main loop's
 * hook above retries once a second and the paced tone (app_host_cmd "btin") remains the ring's writer */
static uint8_t rx_fake_conn, rx_fake_stream, rx_last_op;   /* app_host_cmd "btrx": a stand-in source */
static uint8_t rx_fake_full;                 /* ...its AVRCP queue full: transport refused, as the CT's room check */
static uint32_t rx_ops, rx_refused;
int plat_bt_receiver_on(int on) { return on ? -1 : 0; }
void plat_bt_receiver_pair(int on) { (void)on; }
int plat_bt_receiver_pairing(void) { return 0; }
int plat_bt_receiver_connected(void) { return rx_fake_conn; }
int plat_bt_receiver_codec(void) { return PLAT_BT_CODEC_NONE; }
uint32_t plat_bt_receiver_lost(void) { return 0; }
int plat_bt_receiver_streaming(void) { return rx_fake_conn && rx_fake_stream; }
int plat_bt_receiver_transport(unsigned op)
{
    if (!rx_fake_conn || rx_fake_full) { rx_refused++; return 0; }
    rx_last_op = (uint8_t)op; rx_ops++; return 1;
}
static uint32_t rx_hold_press, rx_hold_rel;   /* REWIND presses taken; releases sent (FULL ignored: the CT's latch) */
int plat_bt_receiver_hold(unsigned op, int press)
{
    if (op != PLAT_BT_REWIND) return 0;
    if (!press) { if (rx_fake_conn) { rx_last_op = (uint8_t)(op | 0x80u); rx_hold_rel++; } return 1; }
    if (!rx_fake_conn || rx_fake_full) { rx_refused++; return 0; }
    rx_last_op = (uint8_t)op; rx_hold_press++; return 1;
}
uint32_t plat_bt_receiver_transport_sent(void) { return rx_ops; }
uint32_t plat_bt_receiver_transport_dropped(void) { return rx_refused; }
#endif
#ifdef APP_BT_RECEIVER
static void put16(uint8_t *o, uint32_t v) { o[0] = (uint8_t)v; o[1] = (uint8_t)(v >> 8); }
void app_stats(uint8_t out[PLAT_STATS_APP])   /* APP_STATS_LAYOUT (app.h): the sink's checks (docs/BT_RX_CHECKLIST.md) */
{
    int32_t ppm = sc_bt.src.trim / 4295;      /* Q32 per output sample -> ppm (2^32 / 1e6 = 4294.97) */
    uint32_t mag = (uint32_t)(ppm < 0 ? -ppm : ppm), ovr_ms = sc_bt.overruns / 44u, lost = plat_bt_receiver_lost();
    out[0] = (uint8_t)(plat_bt_receiver_connected() | (plat_bt_receiver_codec() == PLAT_BT_CODEC_SBC) << 1 |
                       plat_bt_receiver_pairing() << 2 | sc_btin_quiet(&sc_bt) << 3 | (ppm < 0) << 4);
    put16(out + 1, ovr_ms > 0xFFFFu ? 0xFFFFu : ovr_ms);   /* (the readout prints fields unsigned: no signed values) */
    out[3] = (uint8_t)(sc_bt.underruns > 0xFFu ? 0xFFu : sc_bt.underruns);
    out[4] = (uint8_t)(lost > 0xFFu ? 0xFFu : lost);
    put16(out + 5, mag > 0xFFFFu ? 0xFFFFu : mag);
}
#endif

static void home_whole(void);
static void stage_hud(void);
static void header(uint32_t now);
static int home_on(void);
/* the smoke's tip, on its bands once they are black: a trick or a combo of the tutorial's (TIPS_P2, "BANK  NAME" and its
 * recipe; its last page, SEQ's, not one): the header its name (in the trick name's font, as PULL-UP's), the footer
 * "PRESS BANK:" (the button yellow) over its recipe (white); a combo "COMBO:" over its tricks. Straight to the LCD (the
 * bands never smoked) */
static uint32_t smk_tips_shown;           /* (the host checks: tips painted) */
static void smk_tip_line(int32_t y, const char *a, const char *b, const char *c)   /* a white, b yellow, c white: centred */
{
    const felucca_font_t *f = &FONT_B;
    int32_t w = text_w(f, a) + text_w(f, b) + text_w(f, c), x;
    if (w > 236) f = &FONT_XS, w = text_w(f, a) + text_w(f, b) + text_w(f, c);   /* (too long: smaller, never cut) */
    x = 120 - w / 2;
    cv_text(x, y, f, a, C_WHITE), x += text_w(f, a);
    cv_text(x, y, f, b, RASTA_GOLD), x += text_w(f, b);
    cv_text(x, y, f, c, C_WHITE);
}
static void smk_tip_paint(void)
{
    const uint32_t n = sizeof TIPS_P2 / sizeof TIPS_P2[0] - 1u;   /* (SEQ's page left out) */
    const tips_page *t = &TIPS_P2[smk_tip % n];
    const char *sp = t->title;
    while (*sp && !(sp[0] == ' ' && sp[1] == ' ')) sp++;   /* (its bank, then two spaces: no strstr on the device) */
    if (!*sp) sp = 0;
    char bank[16] = "";
    const uint32_t bl = sp ? (uint32_t)(sp - t->title) : 0u;
    const char *name = sp ? sp + 2 : t->title;
    const int combo = !memcmp(t->title, "COMBO", 5);   /* (every title longer: no strncmp on the device) */
    memcpy(bank, t->title, bl < sizeof bank - 1u ? bl : sizeof bank - 1u);
    bank[bl < sizeof bank - 1u ? bl : sizeof bank - 1u] = 0;
    cv_begin(240, SMK_HDR_Y1, C_BLACK);      /* the header: what it is, its name */
    text_fx_at(TX_CENTRE, 120, 1, &FONT_XS, combo ? "LEARN A COMBO" : "LEARN A TRICK", RASTA_GOLD, C_BLACK, C_BLACK, 0);
    text_fx_at(TX_CENTRE, 120, 15, &FONT_B, name, C_WHITE, C_BLACK, RASTA_RED, 0);
    lcd_blit(0, 0, cv_w, cv_h, cv_px);
    cv_begin(240, 240 - SMK_FOOT_Y, C_BLACK);   /* the footer: the button, its recipe */
    smk_tip_line(3, combo ? "" : "PRESS ", combo ? "COMBO" : bank, ":");
    smk_tip_line(21, "", "", t->txt);
    lcd_blit(0, SMK_FOOT_Y, cv_w, cv_h, cv_px);
    CV_GAP();
    smk_tip_up = 1;
    smk_tips_shown++;
}
static void smk_paint(uint32_t now)      /* a smoke frame: the whole screen again (the views paint only what moved) */
{
    smk.paint = 0;
    if (smk.unduck && !smk.on) {             /* the last frame (clean) drawn below, whole: then the music back */
        smk.unduck = 0;
        ui.tips_dirty = 1;                   /* (HOME's tutorial footer back too) */
        smk_paint(now);
        smk_cmd(0);
        return;
    }
    smk.fms = ms_since(plat_ms(), smk.t0) * SMK_SPEED;   /* (the frame's: its header, its scene, its HUD alike) */
    smk_painting = 1;
#if defined(APP_MON) && !defined(PLAT_HOST)
    const uint32_t sp0 = fm1_ticks();
    smk_prof.apply = 0;
#endif
    if (smk_solid()) {                       /* the smoke solid (the swap, the hold): nothing under it shows, so
                                              * none of it drawn; the screen the smoke alone, strip by strip */
        for (int32_t y = 0; y < 240; y += 48) { cv_begin(240, 48, C_BLACK); cv_blit(0, (uint32_t)y); }
        smk_solid_frames++;
    } else {
    if (smk_band_fade() < 256u) header(now);   /* (the bands black: its strips never sent, smk_blit; 2-11 ms a frame, hw) */
#if defined(APP_MON) && !defined(PLAT_HOST)
    { const uint32_t d = (fm1_ticks() - sp0) / 24u; if (d > art_prof[2]) art_prof[2] = d; }
#endif
    if (ui.page && ui.stage && ui.stage_up) {
        stage_pending((sc_art_rect){0, SC_ART_MTR1, 240, STAGE_HUD_Y});
        stage_hud();
    } else if (!ui.page && ui.home_up && home_on()) {
        ui.home_pend = (sc_art_rect){0, SC_ART_TOP, 240, SC_ART_TOP + (int32_t)SC_HOME_BG_H};
        home_whole();
    } else if (ui.arp == ARP_PICK)
        arp_draw(now);
    else if (ui.map)
        map_draw();
    }
    smk_painting = 0;
    if (smk.on && !smk_tip_up && smk_band_fade() >= 256u) smk_tip_paint();   /* (the bands black: the tip on them) */
#if defined(APP_MON) && !defined(PLAT_HOST)
    { const uint32_t d = (fm1_ticks() - sp0) / 24u; if (d > art_prof[1]) art_prof[1] = d; }
    if (smk_prof.apply > art_prof[0]) art_prof[0] = smk_prof.apply;
#endif
    smk.last = plat_ms();                    /* (the next frame SMK_FRAME_MS after this one ended: the main loop's own time) */
}
static void app_frame_body(void)
{
    static uint32_t last_pct, lit_until, last_ble, last_midi;
    uint32_t i, now = plat_ms(), pct = plat_master() * 100u / 4096u;
    btin_poll();
    MON_SEC(1, input());
    MON_SEC(2, speak());
    {   /* the BPM sync's mode (CC 40 / REC), a tap tempo found, a TAP / ARM landing on its bar line: said */
        static uint8_t mode_seen = 0xFFu, settle; static uint32_t tap_seen, nudge_seen;
        static const char *const MODE[4] = {"OFF", "ARM", "FOLLOW", "AUTO"};
        const uint8_t m = sc_eng.cauto.on ? 3u : sc_bpm_st.mode, landed = sc_bpm_st.nudges != nudge_seen;
        char n[10];
        if (settle < 60u) settle++;          /* (the boot's saved mode posted: not said) */
        if (m != mode_seen) { if (settle >= 60u && !(m == 1u && ui.bpm_wait) && !(m == 0u && mode_seen == 1u && (landed || ui.bpm_wait)))   /* (ARM: said by REC / CLOCK SET) */ app_say("BPM SYNC", MODE[m & 3u]); mode_seen = m; }
        if (sc_bpm_st.tap_x100 != tap_seen) { tap_seen = sc_bpm_st.tap_x100; dec_text(n, (int32_t)(tap_seen / 10u)); app_say("TAP TEMPO", n); }
        if (sc_bpm_st.nudges != nudge_seen) {
            nudge_seen = sc_bpm_st.nudges;
            if (ui.bpm_wait) { ui.bpm_wait = 0; dec_text(n, (int32_t)(sc_eng.clock.bpm_x100 / 10u)); app_say("CLOCK SET", n); }
        }
    }
    {   /* debug (CC 41, off by default): the audio BPM and the clock, said when they move (read-only: the render's);
         * held back 1.5 s after any other message (a TRICK NEXT / NEXT GO is never covered) */
        static uint32_t said = UINT32_MAX;
        static const char *const TIER[3] = {"INT", "MIDI", "AUDIO"};
        const uint32_t lk = sc_bpm_st.lock_x100 / 10u, ck = sc_eng.clock.bpm_x100 / 10u, tr = sc_eng.cauto.tier;
        const uint32_t key = (lk << 16) ^ (ck << 3) ^ (tr << 1) ^ sc_bpm_st.state;
        if (key != said) {
            char a[24] = "BPM ", b[24] = "CLK ";
            if (sc_bpm_st.lock_x100) { char n[10]; dec_text(n, (int32_t)lk); text_cat(a, n); }
            text_cat(a, sc_bpm_st.state == SC_BPM_LOCKED ? " LOCK" : " SEARCH");
            text_cat(b, TIER[tr < 3u ? tr : 0u]); text_cat(b, " ");
            { char n[10]; dec_text(n, (int32_t)ck); text_cat(b, n); }
            if (said != UINT32_MAX && sc_eng.bpm_say && now - ui.say_at < 1500u) goto bpm_later;   /* (tried again next frame) */
            if (said != UINT32_MAX && sc_eng.bpm_say) app_say(a, b);
            said = key;
        bpm_later:;
        }
    }
    for (i = 0; i < NE; i++)                 /* an encoder's light goes out */
        if (ui.turned_at[i] && now - ui.turned_at[i] < 400u && now > lit_until)
            lit_until = ui.turned_at[i] + 300u;
    if (lit_until && now >= lit_until) {
        lit_until = 0;
        ui.redraw = 1;
    }
    if (FM1B_BLE_CENTRAL) {                  /* looking: a device found is named at once (REC connects to it) */
        static int found;
        int n = ui.looking ? btdev_count() : 0, ev;
        btdev_page(ui.looking && !set.ble_off);
        if (n > found && btdev_pick() < n)
            ble_device_say();
        found = n;
        while ((ev = btdev_event()) != BTDEV_NONE)   /* a device connected, given up or lost */
            if (ev == BTDEV_CONNECTED || ev == BTDEV_NO_ANSWER || ev == BTDEV_LOST)
                app_say("DEVICE", btdev_word(ev));
    }
    (void)cpu_poll(now);                     /* (the numbers: the header redraws when hdr_right_key moves) */
    if (midi_count != last_midi) {
        last_midi = midi_count;
        ui.redraw = 1;
    }
    {                                        /* the status lines: redrawn when the clash or the channels change */
        static uint32_t last_sig;
        uint32_t sig = ui.page ? (sc_hud_sig(&sc_router, &sc_eng.clash, sc_eng.clock.tick) ^ 1u)
                               : sc_status_sig(&sc_router, &sc_eng.clash);
        if (sig != last_sig) {
            last_sig = sig;
            ui.redraw = 1;
        }
    }
    {                                        /* the clash said as it moves (buttons or MIDI): its state, a refusal */
        const sc_clash *c = &sc_eng.clash;
        const uint32_t rej = c->rejected;
        if (c->state != ui.clash_state || c->round != ui.clash_round) {
            char t[SC_STATUS_LEN];
            ui.clash_state = c->state;
            ui.clash_round = c->round;
            sc_status_clash(t, c);
            app_say("CLASH", c->state == SC_CLASH_IDLE ? "STOPPED" : t);
        } else if (rej > ui.clash_rej)
            app_say("CLASH", "REFUSED");
        ui.clash_rej = rej;                  /* (a panic clears them: taken as they are) */
    }
    pb_frame();                              /* the bank: a LOAD waiting for room; what it owes the store, when quiet */
    tips_frame(now);                         /* the tutorial: opened once Player1 has settled, slid, sensed */
    rate_free_frame(now);                    /* ECHO RATE let be: the TEMPO SYNC back */
    spk_jack = (uint8_t)(plat_headphones() == 1);   /* (SPEAKER EQ: headphones left alone) */
    if (set_reset_say) {                     /* a saved record was refused: said once */
        set_reset_say = 0;
        app_say("SETTINGS", "RESET");
    }
    if (pct != last_pct || (uint32_t)(plat_ble_connected() | plat_ble_device() << 1) != last_ble ||
        (ui.msg_until && now >= ui.msg_until)) {
        last_pct = pct;
        last_ble = (uint32_t)(plat_ble_connected() | plat_ble_device() << 1);
        if (now >= ui.msg_until)
            ui.msg_until = 0;
        ui.redraw = 1;
    }
    if (sc_ok) {                             /* B3: the meter and CLIP (main loop: the render's counters, read) */
        sc_clip_counts cc = mtr_counts();
        if (sc_clipmon_poll(&sc_mon, &cc, sc_eng.bus.soft, sc_meter_peak(&sc_eng.bus.post), sc_meter_rms(&sc_eng.bus.post),
                            sc_meter_peak(&sc_eng.bus.pre), sc_eng.echo.held, now, MTR_W) && ann_on())
            ann_say("CLIP", 0, ANN_NOW);     /* a hard clip: said at most every SC_CLIP_SAY_MS */
    }
    if (sc_ok && (ui.fx || ui.kill) && (fx_sig() ^ (uint32_t)sc_eng.pre.kill << 28) != ui.fx_sig) {   /* an FX subpage: the engine's state moved */
        ui.fx_sig = fx_sig() ^ (uint32_t)sc_eng.pre.kill << 28;
        ui.redraw = 1;
    }
    if (intro_on()) {                        /* the opening scene owns the screen (HOME's redraw waits for it) */
        intro_frame(now);
        return;
    }
    MON_SEC(3, smk_turn(now));               /* the smoke-out: a frame due (the whole screen again, under it) */
    if (smk.paint && !ui.redraw) MON_SEC(4, smk_paint(now));
    if (ui.redraw) {
        MON_T0();
        ui.redraw = 0;
        draw_in++;
        MON_SEC(11, draw());
        draw_in--;
        MON_MAX(drw);
        if (smk.paint && smk_solid()) smk_solid_frames++;   /* (the swap's pass: the smoke solid, the page's own strips
                                              * were the smoke whole: no second whole screen in the pass, the frame next pass) */
        else if (smk.paint) smk_paint(now);  /* (a page just swapped in: whole under the smoke too) */
    } else if (smk.on) {
        /* (the smoke up: its frames alone draw the header and the VU strip, a frame each; drawn between them the strip
         * flickered, 2026-12-28) */
    } else if (hdr_right_key() != hdr_seen || hdr_owed) {
        MON_T0();
        MON_SEC(12, header(now));            /* its right side alone, or owed */
        MON_MAX(hdr);
    }                         /* its right side alone: the load past CPU_SHOW_PCT (4 times a second), the BPM */
    else if (sc_ok && sc_clipmon_due(&sc_mon, sc_mon_sig, now))
        MON_SEC(5, meter_strip(now));        /* the strip alone, at most 20 times a second */
    MON_SEC(6, stage_turn(now));
    MON_SEC(7, arp_turn(now));
    map_turn(now);
    note_turn(now);
    MON_SEC(8, efx_turn(now));
    MON_SEC(9, gest_turn(now));
    MON_SEC(10, home_turn(now));
}
void app_frame(void)
{
#if defined(APP_MON) && !defined(PLAT_HOST)
    static uint32_t pass_end;                /* (the load monitor: the longest pass, and the longest time out of it in */
    const uint32_t t0 = fm1_ticks();         /*  base's loop, its BT decode included; 0.1 ms) */
    if (pass_end) { const uint32_t d = (t0 - pass_end) / 2400u; if (d > mon.out_max) mon.out_max = d; }
    app_frame_body();
    pass_end = fm1_ticks();
    { const uint32_t d = (pass_end - t0) / 2400u; if (d > mon.pass_max) mon.pass_max = d; }
#else
    app_frame_body();
#endif
}

/* ------------------------------------------------------------ companion --- */
/* the computer's side (fm1.toml companion = true: docs/COMPANION.md): the saved settings are a file a page can
 * download and send back (app.h APP_FILE_OBJS); the platform checks a file whole before it saves it */
int app_file_busy(void) { return sc_ok && !sc_engine_quiet(&sc_eng); }   /* a safe boundary: nothing sounding */

static uint8_t file_restored;            /* the last restore said: 1 settings, 2 settings reset (the companion's file),
                                          * 5 a whole backup (app_backup_restored) */
static void unlocks_kept(void)           /* after a restore: an unlock the record lacked written back (none ever lost) */
{
    if (pb.unlock != pb_unlock || set.npc_unlock != pb_unlock)
        pb_owe |= PB_OWE_BANK | PB_OWE_SET;
}
int app_backup_playing(void)             /* what the player plays, as Bass Something 2's: never a tail, the panic's
                                          * echo clear (the restore panics first, then asks again), or audio coming in */
{
    const sc_clash *cl = &sc_eng.clash;
    const char *what = !(cl->state == SC_CLASH_IDLE || cl->state == SC_CLASH_DONE) ? "A ROUND IS ON"
                     : voice_note >= 0 || !sc_synth_quiet(&sc_eng.synth) ? "A NOTE PLAYS" : 0;
    if (!what)
        return 0;
    app_say("STOP FIRST", what);
    return 1;
}
void app_backup_flush(void) { if (pb_owe) (void)pb_commit(0); }   /* (unsaved knobs stay unsaved: SAVE is the player's) */
void app_backup_hold(int on) { backup_held = (uint8_t)(on != 0); }
void app_backup_restored(void)           /* as at power-on: the settings, the bank, the engine told; the screen from app_ui_init */
{
    backup_held = 0;
    pb_owe = 0;                          /* (anything owed was the old set's) */
    settings_load();
    pb_load();
    unlocks_kept();
    route_post();
    fx_load();
    bpm_sync_post(set.sync3 ^ 3u);
    set_dirty = 0;
    file_restored = 5u;
    ui.redraw = 1;
    app_say("RESTORED", "SETTINGS + PRESETS");
}
void app_file_changed(uint32_t obj)      /* the computer replaced the settings (the companion's only file): use them */
{
    if (obj != OBJ_SETTINGS)
        return;
    settings_load();
    if (pb_unlock || hi_score)               /* (the record's unlocks and high score merged in RAM: written back, none lost) */
        pb_owe |= PB_OWE_SET;
    file_restored = set_reset ? 2u : 1u;
    app_say("RESTORED", set_reset ? "SETTINGS RESET" : "SETTINGS");
    route_post();
    fx_load();
    bpm_sync_post(set.sync3 ^ 3u);
    set_dirty = 0;
    ui.redraw = 1;
}

#ifdef PLAT_HOST
int app_expect(const char *what, int *got)
{
    if (!strcmp(what, "octave"))
        *got = set.octave;
    else if (!strcmp(what, "note"))
        *got = voice_note;
    else if (!strcmp(what, "sc_voices")) {   /* the engine's voices sounding */
        uint32_t k;
        *got = 0;
        for (k = 0; k < SC_VOICES; k++)
            *got += sc_eng.synth.v[k].active;
    } else if (!strcmp(what, "sc_ok"))
        *got = sc_ok;
    else if (!strcmp(what, "sc_cpu2"))       /* sc_cpu2_state: 4 barred */
        *got = (int)sc_cpu2_st.state;
    else if (!strcmp(what, "sc_fx_c2"))      /* the FX bus's jobs ran on CPU2 (1) */
        *got = sc_eng.fx_jobs > 0;
    else if (!strcmp(what, "sc_drops"))      /* renders late since the boot settled (the header's "!n") */
        *got = (int)sc_cpu.x;
    else if (!strcmp(what, "sc_fx_drops"))   /* FX jobs CPU2 dropped, redone on CPU0 */
        *got = (int)sc_eng.fx_drops;
    else if (!strcmp(what, "sc_btin_frames"))  /* Bluetooth-in frames the feeder wrote */
        *got = (int)sc_bt_feed.frames;
    else if (!strcmp(what, "sc_btin_owner"))   /* the core feeding it: 0 CPU0 (fallback/barred), 1 CPU2 */
        *got = (int)sc_bt_feed.owner;
    else if (!strcmp(what, "sc_btin_overruns"))
        *got = (int)sc_bt.overruns;
    else if (!strcmp(what, "sc_btin_underruns"))
        *got = (int)sc_bt.underruns;
#if defined(APP_BT_RECEIVER) && defined(PLAT_HOST)
    else if (!strcmp(what, "bt_ops"))         /* AVRCP ops the app queued (the receiver host sim's stand-in) */
        *got = (int)rx_ops;
    else if (!strcmp(what, "bt_last_op"))     /* the last: 0x44 PLAY, 0x45 STOP, 0x46 PAUSE, 0x4B NEXT */
        *got = rx_last_op;
    else if (!strcmp(what, "bt_next_sent"))   /* v2 turn-handoff NEXTs queued / dropped (no link, no room) */
        *got = (int)bt_next_sent;
    else if (!strcmp(what, "bt_next_drop"))
        *got = (int)bt_next_drop;
    else if (!strcmp(what, "bt_back_sent"))   /* v2 slice 3: BACKs queued / dropped; REWIND presses refused */
        *got = (int)bt_back_sent;
    else if (!strcmp(what, "bt_back_drop"))
        *got = (int)bt_back_drop;
    else if (!strcmp(what, "bt_rew_drop"))
        *got = (int)bt_rew_drop;
    else if (!strcmp(what, "bt_hold"))        /* the hold (scrub.h SC_HOLD_*), its refreshes, busy, the last release */
        *got = bt_hold.st;
    else if (!strcmp(what, "bt_hold_refresh"))
        *got = (int)bt_hold.refreshes;
    else if (!strcmp(what, "bt_hold_busy"))
        *got = (int)bt_hold.busy;
    else if (!strcmp(what, "bt_hold_why"))    /* SC_REL_*: 0 ticks, 1 cancel, 2 link / source, 3 wall cap, 4 let go */
        *got = bt_hold.why;
    else if (!strcmp(what, "bt_hold_rels"))   /* releases the main loop made, all reasons */
        *got = (int)(bt_hold.rel[0] + bt_hold.rel[1] + bt_hold.rel[2] + bt_hold.rel[3] + bt_hold.rel[4]);
    else if (!strcmp(what, "bt_rew_press"))   /* the stand-in CT: presses taken, releases sent */
        *got = (int)rx_hold_press;
    else if (!strcmp(what, "bt_rew_rel"))
        *got = (int)rx_hold_rel;
#endif
    else if (!strcmp(what, "hdr_dub_version"))   /* the header's centre: 1 "DUB VERSION", + 2 its line "PICK SELECTOR" */
        *got = !strcmp(hdr_seen_lab, "DUB VERSION") + 2 * !strcmp(hdr_seen_val, "PICK SELECTOR");
    else if (!strcmp(what, "hdr_left_dub_version"))   /* the header's left: 1 "DUB" over "VERSION" (ARP's dub) */
        *got = !strcmp(hdr_seen_left, "DUB VERSION");
    else if (!strcmp(what, "hdr_dub_clash"))     /* ...1 "DUB CLASH" (the clash page's) */
        *got = !strcmp(hdr_seen_lab, "DUB CLASH");
    else if (!strcmp(what, "smoke"))         /* the smoke-out: 0 off, 1 thickening, 2 swapped (clearing) */
        *got = smk.on ? 1 + (smk.ph == SMK_PH_OUT) : 0;
    else if (!strcmp(what, "smoke_duck"))    /* the engine's smoke-out duck */
        *got = sc_eng.smk_duck;
    else if (!strcmp(what, "stamp_wh"))      /* the stamp's mask: width * 1000 + height */
        *got = in.st.w * 1000 + in.st.h;
    else if (!strcmp(what, "stamp"))         /* the title's version stamp: 0 not yet, 1 slamming, 2 landed (its thud sent) */
        *got = in.st_t0 ? 1 + in.st_hit : 0;
    else if (!strcmp(what, "sfx_hits"))      /* the one-shot voice's synth sfx fired (the slam, GO, the stamp) */
        *got = (int)sc_eng.sfx.hits;
    else if (!strcmp(what, "credits"))       /* the opening credits: 0 off; 1 + the lines in (on the screen) */
        *got = in.cr_on ? 1 + (cr_x(0, in.cr_tf) < 240) + (cr_x(1, in.cr_tf) < 240) : 0;
    else if (!strcmp(what, "bg_rand"))       /* CLASH's venue between clashes (the random pick) */
        *got = ui.bg_rand;
    else if (!strcmp(what, "tubby_fires"))   /* TUBBY DROP (tubby.h): taken; holding now; refused; the last refusal's why */
        *got = (int)sc_eng.tubby.fires;
    else if (!strcmp(what, "tubby_on"))
        *got = sc_eng.tubby.on;
    else if (!strcmp(what, "tubby_refused"))
        *got = (int)sc_eng.tubby.refused;
    else if (!strcmp(what, "sc_btin_quiet"))
        *got = sc_btin_quiet(&sc_bt);
    else if (!strcmp(what, "sc_fallback"))   /* blocks CPU0 rendered: grows while CPU2 is not running */
        *got = sc_eng.fallback_blocks > 0;
    else if (!strcmp(what, "sc_clock_bpm"))  /* the engine clock's tempo, x100 */
        *got = (int)sc_eng.clock.bpm_x100;
    else if (!strcmp(what, "sc_bpm_mode"))   /* bpm.h SC_BPM_DISPLAY / ARM / FOLLOW */
        *got = sc_bpm_st.mode;
    else if (!strcmp(what, "sc_clk_auto"))   /* clkauto.h: AUTO on */
        *got = sc_eng.cauto.on;
    else if (!strcmp(what, "sc_bpm_taps"))   /* the engine's taps in its current run */
        *got = sc_bpm_st.taps;
    else if (!strcmp(what, "sc_rec_led"))    /* REC's LED this frame (1 lit) */
        *got = rec_led() != 0u;
    else if (!strcmp(what, "sc_echo_wwf"))   /* WOW x 100 x 1000 + FLUTTER x 100 */
        *got = (int)(sc_eng.echo.ww * 100.0f + 0.5f) * 1000 + (int)(sc_eng.echo.wf * 100.0f + 0.5f);
    else if (!strcmp(what, "sc_bpm"))        /* the audio BPM's lock (x100; 0: none yet) */
        *got = (int)sc_bpm_st.lock_x100;
    else if (!strcmp(what, "sc_bpm_lock"))   /* bpm.h SC_BPM_SEARCH / SC_BPM_LOCKED */
        *got = sc_bpm_st.state;
    else if (!strcmp(what, "sc_bpm_hold"))   /* bpm.h SC_BPM_HOLD_* (0: listening) */
        *got = sc_bpm_st.hold;
    else if (!strcmp(what, "sc_usb_route"))  /* B5: the platform's route switch (plat_usb_audio_route) */
        *got = sc_eng.usbr.route;
    else if (!strcmp(what, "sc_usb_state"))  /* B5: usbroute.h SC_USBR_* (0 off .. 3 on) */
        *got = sc_eng.usbr.state;
    else if (!strcmp(what, "sc_usb_play"))   /* B5: the platform's playback level set (0..4096) */
        *got = (int)sc_eng.usbr.play_q12;
    else if (!strcmp(what, "sc_usb_in"))     /* B5: the engine's routed input gain (Q15; 16384 = -6 dB) */
        *got = sc_ramp_gain(&sc_eng.usbr.in);
    else if (!strcmp(what, "sc_vcancel"))    /* B6: the vocal cancel asked for (USB route's fold; the Bluetooth fold follows) */
        *got = sc_eng.usbr.vc.want;
    else if (!strcmp(what, "sc_sweep_mode")) /* B4: sweep.h SC_SWEEP_* where it is going (0 off, 1 BP, 2 notch) */
        *got = sc_sweep_target(&sc_eng.sweep);
    else if (!strcmp(what, "sc_sweep_on"))   /* B4: the filter running (0: bypassed, bit-exact) */
        *got = sc_eng.sweep.on;
    else if (!strcmp(what, "sc_mtr_colour")) /* B3: the meter's colour (ui/meter.h SC_MTR_*: 0 green .. 3 hold) */
        *got = sc_mon.colour;
    else if (!strcmp(what, "sc_mtr_pre"))    /* B3: the pre-clip drive indicator's colour */
        *got = sc_mon.pre_colour;
    else if (!strcmp(what, "sc_clip_latched")) /* B3: red latched by a hard clip (2 s) */
        *got = sc_mon.latched;
    else if (!strcmp(what, "sc_clip_says"))  /* B3: "CLIP"s said (rate-limited) */
        *got = (int)sc_mon.says;
    else if (!strcmp(what, "sc_clips"))      /* bus samples past the soft clip (hard full scale) */
        *got = (int)sc_eng.bus.clips;
    else if (!strcmp(what, "sc_post_clips")) /* samples saturated after the clip (the panic declick tail) */
        *got = (int)sc_eng.bus.post_clips;
    else if (!strcmp(what, "sc_pre_peak"))   /* meters (fx.h sc_meter): the sum into the clip, held peak / RMS */
        *got = (int)sc_meter_peak(&sc_eng.bus.pre);
    else if (!strcmp(what, "sc_pre_rms"))
        *got = (int)sc_meter_rms(&sc_eng.bus.pre);
    else if (!strcmp(what, "sc_post_peak"))  /* the engine's output */
        *got = (int)sc_meter_peak(&sc_eng.bus.post);
    else if (!strcmp(what, "sc_post_rms"))
        *got = (int)sc_meter_rms(&sc_eng.bus.post);
    else if (!strcmp(what, "sc_iso_kill"))   /* preamp.h: bands killed (bit per band: SUB 1, BASS 2, MIDS 4, TOPS 8) */
        *got = sc_eng.pre.kill;
    else if (!strcmp(what, "sc_iso_mode"))   /* 0 MOMENTARY, 1 LATCH, 2 SOLO */
        *got = sc_eng.pre.mode;
    else if (!strcmp(what, "sc_iso_on"))     /* the isolator processing (0: bypassed, bit-exact) */
        *got = sc_eng.pre.iso_on;
    else if (!strcmp(what, "sc_hpf"))        /* the HPF position, 0 Flat .. 10 (7.5 kHz) */
        *got = sc_eng.pre.hpf.step;
    else if (!strcmp(what, "sc_hpf_on"))
        *got = sc_eng.pre.hpf.on;
    else if (!strcmp(what, "sc_pre_clamps")) /* preamp input samples clamped at +12 dBFS */
        *got = (int)sc_eng.pre.clamps;
    else if (!strcmp(what, "sc_dry_clips"))  /* dry-block samples saturated summing the sources */
        *got = (int)sc_eng.dry_clips;
    else if (!strcmp(what, "sc_drops"))      /* events dropped: MIDI in, keys */
        *got = (int)(sc_router.in.h.dropped + sc_keys_q.h.dropped);
    else if (!strncmp(what, "sc_mel", 6) && what[6] >= '1' && what[6] <= '4' && !what[7])   /* the synth's FREQ, Q, BREATH, LEVEL */
        *got = sc_eng.synth.p[what[6] - '1'];
    else if (!strcmp(what, "sc_prs")) {     /* the melodica's breath from pressure: its voices' most, 0..127 */
        float m = 0.0f;
        for (uint32_t i = 0; i < SC_VOICES; i++) if (sc_eng.synth.v[i].active && sc_eng.synth.v[i].prs > m) m = sc_eng.synth.v[i].prs;
        *got = (int32_t)(m * 127.0f + 0.5f);
    }
    else if (!strncmp(what, "mel", 3) && what[3] >= '1' && what[3] <= '4' && !what[4])   /* GLO SYNTH's K1..K4 as set */
        *got = ui.mel[what[3] - '1'];
    else if (!strcmp(what, "mel_voice"))     /* GLO SYNTH's voicing: the panel's * 10 + the synth's */
        *got = ui.mel_v * 10 + sc_eng.synth.voice;
    else if (!strncmp(what, "sc_chan", 7))   /* sc_chan0, sc_chan1: a track's channel in the router; sc_follow */
        *got = sc_router.track_chan[atoi(what + 7) % SC_TRACK_COUNT];
    else if (!strcmp(what, "sc_live"))       /* live DAW MIDI: 1 while a port holds it; its refusals; the deals held */
        *got = sc_midi_live(&sc_router);
    else if (!strcmp(what, "sc_live_refused"))
        *got = (int)sc_router.live_refused;
    else if (!strcmp(what, "sc_tips"))       /* the tutorial: 0 closed, else its page in its stage (1-based) */
        *got = ui.tips ? ui.tips_pg + 1 : 0;
    else if (!strcmp(what, "sc_tips_stage")) /* ...its stage: 0 CONNECT, 1 MUSIC, 2 DUB */
        *got = ui.tips_stage;
    else if (!strcmp(what, "sc_echo_sync"))  /* the echo's division as running (0 FREE, 1..6 1/16 .. 1/2) */
        *got = sc_eng.echo.sync;
    else if (!strcmp(what, "sc_se_sync"))    /* TEMPO SYNC as set (the panel's) */
        *got = ui.se_sync;
    else if (!strcmp(what, "sc_echo_held"))  /* the echo's HOLD (a freeze) on: 1 */
        *got = sc_eng.echo.held != 0;
    else if (!strcmp(what, "sc_tips_vis"))   /* ...the footer's rows on the screen (0..42: sliding) */
        *got = ui.tips_vis;
    else if (!strcmp(what, "set_spk"))       /* SPEAKER EQ as set (0 FLAT, 1 BASS+, 2 OFF) */
        *got = set.spk;
    else if (!strncmp(what, "set_spk_k", 9) && what[9] >= '1' && what[9] <= '4' && !what[10])   /* BASS+'s K1..K4 as set */
        *got = (int)spk_k((uint32_t)(what[9] - '1'));
    else if (!strcmp(what, "chord")) {      /* the header names a chord (the keys held): 1 */
        char b[SC_CHORD_LEN];
        *got = keys_chord(b);
    }
    else if (!strcmp(what, "set_vel"))       /* GLO SYNTH's VELOCITY (VC_*: 0 SOFT, 1 NORMAL, 2 HARD, 3 OFF) */
        *got = vcurve();
    else if (!strcmp(what, "call_mute"))     /* GLO GLOBAL K3 CALLOUTS: the setting * 10 + the engine's (0 ON .. 3 BOTH OFF) */
        *got = set.call_mute * 10 + sc_eng.call_mute;
    else if (!strcmp(what, "call_vol"))      /* GLO GLOBAL K4 CALLOUT VOLUME: the setting * 100 + the engine's */
        *got = call_vol() * 100 + sc_eng.call_vol;
    else if (!strcmp(what, "set_usb_off"))   /* USB AUDIO IN as kept (1 off) */
        *got = set.usb_off;
    else if (!strcmp(what, "set_tips_off"))  /* BOOT TIPS as kept (1 off) */
        *got = set.tips_off;
    else if (!strcmp(what, "tips_big"))      /* the tutorial grown (the DUB stage); tips_paints its paints; tips_line1 page n's first line */
        *got = tips_big() && ui.tips_vis;
    else if (!strcmp(what, "tips_paints"))
        *got = (int)tips_big_paints;
    else if (!strcmp(what, "tips_pages"))
        *got = (int)TIPS_PB_N;
    else if (!strcmp(what, "tips_widest"))   /* the widest line's right edge, px */
        *got = (int)tips_widest();
    else if (!strcmp(what, "sc_tips_fit"))   /* the hints' lines all inside the footer (4 px spare): 1 */
        *got = tips_widest() <= 232;
    else if (!strcmp(what, "sc_glo"))        /* GLO's subpage on the main page (0: closed) */
        *got = ui.glo;
    else if (!strcmp(what, "sc_fx"))         /* FX's subpage on the main page (0: closed) */
        *got = ui.fx;
    else if (!strncmp(what, "sc_fxv", 6))    /* sc_fxv0..6: an FX knob's value (CC scale) */
        *got = ui.fxv[atoi(what + 6) % FX_CTLS];
    else if (!strcmp(what, "sc_rv_type"))    /* the reverb's TYPE (0 ROOM .. 4 GATED) */
        *got = sc_eng.reverb.sel;
    else if (!strcmp(what, "sc_ext_level"))  /* the external sources' level (% of unity) */
        *got = (int)q15_pct(sc_eng.ext.target);
    else if (!strcmp(what, "sc_fx_rvsend"))  /* the reverb's send (% of unity) */
        *got = (int)q15_pct(sc_eng.reverb.send.target);
    else if (!strcmp(what, "sc_echo_fbk"))   /* FEEDBACK x 100, then WOW x 100 (wow * 1000 + ...) */
        *got = (int)(sc_eng.echo.fbk * 100.0f + 0.5f) + (int)(sc_eng.echo.ww * 100.0f - 100.0f + 0.5f) * 1000;
    else if (!strcmp(what, "sc_echo_bp"))    /* the echo send's band-pass: Q CC + centre CC x 1000 */
        *got = sc_eng.echo.bp.r + sc_eng.echo.bp.f * 1000;
    else if (!strcmp(what, "sc_rv_bp"))
        *got = sc_eng.reverb.bp.r + sc_eng.reverb.bp.f * 1000;
    else if (!strcmp(what, "sc_eq_lvl"))     /* the bands' EQ levels (Q14): SUB + BASS x 100000 */
        *got = sc_eng.pre.lvl[0] + sc_eng.pre.lvl[1] * 100000;
    else if (!strcmp(what, "sc_int_level"))  /* the internal stream's level (% of unity) */
        *got = (int)q15_pct(sc_eng.intl.target);
    else if (!strcmp(what, "sc_mix"))
        *got = ui.mix;
    else if (!strcmp(what, "sc_rv_level"))   /* its LEVEL (CC scale), THROW held (+128) */
        *got = sc_eng.reverb.level | sc_eng.reverb.thrown << 7;
    else if (!strcmp(what, "sc_echo_mode"))  /* the echo's MODE (0..11), its heads, its spring in */
        *got = sc_eng.echo.mode;
    else if (!strcmp(what, "sc_echo_heads"))
        *got = sc_eng.echo.heads | sc_eng.echo.sp_on << 3;
    else if (!strcmp(what, "sc_echo_push"))
        *got = sc_eng.echo.push | sc_eng.echo.held << 1;
    else if (!strcmp(what, "sc_echo_bass"))  /* BASS / TREBLE, CC scale */
        *got = (int)(sc_eng.echo.bass * 127.0f + 0.5f) | sc_eng.echo.tone << 8;
    else if (!strcmp(what, "sc_fx_echo"))    /* the engine's echo send, siren level, phaser depth (% of unity) */
        *got = (int)q15_pct(sc_eng.echo.send.target);
    else if (!strcmp(what, "sc_fx_siren"))
        *got = !sc_siren_quiet(&sc_eng.dsiren);
    else if (!strcmp(what, "sc_fx_depth"))
        *got = (int)q15_pct(sc_eng.phaser.depth.target);
    else if (!strcmp(what, "sc_kill"))       /* ENV's kill page open; the isolator's killed bands (a bit each) */
        *got = ui.kill;
    else if (!strcmp(what, "sc_iso_kill"))
        *got = sc_eng.pre.kill;
    else if (!strcmp(what, "sc_siren"))      /* LFO's trigger: 0 off, 1 held, 2 latched; + 10 the SIREN bank on the knobs */
        *got = ui.siren + 10 * ui.sir;
    else if (!strcmp(what, "sc_siren_ui"))   /* the panel: TUNE * 1000 + MODE * 100 + RATE * 10 + the switches held */
        *got = ui.sr_tune * 1000 + ui.sr_mode * 100 + ui.sr_rate * 10 + ui.sr_man;
    else if (!strcmp(what, "sc_siren_sync"))  /* the LFO's TEMPO SYNC (0 / 1): the panel's * 10 + the engine's */
        *got = ui.sr_sync * 10 + sc_eng.dsiren.sync;
    else if (!strcmp(what, "sc_siren_lfo"))  /* the LFO's phase, in 256ths of a cycle */
        *got = (int)(sc_eng.dsiren.lfo >> 24);
    else if (!strcmp(what, "sc_siren_eng"))  /* ...as the engine has it (the tone asked for) */
        *got = sc_eng.dsiren.tune * 1000 + sc_eng.dsiren.next * 100 + sc_eng.dsiren.rate * 10 + sc_eng.dsiren.man;
    else if (!strcmp(what, "count"))         /* the match's countdown: the engine's beats left * 10 + the stage's (4: GO!) */
        *got = sc_eng.count_left * 10 + ui.count_up;
    else if (!strcmp(what, "approach"))      /* CLASH's walk-up: on (1); the engine's BASS band level (CC scale) */
        *got = ui.approach * 1000 + ui.approach_lvl[SC_ISO_BASS];
    else if (!strcmp(what, "stage_out"))     /* the NPCs off the stage (not in the match), a bit each */
        *got = stage_out();
    else if (!strcmp(what, "stage_npc"))     /* the one NPC on the stage * 100 + its swap's phase * 10 + its fade's level / 2 */
        *got = ui.stage_npc * 100 + (ui.swap ? ui.swap * 10 + ui.swap_lvl / 2 : 0);
    else if (!strcmp(what, "sc_next_held"))  /* the engine holding side B's round-end NEXT for the swap */
        *got = sc_eng.next_held;
    else if (!strcmp(what, "stage_dx"))      /* the NPCs' places, px from their own (+100 each): Speaker * 1000000 + Selector * 1000 + MC */
        *got = (sc_art_cdx[0] + 100) * 1000000 + (sc_art_cdx[1] + 100) * 1000 + sc_art_cdx[2] + 100;
    else if (!strcmp(what, "stage_cast"))    /* ...the NPCs on it: how many */
        *got = !(stage_out() & 1u) + !(stage_out() & 2u) + !(stage_out() & 4u);
    else if (!strcmp(what, "stage_bg"))      /* CLASH's backdrop: a venue's unpacked (1) * 10 + the NPC whose it is */
        *got = (sc_art_bg_img ? 10 : 0) + stage_bg_npc();
    else if (!strcmp(what, "set_clash_bg"))  /* ...between clashes: the last NPC beaten (kept) */
        *got = set.clash_bg;
    else if (!strcmp(what, "sc_siren_fine")) /* FINE + 21: the panel's * 100 + the engine's */
        *got = (ui.sr_fine + 21) * 100 + sc_eng.dsiren.fine + 21;
    else if (!strcmp(what, "sc_siren_lvl"))  /* LFO's siren: its level knob (CC scale) */
        *got = ui.siren_lvl;
    else if (!strcmp(what, "sc_spring_hpf")) /* the spring send's HPF position (0 FLAT) */
        *got = sc_eng.spring_hpf.step;
    else if (!strcmp(what, "sc_trick"))      /* SEL's deck trick shown: 0 REWIND, 1 NEXT, 2 PULL-UP */
        *got = ui.trick;
    else if (!strcmp(what, "sc_hpf"))        /* the preamp's stepped HPF position (0 FLAT) */
        *got = sc_eng.pre.hpf.step;
    else if (!strcmp(what, "sc_pop"))        /* HOME's popup: its move (gesture.h SC_GM_*, 0 none) */
        *got = ui.pop_up & 1u ? ui.pop.move : 0;
    else if (!strcmp(what, "sc_pop_chain"))  /* ...its HITS shown (0: none: a chain of one) */
        *got = ui.pop_up & 2u ? ui.pop.chain : 0;
    else if (!strcmp(what, "sc_pop_pts"))
        *got = ui.pop.points;
    else if (!strcmp(what, "sc_pop_timing")) /* SC_GT_*: 0 PERFECT, 1 GOOD, 2 LOOSE */
        *got = ui.pop.timing;
    else if (!strcmp(what, "sc_gest_score"))
        *got = (int)sc_gest_st.score;
    else if (!strcmp(what, "sc_gest_refused")) /* CLASH: moves over their cap this round: not scored */
        *got = (int)sc_gest_st.refused;
    else if (!strcmp(what, "sc_gest_spam"))  /* moves again inside the cooldown: not scored */
        *got = (int)sc_gest_st.spam;
    else if (!strcmp(what, "sc_gest_cools"))  /* ...cooldowns started (a move repeated past SC_GEST_REPEAT_MAX) */
        *got = (int)sc_gest_st.cools;
    else if (!strcmp(what, "sc_msg"))        /* the header's message up: its first two letters (0: none) */
        *got = (int32_t)(plat_ms() - ui.msg_until) < 0 ? ui.msg[0][0] << 8 | ui.msg[0][1] : 0;
    else if (!strcmp(what, "sc_home"))       /* the Home scene: 1 on the screen (its paint done), 0 not */
        *got = ui.home_up && ui.home_whole;   /* (Player1's steps' bands after it don't count) */
    else if (!strcmp(what, "sc_home_held"))  /* ...held on STANDING's first frame, waiting for the music: 1 */
        *got = ui.home_held;
    else if (!strcmp(what, "sc_home_pos"))   /* ...Player1's step in SC_HOME_SEQ (0 the walk-in's first; art.h sc_home_next) */
        *got = ui.home_pos;
    else if (!strcmp(what, "intro_ph"))      /* the opening scene's phase (0 off, 1 FADE, 2 WALK .. 6 PLAY, 7 IRIS, 8 black, 9 TITLE, 10 READY, 11 WIPE) */
        *got = in.ph;
    else if (!strcmp(what, "intro_theme"))   /* ...the theme's events played */
        *got = in.th_i;
    else if (!strcmp(what, "sc_home_clip"))  /* ...its clip (art.h sc_home_clip): 0 WALKING_NW, 1 TURNAROUND, 2 STANDING, 3 SITDOWN, 4 SITTING, 5 SIT_PUSHBUTTON */
        *got = sc_home_clip(ui.home_pos);
    else if (!strcmp(what, "sc_audible"))
        *got = sc_engine_audible(&sc_eng);
    else if (!strcmp(what, "sc_follow"))
        *got = sc_router.auto_chan;
    else if (!strcmp(what, "sc_cue_sfx"))     /* callout cues' sfx played (a variant, or a THEN: READY's air horn) */
        *got = (int)sc_eng.co_sfx;
    else if (!strcmp(what, "sc_cue_horn"))    /* the air horn sounding now, as a cue's */
        *got = !sc_sfx_quiet(&sc_eng.cue_sfx) && sc_eng.cue_sfx.p == &sc_sfx_presets[SC_SFX_AIRHORN];
    else if (!strcmp(what, "sc_route_synth"))   /* the synth track's MIDI channel as the router has it */
        *got = sc_router.track_chan[SC_TRACK_SYNTH];
    else if (!strcmp(what, "set_sync3"))      /* the BPM SYNC as kept (XOR 3: 0 AUTO, 1 FOLLOW, 3 OFF) */
        *got = set.sync3;
    else if (!strcmp(what, "set_reset"))     /* the last settings load fell back to defaults */
        *got = set_reset;
    else if (!strcmp(what, "sc_clash"))      /* clash state (clash.h SC_CLASH_*) */
        *got = sc_eng.clash.state;
    else if (!strcmp(what, "sc_clash_side"))  /* the side playing (0 A, 1 B); Clash mode on (CC 118) */
        *got = sc_eng.clash.side;
    else if (!strcmp(what, "sc_clash_chain"))
        *got = sc_eng.clash.cfg.chain;
    else if (!strcmp(what, "sc_tune"))       /* Clash mode's tune (engine.h SC_TUNE_*), its drops and fades back */
        *got = sc_eng.tune;
    else if (!strcmp(what, "sc_tune_falls"))
        *got = (int)sc_eng.tune_falls;
    else if (!strcmp(what, "sc_tune_backs"))
        *got = (int)sc_eng.tune_backs;
    else if (!strcmp(what, "sc_slams"))         /* the DUBPLATE SLAM: taken * 100 + NEXTs it sent */
        *got = sc_eng.slams * 100u + sc_eng.slam_nexts;
    else if (!strcmp(what, "sc_sfx_shots"))     /* the trick sfx's sample one-shots (the backspin) */
        *got = sc_eng.sfx.shots;
    else if (!strcmp(what, "sc_sfx_hits"))      /* ...its synth one-shots (the slam, CC 42's) */
        *got = sc_eng.sfx.hits;
    else if (!strcmp(what, "sc_handoff_req"))   /* v2: gated NEXT requests; the active source (handoff.h SC_SRC_*) */
        *got = (int)sc_eng.handoff.req;
    else if (!strcmp(what, "sc_source"))
        *got = sc_engine_source(&sc_eng);
    else if (!strcmp(what, "sc_scrub_backs"))   /* v2 slice 3: BACK / REWIND accepted, held back, pull-ups, duck */
        *got = (int)sc_eng.scrub.backs;
    else if (!strcmp(what, "sc_scrub_rews"))
        *got = (int)sc_eng.scrub.rewinds;
    else if (!strcmp(what, "sc_scrub_why"))
        *got = sc_eng.scrub.why;
    else if (!strcmp(what, "sc_scrub_pulls"))
        *got = (int)sc_eng.scrub.pulls;
    else if (!strcmp(what, "sc_scrub_duck"))
        *got = sc_eng.scrub.duck;
    else if (!strcmp(what, "sc_btin_duck"))   /* slice 4: the stream's duck ramp target, Q15 */
        *got = sc_bt.duck.target;
    else if (!strcmp(what, "sc_clk_src"))    /* the clock's source (clocksrc.h SC_CLK_*), ticks from other ports */
        *got = sc_eng.csrc.src;
    else if (!strcmp(what, "sc_clk_ignored"))
        *got = (int)sc_eng.csrc.ignored;
    else if (!strcmp(what, "sc_stage"))      /* 1: the clash page's stage view (SEQ) */
        *got = ui.stage;
    else if (!strcmp(what, "sc_stage_frame"))  /* the player's idle step; the NPCs' below */
        *got = ui.cast[SC_ART_PLAYER1].pos;
    else if (!strcmp(what, "sc_stage_speaker"))
        *got = ui.cast[SC_ART_SPEAKER].pos;
    else if (!strcmp(what, "sc_stage_selector"))
        *got = ui.cast[SC_ART_SELECTOR].pos;
    else if (!strcmp(what, "sc_stage_mc"))
        *got = ui.cast[SC_ART_MC].pos;
    else if (!strcmp(what, "bars_dark"))     /* the header's and HUD's see-through faded toward black (0 .. 16 black) */
        *got = ui.bars_dark;
    else if (!strcmp(what, "vs_turn"))       /* the VS bar's big name: 1 Player1's (side A's turn), 2 the NPC's, 0 none */
        *got = vs_turn_drawn;
    else if (!strcmp(what, "smk_solid"))     /* the smoke's frames drawn solid (nothing under them drawn) */
        *got = (int)smk_solid_frames;
    else if (!strcmp(what, "smk_lone_mtr"))  /* the VU strip drawn alone between the smoke's frames (0: only in them) */
        *got = (int)smk_lone_mtr;
    else if (!strcmp(what, "smk_bar_text"))  /* the header's lettering drawn while the smoke was up (0: hidden) */
        *got = (int)smk_bar_text;
    else if (!strcmp(what, "npc_zaps"))      /* the NPCs' ATTACK1 sparks fired */
        *got = (int)npc_zaps;
    else if (!strcmp(what, "cone_kicks"))    /* the cones kicked on the beat (cone_ring: the venues', FOREST SOUND's) */
        *got = cone_kicks;
    else if (!strcmp(what, "cone_flips"))    /* the backdrop's cones' flips (their vibration) */
        *got = (int)cone_flips;
    else if (!strcmp(what, "cone_on"))       /* the cones' lens now: 1 out, 2 in, 0 at rest */
        *got = sc_art_cone_a > 0 ? 1 : sc_art_cone_a < 0 ? 2 : 0;
    else if (!strcmp(what, "pulse_dir"))     /* the last pulse: 1 aimed right (0 left), + 2 Player1's */
        *got = (int)pulse_dirs;
    else if (!strcmp(what, "cam_zoom"))      /* the camera's zoom now, x 100 (100 wide) */
        *got = (int)(6553600u / (uint32_t)sc_art_cam_view(&ui.stage_cam).step);
    else if (!strcmp(what, "sc_stage_shot"))   /* the camera's shot (0 wide, 1 crew, 2 + i: on NPC i); moving: 16 + it */
        *got = ui.stage_cam.to + (ui.stage_cam.from != ui.stage_cam.to ? 16u : 0u);
    else if (!strcmp(what, "sc_stage_clip_p1"))   /* Player1's clip from 6 (its idle; ATTACK1 8, WALK 11, STAND 12) */
        *got = ui.cast[SC_ART_PLAYER1].clip - SC_ART_PLAYER1_IDLE + 6;
    else if (!strcmp(what, "sc_stage_clip_mc"))   /* the MC's clip from 4 (its idle; ATTACK1 5, ATTACK2 6) */
        *got = ui.cast[SC_ART_MC].clip - SC_ART_MC_IDLE + 4;
    else if (!strcmp(what, "npc_clip"))      /* the NPC dubbing's clip: 0 its idle, 1 ATTACK1, 2 ATTACK2 */
        *got = ui.cast[ui.battler % SC_CLASH_CREW].clip - SC_ART_IDLE[ui.battler % SC_CLASH_CREW];
    else if (!strcmp(what, "npc_mel_ups"))   /* the NPC's melodica raised (its phrases) */
        *got = (int)npc_mel_ups;
    else if (!strcmp(what, "npc_mel_wins"))  /* tricks / combos triggered while the melodica played: dropped for it */
        *got = (int)npc_mel_wins;
    else if (!strcmp(what, "npc_combo"))     /* its ATTACK2: 0 none, 1 due (going wide), 2 playing */
        *got = ui.npc_combo;
    else if (!strcmp(what, "npc_atk_fx"))    /* attack effects fired */
        *got = (int)npc_fx_fired;
    else if (!strcmp(what, "npc_hit_fx"))    /* hit sparks on Player1 (its throws landing) */
        *got = (int)npc_hits_fx;
    else if (!strcmp(what, "npc_hurt_dx"))   /* the NPC's knock-back now (px left), + 100 while it flashes */
        *got = ui.npc_hurt_who ? -ui.cast[(ui.npc_hurt_who - 1u) % SC_ART_CHARS].hit_dx + 100 * ui.cast[(ui.npc_hurt_who - 1u) % SC_ART_CHARS].hit_fl : 0;
    else if (!strcmp(what, "atk_tier"))      /* Player1's attack owed (its tier: 0 none) */
        *got = ui.atk_tier;
    else if (!strcmp(what, "p1_atk_fx"))     /* Player1's attack effects fired */
        *got = (int)p1_fx_fired;
    else if (!strcmp(what, "p1_hit_dx"))     /* Player1's knock-back now (px right), + 100 while it flashes */
        *got = ui.cast[SC_ART_PLAYER1].hit_dx + 100 * ui.cast[SC_ART_PLAYER1].hit_fl;
    else if (!strcmp(what, "sc_stage_combo"))  /* Player1's combo: 0 none, 1 zooming in, 2 playing; + 16 x its tier */
        *got = ui.stage_combo + 16u * ui.stage_tier;
    else if (!strcmp(what, "sc_stage_sway"))   /* Player1's footwork phase (0 still, 1..6) */
        *got = ui.stage_sway;
    else if (!strcmp(what, "sc_stage_walk"))   /* Player1's walk-in: px still to go (0: in place) */
        *got = ui.stage_walk;
    else if (!strcmp(what, "music_on"))       /* the music on (HOME sits, the NPCs groove): 1 */
        *got = music_on();
    else if (!strcmp(what, "sc_stage_groove")) /* the crew's groove (1) or their stare-down (0) */
        *got = ui.stage_groove;
    else if (!strcmp(what, "sc_stage_ko"))     /* the NPCs knocked out, a bit each */
        *got = ui.stage_cam.ko;
    else if (!strcmp(what, "sc_stage_pend"))   /* rows of the stage still to be drawn */
        *got = (uint32_t)(ui.stage_pend.y1 > ui.stage_pend.y0 ? ui.stage_pend.y1 - ui.stage_pend.y0 : 0);
    else if (!strcmp(what, "fx_hash")) {     /* the knobs as SAVE would keep them (fx_snap_to), hashed (FNV-1a, 24 bits) */
        fx_rec_t r;
        uint32_t h = 2166136261u, i;
        memset(&r, 0, sizeof r);
        fx_snap_to(&r);
        for (i = 0; i < sizeof r; i++) h = (h ^ ((const uint8_t *)&r)[i]) * 16777619u;
        *got = (int)(h & 0xFFFFFFu);
    } else if (!strcmp(what, "final_turn"))  /* Player1's match win: 1 walking to centre, 3 there, 2 turning; 0 the close-up */
        *got = ui.final_turn;
    else if (!strcmp(what, "p1_stand_box")) {   /* Player1's standing frame on the stage: x0 * 1000 + x1 (y: + 1e6 * y0) */
        const sc_art_rect b = sc_art_box(SC_ART_FRAMES + SC_HOME_STANDING);
        *got = (int)(b.y0 * 1000000 + b.x0 * 1000 + b.x1);
    } else if (!strcmp(what, "p1_cdx"))        /* ...its walk's offset now (px, <= 0) */
        *got = sc_art_p1_cdx;
    else if (!strcmp(what, "sc_stage_p1"))   /* Player1's attack: 0 none, 1 due, 2 playing */
        *got = ui.stage_p1;
    else if (!strcmp(what, "arp"))           /* ARP: 0 off, 1 the player select, 2 an NPC dubbing */
        *got = ui.arp;
    else if (!strcmp(what, "satta"))         /* DUB SATTA: 1 on (ARP's dub with SEL) */
        *got = ui.satta;
    else if (!strcmp(what, "satta_on"))      /* its ear fed (ARP's dub, BT / USB the source) */
        *got = sat.on;
    else if (!strcmp(what, "satta_lock"))    /* a key held */
        *got = sat.locked;
    else if (!strcmp(what, "satta_root"))    /* ...its root (pitch class) */
        *got = sat.root;
    else if (!strcmp(what, "satta_frz"))     /* frozen: the hold bits (satta.h SC_SATTA_H_*) */
        *got = sat.hold_eng | sat.hold_app;
    else if (!strcmp(what, "satta_fed"))     /* render blocks fed */
        *got = (int)sat.fed;
    else if (!strcmp(what, "satta_npc"))     /* the NPC's melodica notes played */
        *got = (int)satta_npc_notes;
    else if (!strcmp(what, "satta_phrase"))  /* the NPC's phrase under way: 0 none, 1 a skank, 2 a solo */
        *got = satn.ph_on ? 1 + satn.ph.kind : 0;
    else if (!strcmp(what, "satta_npc_live"))   /* ...of them sounding now */
        { int c = 0; for (uint32_t k = 0; k < SAT_NOTES; k++) c += satn.note[k] != 0; *got = c; }
    else if (!strcmp(what, "hdr_satta_key_a"))  /* the header's centre: the key A shown ("..KEY A") */
        *got = strstr(hdr_seen_lab, "KEY A") != 0;
    else if (!strcmp(what, "hdr_right_bpm"))   /* the header's right: 1 its label ends "BPM" */
        *got = strlen(hdr_seen_right) >= 3 && !strcmp(hdr_seen_right + strlen(hdr_seen_right) - 3, "BPM");
    else if (!strcmp(what, "hdr_left_dub_satta"))   /* the header's left: 1 "DUB" over "SATTA" */
        *got = !strcmp(hdr_seen_left, "DUB SATTA");
    else if (!strcmp(what, "usb_cap_pk") || !strcmp(what, "out_pk")) {   /* the peaks since the last of these read (24-bit) */
        *got = (uint32_t)(what[0] == 'u' ? cap_pk : out_pk);
        if (what[0] == 'o') cap_pk = out_pk = 0;
    } else if (!strcmp(what, "arp_cur"))       /* ...the carousel's NPC */
        *got = ui.arp_cur;
    else if (!strcmp(what, "npc_fx"))        /* the NPC preset on the knobs (1 + its NPC), 0 the player's */
        *got = ui.npc_fx;
    else if (!strcmp(what, "npc_tricks"))    /* the NPC's tricks played through (side B's, ARP's) */
        *got = (int)npc_tricks;
    else if (!strcmp(what, "sc_page"))       /* 1: the clash page */
        *got = ui.page;
    else if (!strcmp(what, "guide"))         /* the key guide: the keys lit (a bit a key); guide_on its toggles (dub + 2 x CLASH) */
        *got = (int)guide_keys;
    else if (!strcmp(what, "guide_on"))
        *got = ui.guide_dub + 2 * ui.guide_clash + 4 * ui.guide_home;
    else if (!strcmp(what, "guide_mid"))     /* ...lit at the mid level on the panel (plat_lights_mid's, held keys not) */
        *got = (int)(guide_keys & ~ui.keys);
    else if (!strcmp(what, "grind"))
        *got = ui.grind;
    else if (!strcmp(what, "fumbles"))       /* Player1's fumbles; npc_fumbles the NPC's; militant the setup's LEVEL */
        *got = (int)chain_fumbles[0];
    else if (!strcmp(what, "npc_fumbles"))
        *got = (int)chain_fumbles[1];
    else if (!strcmp(what, "npc_fumble_rolls"))
        *got = (int)npc_fumble_rolls;
    else if (!strcmp(what, "militant"))
        *got = ui.militant;
    else if (!strcmp(what, "mega"))          /* FOREST SOUND: 0 off, 1 assembling, 2 its turns */
        *got = ui.mega;
    else if (!strcmp(what, "mega_due"))
        *got = ui.mega_due;
    else if (!strcmp(what, "mega_open"))
        *got = mega_open();
    else if (!strcmp(what, "baton"))
        *got = ui.baton;
    else if (!strcmp(what, "mega_turns"))
        *got = (int)mega_turns;
    else if (!strcmp(what, "mega_overlap"))
        *got = (int)mega_overlap;
    else if (!strcmp(what, "mega_slid"))     /* FOREST SOUND's zoom: the turn's one slid in, the others faded (0..16) */
        *got = mega_slid;
    else if (!strcmp(what, "home_standing")) /* HOME: Player1 on its feet (DUB VISION waits for it) */
        *got = (uint32_t)home_standing();
    else if (!strcmp(what, "sc_clash_cfg_bars"))   /* a volley's bars (MILITANT 32, CHILL 16) */
        *got = sc_eng.clash.cfg.round_ticks / SC_CLASH_BAR;
    else if (!strcmp(what, "note_up"))       /* a popup: 1 up, + its kind x 2 (1 the unlocks, 2 MILITANT's rules) */
        *got = note.up ? 1u | (uint32_t)note.kind << 1 : 0u;
    else if (!strcmp(what, "unl_owed"))      /* the unlocks owed their popup (UNL_*) */
        *got = unl_owed;
    else if (!strcmp(what, "mega_kicks"))    /* FOREST SOUND: the woofers kicked on the beat (mega_latch) */
        *got = mega_kicks;
    else if (!strcmp(what, "mega_cut"))      /* FOREST SOUND's pieces cut from the venues */
        *got = mega_cut_ok;
    else if (!strcmp(what, "bg_tag"))        /* the backdrop buffer's: 1 HOME's, 2 BOOT's, 3 + a venue, 9 the map's */
        *got = home_mem.img_ok;
    else if (!strcmp(what, "dv_a"))          /* DUB VISION's blend 0..32 */
        *got = dv.a;
    else if (!strcmp(what, "p1_home_frame")) {   /* FOREST SOUND's Player1: 1 sat (FM-1), 2 the melodica, 0 neither */
        const uint32_t f = ui.mega ? mega_p1_frame() - SC_ART_FRAMES : 0u;
        *got = !ui.mega ? 0 : f >= SC_HOME_PLAYING ? 2 : f >= SC_HOME_SITTING && f < SC_HOME_SITTING + 4u ? 1 : 0;
    } else if (!strcmp(what, "flip_rt"))       /* the characters mirrored at run time */
        *got = sc_art_flip_rt;
    else if (!strcmp(what, "mega_post"))     /* the stage's backdrop FOREST SOUND's (1), DUB VISION's (2), none */
        *got = sc_art_bg_post == mega_post ? 1 : sc_art_bg_post == dv_post ? 2 : 0;
    else if (!strcmp(what, "fumble_up"))
        *got = ui.fumble_t != 0;
    else if (!strcmp(what, "fb_pts"))
        *got = (int)ui.fb_pts[0];
    else if (!strcmp(what, "npc_mel_pts"))   /* the CLASH NPC's melodica: its points; npc_grind its grind */
        *got = (int)npc_mel_pts;
    else if (!strcmp(what, "npc_grind"))
        *got = ui.npc_grind;
    else if (!strcmp(what, "p1_muted"))      /* side B: keys muted by the NPC's gate; p1_counter the points drained */
        *got = (int)p1_muted;
    else if (!strcmp(what, "p1_counter"))
        *got = (int)p1_counter_pts;
    else if (!strcmp(what, "npc_gate"))
        *got = p1_gated(plat_ms());
    else if (!strcmp(what, "chain_links"))   /* in-key notes that kept the trick chain alive; gest_chain its HITS */
        *got = (int)chain_links;
    else if (!strcmp(what, "gest_chain"))
        *got = sc_gest_st.chain;
    else if (!strcmp(what, "grind_cashed"))
        *got = (int)grind_cashed;
    else if (what[0] == 'l' && what[1] == 'e' && what[2] == 'd' && what[3] == '_' && btn_named(what + 4) < NB) {
        const uint32_t i = btn_named(what + 4);   /* led_<BUTTON>: 2 lit, 1 the mid level, 0 neither (glowing) */
        *got = led_lit >> i & 1u ? 2 : led_mid >> i & 1u ? 1 : 0;
    }
    else if (!strcmp(what, "beat_shift"))    /* the NPC's beat lock: its grid's shift (ticks, 0..23); beat_mass onsets */
        *got = (int)beat_shift;
    else if (!strcmp(what, "beat_mass"))
        *got = (int)beat_mass;
    else if (!strcmp(what, "dv_a"))          /* DUB VISION: its blend now (0..32); dv_frames its frames drawn */
        *got = dv.a;
    else if (!strcmp(what, "dv_frames"))
        *got = (int)dv.frames;
    else if (!strcmp(what, "play_red"))      /* PLAY's light red (the music stopped / paused), 0 green */
        *got = led_play_red;
    else if (!strcmp(what, "grind_pts"))     /* ...the points its notes scored; pop_mel the popup a note's (grade + 1) */
        *got = (int)grind_pts_total;
    else if (!strcmp(what, "pop_mel"))
        *got = ui.pop_mel;
    else if (!strcmp(what, "grind_notes"))
        *got = (int)grind_notes;
    else if (!strcmp(what, "satta_conf"))
        *got = sat.conf;
    else if (!strcmp(what, "smk_tips"))      /* the smoke's tips painted on its black bands */
        *got = (int)smk_tips_shown;
    else if (!strcmp(what, "map"))           /* the Redwoods map: 1 up; map_at its node (0 HOME, n NPC n - 1's camp) */
        *got = ui.map;
    else if (!strcmp(what, "map_at"))
        *got = ui.map_at;
    else if (!strcmp(what, "map_run"))       /* ...Player1 sprinting (its step), 0 still */
        *got = ui.map_step;
    else if (!strcmp(what, "map_pumps"))     /* ...the rigs' cone changes (on the beat while the music plays) */
        *got = (int)map_pumps;
    else if (!strcmp(what, "camp"))          /* the camp CLASH was entered from (its NPC + 1), 0 none */
        *got = ui.camp;
    else if (!strcmp(what, "setup_crew"))    /* the setup's FORMAT (1..3 V 1); setup_max its lock */
        *got = ui.setup_crew;
    else if (!strcmp(what, "setup_max"))
        *got = (int)setup_crew_max();
    else if (!strcmp(what, "sc_vs"))         /* CLASH: the VS bar up; the final card up (+ 16 x its winner: a character, 15 a draw) */
        *got = ui.vs_up;
    else if (!strcmp(what, "sc_final"))
        *got = ui.final_up ? 1 + 16 * (ui.final_who == FINAL_DRAW ? 15 : ui.final_who) : 0;
    else if (!strcmp(what, "sc_npc_hits"))   /* side B's NPC: its tricks scored */
        *got = (int)npc_gest.hits;
    else if (!strcmp(what, "sc_battler"))    /* side B's NPC dubbing (SC_ART_SPEAKER, SELECTOR, MC) */
        *got = ui.battler;
    else if (!strcmp(what, "sc_match_a"))    /* the VS bar's points: the clash's, each side */
        *got = (int)ui.match_score[0];
    else if (!strcmp(what, "sc_match_b"))
        *got = (int)ui.match_score[1];
    else if (!strcmp(what, "setup_slide"))   /* the match setup sliding: 1 in, 2 out (0: at rest, or off) */
        *got = ui.setup_slide;
    else if (!strcmp(what, "setup_y"))       /* ...its top as last drawn (+100) */
        *got = (uint32_t)(ui.setup_y + 100);
    else if (!strcmp(what, "setup"))         /* the match setup: 1 + its row while up, else 0 */
        *got = ui.setup_up ? 1 + (ui.setup_row + SETUP_ROWS - SETUP_FORMAT) % SETUP_ROWS : 0;   /* (FORMAT 1, SONGS 2, MELODICA 3) */
    else if (!strcmp(what, "setup_pick"))    /* ...its picks: NPCs * 10000 + songs * 100 + bars */
        *got = (int)(ui.setup_crew * 10000u + ui.setup_songs * 100u + 16u);
    else if (!strcmp(what, "npc_in"))        /* the clash's NPCs, a bit each (its setup's draw) */
        *got = ui.npc_in;
    else if (!strcmp(what, "npc_n"))         /* ...how many (no NPC drawn twice: the format's count) */
        *got = (ui.npc_in & 1u) + (ui.npc_in >> 1 & 1u) + (ui.npc_in >> 2 & 1u);
    else if (!strcmp(what, "clash_cfg"))     /* the engine's clash: crew * 10000 + the round cap * 100 + bars a volley */
        *got = (int)(sc_eng.clash.cfg.crew * 10000u + sc_eng.clash.cfg.max_rounds * 100u + sc_eng.clash.cfg.round_ticks / SC_CLASH_BAR);
    else if (!strcmp(what, "cont"))          /* CONTINUE?: 1 + the count shown while asked, else 0 */
        *got = ui.cont_up ? 1 + ui.cont_n : 0;
    else if (!strcmp(what, "sc_fx_on"))      /* effects flying now (fx_fire) */
        *got = (int)efx_count();
    else if (!strcmp(what, "sc_clash_over")) /* how it ended: 0 on / abandoned, 1 won, 2 ended at the cap */
        *got = sc_eng.clash.over;
    else if (!strcmp(what, "hiscore"))       /* the high score: RAM's, and the settings record's must agree */
        *got = set.hiscore == hi_score ? (int)hi_score : -1;
    else if (!strcmp(what, "sc_knob_locked")) /* knob turns spent while side B's NPC plays (locked) */
        *got = (int)knob_locked;
    else if (!strcmp(what, "sc_save_refused")) /* SAVE pressed during side B (the NPC's preset up): refused */
        *got = (int)save_refused;
    else if (!strcmp(what, "pb_mode"))       /* the preset bank's screen: 0 shut, 1 BROWSE, 2 NAME, 3 COPY, 4 CONFIRM */
        *got = ui.pb;
    else if (!strcmp(what, "pb_cur"))        /* ...its cursor's slot (0..31) */
        *got = ui.pb_cur;
    else if (!strcmp(what, "file_restored")) /* the last restore the screen confirmed (app_file_changed) */
        *got = file_restored;
    else if (!strcmp(what, "pb_active"))     /* the active slot */
        *got = pb.active;
    else if (!strcmp(what, "pb_used"))       /* the player's slots holding a preset, a bit each */
        *got = (int)pb.used;
    else if (!strcmp(what, "pb_unlock"))     /* the NPCs' presets unlocked, a bit each (RAM: both copies OR'd) */
        *got = pb_unlock & 7u;
    else if (!strcmp(what, "map_p1")) {      /* Tiny PLAYER1's walk: 0 standing, 1 NORTH, 2 SOUTH, 3 SOUTH mirrored (west) */
        uint32_t id;
        int fl;
        int32_t x, y;
        map_where(&x, &y);
        map_p1_at(x, y, &id, &fl);
        *got = id == SC_MAP_P1_STAND ? 0 : id < SC_MAP_P1_SOUTH ? 1 : 2 + fl;
    }
    else if (!strcmp(what, "en_frames"))     /* ENERGY FX: its frames stepped */
        *got = (int)en.frames;
    else if (!strcmp(what, "en_live"))       /* ...its effects on (the last frame) */
        *got = en.live;
    else if (!strcmp(what, "en_lit"))        /* ...its light's box, texels (0: dark) */
        *got = en.lit.x0 < en.lit.x1 ? (en.lit.x1 - en.lit.x0) * (en.lit.y1 - en.lit.y0) : 0;
    else if (!strcmp(what, "efx_on")) {      /* the old effect objects up */
        *got = 0;
        for (uint32_t k = 0; k < SC_ART_FX_MAX; k++) *got += fxo[k].on;
    }
    else if (!strcmp(what, "map_shown")) {   /* the camps' sound systems on the map, a bit each */
        *got = 0;
        for (uint32_t n = 1; n < MAP_NODES; n++) *got |= map_played(n) << (n - 1u);
    }
    else if (!strcmp(what, "camps_played"))  /* the camps played (a whole match each), a bit each (pb_unlock's 4..6) */
        *got = pb_unlock >> MAP_PLAYED & 7u;
    else if (!strcmp(what, "pb_unlock_set")) /* ...the settings' copy */
        *got = set.npc_unlock & 7u;
    else if (!strcmp(what, "pb_owe"))        /* what the store is owed (1 the bank, 2 the settings) */
        *got = pb_owe;
    else if (!strcmp(what, "pb_from_ver"))   /* the last load's bank version (0: none, made anew) */
        *got = pb_from_ver;
    else if (!strcmp(what, "pb_migrated"))   /* ...made from the one saved preset (no bank yet) */
        *got = pb_migrated;
    else if (!strcmp(what, "pb_reset"))      /* ...a bank it could not read (made anew) */
        *got = pb_reset;
    else if (!strcmp(what, "pb_filled"))     /* ...its slots default-filled (a shorter, older preset) */
        *got = (int)pb_filled;
    else if (!strcmp(what, "pb_ro_refused")) /* writes refused on an NPC's slot (read-only) */
        *got = (int)pb_ro_refused;
    else if (!strcmp(what, "pb_lock_refused")) /* loads / copies refused on a locked NPC slot */
        *got = (int)pb_lock_refused;
    else if (!strcmp(what, "pb_loads"))      /* recalls done */
        *got = (int)pb_loads;
    else if (!strncmp(what, "pb_fxv1_", 8) || !strncmp(what, "pb_eq0_", 7) || !strncmp(what, "pb_sync_", 8)
             || !strncmp(what, "pb_name0_", 9)) {   /* slot N's ECHO INTENS, SUB EQ, TEMPO SYNC, its name's first letter */
        const char *u = strrchr(what, '_') + 1;
        const uint32_t sl = (uint32_t)atoi(u) % PB_SLOTS;
        pb_preset q;
        pb_get(sl, &q);
        *got = what[3] == 'f' ? q.fx.fxv[1] : what[3] == 'e' ? q.fx.eq[0] : what[3] == 's' ? q.fx.se_sync : q.name[0];
    }
    else if (!strcmp(what, "sc_npc_rides"))  /* side B: the NPC pulled its echo back (the meter red 3 s) */
        *got = (int32_t)npc_rides;
    else if (!strcmp(what, "sc_npc_fx"))     /* CLASH: the NPC preset on the knobs (1 + SPEAKER / SELECTOR / MC), 0 the player's */
        *got = ui.npc_fx;
    else if (!strcmp(what, "sc_clash_score_a")) /* CLASH: each side's trick points this pair of rounds */
        *got = (int)ui.clash_score[0];
    else if (!strcmp(what, "sc_clash_score_b"))
        *got = (int)ui.clash_score[1];
    else if (!strcmp(what, "sc_clash_rej"))  /* the clash's refusals, its round (0-based), the wins and draws */
        *got = (int)sc_eng.clash.rejected;
    else if (!strcmp(what, "sc_clash_round"))
        *got = sc_eng.clash.round;
    else if (!strncmp(what, "sc_clash_wins", 13))
        *got = sc_eng.clash.wins[atoi(what + 13) & 1];
    else if (!strcmp(what, "sc_clash_draws"))
        *got = sc_eng.clash.draws;
    else if (!strcmp(what, "sc_quiet"))
        *got = sc_engine_quiet(&sc_eng);
    else if (!strcmp(what, "dirty"))
        *got = set_dirty || fx_unsaved();
    else if (!strcmp(what, "vel"))           /* the last key's velocity and pressure */
        *got = ui.vel[ui.last_key];
    else if (!strcmp(what, "prs"))
        *got = ui.prs[ui.last_key];
    else if (!strncmp(what, "turns", 5))    /* turnsN: encoder N's count (plat.h EN_*) */
        *got = ui.turns[atoi(what + 5) % NE];
    else
        return 0;
    return 1;
}
/* btin tone AMP: the paced tone feeds the Bluetooth input (AMP 1..32767, from now); btin off: the source stops
 * (the ring drains and the input fades out, an underrun). */
void app_host_reboot(void)                /* the bank's RAM forgotten (the store kept): its unlocks only from the store */
{
    pb_unlock = 0; pb_owe = 0; pb_load_to = 0;
    pb_ro_refused = pb_lock_refused = pb_loads = 0;
    ui.pb = 0; ui.save_t = 0;
    ui.tips = ui.tips_done = ui.tips_vis = ui.tips_stage = 0;   /* (the tutorial: owed again) */
}
int app_host_cmd(const char *cmd, const char *a, const char *b, const char *c, const char *d)
{
    (void)c; (void)d;
#ifdef APP_BT_RECEIVER
    if (!strcmp(cmd, "btrx")) {              /* btrx CONNECTED STREAMING [FULL]: the stand-in source's state (0 / 1 each) */
        rx_fake_conn = (uint8_t)(atoi(a) != 0);
        rx_fake_stream = (uint8_t)(atoi(b) != 0);
        rx_fake_full = (uint8_t)(c && atoi(c) != 0);
        return 1;
    }
#endif
    if (!strcmp(cmd, "fx")) {                /* fx KIND X0,Y0 X1,Y1 MS[,FLIP[,SCREEN]]: an effect fired (the effects' tests) */
        int x0 = 0, y0 = 0, x1 = 0, y1 = 0, ms = 0, fl = 0, sc = 0;
        sscanf(b, "%d,%d", &x0, &y0); sscanf(c, "%d,%d", &x1, &y1); sscanf(d, "%d,%d,%d", &ms, &fl, &sc);
        return efx_fire((uint32_t)atoi(a), x0, y0, x1, y1, (uint32_t)ms, fl, sc) >= 0 || 1;
    }
    if (!strcmp(cmd, "judge")) {             /* judge N: every round's verdict set (0 by the scores, 1 Player1, 2 the NPC, 3 draw) */
        judge_host = (uint8_t)atoi(a);
        return 1;
    }
    if (!strcmp(cmd, "hiscore")) {           /* hiscore N: the high score in RAM (the title's layout tests: big numbers) */
        hi_score = (uint32_t)atoi(a);
        return 1;
    }
    if (!strcmp(cmd, "clash_pts")) {         /* clash_pts N: Player1's points on the VS bar (the high score's tests) */
        ui.match_score[0] = (uint32_t)atoi(a);
        return 1;
    }
    if (!strcmp(cmd, "approach")) {          /* approach off|on: CLASH's walk-up (the scripts that test other things: off) */
        approach_off = !strcmp(a, "off");
        return 1;
    }
    if (!strcmp(cmd, "camp_played")) {       /* camp_played N: a whole match played at camp N (its sound system shown) */
        pb_camp_played((uint32_t)atoi(a));
        return 1;
    }
    if (!strcmp(cmd, "mega_next")) {         /* mega_next: FOREST SOUND's turn passed on now (its bars skewed one turn) */
        ui.mega_n = (uint16_t)(ui.mega_n + MEGA_TURN_BARS);
        return 1;
    }
    if (!strcmp(cmd, "mega_skip")) {         /* mega_skip: FOREST SOUND's assembly over (its clock skewed past it) */
        ui.mega_t -= MEGA_IN_MS + MEGA_FADE_MS;
        return 1;
    }
    if (!strcmp(cmd, "npc_mel_next")) {      /* npc_mel_next: the NPC's next bar line starts a melodica phrase (no dice) */
        npc_mel_force = 1;
        return 1;
    }
    if (!strcmp(cmd, "npc_lost")) {          /* npc_lost N: NPC N lost a round in a clash (the crew's last: FOREST SOUND owed) */
        npc_lost((uint32_t)atoi(a));
        return 1;
    }
    if (!strcmp(cmd, "npc_beaten")) {        /* npc_beaten N: NPC N beaten, as a knock-out (its unlock, CLASH's backdrop) */
        pb_npc_beaten((uint32_t)atoi(a));
        return 1;
    }
    if (!strcmp(cmd, "intro")) {             /* intro: the opening scene from its start, as at power-on (the tests boot to HOME) */
        intro_start(plat_ms());
        return 1;
    }
    if (!strcmp(cmd, "clash")) {             /* clash CMD [ARG]: a clash command (clash.h SC_CLASH_*) as the page sends it */
        sc_event e = sc_hud_event(0xFFu);
        e.d1 = (uint8_t)atoi(a); e.d2 = (uint8_t)(b ? atoi(b) : 0);
        clash_send(e);
        return 1;
    }
    if (!strcmp(cmd, "bgrand")) { bg_host = (uint8_t)(a && atoi(a) != 0); return 1; }   /* bgrand 1: the venue at random */
    if (!strcmp(cmd, "map")) { map_host = (uint8_t)(a && atoi(a) != 0); return 1; }   /* map 1: HOME's SEQ to the map */
    if (!strcmp(cmd, "smoke")) { smk_host = (uint8_t)(a && atoi(a) != 0); return 1; }
    if (!strcmp(cmd, "smkskew")) { smk_skew = (uint32_t)atoi(a); return 1; }   /* smkskew MS: the smoke's stamp ahead (smoke.txt) */   /* smoke 1: the smoke-out on (smoke.txt) */
    if (!strcmp(cmd, "pbank")) {             /* pbank wipe: no bank (as before it, the one saved preset only);
                                              * pbank old RS: the bank rewritten as an older firmware's, RS bytes a preset */
        static uint8_t o[sizeof pb];
        if (!strcmp(a, "wipe")) { plat_store_save(OBJ_PRESETS, o, 0); return 1; }
        if (!strcmp(a, "fresh")) {           /* pbank fresh: a fresh install's (no settings, no bank, the shipped presets) */
            plat_store_save(OBJ_PRESETS, o, 0), plat_store_save(OBJ_SETTINGS, o, 0);
            pb_ship_on = 1;
            return 1;
        }
        if (!strcmp(a, "relock")) return pb_relock() == 0;   /* pbank relock: no NPC beaten (written now) */
        if (!strcmp(a, "unlock") && b) {     /* pbank unlock N: NPC N's preset unlocked, as a KO does (written now) */
            pb_unlock |= (uint8_t)(1u << (atoi(b) % (int)PB_NPCS));
            return pb_commit(PB_OWE_BANK | PB_OWE_SET) == 0;
        }
        if (!strcmp(a, "old")) {
            const uint32_t rs = (uint32_t)atoi(b);
            uint32_t i;
            pbank_t h = pb;
            if (rs < 1u || rs > sizeof(pb_preset)) return 0;
            h.version = 0; h.rec_size = (uint16_t)rs;
            memcpy(o, &h, PB_HDR);
            for (i = 0; i < PB_USER; i++) memcpy(o + PB_HDR + i * rs, &pb.p[i], rs);
            plat_store_save(OBJ_PRESETS, o, PB_HDR + PB_USER * rs);
            return 1;
        }
        return 0;
    }
    if (strcmp(cmd, "btin")) return 0;
    if (!strcmp(a, "tone")) {
        int amp = atoi(b);
        sc_bt_tone.amp = (int16_t)(amp < 1 ? 1 : amp > 32767 ? 32767 : amp);
        sc_bt_tone.budget = 0; sc_bt_tone_ms = plat_ms(); sc_bt_tone_rem = 0; sc_bt_tone_on = 1;
        sc_bt_feed.pull = sc_btin_tone_pull; sc_bt_feed.ctx = &sc_bt_tone;   /* main loop: the feeder's own thread */
    } else if (!strcmp(a, "off")) {
        sc_bt_tone_on = 0; sc_bt_feed.pull = 0;
    } else
        return 0;
    return 1;
}
#endif
