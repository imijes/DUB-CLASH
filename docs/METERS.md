# Meters and clip conventions (Stage B3)

Every level and saturation point Soundclash keeps, what it counts, and what the screen shows. The render keeps
the counters and meters (`app/engine/voice_bus.*`, `preamp.*`, `engine.*`); `app/ui/meter.h` reads them in the
main loop only, so the meter adds no work to the render path.

## Points

| Point | Counter / meter | Counts | Trips red |
|---|---|---|---|
| Preamp input clamp (+12 dBFS) | `sc_eng.pre.clamps` | samples clamped into the insert | yes: latched 2 s |
| Dry sum (riddim, groove, section, Bluetooth into the dry block) | `sc_eng.dry_clips` | samples saturated summing | yes: latched 2 s |
| Bus into the soft clip | `bus.pre` (meter: held peak, RMS) | the sum after the insert, kept past full scale | drive indicator |
| Soft clip knee (-1.6 dBFS .. +0.7 dBFS) | `bus.soft` | samples inside the knee | yes, while it moves (not latched) |
| Soft clip hard (past +0.7 dBFS in) | `bus.clips` | samples at hard full scale | yes: latched 2 s |
| Panic declick tail (after the clip) | `bus.post_clips` | samples saturated adding the tail | yes: latched 2 s |
| Output | `bus.post` (meter: held peak, RMS) | the final block (after master and tail) | the bar and its tick |
| Echo loop (tanh on the record head), spring record (tanh) | none | saturation is the sound (intensity up to 1.1) | **never** |

All counters are monotonic `uint32_t` and wrap; readers compare by difference. Meters: peak held ~1 s then -20 dB
in ~1.7 s, RMS over ~0.37 s (`fx.h` `sc_meter_*`).

## Screen (240 x 240)

One strip under the header, y = 26..31, redrawn alone at most every 50 ms (a turn to red at once) and only when
what it shows changes:

- **Output bar** (x 10..213, 3 px): the output RMS, linear in dB from -48 dBFS to 0 dBFS.
- **Peak-hold tick** (2 x 6 px): the output's held peak on the same scale.
- **Pre-clip drive** (12 x 4 px at x 222): the bus sum into the clip, by the same bands; dim while green.

Colours are fixed (not the user's palette):

| Colour | When |
|---|---|
| GREEN | output peak under -12 dBFS |
| AMBER | -12 dBFS up to the knee (-1.6 dBFS) |
| RED | samples in the knee (the soft counter moving), or for 2 s after any hard clip (input clamp, dry, bus, tail); the latch runs from the last clip |
| HOLD (cyan) | the echo is frozen (HOLD) and nothing is red |

## Screen reader

A hard clip says **"CLIP"** at once, then at most once per 5 s however often it clips. The whole-screen reading adds
". CLIP" while the 2 s latch is on. Host-sim queries: `sc_mtr_colour`, `sc_mtr_pre`, `sc_clip_latched`, `sc_clip_says`.
