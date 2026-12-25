/* SPDX-License-Identifier: MPL-2.0 */
/* From Bass Something 2 (bs2/bs2_spk.c, the same author's, MPL-2.0), BASS+ rewritten (below); here
 * GLO's SPEAKER EQ, called at the end of app_render on the mono mix (both channels the same), jack from the main loop's
 * plat_headphones (fm1.toml headphones = true).
 * What goes to the FM-1's speaker. One DAC feeds the speaker and the headphones, and the speaker plays its left channel
 * alone: with nothing in the headphone jack (the jack cuts the speaker in hardware, and PB5 tells: fm1_jack_in) that
 * channel carries left and right summed, as SPEAKER (GLO AUDIO) has it: FLAT; BASS+, the bass the small speaker cannot play
 * heard through its harmonics; OFF. Headphones are left as they are, in stereo; the USB recording takes the render
 * before this (app_usb_capture), so it hears none of it.
 *
 * BASS+ (2026-12-24, after the FM-1's speaker was listened to: a sine heard from ~147 Hz, clean from ~196 Hz alone;
 * the bass band itself, kick and bass guitar, through the cone was a "wet fart", and a waveshaper on the whole mix,
 * crunch): after Aphex's Big Bottom and Aural Exciter (their published descriptions; no circuit of theirs), chosen by
 * ear over pitch-following synths and waveshapers, 2026-12-24.
 *   - the mix high-passed at 250 Hz, 24 dB/oct (two Butterworth biquads: Linkwitz-Riley), so the cone is never driven
 *     where its travel runs out;
 *   - the bass: the engine's dry block after the band kills (app.c spk_src: no echo or reverb tails in it, and a
 *     kill still drops it), low-passed at 250 Hz, 24 dB/oct, at a quarter of the rate;
 *   - an optical-style compressor on it (up in ~1 ms: a kick clamped; ~450 ms down: sustain), then a harmonic
 *     generator of low odd and even orders (DRIVE), high-passed where the speaker plays (TUNE), a frequency-dependent
 *     phase shift (first-order all-passes), its top off at 500 Hz, added dry, after the FX, at LEVEL;
 *   - a hit with no note in it (YIN hears no pitch: a kick, a snare) at KICK's share, so the bass line leads;
 *   - a soft ceiling keeps the sum under full scale. */
#include <stdint.h>

enum { SPK_FLAT, SPK_BASS, SPK_OFF, NSPK };

#define SPK_FS 8388608.0f                /* the render's full scale */
#define SPK_RAMP 0.0045f                 /* a share a sample: changes over about 5 ms, no click */
#define SPK_DEC 16u                      /* the pitch's rate: 44.1 kHz / 16 = 2756 Hz */
#define SPK_RING 256u                    /* its window's ring (93 ms) */
#define SPK_W 96u                        /* YIN's window (35 ms) */
#define SPK_TMIN 11u                     /* its lags: 250 Hz .. */
#define SPK_TMAX 72u                     /* ... 38 Hz */
#define SPK_HOP 32u                      /* a pitch every 11.6 ms */
#define SPK_YTH 0.2f                     /* YIN's threshold: a dip under it, a note heard */
#define SPK_CEIL 0.7f                    /* the soft ceiling starts here, and stays under 1 */
#define SPK_JACK_FRAMES 2048u            /* the jack's contacts settled: unchanged about 46 ms */

/* BASS+'s knobs (GLO SPEAKER K1..K4), as the caller sets them: LEVEL 1..30 (x 0.1), DRIVE 1..30 (x 0.1), TUNE an index
 * of SPK_TUNE_HZ, KICK 0..10 (x 0.1) */
#define SPK_LVL_DEF 10u
#define SPK_DRV_DEF 8u                   /* (0.8: gentle, no crunch) */
#define SPK_NTUNE 7u
#define SPK_TUNE_DEF 4u                  /* (280 Hz) */
#define SPK_KICK_DEF 3u                  /* (0.3) */
static const uint16_t SPK_TUNE_HZ[SPK_NTUNE] = {120, 150, 180, 220, 280, 330, 400};

