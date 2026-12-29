/* SPDX-License-Identifier: MPL-2.0 */
/* Receiver backend of bt_own_audio.c. Classic only: BLE advertising stays off. */
/* DUB CLASH (lifted from FM-1 Audio Router v0.7.2, db71f370; docs/BT_SBC_LIFT.md): SBC only, 44.1 kHz only, decode on
 * CPU0. Marked edits: BLE stays as the app set it (BLE MIDI beside the sink, as base's source role does), no CPU2 /
 * aptX / LDAC / AAC polls, no multipoint, no plat_bt_receiver_mix / _graphs / _preference / _codecs. */
#undef BTI_RING
#define BTI_RING 32u
#include "bt_audio.h"
#include "bta_mem.c"
static int own_bt_trims(struct ble_rf_trims *t) {*t=OWN_TRIMS;fm1_rf_cal_on=1;return 1;}
#define BTI_RADIO_TRIMS own_bt_trims
#include "bt_inq.c"
#pragma pop_macro("FELUCCA_CDC")
#include "../bt/br/bt_receiver_ui.h"
static void own_bta_load(void)
{
    memcpy(bta.own,own.bta_own,6);bta.own_set=own.bta_own_set;
    memcpy(bta.mem,own.bta_mem,sizeof bta.mem);bta.nmem=own.bta_nmem<=BTA_MEMS?own.bta_nmem:0;
}
static void own_bta_keep(void)
{
    if(!bta.key_new)return;bta.key_new=0;
    memcpy(own.bta_own,bta.own,6);own.bta_own_set=bta.own_set;memcpy(own.bta_mem,bta.mem,sizeof bta.mem);own.bta_nmem=bta.nmem;own_dirty=1;
}
static void own_bta_poll(void) {
    bp_poll();                                     /* DUB CLASH: CPU0 decode only (no _cpu2 / codec polls) */
}
int plat_bt_receiver_on(int on)
{
    if(on) {
        ble_start();                               /* DUB CLASH: was plat_ble_enable(0);ble_start(): BLE MIDI stays up */
        if(!own_bta_attached) {uint32_t f=irq_save();fm1_guard_unlock_top();bti_attach();fm1_guard_lock_top();irq_restore(f);own_bta_attached=1;}
        if(!brl.on){br_reset();br_retry_at=fm1_ms+3000;br_retry_index=0;brl.reconnect_hold=0;brl.on=1;brl.pairing=0;br_listen();}
        return bti_busy()?0:-1;
    }
    if(brl.on){brl.on=0;brl.pairing=0;br_drop(1,BR_FAIL_USER,0);}
    return 0;
}
void plat_bt_receiver_pair(int on)
{
    br_pair(on);
}
int plat_bt_receiver_pairing(void) {
    return brl.on&&brl.pairing;
}
int plat_bt_receiver_connected(void) {
    for(unsigned i=0;i<BR_LINKS;i++)if(br_links[i].on && !br_links[i].closing && br_links[i].encrypted &&
        br_links[i].setup && br_links[i].phase==BR_LINKED)return 1;
    return 0;
}
int plat_bt_receiver_codec(void)
{
    unsigned selected=0;
    const struct btr_profile *profile=&br_channels[selected].profile;
    if(!plat_bt_receiver_connected() || profile->state==BTR_IDLE)return PLAT_BT_CODEC_NONE;
    return profile->codec==BTR_CODEC_SBC?PLAT_BT_CODEC_SBC:
        PLAT_BT_CODEC_NONE;                        /* DUB CLASH: SBC only */
}
/* DUB CLASH: no plat_bt_receiver_graphs / plat_bt_receiver_mix (the app owns the ring and the mix) */
int plat_bt_receiver_streaming(void)              /* DUB CLASH: AVDTP STREAMING, the only truth for the UI */
{
    return plat_bt_receiver_connected() && br_channels[0].profile.state==BTR_STREAMING;
}
uint32_t plat_bt_receiver_lost(void)              /* DUB CLASH: the app's debug stats (checklist §2) */
{
    return btr_stats.gaps+btr_stats.malformed+btr_stats.decoder_errors+BTR_RX_DROPPED();
}
void plat_bt_receiver_lost_parts(uint32_t v[3])  /* DUB CLASH dev (app.c APP_MON): the stream's sequence gaps, the
                                                   * ingress ring's drops, malformed + decoder errors */
{
    v[0]=btr_stats.gaps; v[1]=BTR_RX_DROPPED(); v[2]=btr_stats.malformed+btr_stats.decoder_errors;
}
static int own_bta_feed(const int32_t *o,uint32_t n) {(void)o;(void)n;return 0;}
static int bta_frame(const uint8_t *p,uint32_t n) {(void)p;(void)n;return 0;}
int plat_bta_job_pending(void) {return 0;}
void plat_bta_job(void) {}
void plat_bta_job_keep(int on) {(void)on;}
uint32_t plat_bta_job_inline(void) {return 0;}

/* DUB CLASH: no plat_bt_receiver_preference / plat_bt_receiver_codecs (SBC only) */
