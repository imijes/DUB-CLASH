/* SPDX-License-Identifier: MPL-2.0 */
/* Soundclash's AVRCP transport for the A2DP sink (docs/BT_SBC_LIFT.md, AVRCP slice): PLAY / STOP / PAUSE as AV/C
 * PASS THROUGH commands to the connected source, written for Soundclash beside the donor's br_avrcp_poll pattern
 * (FM-1 Audio Router v0.7.2), which sent only PAUSE for its multipoint switch.
 *   plat_bt_receiver_transport(op)   the app's main loop: op PLAT_BT_PLAY 0x44, _STOP 0x45, _PAUSE 0x46, _NEXT 0x4B
 *                                    (FORWARD: Clash mode v2's turn handoff, engine/handoff.h), _BACK 0x4C -> 1 queued
 *   plat_bt_receiver_hold(op, press) the main loop: _REWIND 0x48 held (engine/scrub.h). A press goes through the ring
 *                                    as a press alone (its drops apply; the app repeats it inside the TG's hold
 *                                    timeout); the release is latched apart (bra.rel): never dropped for room or
 *                                    age, sent once any press queued ahead of it is out; no link: forgotten (the TG
 *                                    times the hold out). A press while a release waits is refused
 *   bra_poll()                       br_avrcp_poll (the Bluetooth foreground, CPU0): each tap as a press + release
 * A 4-entry SPSC ring; a repeat of the newest queued op coalesces; a full ring, or an op not sent within 1 s (no AVRCP
 * channel yet), is dropped and counted. Never the audio interrupt. bra_poll also opens AVCTP (PSM 0x17, local CID
 * 67) 1 s after the link is secure if the source has not, once per link, as the donor's br_avrcp_poll did. Included
 * by bt_receiver_link.c in single-link builds (multipoint keeps the donor's br_avrcp_poll). */
#define BRA_Q 4u
#define BRA_STALE_MS 1000u
static struct {
    uint8_t op[BRA_Q];
    uint32_t at[BRA_Q];
    volatile uint8_t w, r;                         /* w: the app (main loop), r: br_avrcp_poll */
    uint32_t sent, dropped;
    uint8_t ready, notes;                          /* the channel's last state (logged on change); lines this link */
    uint32_t accepted, refused;                    /* PASS THROUGH answers: ACCEPTED (0x09), anything else */
    volatile uint8_t rel;                          /* a latched hold release (its op), 0: none (app sets, poll clears) */
    uint32_t released, rel_lost;                   /* hold releases sent; forgotten with no link */
} bra;
/* the radio's log (fm1_remote.py log, its last 32 lines), main loop only: each AVRCP event, at most 48 lines a link (iOS sends a few
 * commands of its own at connect) so a chatty source cannot flood it */
