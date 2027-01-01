/* SPDX-License-Identifier: MPL-2.0 */
/* DUB CLASH's replacement for the donor's bt/br/bt_receiver_pcm.c (FM-1 Audio Router v0.7.2, db71f370): SBC only,
 * 44.1 or 48 kHz (48 read down to 44.1 by the app's ASRC, asrc.h SC_ASRC_48K). No btr_pcm ring (8-32 KiB), no btr_output (16 KiB), no BTR_FIR_44/BTR_FIR_48 (24,960 B), no CPU2
 * resampler: each decoded SBC frame goes straight to the app (plat.h app_bt_pcm -> DUB CLASH sc_btin_write into
 * sc_btin_buf, PLAT_POOL), which owns the ring, the clock-drift correction (app/engine/asrc.h) and the mix.
 * Runs where btr_decode runs: the Bluetooth foreground on CPU0 (APP_BT_SBC_CPU2 and APP_BT_RESAMPLE_CPU2 off), so the
 * ring's writer and the render share a core. Lifted beside the donor's bt/br/bt_receiver_* set (docs/BT_SBC_LIFT.md). */
#include "bt_receiver.h"
static volatile struct btr_counters btr_stats;     /* (the donor's diagnostics read packets / frames / errors here) */
void btr_audio_reset(uint32_t rate)                /* a new or dropped stream: nothing to flush here, the app's */
{                                                  /* reader fades a starved ring out and back in without a click */
    app_bt_rate(rate);                             /* 44.1 or 48 kHz: the app's reader (asrc.h) takes 48 down to 44.1 */
}
static void btr_pcm_put(const int16_t *p, uint32_t frames)   /* bt_receiver_media.c btr_decode: <= 128 frames */
{
    if (app_bt_pcm(p, frames) < frames) btr_stats.overruns++;
}
