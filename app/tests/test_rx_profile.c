// SPDX-License-Identifier: MPL-2.0
// The A2DP sink's AVDTP signalling as lifted (platform/receiver/bt_receiver_profile.c, SBC only, 44.1 kHz only):
// discovery lists SEID 4 only, the caps say 44.1 and 48 kHz (0x3f: a TV sends 48), SET_CONFIGURATION at either is accepted
// (48 read down to 44.1 by app/engine/asrc.h), both at once refused with 0x29. Built by tests/run_tests.sh against tools/rx_build.sh's export (build/rx/base/bt/br).
#include <stdio.h>
#include <string.h>
#include "bt_receiver_profile.c"

static int fails;
#define CHECK(name, cond) do { if (cond) printf("ok   %s\n", name); else { printf("FAIL %s\n", name); fails++; } } while (0)

static uint32_t set_conf(struct btr_profile *s, uint8_t freq_mode, uint8_t *out)
{
    const uint8_t p[] = {0x10, 3, 4, 4, 1, 0, 7, 6, 0, 0, freq_mode, 0x15, 2, 53};   // label 1; ACP SEID 1, INT SEID 1
    return btr_signal(s, p, sizeof p, out);
}

int main(void)
{
    struct btr_profile s;
    uint8_t out[64];
    uint32_t n;
    memset(&s, 0, sizeof s);
    const uint8_t disc[] = {0x00, 1};
    n = btr_signal(&s, disc, sizeof disc, out);
    CHECK("rx: discovery lists SBC (SEID 4) only", n == 4 && out[0] == 2 && out[2] == 4);
    const uint8_t caps[] = {0x00, 2, 4};
    n = btr_signal(&s, caps, sizeof caps, out);
    CHECK("rx: caps advertise 44.1 and 48 kHz (0x3f)", n == 12 && out[8] == 0x3f);
    const uint8_t aac[] = {0x00, 2, 8};
    n = btr_signal(&s, aac, sizeof aac, out);
    CHECK("rx: AAC SEID refused", (out[0] & 3) == 3 && out[n - 1] == 0x12);
    n = set_conf(&s, 0x31, out);                 // 44.1 and 48 at once: not one rate
    CHECK("rx: two rates in one SET_CONFIGURATION refused with 0x29", n == 4 && (out[0] & 3) == 3 && out[2] == 7 && out[3] == 0x29 &&
          s.state == BTR_IDLE);
    n = set_conf(&s, 0x11, out);                 // 48 kHz, joint stereo
    CHECK("rx: 48 kHz SET_CONFIGURATION accepted (a TV's)", n == 2 && (out[0] & 3) == 2 && s.state == BTR_CONFIGURED &&
          s.codec == BTR_CODEC_SBC && btr_config_rate(&s) == 48000);
    memset(&s, 0, sizeof s);
    n = set_conf(&s, 0x21, out);                 // 44.1 kHz, joint stereo
    CHECK("rx: 44.1 kHz SET_CONFIGURATION accepted", n == 2 && (out[0] & 3) == 2 && s.state == BTR_CONFIGURED &&
          s.codec == BTR_CODEC_SBC && btr_config_rate(&s) == 44100);
    return fails ? 1 : 0;
}