static void bra_hex(char *q, uint32_t v) { static const char h[] = "0123456789ABCDEF"; q[0] = h[v >> 4 & 15u]; q[1] = h[v & 15u]; }
static void bra_note(const char *what, uint32_t a, uint32_t b)
{
    char line[48];
    uint32_t i = 0;
    if (bra.notes >= 48u)
        return;
    /* "N AVRCP ...": a rolling digit first, because shim_log folds a line into the one before when their first 5
     * characters match (base device/radio.c), keeping only the newest. Every AVRCP line would fold into one */
    line[i++] = (char)('0' + bra.notes % 10u);
    line[i++] = ' ';
    bra.notes++;
    if (what[0] == 'B' && what[1] == 'T' && what[2] == ' ')
        what += 3;                                 /* (the digit replaces "BT ": the line stays short) */
    while (*what && i < 36u)
        line[i++] = *what++;
    line[i++] = ' '; bra_hex(line + i, a); i += 2;
    line[i++] = ' '; bra_hex(line + i, b >> 8); bra_hex(line + i + 2, b); i += 4;
    line[i] = 0;
    shim_log(line);
}
static void bra_rsp(uint32_t code) { if (code == 0x09u) bra.accepted++; else bra.refused++; }
static int bra_put(unsigned op)
{
    uint8_t w = bra.w, r = bra.r;
    if (w != r && bra.op[(uint8_t)(w - 1u) % BRA_Q] == op)
        return 1;                                  /* the same op already waits */
    if ((uint8_t)(w - r) >= BRA_Q) {
        bra.dropped++;
        return 0;
    }
    bra.op[w % BRA_Q] = (uint8_t)op;
    bra.at[w % BRA_Q] = fm1_ms;
    __asm__ volatile("" ::: "memory");             /* the slot before the index */
    bra.w = (uint8_t)(w + 1u);
    return 1;
}
int plat_bt_receiver_transport(unsigned op)
{
    if (op != 0x44u && op != 0x45u && op != 0x46u && op != 0x4Bu && op != 0x4Cu)
        return 0;
    return bra_put(op);
}
int plat_bt_receiver_hold(unsigned op, int press)
{
    if (op != 0x48u)                               /* REWIND only: in the ring 0x48 is always a press alone */
        return 0;
    if (!press) {
        bra.rel = (uint8_t)op;
        return 1;
    }
    return bra.rel ? 0 : bra_put(op);
}
uint32_t plat_bt_receiver_transport_sent(void) { return bra.sent; }
uint32_t plat_bt_receiver_transport_dropped(void) { return bra.dropped; }
static void bra_send(uint8_t id)                   /* AVCTP single command, AV/C CONTROL, panel subunit, PASS THROUGH */
{
    uint8_t out[8];
    out[0] = (uint8_t)((brc.label++ & 15u) << 4); out[1] = 0x11; out[2] = 0x0e;   /* label, C, PID 0x110E (AVRCP) */
    out[3] = 0; out[4] = 0x48; out[5] = 0x7c; out[6] = id; out[7] = 0;            /* CONTROL, panel, PASS THROUGH */
    br_send(3, out, 8);
}
static void bra_poll(void)
{
    uint8_t ready = (uint8_t)(brc.ch[3].remote && brc.ch[3].cfg_in && brc.ch[3].cfg_out);
    if (!brl.encrypted)
        bra.notes = 0;                             /* a new link logs afresh */
    if (ready != bra.ready) {
        bra.ready = ready;
        bra_note(ready ? "BT AVRCP ready mtu" : "BT AVRCP down", ready ? brc.ch[3].mtu >> 8 : 0, brc.ch[3].mtu);
    }
    if (bra.rel && (!brl.encrypted || brl.closing)) {
        bra.rel_lost++;                            /* no link: the TG ends the hold on its own timeout */
        bra_note("BT AVRCP rel lost", bra.rel | 0x80u, bra.rel_lost);
        bra.rel = 0;
    }
    if (!brl.encrypted || !brl.setup || brl.closing || brl.reconnect_hold || !brc.profile_ready)
        return;
    /* our own open only if the source has not opened AVRCP by 3 s after the link is secure (iOS opens its own: a
     * crossed open is answered "no resources" or ignored, below) */
    if (!brc.ch[3].remote && !brc.avrcp_sent && fm1_ms - brl.secure_at >= 3000u) {
        uint8_t out[16], id = (uint8_t)(brc.id + 1u);
        if (!id)
            id = 1;
        if (BTR_SEND(out, bl_conn_req(out, id, 0x17, 67)))
            brc.id = brc.avrcp_id = id, brc.avrcp_sent = 1, bra_note("BT AVRCP out open", id, 0x17);
    }
    while (bra.r != bra.w) {
        uint8_t k = bra.r % BRA_Q, op = bra.op[k];
        if (fm1_ms - bra.at[k] >= BRA_STALE_MS || !brl.encrypted || brl.closing) {
            bra.dropped++;                         /* stale or no link: never sent late */
            bra_note(ready ? "BT AVRCP drop stale" : "BT AVRCP drop no channel", op, bra.dropped);
        } else if (!brc.ch[3].cfg_in || !brc.ch[3].cfg_out || !BTR_ROOM(2)) {
            return;                                /* the channel is not up yet, or no TX room: next pass */
        } else {
            bra_send(op);                          /* press, then release (0x80): two labelled transactions */
            bra_note("BT AVRCP tx press", op, (brc.label - 1u) & 15u);    /* op id, the AVCTP label */
            if (op != 0x48u) {                     /* a held op's press goes alone; its release is bra.rel's */
                bra_send((uint8_t)(op | 0x80u));
                bra_note("BT AVRCP tx release", op | 0x80u, (brc.label - 1u) & 15u);
            }
            bra.sent++;
        }
        __asm__ volatile("" ::: "memory");
        bra.r = (uint8_t)(bra.r + 1u);
    }
    if (bra.rel && brc.ch[3].cfg_in && brc.ch[3].cfg_out && BTR_ROOM(1)) {   /* the presses ahead are out: release */
        uint8_t op = bra.rel;
        bra_send((uint8_t)(op | 0x80u));
        bra_note("BT AVRCP tx hold release", op | 0x80u, (brc.label - 1u) & 15u);
        bra.released++;
        __asm__ volatile("" ::: "memory");
        bra.rel = 0;
    }
}