typedef struct { float b0, b1, b2, a1, a2; } spk_bq_c;   /* a biquad (RBJ, Q 0.707), transposed direct form II */
static const spk_bq_c SPK_HPX = {9.751280722e-01f, -1.950256144e+00f, 9.751280722e-01f, -1.949637436e+00f,
                                 9.508748529e-01f};     /* the mix's high-pass: 250 Hz at 44.1 kHz */
static const spk_bq_c SPK_LPX = {3.093542466e-04f, 6.187084932e-04f, 3.093542466e-04f, -1.949637436e+00f,
                                 9.508748529e-01f};     /* the bass's low-pass: 250 Hz at 44.1 kHz */
static const spk_bq_c SPK_NHP[SPK_NTUNE] = {   /* TUNE: the harmonics' floor at 11.025 kHz */
    {9.527920854e-01f, -1.905584171e+00f, 9.527920854e-01f, -1.903354340e+00f, 9.078140010e-01f},   /* 120 Hz */
    {9.413417960e-01f, -1.882683592e+00f, 9.413417960e-01f, -1.879239842e+00f, 8.861273417e-01f},   /* 150 Hz */
    {9.300284186e-01f, -1.860056837e+00f, 9.300284186e-01f, -1.855154807e+00f, 8.649588668e-01f},   /* 180 Hz */
    {9.151535802e-01f, -1.830307160e+00f, 9.151535802e-01f, -1.823095243e+00f, 8.375190783e-01f},   /* 220 Hz */
    {8.932813225e-01f, -1.786562645e+00f, 8.932813225e-01f, -1.775141156e+00f, 7.979841338e-01f},   /* 280 Hz */
    {8.754479208e-01f, -1.750895842e+00f, 8.754479208e-01f, -1.735321985e+00f, 7.664696982e-01f},   /* 330 Hz */
    {8.510640602e-01f, -1.702128120e+00f, 8.510640602e-01f, -1.679821813e+00f, 7.244344274e-01f},   /* 400 Hz */
};
static const spk_bq_c SPK_SLP = {1.681915011e-02f, 3.363830021e-02f, 1.681915011e-02f, -1.601092394e+00f,
                                 6.683689946e-01f};     /* the harmonics' top: 500 Hz at 11.025 kHz */
#define SPK_CMP_ATT 0.08f                /* the compressor's detector at 11.025 kHz: up in ~1 ms (a kick clamped) .. */
#define SPK_CMP_REL 0.0002f              /* ... ~450 ms down (an opto cell's let-go: sustain) */
#define SPK_CMP_T 0.04f                  /* its threshold (-28 dBFS of the bass), 4:1 over it */
#define SPK_CMP_MAKE 2.5f                /* its make-up */
#define SPK_EVEN 0.15f                   /* the harmonic generator's even orders' share */
#define SPK_GAIN 113.6f                  /* the harmonics into the mix at LEVEL 10 (by ear on the FM-1, 2026-12-24) */
#define SPK_AP1 -0.8180742f              /* the phase smear's all-passes: 350 Hz .. */
#define SPK_AP2 -0.6636799f              /* ... 700 Hz, at 11.025 kHz */

typedef struct {
    float a;                             /* 1: the speaker's signal on both channels; 0: the stereo as it came */
    float on;                            /* 0: SPEAKER OFF */
    float wet;                           /* 1: BASS+ */
    float hp[2][2], lp[2][2];            /* the biquads' states */
    float now, step, note, note_s, sl[2], nh[2][2], cmp, ap[2];   /* the harmonics drawn between quarter samples; YIN's note
                                          * (1 heard), smoothed; the top's, the floor's, the compressor's, the all-passes' */
    float lvl, drive, hit;               /* LEVEL, DRIVE, KICK as gains, set by the caller (0 LEVEL / DRIVE: as made) */
    uint32_t tune;                       /* TUNE, SPK_TUNE_HZ's index, set by the caller */
    float ring[SPK_RING];                /* the bass at 2756 Hz */
    uint32_t ph, rw, dn;                 /* the quarter rate's count; the ring's write index; samples since the last pitch */
    uint32_t held;                       /* frames the jack has read other than jack */
    int jack;                            /* the jack, settled */
    int started;
} spk_t;

static inline float spk_bq(const spk_bq_c *c, float *s, float x)
{
    const float y = c->b0 * x + s[0];
    s[0] = c->b1 * x - c->a1 * y + s[1];
    s[1] = c->b2 * x - c->a2 * y;
    return y;
}

