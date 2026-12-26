// SPDX-License-Identifier: MPL-2.0
#include "usbroute.h"
#include "hot.h"

void sc_usbroute_init(sc_usbroute *r)
{
    sc_ramp_set(&r->in, 0); r->left = 0; r->play_q12 = 4096u; r->want = 0; r->state = SC_USBR_OFF; r->route = 0; r->ons = 0; r->hush = 0; r->mute = 0;
    sc_vcancel_init(&r->vc);
}

void sc_usbroute_block(sc_usbroute *r, uint32_t n)
{
    switch (r->state) {
    case SC_USBR_OFF:
        if (r->want) { r->state = SC_USBR_PLAY_DOWN; r->left = SC_USBR_FADE; }
        break;
    case SC_USBR_PLAY_UP:                      // asked again on the way back: down from where it is
        if (r->want) { r->state = SC_USBR_PLAY_DOWN; r->left = SC_USBR_FADE - r->left; }
        break;
    case SC_USBR_IN_UP: case SC_USBR_ON:
        if (!r->want) { r->state = SC_USBR_IN_DOWN; sc_ramp_to(&r->in, 0, SC_USBR_FADE); }
        else if (r->state == SC_USBR_IN_UP && sc_ramp_done(&r->in)) r->state = SC_USBR_ON;
        break;
    case SC_USBR_IN_DOWN:
        if (r->want) { r->state = SC_USBR_IN_UP; sc_ramp_to(&r->in, SC_USBR_LEVEL, SC_USBR_FADE); }
        else if (sc_ramp_done(&r->in)) { r->state = SC_USBR_PLAY_UP; r->left = SC_USBR_FADE; r->route = 0; }
        break;
    default: break;
    }
    if (r->state == SC_USBR_PLAY_DOWN) {       // the platform's playback falls a block at a time
        if (!r->want) { r->state = SC_USBR_PLAY_UP; r->left = SC_USBR_FADE - r->left; }
        else {
            r->left = r->left > n ? r->left - n : 0;
            if (!r->left) { r->state = SC_USBR_IN_UP; r->route = 1; r->ons++; r->hush = 0; sc_ramp_to(&r->in, SC_USBR_LEVEL, SC_USBR_FADE); }
        }
    }
    if (r->state == SC_USBR_PLAY_UP) {         // and rises again once the route has closed
        r->left = r->left > n ? r->left - n : 0;
        if (!r->left) r->state = SC_USBR_OFF;
    }
    r->play_q12 = r->mute ? 0u : r->state == SC_USBR_PLAY_DOWN ? 4096u * r->left / SC_USBR_FADE
                : r->state == SC_USBR_PLAY_UP ? 4096u * (SC_USBR_FADE - r->left) / SC_USBR_FADE
                : r->route ? 0u : 4096u;
}

void sc_usbroute_fold(sc_usbroute *r, const int32_t *lr, int16_t *mono, uint32_t n)   // off: sat16((L + R) >> 9) as before
{
    int16_t pk = 0;
    for (uint32_t i = 0; i < n; i++) {
        mono[i] = sc_sat16(sc_vcancel_fold(&r->vc, lr[2 * i], lr[2 * i + 1]) >> 8);
        const int16_t a = mono[i] < 0 ? (int16_t)-(mono[i] + 1) : mono[i]; if (a > pk) pk = a;
    }
    r->hush = pk >= SC_USBR_HUSH_LSB ? 0 : r->hush + n < r->hush ? 0xFFFFFFFFu : r->hush + n;   // live MIDI's priority (engine.c)
}

void sc_usbroute_panic(sc_usbroute *r)
{
    r->want = 0; sc_ramp_set(&r->in, 0);
    if (r->route) { r->state = SC_USBR_PLAY_UP; r->left = SC_USBR_FADE; r->route = 0; }
}

SC_HOT void sc_usbroute_mix(sc_usbroute *r, const int16_t *src, int16_t *dry, uint32_t n, uint32_t *clips)
{
    // closed, or no frames yet (the route opened this render takes the next): the ramp holds, so the first frames
    // in start from 0
    if (!src || (!r->in.target && sc_ramp_done(&r->in))) return;
    for (uint32_t i = 0; i < n; i++) sc_add_sat(&dry[i], sc_mul_q15(src[i], sc_ramp_next(&r->in)), clips);
}
