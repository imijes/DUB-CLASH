// SPDX-License-Identifier: MPL-2.0
// Stage B5: the computer's USB audio as the engine's input (app.h APP_USB_ROUTE; plat.h plat_usb_audio_route).
// A runtime opt-in, OFF by default (not saved): off, the platform plays the computer's audio after the render as
// before; on, it joins the dry block at -6 dB (as the Bluetooth stream), so the preamp, the sweep, the echo and the
// spring hear it. The platform's switch is a hard one at a render's edge, so the hand-over is faded both ways, with
// SC_USBR_FADE samples each side and never a step: turning on, the platform's own playback falls to 0
// (plat_usb_play_gain, a block at a time), then the route opens and the engine's input rises; turning off, the
// reverse. Stepped once a render (sc_usbroute_block, before the engine's render); the engine's ramp runs per sample.
// The app sets mute (GLO GLOBAL USB AUDIO IN): the platform never plays it dry, and it asks the route while the
// computer's stream is live and the setting on (CC 3 each 250 ms); off, the computer's audio is not heard.
#ifndef SC_USBROUTE_H
#define SC_USBROUTE_H
#include <stdint.h>
#include "fx.h"
#include "ramp.h"
#include "vcancel.h"

#define SC_USBR_FADE  441u      // samples: 10 ms each side
#define SC_USBR_LEVEL 16384     // Q15: -6 dB into the dry block (the Bluetooth stream's nominal)
#define SC_CC_USB_ROUTE 3       // clash channel: >= 64 on, else off
enum { SC_USBR_OFF, SC_USBR_PLAY_DOWN, SC_USBR_IN_UP, SC_USBR_ON, SC_USBR_IN_DOWN, SC_USBR_PLAY_UP };

typedef struct {
    sc_ramp  in;                // Q15: the engine's input gain (per sample)
    uint32_t left;              // samples left in a platform-side fade
    uint32_t play_q12;          // the platform's playback level to set (plat_usb_play_gain), 0..4096
    uint8_t  want, state, route;   // route: plat_usb_audio_route's setting
    uint8_t  mute;              // 1: the platform's own playback held at 0 (the app: never dry; routed in or not heard)
    uint32_t ons;               // times the route opened (for the checks)
    sc_vcancel vc;              // B6 vocal cancel in the stereo -> mono fold (vcancel.h); off by default
    uint32_t hush;              // samples in a row folded below SC_USBR_HUSH_LSB (a silent stream: saturating)
} sc_usbroute;
#define SC_USBR_HUSH_LSB 8      // |mono| below this: silence (about -72 dBFS), as btin.h

void sc_usbroute_init(sc_usbroute *r);
SC_AI void sc_usbroute_want(sc_usbroute *r, int on) { r->want = (uint8_t)(on != 0); }
void sc_usbroute_block(sc_usbroute *r, uint32_t n);   // once a render, before it: the state, route and play_q12
void sc_usbroute_panic(sc_usbroute *r);
// The computer's frames (24-bit stereo, as plat_usb_audio_in gives them) folded to int16 mono, B6's cancel in the fold
void sc_usbroute_fold(sc_usbroute *r, const int32_t *lr, int16_t *mono, uint32_t n);               // off: the engine's input to 0 now (the master is shut)
// The routed block (mono int16, or NULL: none this render, the ramp held) into dry, ramped, saturating (*clips)
void sc_usbroute_mix(sc_usbroute *r, const int16_t *src, int16_t *dry, uint32_t n, uint32_t *clips);
#endif