static inline float spk_sat(float x)     /* tanh's shape (a rational fit), +-1 from |x| = 3 */
{
    if (x > 3.0f) return 1.0f;
    if (x < -3.0f) return -1.0f;
    return x * (27.0f + x * x) / (27.0f + 9.0f * x * x);
}

static inline float spk_log2(float x)    /* x > 0: the exponent's bits, then a cubic on the mantissa (~0.0001) */
{
    union { float f; uint32_t u; } v = {x};
    const float e = (float)(int32_t)((v.u >> 23) & 255u) - 127.0f;
    float m;
    v.u = (v.u & 0x007FFFFFu) | 0x3F800000u;   /* 1 .. 2 */
    m = v.f - 1.0f;
    return e + m * (1.4425449f + m * (-0.7181452f + m * (0.4575485f + m * -0.1825003f)));
}

static inline float spk_exp2(float x)    /* 2^x: the integer part into the exponent, a cubic on the rest */
{
    union { float f; uint32_t u; } v;
    const int32_t i = (int32_t)(x < 0.0f ? x - 1.0f : x);
    const float f = x - (float)i;
    v.f = 1.0f + f * (0.6931472f + f * (0.2402265f + f * (0.0555041f + f * 0.0096181f)));
    v.u += (uint32_t)i << 23;
    return v.f;
}

static inline float spk_opto(float *e, float x)   /* an optical-style compressor's gain for x (4:1 over SPK_CMP_T) */
{
    const float d = x < 0.0f ? -x : x;
    *e += (d > *e ? SPK_CMP_ATT : SPK_CMP_REL) * (d - *e);
    return *e > SPK_CMP_T ? spk_exp2(0.75f * spk_log2(SPK_CMP_T / *e)) : 1.0f;
}

static inline float spk_ap(float *ap, float x)   /* two first-order all-passes: a frequency-dependent phase shift */
{
    float y = SPK_AP1 * x + ap[0];
    ap[0] = x - SPK_AP1 * y;
    x = y;
    y = SPK_AP2 * x + ap[1];
    ap[1] = x - SPK_AP2 * y;
    return y;
}

static float spk_bass(spk_t *z, float m, float b)   /* one sample, full scale 1: m the mix, b the dry bass's source */
{
    float y, abs_y;
    const float low = spk_bq(&SPK_LPX, z->lp[1], spk_bq(&SPK_LPX, z->lp[0], b));
    if ((z->ph & (SPK_DEC - 1u)) == 0u) {   /* the pitch's rate: into the ring; every SPK_HOP, YIN: a note in it? */
        z->ring[z->rw++ & (SPK_RING - 1u)] = low;
        if (++z->dn >= SPK_HOP) {
            float d[SPK_TMAX + 2u], sum = 0.0f;
            uint32_t tau, j0 = z->rw - SPK_W - SPK_TMAX - 2u, j;
            z->dn = 0;
            d[0] = 1.0f;
            for (tau = 1u; tau <= SPK_TMAX + 1u; tau++) {   /* the difference function, cumulative-mean normalised */
                float s = 0.0f;
                for (j = 0; j < SPK_W; j++) {
                    const float e = z->ring[(j0 + j) & (SPK_RING - 1u)] - z->ring[(j0 + j + tau) & (SPK_RING - 1u)];
                    s += e * e;
                }
                sum += s;
                d[tau] = sum > 1e-12f ? s * (float)tau / sum : 1.0f;
            }
            for (tau = SPK_TMIN; tau <= SPK_TMAX; tau++)
                if (d[tau] < SPK_YTH && d[tau] <= d[tau + 1u]) break;
            z->note = tau <= SPK_TMAX ? 1.0f : 0.0f;
        }
    }
    if (!(z->ph++ & 3u)) {               /* every 4th sample, drawn straight between */
        const float drv = z->drive > 0.0f ? z->drive : 0.8f, hit = z->hit;
        const float xc = low * spk_opto(&z->cmp, low) * SPK_CMP_MAKE;
        const float ua = xc * (1.0f / 0.25f);   /* (a loud bass near 1) */
        float w, h;
        z->note_s += (z->note - z->note_s) * 0.01f;   /* a note heard, smoothed (~9 ms) */
        w = spk_sat(drv * (ua + SPK_EVEN * ua * ua)) * (0.2f / drv);   /* (the square: the even orders; DRIVE the
                                              * density, its level held: 0.25 at 0.8, as tuned) */
        w = spk_bq(&SPK_NHP[z->tune], z->nh[1], spk_bq(&SPK_NHP[z->tune], z->nh[0], w));
        h = spk_ap(z->ap, w) * (hit + (1.0f - hit) * z->note_s);   /* (a hit with no note: KICK's share) */
        h = spk_bq(&SPK_SLP, z->sl, h);
        z->step = (h - z->now) * 0.25f;
    }
    z->now += z->step;
    y = spk_bq(&SPK_HPX, z->hp[1], spk_bq(&SPK_HPX, z->hp[0], m)) + z->now * SPK_GAIN * (z->lvl > 0.0f ? z->lvl : 1.0f);
    abs_y = y < 0.0f ? -y : y;
    if (abs_y > SPK_CEIL) {              /* over the ceiling: towards 1, never reaching it */
        const float x = (abs_y - SPK_CEIL) / (1.0f - SPK_CEIL);
        abs_y = SPK_CEIL + (1.0f - SPK_CEIL) * x / (1.0f + x);
        y = y < 0.0f ? -abs_y : abs_y;
    }
    return y;
}

