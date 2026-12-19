// SPDX-License-Identifier: MPL-2.0
#include "delay.h"

int sc_delay_init(sc_delay *d, int16_t *buf, uint32_t len, uint32_t cap_bytes)
{
    if (!buf || len < 2 || !sc_is_pow2(len) || len > cap_bytes / sizeof(int16_t)) return 0;
    for (uint32_t i = 0; i < len; i++) buf[i] = 0;   // init only, off the audio path
    d->buf = buf; d->mask = len - 1; d->w = 0;
    return 1;
}

int sc_dub_init(sc_dub *d, int16_t *buf, uint32_t len, uint32_t cap_bytes)
{
    if (!sc_delay_init(&d->line, buf, len, cap_bytes)) return 0;
    d->time = d->line.mask; d->fb = 0;
    sc_ramp_set(&d->send, 0);
    return 1;
}

void sc_dub_set_time(sc_dub *d, uint32_t samples) { d->time = sc_delay_clamp(&d->line, samples); }
void sc_dub_set_feedback(sc_dub *d, int16_t q15) { d->fb = (int16_t)sc_clamp32(q15, 0, SC_DUB_FB_MAX); }
void sc_dub_set_send(sc_dub *d, int16_t q15) { sc_ramp_to(&d->send, (int16_t)sc_clamp32(q15, 0, SC_Q15_ONE), SC_RAMP_LEN); }

void sc_dub_process(sc_dub *d, const int16_t *dry, int16_t *wet, uint32_t n)
{
    for (uint32_t i = 0; i < n; i++) {
        int16_t y = sc_delay_tap(&d->line, d->time);
        int32_t in = sc_mul_q15(dry[i], sc_ramp_next(&d->send));
        sc_delay_write(&d->line, sc_sat16(in + sc_mul_q15(y, d->fb)));
        wet[i] = y;
    }
}