/* n stereo frames in place; mode SPK_*; jack: the raw reading, 1 something in the headphone jack; src: BASS+'s source,
 * n frames of the dry bass (int16, the mix's scale; 0: the mix itself) */
static void spk_process(spk_t *z, int32_t *lr, uint32_t n, uint32_t mode, int jack, const int16_t *src)
{
    const float wet_to = mode == SPK_BASS ? 1.0f : 0.0f, on_to = mode == SPK_OFF ? 0.0f : 1.0f;
    float a_to;
    uint32_t i;
    if (!z->started) {                   /* (as they are from the first frame) */
        z->started = 1;
        z->jack = jack;
        z->a = jack ? 0.0f : 1.0f;
        z->wet = wet_to;
        z->on = on_to;
    }
    if (z->tune >= SPK_NTUNE)
        z->tune = SPK_TUNE_DEF;
    if (jack == z->jack) {
        z->held = 0;
    } else if ((z->held += n) >= SPK_JACK_FRAMES) {
        z->jack = jack;
        z->held = 0;
    }
    a_to = z->jack ? 0.0f : 1.0f;
    if (z->jack && z->a == 0.0f)         /* (headphones, settled: nothing to do) */
        return;
    for (i = 0; i < n; i++) {
        const float l = (float)lr[2u * i], r = (float)lr[2u * i + 1u];
        float s = (l + r) * 0.5f;
        z->a += (a_to - z->a) * SPK_RAMP;
        z->on += (on_to - z->on) * SPK_RAMP;
        z->wet += (wet_to - z->wet) * SPK_RAMP;
        if (z->wet > 0.001f)
            s += (spk_bass(z, s * (1.0f / SPK_FS), src ? (float)src[i] * (1.0f / 32768.0f) : s * (1.0f / SPK_FS)) * SPK_FS - s)
                 * z->wet;
        s *= z->on;
        lr[2u * i] = (int32_t)(l + (s - l) * z->a);
        lr[2u * i + 1u] = (int32_t)(r + (s - r) * z->a);
    }
    if (a_to == 0.0f && z->a < 0.0005f)  /* (the ramps' tails: done) */
        z->a = 0.0f;
    if (on_to == 0.0f && z->on < 0.0005f)
        z->on = 0.0f;
    if (wet_to == 0.0f && z->wet < 0.001f) {
        uint32_t k;
        z->wet = z->now = z->step = z->note = z->note_s = z->cmp = 0.0f;
        z->sl[0] = z->sl[1] = z->ap[0] = z->ap[1] = 0.0f;
        z->dn = 0;
        for (k = 0; k < SPK_RING; k++)
            z->ring[k] = 0.0f;
        for (k = 0; k < 2u; k++)
            z->hp[k][0] = z->hp[k][1] = z->lp[k][0] = z->lp[k][1] = z->nh[k][0] = z->nh[k][1] = 0.0f;
    }
}
