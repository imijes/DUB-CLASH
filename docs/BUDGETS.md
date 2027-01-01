# DUB CLASH budgets

Caps live in `app/engine/budgets.h`: a `_Static_assert` per backing store fails the build when its caps sum past
its ceiling. Ceilings come from base/README.md's measurements. DUB CLASH's caps were **measured** against an FM-1
device build after f669f12 (below): each cap's status gives the use found there. Change the header and this page
together, and measure again after a change that moves them.

## Running tally: where every byte is (receiver + speech C0E6F94C, Redwoods map V2 art, Redwoods map + smoke tips + key guide / MELODICA grind; app_end 0xDA000, boot_pack upkr, m-card on, no overdub ring, HOME V4 art + opening scene, DUB SATTA; 2026-12-28)

**Keep this section current.** After each feature, rebuild (`RX_SPEECH_HDR=.staging/speech/out/callouts.h
tools/rx_build.sh`), read `build/rx/app/build/sizes.json`, and add a row to the feature log at the end of this
section. The per-feature split comes from the linked image's symbols (each symbol to its source file or its name);
"unlabelled" is padding, alignment and literal pools no symbol claims.

### Regions (fixed RAM layout, `base/device/app.ld`)

| Area | Used | Cap | Free | Used % | Free % |
|---|---|---|---|---|---|
| Flash: app image (code and data, fast-RAM code and `.data` included: all stored in flash) | 827,980 B | 872,380 B | 44,400 B | 94.9 % | 5.1 % |
| Fast-RAM code (`.ram_text`) | 29,340 B | 32,768 B | 3,428 B | 89.5 % | 10.5 % |
| RAM variables (`.data` + `.bss`) | 82,236 B | 98,304 B | 16,068 B | 83.7 % | 16.3 % |
| Pool (big buffers) | 307,752 B | 344,064 B | 36,312 B | 89.4 % | 10.6 % |
| No-init RAM (crash record, survives a restart) | 2,236 B | 15,696 B | 13,460 B | 14.2 % | 85.8 % |
| Stacks: user 24,320 + system 7,936 + 2 guard bands 512 | not measured | 32,768 B | not measured | | |
| Cache as RAM (`cache_ram_ways`, off: the data cache keeps it) | 0 B | 28,672 B | (off) | 0 % | |

Hidden RAM slack: `ram_layout = "packed"` (base/tools/build.py) merges fast-RAM code, RAM variables and the pool into
one 475,136 B budget. Today's use, 409,648 B, would leave 65,488 B (13.8 %) in one place, instead of three separate
leftovers. Not enabled.

### By feature

Flash includes each feature's fast-RAM code and `.data`, because both are stored in flash and copied at boot.
Percentages are of the region's cap above.

| Feature | Fast-RAM code | RAM vars | Pool | Flash |
|---|---|---|---|---|
| Melodica synth (synth.c, chord.c) | 3,628 (11.1 %) | 0 | 0 | 14,588 (2.5 %) |
| Preamp + dub FX (preamp, echo, spring tank, reverb, sweep, phaser, siren, voice bus) | 15,208 (46.4 %) | 9 | 96,274 (28.0 %) | 26,307 (4.5 %) |
| Artwork + screens (HOME and stage sprites and backgrounds, boot screen, deflate decoder, canvas, fonts, UI drawing) | 0 | 606 (0.6 %) | 130,344 (37.9 %) | 226,591 (39.0 %) |
| Speech callouts + SFX | 2,720 (8.3 %) | 0 | 0 | 10,510 (1.8 %) |
| Bluetooth audio in (A2DP sink, SBC decoder, ring, resampler) | 0 | 2,126 (2.2 %) | 48,832 (14.2 %) | 24,139 (4.2 %) |
| BLE radio + BLE MIDI | 36 | 5,529 (5.6 %) | 0 | 43,975 (7.6 %) |
| m-card support (fm1-base SD driver, `sd = true`), measured before/after | 0 | 800 (0.8 %) | 1,076 (0.3 %) | 1,492 (0.3 %) |
| USB audio + USB MIDI (incl. the USB AUDIO IN route) | 146 (0.4 %) | 8,479 (8.6 %) | 2,048 (0.6 %) | 3,118 (0.5 %) |
| BPM detect + clock | 1,160 (3.5 %) | 1,476 (1.5 %) | 0 | 3,090 (0.5 %) |
| Clash game + HOME gestures | 0 | 1,498 (1.5 %) | 0 | 12,966 (2.2 %) |
| Engine core (render, events, CPU2 handoff, MIDI router) | 138 (0.4 %) | 7,116 (7.2 %) | 1,160 (0.3 %) | 11,166 (1.9 %) |
| fm1-base system + app UI, settings, presets, store, backup, OTA | 3,994 (12.2 %) | 34,532 (35.1 %) | 4,696 (1.4 %) | 99,801 (17.2 %) |
| Unlabelled (padding, literal pools) | 2 | 3,329 (3.4 %) | 2 | 8,745 (1.5 %) |
| **Total** | **25,536** | **65,500** | **284,432** | **486,488** |

### The 1 MiB flash chip

| Range | Size | What | Used by DUB CLASH |
|---|---|---|---|
| 0x00000-0x04000 | 16,384 | Boot area: the boot head, then the SPL or **m-bootloader** (2.4: a 13,760 B image, at most 16,128 B) | m-bootloader is a **separate install** (the web installer), not part of our image; it costs the app slot nothing |
| 0x04000-0xDA000 | 876,544 | App area (`app_end = 0xDA000`, app/fm1.toml): directory 288 + app slot 872,380 + config tail 3,876 | the image above (540,812 B, 63FC13D3): **331,568 B free (38.0 %)** of the slot |
| 0xDA000-0xE0000 | 24,576 | Store objects: presets 0xDA000, panel 0xDC000, BLE bonds 0xDE000 (8,192 each) | yes |
| 0xE0000-0xE5000 | 20,480 | OTA staging, update records | the updater |
| 0xE5000-0xE7000 | 8,192 | Autosave | fm1-base's |
| 0xE7000-0xFC000 | 86,016 | Extra data 1 (`PLAT_XDATA1`) | unused |
| 0xFC000-0xFF000 | 12,288 | Globals: the settings object | yes |
| 0xFF000-0x100000 | 4,096 | Key area | the chip's |

Bigger slot (2026-12-26, 6A091BEF): `app_end = 0xDA000` folds Extra data 0 and the data area into the app area, so the
slot is 872,380 B (was 581,564). Every save sits at or above 0xDA000, so an install over the old slot keeps them; no
`app_clear_end` (it would erase from 0xDA000: the presets). Checked on the FM-1 (2026-12-26, fm1_install, saves
compared object by object with a backup taken first): over the 581,564 B slot (saves identical); to M-VAVE's stock V15
and back (boots both ways; stock wipes the preset bank at 0xDA000, settings kept; the bank restored from the backup);
a rollback to the small slot (6EF90F96) and up again (saves identical, no crash record); m-bootloader 2.4 (the
installer's option) and its MIDI-mode install (recovery menu, PLAY at power-on, MIDI mode: port "Felucca Update")
of release 0.4 (010D936C, UPKR), the whole area written: boots, saves identical, no crash record. (REC at power-on is
its USB update mode, "WL80UBOOT1.00", no MIDI.) A 1 V 1 one-song CLASH match with Bluetooth music on 0.4: worked,
DROPOUTS 0, CPU0 peak 41 %, CPU1 peak 22 %, no crash record. BLE MIDI to an iPhone: connects by hand, as it always has (it never reconnected by itself, before
the bigger slot too): no regression. Still unused: Extra data 1, 86,016 B.

### m-bootloader and m-card

- **m-bootloader** lives in the boot area [0x0, 0x4000) and is installed on its own. It does not share the app slot,
  RAM or the pool with the firmware: our 581,564 B slot is already what is left beside it.
- **m-card** support is fm1-base's SD driver, now on in every build (`sd = true`, app/fm1.toml): +1,492 B flash,
  +800 B RAM, +1,076 B pool. The FatFs file code is not linked yet because the app opens no files; using card
  files later will cost more.
- m-card's own program (`/MBOOT/MENU.BIN`, at most 32 KiB; RAM apps up to 326,016 B) stays on the card. m-bootloader
  loads it into RAM at boot **instead of** the firmware, so it never shares flash or RAM with DUB CLASH (m-bootloader
  docs/SPEC.md sections 11.5 and 11.8).

### CPU (latest hardware runs)

The render gate is 65 % of the 5,805 us render period: 3,773 us.

| Run | Worst render (`maxus`) | Of the period | Under the gate | CPU0 average / most | CPU1 (FX core) |
|---|---|---|---|---|---|
| Latest load run, phone streaming (7F5E5631, 2026-12-21) | 3,043 us | 52.4 % | 730 us | about 39 % / 56 % | 13 % |
| Worst ever (E8AC3449 + phone, 2026-12-20) | 3,617 us | 62.3 % | 156 us | 41 % / 57 % | 13 % |

**Not measured on hardware since then:** v2-slim (it removed the groove, about 1,200 us of render), speech
callouts, the melodica (the old synth's render: 415 us), USB AUDIO IN, m-card. A 5-minute load with a phone streaming is
owed on the current build.

### Art assets (flash; `ui/clash_art.h` run-length coded frames; `ui/home_art.h` deflate-packed 4 bpp, unpacked into the pool)

| Asset | Bytes | Notes |
|---|---|---|
| Stage background `SC_ART_BG` | 28,080 | 240 x 234, unpacked 4 bpp |
| Stage sprites `SC_ART_SPR` | 75,516 | 44 frames, below |
| HOME backdrop (the clearing, sky rows included) | 13,023 | 240 x 240, 28,800 B unpacked |
| HOME Player1 clips (worn: speaker backpack + melodica) | 53,156 | 6 clips, 36 steps, 30 stored frames, below |
| BOOT screen (the trail, `APP_SPLASH`) | 13,048 | 240 x 240, 28,800 B unpacked; new |
| Deflate decoder `engine/inflate.c` + `app_splash` | about 1,550 | code, -Os |
| Frame tables, palettes | about 700 | |
| **Art total** | **183,863** | `SC_ART_BYTES` cap 246 KiB: 68,041 B spare |
| Fonts L / B / S / XS | 18,854 | 8,950 / 3,747 / 3,603 / 2,554 (`font_trim` on) |

| Clip | Steps x ms | Stored frames | Bytes | Per frame | Coded size vs raw 4 bpp |
|---|---|---|---|---|---|
| Speaker idle | 5 x 200 | 5 | 5,796 | 1,159 | 90 % |
| Selector idle | 5 x 200 | 5 | 4,563 | 912 | 73 % |
| MC idle | 5 x 200 | 5 | 5,731 | 1,146 | 75 % |
| MC attack | 9 x 200 | 8 | 8,370 | 1,046 | 61 % |
| Player1 idle | 5 x 200 | 5 | 11,204 | 2,240 | 76 % |
| Player1 attack 1 / 2 / 3 | 9 / 5 / 5 x 200 | 8 / 4 / 4 | 20,574 / 9,462 / 9,816 | about 2,450 | 53-59 % |
| Speaker attack, selector attack, Player1 defense | 9 / 9 / 8 | not baked | about 38,000 at today's rates | | now fits in the 95,076 B the slot has free (less if packed too) |
| HOME walking NW (deflate) | 15 x 100 | 5 (slid copies) | 8,298 | 1,660 | 26 % of its 32,419 B unpacked |
| HOME turnaround (deflate) | 5 x 100 | 5 | 10,954 | 2,191 | 36 % |
| HOME standing / sit down / sitting / sit + push button (deflate) | 4 x 100 each | 4 each | 7,440 / 8,818 / 9,066 / 8,580 | about 2,150 | 30-37 % |

The run-length coding saves only 10-47 % on a frame: the frames are noisy (shading and dithering), so runs are short.
Deflate over a whole clip (HOME V3) keeps every pixel and saves 63-74 %: it reuses patterns across frames. Cost: the
unpacked backdrop + largest clip in the pool (61,224 B, `app.c home_mem`), and one unpack per clip start in the main
loop (host 0.15-0.33 ms a stream; device time to measure).

### Feature log (add a row per feature)

| Date | Build | Change | Flash | Fast-RAM code | RAM vars | Pool |
|---|---|---|---|---|---|---|
| 2026-12-25 | DFB2388B | Melodica: `voicing()` moved out of fast RAM (it was 544 B over the cap) | ±0 | -7,776 (33,312 -> 25,536) | ±0 | ±0 |
| 2026-12-25 | DFB2388B | GLO GLOBAL K2 USB AUDIO IN (main-loop code only) | not measured apart | ±0 | not measured apart | ±0 |
| 2026-12-25 | 9F2CDB56 | m-card support on (`sd = true`) | +1,492 | ±0 | +800 | +1,076 |
| 2026-12-25 | D3C5A4D3 | Dead overdub ring removed (never switched on; its bus source ran every block) | -368 | ±0 | -32 | -65,536 |
| 2026-12-25 | 74A25640 | HOME V3 art: deflate-packed (clean-room `engine/inflate.c`), worn Player1, new BOOT screen (trail) | -60,108 | ±0 | ±0 | +61,224 |
| 2026-12-26 | 744ECB1D | Opening scene (app.c intro: walk-in, theme on the melodica, iris, DUB CLASH title, READY, wipe to HOME); art V4: HOME back on the clearing, red melodica, BOOT's 4 clips + backdrop; placeholder theme | +50,592 | ±0 | +424 | +21,268 |
| 2026-12-26 | 935AE84C | Opening scene: PLAY with the SOUTH backpack (melodica in front), fade-in from black, READY's reggae tint and stripe | -1,072 | ±0 | ±0 | +1,376 |
| 2026-12-26 | 735751AC | Opening theme: the player's take 12 (9 notes, 8.1 s) in place of the placeholder | +96 | ±0 | ±0 | ±0 |
| 2026-12-26 | 27958A3C | PLAY wears STANDING IDLE SOUTH's backpack + vertical melodica; HOME holds the FM-1; BOOT's own IDLE; HOME's keys-driven RAISE / PLAYING (BOOT's streams) | +9,776 | ±0 | ±0 | +400 |
| 2026-12-26 | 2512BCB0 | Art: PLAY's melodica at the mouth per frame; the backpack's holes filled on every south clip (PLAY, RAISE, IDLE, STANDING, SITDOWN, SITTING, SIT_PUSHBUTTON) | -176 | ±0 | ±0 | ±0 |
| 2026-12-26 | A18436D6 | Mirroring for every scene (art.h sc_art_mirror_x; flip in sc_art_px4_vf and sc_art_rle_vf; switches IN_FLIP, SC_HOME_FLIP, SC_ART_FLIP, all off) | -1,232 | ±0 | ±0 | ±0 |
| 2026-12-26 | 0AE47E0D | Smooth HOME/BOOT: HOME's step box drawn whole in one pass (no half-drawn frame); both walk-ins slide by the clock (HOME's frames stored at the anchor, sc_home_walk_dx) | +576 | ±0 | ±0 | ±0 |
| 2026-12-26 | 1BB51A7C | READY PLAYER 1 on plain black (its faint red, gold, green gradient removed; the stripe under the name kept) | -272 | ±0 | ±0 | ±0 |
| 2026-12-26 | 84813BE3 | The melodica's bob played by the notes (art.h sc_bob): BOOT's theme and HOME's keys dip the head on each note-on, the rise spread over the gap, rest between | +720 | +48 | ±0 | ±0 |
| 2026-12-26 | 46A3BEBC | High score on READY PLAYER 1 (top left): Player1's best clash total, saved as a clash ends (settings SCS8, +4 B record; SCS7 migrated), never lowered | +384 | +32 | ±0 | ±0 |
| 2026-12-26 | 93B8B8A0 | 10-round cap: CONTINUE? (clash.h SC_CLASH_CONT, a 10 s count; PLAY 10 more rounds, SEL or time-out ends it); the high score only from a won or ended clash or at CONTINUE?, never an aborted one | +992 | ±0 | ±0 | ±0 |
| 2026-12-26 | FB17067C | MIDI at CONTINUE?: CC 104 (was STAMP, retired) a press ends the clash, CC 102 START continues | ±0 | ±0 | ±0 | ±0 |
| 2026-12-26 | 32F5EA72 | ECHO MODE said by name after its number ("11 HEADS 1+2+3 SPRING", "12 REVERB ONLY"), as BS2's header | +272 | ±0 | ±0 | ±0 |
| 2026-12-26 | C76F181E | CHOP THROW combo (gesture.h SC_GM_CHOP_THROW: MIDS SLAM BACK -> DROP-OUT inside 1.5 s, the echo's longest head >= 300 ms and INTENSITY >= 80); its callout SC_CALL_CHOP_THROW, "CHOP THROW" baked 427 B (rx images only; SC_CALL_BYTES 5,215 -> 5,642) | +772 (rx; 427 the voice) | ±0 | +48 | ±0 |
| 2026-12-26 | 19E61A4B | Arcade header: a score bar in the trick banner's lettering (pop_text: FONT_XS labels in the rasta colours over FONT_B values), over the scene dimmed: 40 rows over HOME / the stage (the meter its last 6; the scenes' blits start under it; the banner and VS bar 8 rows down), 32 elsewhere; HOME HIGH SCORE / bank over trick / BPM, CLASH 1UP / ROUND n/cap SIDE / HIGH (PRESS PLAY, CONTINUE? blinking); a changed number flashes | +1,952 | ±0 | ±0 | ±0 |
| 2026-12-26 | (this) | CLASH header: its backdrop still under the bar and meter (the art's meter rows skipped), dimmed by the palette as HOME's; no camera-drawn rows, no header redraw per stage band | -176 | ±0 | ±0 | ±0 |
| 2026-12-26 | (this) | Header see-through one function (art.h `sc_art_dim`, app.c `hdr_pal`): HOME 25 %, CLASH 55 % (its darker backdrop: the two read the same) | +128 | ±0 | +32 | ±0 |
| 2026-12-26 | E323352C | UI refactor: one dim (`sc_art_dim` /256, `scene_dim_pal`: header, meter, footer, stage HUD, wipe; `intro_fade` on it), `text_fx` / `text_fx_at` (outlined text, every page's: `pop_text`, `title_text`, the header), `OVERLAY[]` (the bands' cards and popups), `scene_clip` (the header's and footer's strips) | -288 | ±0 | ±0 | ±0 |
| 2026-12-26 | 02C7037E | Effect objects: `fx_art.h` (tools/convert_fx.py: PNG frames in the stage palette, run-length coded as its sprites; a 367 B placeholder FIREBALL), 4 slots (`efx_fire`: eased point to point, looped frames, mirrored; world effects in the stage through the camera, screen ones an `OVERLAY[]` row); SAVE's header the HOME / CLASH bar (SAVE / SLOT / ACTIVE over the stage's backdrop dimmed, 40 rows; the bank under it) | +1,952 | ±0 | +192 | ±0 |
| 2026-12-26 | 627444AE | CLASH match setup card (app.c `setup_*`: FORMAT 1-3 V 1, the NPCs drawn without repeats; SONGS 1-10, the cap songs x 2; ROUND 16/32/64 bars; code-drawn over the stage dimmed in place, art.h `sc_art_dim1`; an `OVERLAY[]` row, a 400 ms key guard); clash.h `SC_CLASH_SETUP` (IDLE/DONE only); SEL unlocked at CONTINUE? | +2,080 | ±0 | +16 | ±0 |
| 2026-12-26 | 88370BF3 | Dub siren rebuilt as a hardware one (siren.c: TUNE LOW/MID/HIGH, MODE A SINE 1 / B SINE 2 / C TEST / D SQUARE, LFO RATE SLOW/MEDIUM/FAST/MANUAL with the OCT- / OCT+ manual envelope, a tone change through silence; no 2 s limit; CC 108-112); LFO a tap momentary / a 0.5 s hold latched, its SIREN bank on K1-K4; kept in presets (the record's spare byte, no layout change) | +1,928 | +420 | +48 | ±0 |
| 2026-12-26 | 3D1AE84D | SIREN CHOP combo (gesture.c's own detector: 3 LFO taps <= 250 ms, <= 450 ms apart, a bending MANUAL switch held; the last tap's stab replaced; `chain_on` / `land_combo` shared); its callout SC_CALL_SIREN_CHOP, "SIREN CHOP" baked 441 B and spliced in (rx images only; SC_CALL_BYTES 5,642 -> 6,083). Plain image 85492FAC: 509,736 B (71,828 free), fast-RAM 25,956 | +1,172 (rx; 441 the voice) | ±0 | +48 | ±0 |
| 2026-12-26 | 3DAE4D2E | Match setup: ROUND row removed, volleys fixed at 16 bars (longer, a song could turn over inside side B's turn); `SC_CLASH_SETUP` refuses a length bit, `sc_clash_setup_arg(crew, songs)`; the card two rows (SET_R 81 high). Plain image 55020611: 509,624 B | -288 | ±0 | ±0 | ±0 |
| 2026-12-26 | 31CBF490 | SIREN bank: K3 LFO RATE, K4 VOLUME (swapped). Plain image 8816E587 | ±0 | ±0 | ±0 | ±0 |
| 2026-12-26 | A88FCACF | Dub siren TEMPO SYNC (SELECT on the SIREN bank, ON/OFF): SLOW/MEDIUM/FAST become 1/4, 1/8, 1/16 on the clock; `sc_siren_sync` once a block (flash, float at block rate) sets the step and phase-locks the LFO (snap on a fire, else an eighth of the error a block). No new CC: CC 110's upper half of each quarter; kept in the preset's siren byte (bit 6), no layout change, no extra switch event. Plain image 9AFE9789: 509,948 B | +644 | ±0 | ±0 | ±0 |
| 2026-12-26 | 03220B92 | Dub siren lickshots: MODE E LASER, F MACHINE GUN, G AIR HORN, H RICOCHET (breakpoint shots, control rate 16 samples, `shot_ctrl` in fast RAM), I CLASSIC (the original LFO siren); ALGO FINE (quarter semitones, in CC 108); PRESET 10 siren presets (app.c `SIR_PRE`); MODE's high bits and FINE in the record's spare bits (no layout change, no new CC) | +2,844 | +1,496 | +64 | ±0 |
| 2026-12-26 | 9E2F4F49 | Siren MODE names without the A-I letters (the header shows the name: SIREN prefix dropped) | -48 | ±0 | ±0 | ±0 |
| 2026-12-26 | 08E56751 | GLO SYNTH PRESET: 10 melodica presets (app.c `MEL_PRE`: the four knobs + a voicing), 8 voicings (synth.c `VOICE`: trimmer sets, carried in BREATH's bits 4-6, kept in the record's BREATH byte); PHASER STAGES said 4-STAGE / 6-STAGE; ECHO K2 INTENSITY | +1,168 | ±0 | ±0 | ±0 |
| 2026-12-26 | 6D7CC63C | Header: PREAMP spelled out (was PRE) before the killed bands | -16 | ±0 | ±0 | ±0 |
| 2026-12-26 | DBA45829 | Melodica presets reset every GLO SYNTH knob, K4 VELOCITY included; PRESET at an end re-applies | +80 | ±0 | ±0 | ±0 |
| 2026-12-26 | 58324C2F | CLASH venues: NPC2's backdrop (cannabis field, UFO, sasquatch; `ui/clash_bg.h`, 11,144 B deflate of 28,800) unpacked into home_mem's backdrop buffer (no new pool); a clash on its first NPC's, between clashes the last beaten's (`set.clash_bg`, the spare settings byte) | +11,536 | ±0 | ±0 | ±0 |
| 2026-12-26 | EA886059 | CLASH walk-up: page entry ducks the engine's BASS/MIDS/TOPS to ~-32 dB (SUB through), Player1's walk-in 2 s late, the mix back across the walk, MATCH SETUP 5 s after it is in place (host tests: `approach off`) | +432 | ±0 | ±0 | ±0 |
| 2026-12-26 | 59F1ECC4 | Match line-up: only the NPCs drawn for the match on the stage (1 V 1 one, 2 V 1 two, 3 V 1 three), from PLAY GO to the next setup | -112 | ±0 | ±0 | ±0 |
| 2026-12-26 | DDF16D62 | Match positions: the match's NPCs to positions 1 (centre), 2 (left), 3 (right) in stage order, a per-character x offset (`sc_art_cdx`, `sc_art_frame_x` out of line, frames' characters in a 45 B table); cannabis venue now NPC1's + the default, the first stage NPC2's | +960 | ±0 | +64 | ±0 |
| 2026-12-26 | 6EF90F96 | Venues: three packed streams (36,720 B): NPC1 + default the sequoia sound system, NPC2 the cannabis field (UFO), NPC3 the first stage backdrop (lossless from SC_ART_BG, whose raw 28,080 B no longer links); MATCH SETUP slides in from the stage's top and off its foot on PLAY GO (450 ms, eased) | -1,728 | ±0 | +32 | ±0 |
| 2026-12-26 | 6A091BEF | Bigger app slot: `app_end = 0xDA000` (slot 581,564 -> 872,380 B); saves all above it, no `app_clear_end` | -8 | ±0 | ±0 | ±0 |
| 2026-12-26 | 86ECC24C | `boot_pack = "upkr"` (as Bass Something 2's): `.ram_text` + `.data` 31,232 B stored as 17,400 B, unpacked at boot (device builds need `UPKR=~/.cargo/bin/upkr`) | -14,568 | ±0 | ±0 | ±0 |
| 2026-12-26 | B1ABB5A3 | SEL tricks: PULL-UP's record backspin (CC0 il112, `engine/backspin_pcm.h` 12,080 B, 16 kHz 8-bit, read from flash by `sfx.c`'s one-shot voice) and the DUBPLATE SLAM (NEXT: `SC_SFX_SLAM` synth, a NEXT at once in side A's volley, once a volley, the pull-up's duck let go). Plain build (AAC616D7 -> 66BE742F): flash +12,704, `.ram_text` +168, `.data`+`.bss` +80, pool ±0 | +12,764 | +168 | +80 | ±0 |
| 2026-12-26 | 63FC13D3 | CLASH cast V2: the new NPC1..NPC3 (STANDING IDLE SOUTH-EAST) and HOME's Player1 (IDLE NORTH-WEST; its walk-in and, for now, its attack = HOME's own WALKING NW / TURN AROUND NW frames, no second copy), 1:1, made as HOME's (outfit layers, pack holes filled, every other frame of a 8-9 frame clip), deflate-packed a frame a stream into slots of HOME's clip buffer (51,768 of 55,461 B: no new pool); the old run-length cast (75,516 B) and the unused SC_ART_BG gone. 3 V 1 drawn smaller (Q8 184/168), the NPCs right to left. Plain build (66BE742F -> 77D9A209): flash -29,540, `.ram_text` ±0, `.data`+`.bss` +32, pool ±0 | -29,512 | ±0 | ±0 | ±0 |
| 2026-12-26 | 0EC3402A | Shipped presets 01 WET / 02 DRY (`PB_SHIP`, 146 B, DA03DF47); SEL's PULL-UP held till let go (`SC_SCRUB_OPEN`, 20 s cap) and SATAN'S SCRUB (10 s held, a combo). Receiver build vs 95D9B24D: flash +556, `.data`+`.bss` +48 (gesture tables), pool ±0 | +556 | ±0 | +48 | ±0 |
| 2026-12-26 | ACA70203 | Callout cues use all 10 dub siren presets (`CUE_SIR`, a second `sc_siren` voice `cue_siren`, rendered only while it sounds): WHEEL, BIG TUNE, BOOM, SIREN CHOP. vs 0EC3402A: flash +320, `.data`+`.bss` +160 (the voice), pool ±0 | +320 | ±0 | +160 | ±0 |
| 2026-12-26 | 850FF79C | TUBBY DROP (`engine/tubby.h` gate, hold a bar, snapshot put back; `gesture.c` tdrop read; `SC_CLASH_TUBBY`; `sc_preamp_restore`). Receiver vs ACA70203: flash +1,048, `.ram_text` ±0, `.data`+`.bss` +128 (`sc_tubby` in `sc_engine`, the gesture's TUBBY DROP fields, a combo's tables), pool ±0 (free 36,588 B, 10.6 %). Plain 95220AC6 vs 939B1FD7 (the same tree without it): flash +1,560, `.ram_text` ±0, `.data`+`.bss` +112, pool ±0 | +1,048 | ±0 | +128 | ±0 |
| 2026-12-26 | 8A1BC2DF | The HOME <-> CLASH smoke-out: PixelLab puff (`ui/smoke_art.h` 11,505 B, 13 frames 60x59 at 2 bits), the bong hit (`engine/bong_pcm.h` 34,080 B: 4.26 s, 8 kHz 8-bit), the robot cough (speech header +452 B, receiver only), the smoke laid over every strip (`smk_blit`, no buffer), the venue picked at random; the backspin rebaked the same way (`backspin_pcm.h` 12,080 -> 6,040 B, 8 kHz). Receiver vs 850FF79C: flash +41,632, `.ram_text` ±0, `.data`+`.bss` +48, pool ±0. Plain 3D23C46D vs 95220AC6: flash +41,220, `.data`+`.bss` +32, pool ±0 | +41,632 | ±0 | +48 | ±0 |
| 2026-12-26 | C7833417 | The NPCs' FM-1s recoloured (PixelLab outfit exports: NPC1 white, NPC2 pink, NPC3 yellow; the manifest pins each NPC's worn items, the old orange layers dropped). Receiver vs 8A1BC2DF: flash +236, `.ram_text` ±0, `.data`+`.bss` ±0, pool ±0. Plain 54266F26 vs 3D23C46D: flash +260 | +236 | ±0 | ±0 | ±0 |
| 2026-12-26 | 0603C30D | The robot cough rebuilt from harsh unvoiced bursts (`.staging/speech/cough.py`, 452 -> 259 B, its natural level: under the other callouts); the smoke-out smoothed (eased growth with frames cross-faded, a drift up, a spread out as it clears, an eased fog). Receiver vs C7833417: flash +204, `.ram_text` ±0, `.data`+`.bss` ±0, pool ±0 | +204 | ±0 | ±0 | ±0 |
| 2026-12-26 | 59B55DA2 | The robot cough removed (the bong hit alone: the page swapped as it ends; speech header back to 6,083 B); the FINAL card's winner close-up at once (before: after a round win's attack and the knock-out). Receiver vs 0603C30D: flash -484, `.ram_text` ±0, `.data`+`.bss` -16, pool ±0 | -484 | ±0 | -16 | ±0 |
| 2026-12-26 | F4479811 | GLO GLOBAL K3 CALLOUTS (ON / ROBOT OFF / SFX OFF / BOTH OFF) and K4 CALLOUT VOLUME (0..10, squared, ramped): only the callouts; kept in the settings' spare bytes (the old WAVE byte, the pad before hiscore: the record unchanged, 92 B). Receiver vs 59B55DA2: flash +1,588, `.ram_text` ±0, `.data`+`.bss` +16, pool ±0 | +1,588 | ±0 | +16 | ±0 |
| 2026-12-26 | 9CF7EC86 | SATAN'S SCRUB at 5 s; READY PLAYER 1's high score one centred line (the logo 6 px lower); the opening credits over the theme (two lines sliding in, drifting off, the names glowing; drawn into the scene's bands, no buffer). Receiver vs F4479811: flash +492, `.ram_text` ±0, `.data`+`.bss` +16, pool ±0 | +492 | ±0 | +16 | ±0 |
| 2026-12-26 | 8240F677 | HOME: Player1's STANDING idle loops in silence (SC_HOME_IDLE_MS 260 ms a step) instead of a held frame, into SITDOWN at the music, back into the loop on standing up. Receiver vs 9CF7EC86: flash +4, RAM ±0, pool ±0 | +4 | ±0 | ±0 | ±0 |
| 2026-12-26 | 90E2AB0C | The title's version stamp (APP_VERSION "v0.3": a speckled ink mask in the clip buffer after the words', slammed and turned; the STAMP sfx, SC_CLASH_STAMP); the iris closing on Player1's mouth. Receiver vs 8240F677: flash +1,268, `.ram_text` ±0, `.data`+`.bss` +24, pool ±0 | +1,268 | ±0 | +24 | ±0 |
| 2026-12-27 | 2FE4B81A | The stamp after READY's air horn (B94EC381: flash +64); a clash keeps the venue picked under the smoke (no backdrop change at a match's start). Receiver vs 90E2AB0C: flash -16, `.ram_text` ±0, `.data`+`.bss` ±0, pool ±0 | -16 | ±0 | ±0 | ±0 |
| 2026-12-27 | 74AD6430 | The stamp in two lines (VERSION over the number, each justified edge to edge, the fonts' blank rows trimmed; APP_VERSION "0.3.0"), lower, clear of the hi score; the STAMP sfx a wet bass kick. Receiver vs 2FE4B81A: flash +388, `.ram_text` ±0, `.data`+`.bss` ±0, pool ±0 | +388 | ±0 | ±0 | ±0 |
| 2026-12-27 | 634BCA1F | The stamp's glow (as the credits': a hot red face, a red ring, a deep red halo) and its box's inside darkened over the logo. Receiver vs 74AD6430: flash +320, `.ram_text` ±0, `.data`+`.bss` ±0, pool ±0 | +320 | ±0 | ±0 | ±0 |
| 2026-12-27 | 01BF78A1 | The smoke-out drawn by code (`ui/smoke_art.h` 11,505 B gone): drifting, warped value noise on a 4 px grid, seeded afresh each time, see-through but at the swap, churning at twice the puff's speed; its next frame 33 ms after the last one ended (the BT feed polled between its strips); the music faded out whole for it (~500 ms) and back in (~900 ms). Receiver vs 1AB6F173: flash -11,196, `.ram_text` ±0, `.data`+`.bss` ±0, pool ±0 | -11,196 | ±0 | ±0 | ±0 |
| 2026-12-27 | 1F6C63AA | A match over: the camera never on side B's spot (stage_side_cam), the winner's close-up kept past the card; CLASH entered again after one: wide, the crew back, the walk-in (as after BOOT). Receiver vs 01BF78A1: flash +132, `.ram_text` ±0, `.data`+`.bss` ±0, pool ±0 | +132 | ±0 | ±0 | ±0 |
| 2026-12-27 | 92E848FB | NPC3's venue: VENUE3 (PixelLab gallery 1798362095785, the cannabis field on a mountain top) in place of the stage's first backdrop (`ui/clash_bg.h` stream 3 11,531 -> 12,062 B). Receiver vs 1F6C63AA: flash +520, `.ram_text` ±0, `.data`+`.bss` ±0, pool ±0 | +520 | ±0 | ±0 | ±0 |
| 2026-12-27 | 608F78C0 | CLASH entered: the camera on the venue's focal point first (art.h SC_ART_SHOT_SPOT at the face's 2x; app.c BG_SPOT: the speaker stack, the UFO, the sun), held SPOT_MS 3 s, then wide by the camera's own move and bar fade; Player1's walk-in after it (APPROACH_WAIT_MS 2 -> 4.15 s). Receiver vs 92E848FB: flash +232, `.ram_text` ±0, `.data`+`.bss` ±0, pool ±0 | +232 | ±0 | ±0 | ±0 |
| 2026-12-27 | 1B306553 | ARP mode (app.c arp_*): HOME's ARP, locked till an NPC is beaten in CLASH (its message); a black PLAYER SELECT carousel over the whole roster (faces sampled from each idle frame, a locked one a silhouette), SELECT / OCT turn it, PLAY to that NPC alone on its venue (its focal point first), its stock preset on the knobs and its tricks dubbing freeform (npc_turn, no rounds, no score), the knobs and SAVE the player's. The smoke-out's robot "COUGH, COUGH" as the bong ends (SC_CALL_COUGH, speech header +458 B, receiver only; the next callout waits for it). Receiver vs 608F78C0: flash +5,060, `.ram_text` ±0, `.data`+`.bss` +48, pool ±0 | +5,060 | ±0 | +48 | ±0 |
| 2026-12-27 | B3919927 | The smoke-out's cough faster (espeak rate 240: 930 -> 550 ms, the pitch kept; 458 -> 251 B); ARP from the CLASH page out of a match too (the clash page's ARP NXT in a match only; btrx.txt's re-pull by CC 119); Player1's match win: its turnaround wide, then HOME's STANDING facing out (art.h SC_ART_PLAYER1_STAND, no baked clip), then the close-up on its face (SC_ART_P1_FACE_DX/DY). Receiver vs 1B306553: flash +748, `.ram_text` ±0, `.data`+`.bss` ±0, pool ±0 | +748 | ±0 | ±0 | ±0 |
| 2026-12-27 | E889333A | Player1's match win: it walks to centre stage first (HOME's walk, 70 px/s, its face on the stage's middle: app.c p1_centre_walk, art.h sc_art_p1_cdx, stage_box for its redraws), then the turnaround, standing facing out, the close-up centred (SC_ART_P1_FACE_DX measured: +16). Receiver vs B3919927: flash +1,772, `.ram_text` ±0, `.data`+`.bss` ±0, pool ±0 | +1,772 | ±0 | ±0 | ±0 |
| 2026-12-27 | 7AD96073 | NPC attacks on (app.c stage_turn, npc_atk_fx): a single trick its ATTACK1 (PixelLab, from its dressed idle frame 0 as start and end key frame: the FM-1 up to its waist, tapped; 5 frames, the taps replayed by the sequence), coded sound waves out of its speaker stack; a combo its ATTACK2 wide (Player1 in the shot: TUBBY-BOT throws dubplates, ARK-201 a sound-wave blast, PROF-VOX a bass drop's ground shockwave; 7 frames each, from its bare idle frame 0, dressed). Effects drawn in code (tools/convert_fx.py --coded: DUBPLATE, PULSE, BLAST, SHOCK, 4,262 B with the fireball). ARP's tricks attack too. clash_art.h 44 KB -> 135 KB (SC_ART_BYTES 246 -> 284 KiB); HOME's clip buffer sized for the cast's slots (SC_HOME_CLIP_BUF, +279 B). Receiver vs E889333A: flash +97,568 (184,764 B of the slot free), `.ram_text` ±0, `.data`+`.bss` +16, pool +276 | +97,568 | ±0 | +16 | +276 |
| 2026-12-27 | AA239074 | NPC attacks, arcade pass: effects redrawn (tools/convert_fx.py --coded: black outlines, hot colours; a flaming DUBPLATE, thick PULSE rings, a hadouken-like BLAST, a SHOCK fire wall, a HIT starburst where a throw lands on Player1: app.c npc_hit_due/npc_hit_turn), flights 800-900 ms; SC_ART_FX_MAX 4 -> 6. ATTACK1 again: an edited key frame per NPC (PixelLab edit, the FM-1 edge-on in its right hand at its waist, its left hand over it), raised from its idle frame 0 into it (4), tapped (4, twice), lowered (the raise backwards): 16 steps from 8 frames; pulses on the taps. SC_ART_BYTES 284 -> 312 KiB. Receiver vs 7AD96073: flash +25,812 (158,952 B of the slot free), `.ram_text` ±0, `.data`+`.bss` +144, pool ±0 | +25,812 | ±0 | +144 | ±0 |
| 2026-12-27 | C970F5B9 | Player1 hit by an NPC combo's throw: white flash (art.h SC_ART_PAL_FLASH), knocked back 16 px and stumbling, eased home (app.c p1_hit_at, coded: no frames); camera kept wide till done. Receiver vs AA239074: flash +856, `.data`+`.bss` ±0 | +856 | ±0 | ±0 | ±0 |
| 2026-12-27 | CFF6ADB9 | Player1's attacks: ATTACK1 = its FM-1 raised edge-on and tapped (PixelLab key frame edit + raise/tap clips, as the NPCs'; backpack pulses on taps); combos one of three at random (never the same twice): ATTACK2 dubplate frisbee, ATTACK3 siren cannon (blast), ATTACK4 bass stomp (shockwave), 7 frames each, wide; the old turnaround kept as TURN for the match win. NPC hit reaction: flash + knock-back to the left (sc_art_scene hit_who/hit_dx). SC_ART_BYTES 312 -> 370 KiB (= SC_FLASH_DATA_CAP). Receiver vs C970F5B9: flash +57,656 (101,296 B of the slot free), `.data`+`.bss` +48, pool ±0 | +57,656 | ±0 | +48 | ±0 |
| 2026-12-27 | 95CBF2E6 | Space pass 1+5: the one-shots (bong, backspin) 4-bit IMA ADPCM (engine/adpcm.h; sfx.c decodes as it plays; .staging/oneshot/bake_oneshot.py a beam-search encoder on the same decode; SNR bong 19.4 dB, backspin 23.4 dB vs 8-bit 26.3 / 37.9: ear check owed), 40,120 -> 20,060 B; the effects drawn in code at run time (ui/fx_draw.h, convert_fx.py --procedural: boxes and canvases only), SC_FX_SPR 8,873 B gone, 2.6 % of pixels off the old bitmaps (edges). Receiver vs CFF6ADB9: flash -22,732 (124,028 B of the slot free), `.ram_text` +280 vs AA239074 (the ADPCM decode in the render), `.data`+`.bss` +48, pool ±0. Spike (temporary builds 2C1CF9F6/3CD3694C, not kept), unpack times on the FM-1, inflate vs base's boot_upkr.h (upkr -9 -p 2): HOME clip 55,461 B 36.8 vs 77.1 ms; venue 28,800 B 32.4 vs 54.0 ms; stage frame 9,100 B 6.5 vs 12.0 ms; upkr 15 % smaller (17,141 -> 14,514; 14,045 -> 12,176; 2,765 -> 2,444) | -22,732 | +280 | +48 | ±0 |
| 2026-12-27 | 4553654F | The test fireball gone (fx_draw.h, convert_fx.py's placeholder; effects.txt on the dubplate). Receiver vs 95CBF2E6: flash -444 (124,472 B free) | -444 | ±0 | ±0 | ±0 |
| 2026-12-27 | 9D989A21 | ARP: a trick or a combo, the NPC's ATTACK1 alike (no ATTACK2); the NPCs hold their key frame while no music plays (app.c music_on, shared with HOME's sit: sc_engine_audible); one knock-back step for Player1 and the NPC (hit_step); USB audio under the Bluetooth stream's Clash tune rules (engine.c tune_block: dropped past 250 ms, held, back on a bar line; pull-up and DUBPLATE SLAM stay Bluetooth's: transport). Receiver vs 4553654F: flash +344 (124,128 B free), `.data`+`.bss` +16 | +344 | ±0 | +16 | ±0 |
| 2026-12-27 | A146334D | TUBBY-BOT's thrown record black (its bare ATTACK2 frames 5-6 recoloured: black grooves, a shine, a red label; PixelLab drew it red); the PULSE rings a whole stack's (34x44 -> 54x100, 4 px thick, 5 px a frame; Player1's too). Receiver vs 9D989A21: flash -36 (124,164 B free) | -36 | ±0 | ±0 | ±0 |
| 2026-12-27 | C2E142C6 | Unified stage camera + character record + backpack layer. Camera (art.h sc_art_cam_rule): wide by default on both sides (side B no longer locked on its NPC); a trick (ATTACK1) by Player1 or an NPC zooms on its actor's full body (SC_ART_SHOT_KO + i, fitted 1.07-1.5x to idle + ATTACK1, sc_art_body_box) and back out; the bars cut to black at once for it (no 0.3 s fade; kept for knock-outs, the face, the venue spot) and stay dark through the cooldown; SC_ART_ZOOM_COOL_MS 850 ms between a zoom's end and the next (a trick inside it plays wide); a combo owed or playing cancels a zoom at once, the move reversed from where it is (no jump); ARP follows the same rules. Character record (art.h sc_actor: clip, step, due, hit knock-back and flash) replaces the stage's parallel arrays and the two hit sets (CLASH + ARP; BOOT and HOME keep their own sequencers over the same drawers). Backpack layer (clash_art.h SC_ART_LAYER, converter "layer": true): Player1 and TUBBY-BOT's rigid pixels once, raw 4 bpp in flash (9,288 B), zeroed in 38 frames (streams 211,207 -> 188,477 B), lossless (all 91 frames verified pixel-equal); ARK-201 and PROF-VOX opted out (the layer cost more than it saved). The A2DP sink freezes the NPCs at a BT pause itself (music_on: bt_playing). Baseline A146334D rebuilt from source (receiver + speech 748,216 B, 124,164 B free: matches). Receiver + speech vs A146334D: flash -11,992 (136,156 B of the slot free), `.ram_text` ±0, `.data`+`.bss` ±0, pool ±0. Plain vs A146334D: flash -12,132 (701,700 -> 689,568), `.ram_text` ±0, `.data`+`.bss` +32, pool ±0. Receiver without speech: 730,016 B | -11,992 | ±0 | ±0 | ±0 |
| 2026-12-27 | B6B6A641 | Follow-up on C2E142C6 (its hw checks passed). ARP mode shown as DUB VERSION: the select's header DUB VERSION / SELECT NPC (spoken too), the dub's left column DUB / VERSION. CLASH's VS bar: the side whose turn it is in FONT_B (as VS), white, the other dimmed; repainted when the side flips. Timer wrap fixed (app.c ms_since): stamps from plat_ms() or now | 1 ahead of the loop's now read as long past, so the first smoke-out after BOOT could end at once, the venue spot's hold be skipped, an effect end on its first pass. Pulses aimed at the opponent (pulse_fire: Player1 left, the NPCs right; ARP right, ended past the world's edge), every other frame white-hot (fx_draw.h), the anchor row kept inside the shot (art.h sc_art_pulse_fit; in Player1's zoom both taps' rings fire from one row; a 1.7x shot would trim 10 of 108 rows). Trick zoom measured at 1.48-1.50x on the 2/3-scale stage (no change needed). Receiver + speech vs C2E142C6: flash +952 (135,204 B of the slot free), `.ram_text` ±0, `.data`+`.bss` +16, pool ±0. Plain: flash +944 (690,512 B), `.ram_text` ±0, `.data`+`.bss` ±0, pool ±0. Receiver without speech: 730,980 B (+964), `.data`+`.bss` +16 | +952 | ±0 | +16 | ±0 |
| 2026-12-27 | AFF0A7E6 | On B6B6A641: the NPC's own trick reading (ARP's dub: never shown there) dropped outside side B's round, no longer popped on HOME as Player1's (a stray METRIC FLIP banner); the NPC's knob moves posted past Player1's reader (fx_cc_quiet); the dub's footer hint ARP PICK now ARP: SELECT NPC. Receiver + speech: flash +260 (737,436 B; 134,944 B of the slot free), rest ±0. Plain +176 (690,688 B), receiver +232 (731,212 B) | +260 | ±0 | ±0 | ±0 |
| 2026-12-27 | 0FBD447C | On AFF0A7E6: the bars hidden while the smoke is up (app.c bars_hidden): the header, the stage's HUD and HOME's tutorial footer drawn as the scene alone, undimmed, no lettering (their text redrawn each smoke frame stuttered it); back with the smoke's last, clean frame. Receiver + speech: flash -120 (737,316 B; 135,064 B of the slot free), rest ±0. Plain +68 (690,756 B), receiver -112 (731,100 B) | -120 | ±0 | ±0 | ±0 |
| 2026-12-27 | 5135FB64 | On 0FBD447C: ARP's NPC dubs only to music (app.c npc_dub: music_on; none: it stands on its key frame, a trick under way cut short; the music on: it starts; arp.txt / npcatk*.txt feed the USB tone). The smoke's churn time one per frame (smk.fms: each strip's own time drew seams and a stutter between the header, the scene and the HUD); the stage's hidden bars black under the smoke (its still backdrop never matched the camera's shot). Receiver + speech: flash -36 vs 0FBD447C (737,280 B; 135,100 B of the slot free), rest ±0. Plain -8 (690,748 B), `.data`+`.bss` +16; receiver -48 (731,052 B) | -36 | ±0 | ±0 | ±0 |
| 2026-12-27 | 564FAFC6 | The MC NPC renamed PROF-VOX -> PROF-SCI (app.c NPC_NAME / PB_NPC_NAME, NPC_PRESET_PROF_SCI, comments, MANUAL.md, landing.md, tests; the rows above keep the old name). Every build ±0: flash, `.ram_text`, `.data`+`.bss`, pool (receiver + speech 737,280 B, 135,100 B free) | ±0 | ±0 | ±0 | ±0 |
| 2026-12-28 | FD651E9A | An NPC's ATTACK1 drives the venue's sound system, not sound waves: electricity crackling round it (SC_FX_ZAP, tools/convert_fx.py --coded --procedural + fx_draw.h sc_fx_zap: three jagged bolts, sparks, fixed vertex tables; a spark a step at random on its sides / its FM-1: app.c zap_fire) and the backdrop stack's cones vibrating (art.h sc_art_cone_*: a lens on each cone, flipped every 45 ms while it taps, each cone's rect repainted: app.c cone_turn; cones per venue placed by hand). NPC_FXP's speaker points gone; Player1's ATTACK1 pulses kept. Receiver + speech vs 564FAFC6: flash +888 (738,168 B; 134,212 B of the slot free), `.ram_text` ±0, `.data`+`.bss` +32, pool ±0. Plain +968 (691,716 B), +16; receiver +896 (731,948 B), +32 | +888 | ±0 | +32 | ±0 |
| 2026-12-28 | 24176DF6 | TOP RANKIN' added as KNOCKOUT's second phrase (one of the two at random, never the same twice running; the local bake only, `.staging/speech/out/callouts.h` spliced: KNOCKOUT_1 463 B, SC_CALL_BYTES 6,334 -> 6,797; no app/ change). Receiver + speech vs FD651E9A: flash +476 (738,644 B; 133,736 B of the slot free), `.ram_text` ±0, `.data`+`.bss` ±0, pool ±0. Plain and receiver without speech: unchanged | +476 | ±0 | ±0 | ±0 |
| 2026-12-28 | 49E54A4B | DUB SATTA prototype (uncommitted): engine/satta.c (the pre-kill tap fed from the BT / USB sum before the band kills, only while on; a bass follower of its own: YIN + parabolic fit + tuning offset, BASS+-independent; key root + scale family with hysteresis; R+5th skank judge; the crew's melodica lines), app.c satta_* (SEL on ARP's select: DUB SATTA; DUB VERSION's NPCs solo now and then; the header's R+5th / KEY / scale / confidence / FROZEN). `sat` in `.bss` (no pool), the feed XIP (no RAM code). Receiver + speech vs 24176DF6: flash +6,220 (744,864 B; 127,516 B of the slot free), `.ram_text` ±0, `.data`+`.bss` +768, pool ±0. Plain +5,188 (696,904 B), +768; receiver +6,208 (738,156 B), +768. CPU: not measured (the YIN runs in the main loop, ~86 a second, only in ARP's dub on BT / USB) | +6,220 | ±0 | +768 | ±0 |
| 2026-12-28 | 395DE869 | DUB SATTA, after the FM-1 load runs (RX_MON=1 monitor: the BT ring under/overran from CPU0 main-loop stalls, not the render): the YIN at 1,378 Hz every 23 ms (its ring halved), the readout's header at most twice a second, the BT ring fed after every strip blit (app.c smk_blit) and after the YIN; the crew's melodica in the keys' octave 1 alone (F4..G6); the load monitor (app.h APP_MON, tools/rx_build.sh RX_MON=1) compiled out of every normal build. Receiver + speech vs 49E54A4B: flash +220 (745,084 B; 127,296 B of the slot free), `.ram_text` ±0, `.data`+`.bss` -256, pool ±0. Plain +164 (697,068 B), -240; receiver +224 (738,380 B), -256 | +220 | ±0 | -256 | ±0 |
| 2026-12-28 | 9558ACD6 | DUB SATTA's crew phrased (uncommitted): satta.c sc_satta_compose / _play replace the per-step notes: skanks as 1-2 bar off-beat grooves (R+5th, R+5th+8ve, R+8ve, short gates, voiced on the chord at play time; bar 2's last pushed or dropped now and then), solos from rhythm templates (legato slurs, staccato pickups, a held tapered end, a breath) over a stepwise arc from 1 / 5 / b7 / 2 with rare true 5th / octave leaps, home on the root or 5th; app.c satta_turn plays a phrase from its call's bar line (DUB VERSION: a spot about one bar in six), drops it on any freeze, re-tongues a repeated note. Receiver + speech vs 395DE869: flash +1,932 (747,016 B; 125,364 B of the slot free), `.ram_text` ±0, `.data`+`.bss` +160 (the phrase buffer), pool ±0. Plain +2,752 (699,820 B), +160; receiver +1,956 (740,336 B), +160 | +1,932 | ±0 | +160 | ±0 |
| 2026-12-28 | 10985AA4 | DUB SATTA wrap-up and the stage's draw time (uncommitted; hardware runs 15-20 on RX_MON=1 monitor images AB765BDD..590C1B49): the crew plays only over a key above 60 % (SC_SATTA_CONF_MIN); its phrases 2-6 bars each (SC_SATTA_PH_MAX 20 -> 48 events; DUB SATTA's next call after the player's answer as long); DUB VERSION's select auditions the front NPC's preset, once a smoke-out has cleared; USB audio out at unity (MASTER only on the speaker / headphones); the zoomed effects pass clipped to the effects' boxes; inflate.c's 9-bit table decode (byte for byte as before, test_inflate.c: unpack 8.9 -> 3.3 ms avg); fx_draw.h's integer bounds and once-a-frame values (every pixel as before, test_fx.c) and ZAP's 4 frames worked out at boot into a 4-bit table (its slowest band draw 8.9 -> 4.0 ms); no lone header / VU redraws while the smoke is up (the flicker). DUB SATTA on hardware: underruns 9 in 128 s (run 15) -> 1 in 132 s (run 20, in its smoke-out), no FROZEN seen; CPU0 <= 51 %, CPU1 <= 27 %. Flash +1,648 vs 9558ACD6 (748,664 B; 123,716 B of the slot free); `.ram_text` 27,892 B (+280 vs the tally's 27,612, not split apart); `.data`+`.bss` 72,604 B (+5,304 vs the tally's 67,300 at 9558ACD6: ZAP's table 3,872, the effects' kept frame values 412, the phrase buffer +224, the rest not split apart); pool ±0. inflate's table +~2 KB of the main loop's stack while unpacking (24 KB) | +1,648 | +280 | +5,304 | ±0 |
| 2026-12-28 | 1C85263B | NPC phrases 1-4 bars (SC_SATTA_BARS_MIN / _MAX; 6 was too long), a 1-bar skank keeps both hits, SC_SATTA_PH_MAX 48 -> 36; the NPC presets' EXT LEVEL 88 (was 116 / 116 / 124); the smoke-out's overlay in RAM code (engine/smk_px.c, reached through PLAT_FAR), each row blended from its grid rows once and stepped across its cells (pixels as before: test_smk.c); the swap's pass no longer a second whole screen under solid smoke (smk_solid). Hardware run 23 (FED028E2 monitor): a smoke frame 76 -> 62 ms avg, its longest pass 196 -> 152 ms; 5 BT underruns, all in smoke-outs, none heard (the music ducked): the frame's split over two passes held back. DUB SATTA 0 underruns. Flash +320 vs 10985AA4 (748,984 B; 123,396 B free), `.ram_text` +1,448 (29,340 B: the overlay), `.data`+`.bss` -64 (72,540 B: the phrase buffer -96, the rest not split apart), pool ±0 | +320 | +1,448 | -64 | ±0 |
| 2026-12-28 | E57F9BB7 | NPC melodica clips for DUB VERSION / DUB SATTA (clash_art.h MELUP / MELPLAY / MELDOWN per NPC, 3 frames each, MELDOWN the raise backwards: seq only): raised for its phrase, a frame a step while a note sounds (a SKANK in bursts, a SOLO held), lowered after; no ATTACK1 while it is up. Each NPC's FM-1 and melodica in a colour on the stage palette (convert_clash_v2.py + .staging/tint/tint.py): TUBBY-BOT lime (its ATTACK1 regenerated), ARK-201 cyan (its pink indexed to grey before). The art 333,659 -> 378,791 B of SC_ART_BYTES 378,880 (89 B spare: the next art needs a cap decision). Flash +45,056 vs 1C85263B (794,040 B; 78,340 B free), `.ram_text` ±0, `.data`+`.bss` +16, pool ±0 | +45,056 | ±0 | +16 | ±0 |
| 2026-12-28 | 934F8430 | The melodica first: a trick or a combo triggered while the NPC's melodica plays (or its phrase is due) dropped, the melodica kept (npc_mel_wins, satta.txt). Flash +48 vs E57F9BB7 (794,088 B; 78,292 B free), the rest ±0 | +48 | ±0 | ±0 | ±0 |
| 2026-12-28 | 00377E27 | The NPC's melodica zoomed on as a trick (its body shot, from its phrase due to lowered; wide again after the cooldown: satta.txt sc_stage_shot). Flash +44 vs 934F8430 (794,132 B; 78,248 B free), the rest ±0 | +44 | ±0 | ±0 | ±0 |
| 2026-12-28 | E55861E2 | The Redwoods map (uncommitted): HOME's SEQ to an overworld drawn in code (app.c map_*: redwoods, the trail, HOME's clearing, a camp a NPC with a mini sound system pumping on the beat while the music plays, a beaten NPC's flag gold), Player1 the stage's WALK clip shrunk at a sprint (no new art: SC_ART_BYTES unchanged, 89 B spare); PLAY at a camp: CLASH on that NPC's venue, the NPC always in the draw; the setup's FORMAT locked (1 V 1; 2 V 1 at 2 NPCs beaten, 3 V 1 at 3: pb_unlock); `pbank relock` / RX_RELOCK=1 (test image F7C1B5C2) forget the NPCs beaten. Map draw XIP (no RAM code), no pool (bands in the canvas). Receiver + speech vs 00377E27: flash +6,136 (800,268 B; 72,112 B of the slot free), `.ram_text` ±0, `.data`+`.bss` +256 (the tree table 192, the map's state), pool ±0. Hardware: not run | +6,136 | ±0 | +256 | ±0 |
| 2026-12-28 | 8862A835 | The smoke-out's tips (uncommitted): its header and footer bands (rows 0..40, 200..240) kept out of the smoke, faded to black in its first ~1.3 s and held black till it clears, then a trick or a combo at random from the tutorial's TIPS_P2 (no new table): the header its name in FONT_B (the trick name's, as PULL-UP's), the footer "PRESS BANK:" (the button yellow) over its recipe (white). Receiver + speech vs E55861E2: flash +824 (801,092 B; 71,288 B of the slot free), `.ram_text` ±0, `.data`+`.bss` ±0, pool ±0. Hardware: not run | +824 | ±0 | ±0 | ±0 |
| 2026-12-28 | D8F4D629 | The siren's JUMP (uncommitted): sfx.c SC_SFX_JUMP (CC 42 = 8), a boingy square jump: 9 steps springing up in shrinking bounces, 300 Hz to ~1.2 kHz, through a resonant low-pass (0.28 s), my own; siren MODE J JUMP (CC 109 126-127; the record's 4-bit mode), its trigger the sfx (a shot a tap, no siren tone, engine.c); PRESET's 11th, after RICOCHET. Receiver + speech vs 8862A835: flash +232 (801,324 B; 71,056 B of the slot free), the rest ±0. Hardware: not run | +232 | ±0 | ±0 | ±0 |
| 2026-12-29 | 8C12680F | The key guide and CLASH's MELODICA (uncommitted): satta.c sc_satta_guide_step (the held key's pitch classes lit at 50 %, kept to 45 %, each change after 400 ms steady) and sc_satta_grind / _grind_pts (a skank +3, root / 5th +2, scale +1, a miss halves, cap 16: x(16+g)/16 on the rules' points, after the 3-use cap and halving); app.c: the key LEDs' mid level (plat_lights_mid, no art), GLO SYNTH's ALGO the toggle (ARP's dub on, CLASH off at boot), the ear on the CLASH page only while MELODICA or its guide is on, the setup's MELODICA row on top (off at boot), side A's judged notes into the grind, cashed by its next hit (MELODICA GRIND said), from 0 at a side / page / abort / a non-trick freeze. All XIP (no RAM code), no pool. Receiver + speech vs D8F4D629: flash +1,884 (803,208 B; 69,172 B of the slot free), `.ram_text` ±0, `.data`+`.bss` +48, pool ±0, art ±0. CPU: the YIN now also in CLASH when opted in (~0.3 ms a 23 ms hop): not measured on hardware | +1,884 | ±0 | +48 | ±0 |
| 2026-12-29 | B896EB94 | MELODICA's grind shown and scored as it builds (THPS's grind, uncommitted): satta.c sc_satta_grind_note_pts (a scale tone 5, a root / 5th 10, a skank 20, x the chain's (16+g)/16; grace / miss 0) on side A's score at each judged note; its popup down with the score text (no banner): the notes' count, its grade, the multiplier (x1.00-x2.00), +points under MELODICA. Receiver + speech vs 8C12680F: flash +2,764 (805,972 B; 66,408 B of the slot free), `.ram_text` ±0, `.data`+`.bss` ±0, pool ±0, art ±0 | +2,764 | ±0 | ±0 | ±0 |
| 2026-12-29 | CAE7A831 | The siren's JUMP taken out (user: it didn't play as the other siren modes): SC_SFX_JUMP, MODE J, PRESET JUMP and their tests gone, CC 109 back to A-I. Receiver + speech vs B896EB94: flash -216 (805,756 B; 66,624 B of the slot free), the rest ±0 | -216 | ±0 | ±0 | ±0 |
| 2026-12-29 | 8204A358 | DUB SATTA merged into DUB VERSION (PLAY on the select; SEL its PULL-UP / SLAM again), VERSION's header the BPM (no score: freeform); button lights: the scene's button lit, the rest usable at the mid level, REC the tempo meter, PLAY lit green playing / red stopped; the NPC's beat lock (onsets binned on the clock's beat, its grid shifted onto the song's; clkauto.onset_tick +4 B). Receiver + speech vs CAE7A831: flash -124 (805,632 B; 66,748 B of the slot free), `.ram_text` ±0, `.data`+`.bss` +48, pool ±0, art ±0 | -124 | ±0 | +48 | ±0 |
| 2026-12-29 | 9C043109 | DUB VISION (uncommitted): ui/dubvis.h, a MilkDrop-style feedback picture (two 80 x 56 8-bit frames ping-ponged: zoom, swing, sine warp, a 2 x 2 blur read back; echo-repeat rings, reverb blobs, a beat wave; a 256-entry cosine palette drifting) blended 3x over DUB VERSION's venue under the NPC (art.h sc_art_bg_post) while an echo / reverb throw's tail rings, fading as the tail would; ~17-20 frames a second, the stage painted whole each, off: no cost. VERSION's trick popup: no score part. Receiver + speech vs 8204A358: flash +3,128 (808,760 B; 63,620 B of the slot free), `.ram_text` ±0, `.data`+`.bss` +9,520 (the frames 8,960 + the palette 512), pool ±0, art ±0. CPU and underruns on hardware: not measured | +3,128 | ±0 | +9,520 | ±0 |
| 2026-12-29 | E7610BDD | SEQ from any screen to the map (a match on: HOLD HOME TO ABORT). Flash 808,600 B (-160) |
| 2026-12-29 | C0E6F94C | Redwoods map V2 (uncommitted): ui/map_art.h from PixelLab (.staging/convert_map_v2.py): 240 x 186 backdrop 4 bpp deflated 10,038 B (unpacked into home_mem.img, tag 9), camps' sound systems 0.5x + Tiny PLAYER1 0.75x (stand, 8 N, 8 S) 4 bpp 11,929 B, the trail's 45 points; code-drawn trees / rigs / trail gone; camps gated by the NPC before, sound system once played (pb_unlock bits 4..6). Flash 827,980 B (+19,380), RAM 82,236 B (-192) |
| 2026-12-29 | BEB65B65 | Side B's melodica gate (uncommitted, on A48477B4: the CLASH NPC's melodica, LEVEL CHILL / MILITANT, no MELODICA row): Player1's keys muted 3 s after the NPC's last melodica note (held ones let go cleanly), outside it Player1's melodica drains the NPC's score (clamped at 0). Receiver + speech vs A48477B4: flash +132 (838,468 B), `.ram_text` ±0 (29,340 B), `.data`+`.bss` ±0 (82,444 B), pool ±0 | +132 | ±0 | ±0 | ±0 |
| 2026-12-29 | 8CE21749 | The tutorial's DUB stage grown (uncommitted, on 4967bd9): once the BT link and the music checks pass, the footer grows up to the header's foot at once: a 4-page story (FOREST SOUND, the old crew and their styles, DUB-1, the quest), then HOW TO PLAY (7 pages) only if the player asks (OCT+ on the story's last; HOME there: playing); each part counted on its own; a point a string, '|' its line breaks, '^' a centred name in the header's red shadow; FONT_B; OCT+ next / OCT- back, HOME (or past either end) closed; painted in two 100-row bands only as the gate flips or the page turns (the scene under it still; HOME's popups held off it). Cut from 27 pages to 11 (-2,632 B vs 20F05FA4) to make room for an ending. The trick list kept as the smoke-outs' tips. No art: SC_ART_BYTES ±0. Receiver + speech vs BEB65B65: flash +3,724 (842,192 B), `.ram_text` ±0 (29,340 B), `.data`+`.bss` ±0 (82,444 B), pool ±0 | +3,724 | ±0 | ±0 | ±0 |
| 2026-12-29 | 8B9ACA05 | FOREST SOUND, DUB VERSION's hidden mode (uncommitted, on 8CE21749): the whole crew beaten (CHILL or MILITANT) owes it after the match's card, then VERSION's select's 4th card (Player1's face). DUB VISION the stage's backdrop whole (its one field, dvis; dv_turn's frames reused); the map's three camp sprites fly in and stack, four backpacks (crops of the stage's layers: TUBBY-BOT's, tinted for ARK-201 / PROF-SCI, Player1's) lock on top, the crew fades in round it. Turns: 4 bars each on DUB SATTA's bar lines (TUBBY-BOT, ARK-201, PROF-SCI, Player1; no music: Player1's); an NPC's phrase never past its turn, no trick begun in its last bar, Player1's keys muted out of its turn (p1_gated), the NPC's preset on the knobs in its turn only; HOME / ARP / HOLD HOME reset the turns and DUB VISION. No art: SC_ART_BYTES ±0. Receiver + speech vs 8CE21749: flash +1,936 (844,128 B; 28,252 B free, the 4 KB melodica reserve kept), `.ram_text` ±0 (29,340 B), `.data`+`.bss` +32 (82,476 B: its state), pool ±0 | +1,936 | ±0 | +32 | ±0 |
| 2026-12-29 | 45751001 | FOREST SOUND refined (uncommitted, on 8B9ACA05): HOME's clearing its backdrop (header and footer too); the assembly now 11 cabinets cut on the way in from the three venues' own backdrops (rects, no new art: cutting them out of the venues measured +641 B, their tiles near-unique) into the pool (9,706 B), jumbled into one stack, each flying in from the left or right and locking; drawn through the camera. Wide: no DUB VISION; zoomed: DUB VISION over black fades in with the header and footer (bars_dark, faded not snapped). Player1 HOME's frames centre stage (sat at the FM-1 on the beat; the melodica up in its turn, PLAYING's first 5 frames: `sc_inflate_head`, the stage slot's head of the 55 KB stream); PROF-SCI mirrored to the stack; the crew placed round it. SC_ART_BYTES ±0. Receiver + speech vs 8B9ACA05: flash +1,476 (845,604 B; 26,776 B free, the 4 KB melodica reserve kept), `.ram_text` ±0 (29,340 B), `.data`+`.bss` +32 (82,508 B), pool +9,708 (317,460 B: the cut pieces) | +1,476 | ±0 | +32 | +9,708 |
| 2026-12-29 | 1F4CBD11 | FOREST SOUND staging (uncommitted, on 45751001): the crew one size (Q8 150) on one row, Player1 (HOME's frames, scaled) and PROF-SCI mirrored facing in; a zoom: the turn's one slides to centre stage as the others fade (with the bars going dark), then the camera; back the other way; an NPC's turn callout STEPPING UP. Receiver + speech vs 45751001: flash +480 (846,084 B; 26,296 B free), `.ram_text` ±0, `.data`+`.bss` ±0 (82,508 B), pool ±0 | +480 | ±0 | ±0 | ±0 |
| 2026-12-29 | 9787B3E1 | FOREST SOUND's stack rearranged (uncommitted, on 1F4CBD11): 9 pieces, a centre tower (bins, woofers, the orange cluster, two woofers, the CLASH banner) between two side towers (the column + LED panel, the grey cabinet + horns); nothing overhanging. Receiver + speech vs 1F4CBD11: flash -32 (846,052 B; 26,328 B free), `.ram_text` ±0, `.data`+`.bss` ±0, pool -1,340 (316,120 B) | -32 | ±0 | ±0 | -1,340 |
| 2026-12-29 | A5CB09B2 | FOREST SOUND smoothing (uncommitted, on 9787B3E1): 8-bar turns; Player1's melodica zoom (the NPCs' code); TUBBY-BOT and PROF-SCI swapped (stage offsets int16: 212 overflowed int8); the stack's clock, bounce and shake latched once a DUB VISION frame (no box of another moment); DUB VISION 30 fps in FOREST SOUND (33 ms); wide: no bass bounce (a whole repaint a frame), DUB VISION held while hidden. Receiver + speech vs 9787B3E1: flash -616 (845,436 B; 26,944 B free), `.ram_text` ±0, `.data`+`.bss` +32 (82,540 B), pool ±0 | -616 | ±0 | +32 | ±0 |
| 2026-12-30 | 151E3988 | c4c5bfb, on A5CB09B2 (the timing images between, RX_MON, folded in here; their temporary monitor slots removed): repaints banded at 16 ms a pass (rolling, figure-sized ones whole, no clobber of a pending whole one); cones on the VERSION / CLASH venues; the unlock popup on the map after a defeat and MILITANT's rules popup (one note panel, an overlay); PICK SELECTOR, the redwood card, the tutorial's lime and name shadows, the cough at the default rate; HOME's DUB VISION once FOREST SOUND is unlocked (fade to black, the picture over the clearing, bars dark, a kick's 3 s, the melodica stands Player1 first, brighter on HOME); six DUB VISION presets morphing into a random next (~8 s held, ~4 s morph); HOME's sky no longer unpacks a BOOT clip over Player1's; MILITANT: 32-bar volleys and a NEXT at side B's start. Receiver + speech vs A5CB09B2: flash +6,816 (852,252 B; 20,128 B free), `.ram_text` ±0 (29,340 B), `.data`+`.bss` +288 (82,828 B), pool ±0 (316,120 B) | +6,816 | ±0 | +288 | ±0 |
| 2026-12-31 | DEECBF75 | 7778f2d, on 151E3988: the Bluetooth receiver takes 48 kHz SBC (caps 0x3f: an LG TV paired but could not stream at 44.1 only), read down to 44.1 by the reader's ASRC (a fixed Q32 base step, 3900 / 44100, beside its drift trim: no new buffer or filter); the TV streamed 4.4 min on hw, the ring never empty. Receiver + speech vs 151E3988: flash +120 (852,372 B; 20,008 B free), `.ram_text` ±0, `.data`+`.bss` ±0, pool ±0 | +120 | ±0 | ±0 | ±0 |
| 2026-12-31 | 38EBEADB | On DEECBF75: HOME's DUB VISION as VERSION's (user): blended through the clearing (no fade to black, the bars as ever), its frames only between the header and the footer (their redraw each frame was the footer's stutter), drawn in small bands, one BAND_MS a pass, a frame sent whole before the next (HOME_DV_FRAME_MS 66: the LCD sends ~30 ms a frame, hw); the map: the camps' light 2x (SC_DV_GLOW_GAIN), only its columns sent, the map whole only when owed (map_drawn: a redraw a pass, 66 ms each, hw). Receiver + speech vs DEECBF75: flash +172 (852,544 B; 19,836 B free), `.ram_text` ±0, `.data`+`.bss` +16 (82,844 B), pool ±0 | +172 | ±0 | +16 | ±0 |
| 2026-12-31 | 8D290B80 | On 38EBEADB: Bluetooth's turn mid-pass (smk_blit: plat_yield at most every DRAW_YIELD_MS 5 ms, device only): the A2DP receiver runs in the main loop, so a long pass (a smoke frame's whole screen, the stage's repaints, 60-130 ms) ran the ring dry; hw 4.3 min: 0 underruns (5 before), ring low 23 ms. Receiver + speech vs 38EBEADB: flash -20 (852,524 B; 19,856 B free), `.ram_text` ±0, `.data`+`.bss` +16 (82,860 B), pool ±0 | -20 | ±0 | +16 | ±0 |
| 2026-12-31 | FFCDC612 | On 8D290B80: the stage's band loops share one BAND_MS a pass (stage_pass_t0: stage_turn's, stage_pending's, ENERGY FX's each had one); a smoke frame skips the header once the bands are black (never sent). hw over BT (a TV): stage pass mean 43 -> 40 ms, longest 132 -> 115 ms, smoke frames unchanged (~50 ms), 0 underruns. Pipelined LCD DMA (draw the next band while the last sends) left for later: only if longest passes pass ~120 ms with BT starving. Receiver + speech vs 8D290B80: flash +36 (852,560 B; 19,820 B free), `.ram_text` ±0, `.data`+`.bss` ±0, pool ±0 | +36 | ±0 | ±0 | ±0 |
| 2026-12-31 | 5EC22A8D | On FFCDC612 (code review): HOME's and the stage's pass budgets on a flag of their own (t0 | 1 ran 1 ms ahead: on half the passes the budget spent before it began, one band); Player1's HOME step painted whole at once when a repaint is under way (joined to DUB VISION's, its head waited passes behind the bands: cut off, hw); SITDOWN / the stand-up at their own 110 ms a step (SC_HOME_SIT_MS; the beat's 320 ms cap at reggae tempos: 1.3 s a move). The review's media-only BT pump tried and dropped (it stops at the first other packet in the FIFO, BLE MIDI's: 11 underruns, hw): plat_yield kept. hw over BT 4.7 min: 0 underruns, ring low 30 ms. Receiver + speech vs FFCDC612: flash +232 (852,792 B; 19,588 B free), `.ram_text` ±0, `.data`+`.bss` ±0, pool ±0 | +232 | ±0 | ±0 | ±0 |
| 2026-12-31 | 8A4AB509 | On 5EC22A8D: HOME's zoom state pruned (sc_home_zoom, sc_home_zoom_cx, sc_home_bg_skip, home_bars_dark and sc_home_draw_d's zoomed path: fixed since HOME's DUB VISION took VERSION's blend). The per-pass redraw hunt: hw counters (MIDI in, the master's %, status / BLE / messages) found none idle on HOME (8 in 70 s) or on the map with music (0 in 40 s); the earlier burst was the player's, and map_drawn keeps a redraw to the header there. Host screenshots identical. Receiver + speech vs 5EC22A8D: flash -12 (852,780 B; 19,600 B free), rest ±0 | -12 | ±0 | ±0 | ±0 |

## Measured: v2-slim, the pre-BT test features removed (receiver + speech 92171596, plain 9EEF813A; host 2026-12-24)

Gone: the groove (bass, drums, skank organ / keys, guitar chop, its siren throws), the riddim and one-shot players,
the sample bank and its baked backspin, the section cues, the crate deal, dub plates (patrec, the SysEx path, the
web press), the dub stamps and their slot / riddim picks, repeat-riddim penalties, and the MIDI bass track's voice.
A Bluetooth dropout in a round is now held silent and faded back in at a bar line (`SC_TUNE_DROP`), not covered
by a synth groove. The REWIND pull-up is silent until the stream backspin lands. `SC_MC_BANK_BYTES` is gone: the
flash-data cap is the art's alone.

| Image (receiver + speech) | before (with the bank) | v2-slim | freed |
|---|---|---|---|
| Flash: app image, of 581,564 B | 554,440 B (27,124 free, 4.7 %) | 522,772 B (58,792 free, 10.1 %) | 31,668 B |
| RAM code `.ram_text`, of 32,768 B | 24,660 B | 22,760 B | 1,900 B |
| RAM `.data` + `.bss`, of 98,304 B | 69,724 B | 63,860 B | 5,864 B |
| Pool, of 344,064 B | 283,948 B | 283,948 B | 0 |

The plain image is 476,524 B. CCs 104 and 107-116 lost their engine meanings: 104 (STAMP) and the clash commands
3, 6 and 7 are refused, 107 is only the REWIND + slam combo's fader, and 108-116 did nothing (since 2026-12-26 108-112 are the dub siren's panel, on the FX channel).

## Handoff (2026-12-21)

- **Stage view:** approved and committed locally on `clash-mode-v2` (f6e6698), not pushed. `base/` is at 0dfcbf5; the
  tags and `.staging/` are untouched. The art converter is in `build/clash_art/` (git-ignored: a clean of `build/` loses it).
- **Bluetooth underruns:** filed as a separate, pre-existing receiver issue (docs/BT_RX_CHECKLIST.md, open items).
  ovrms / und / lost 0 / 1 / 0 in block 4 (stage view on) and in block 5 (off). In that session: render peak 3,526 us,
  0 dropouts after boot, 0 crashes. The most in any run is 3,617 us: plan on 156 us of headroom.
- **Next:** triggers for the baked attacks (Player1 Attack1, MC Attack); the first-window TIMER5 gap (below).
  `SC_ART_BYTES` has 1,216 B left (combat subset (a), below).

## Measured: the Clash stage camera and open rounds (plain 19CA27B9, receiver CDC5F552, vs a383eeb; hardware 2026-12-21)

The stage has a camera (`ui/art.h`): side A wide (1x), side B on the crew (2x: a 120 x 83 window filling rows
32..197, left on the first NPC standing, never past x 14 so Player1 stays out; the whole crew: x 0, the MC's edge
cut). Each side A round win knocks out the next NPC standing (Speaker, Selector, MC): the camera locks on it (2x), it
goes to `SC_ART_PAL_DIM`, then a 4 x 4 dither keyed to the screen's pixels (16/12/8/4/0, 120 ms a step), and it stays
hidden. A move eases over 450 ms (log zoom, the centre carried across), a frame a stage repaint in 7 bands of <= 6,480
px; integer shots draw runs straight through the camera, moving frames sample a 1:1 world rect from the canvas's
spare rows. Main loop only, 12 B of state, no buffer of its own. Credits: Bass Something 2 (MPL-2.0, adapted) and
FM-Dub (ideas only), CREDITS.md.

The clash's rounds are open: it ends when side A's wins reach `cfg.crew` (3, the NPCs); ties and side B's wins go on.
Clash mode judges each pair (side A's volley, side B's); the stream's handoff stays at the A-to-B boundary. The HUD's
title is "ROUND n".

| Store | Plain | Receiver | Δ |
|---|---|---|---|
| Flash: app image | 294,552 -> 296,460 B | 335,544 -> 337,444 B | +1,908 / +1,900 B (code) |
| RAM (`.data` + `.bss`) | 47,292 -> 47,308 B | 55,020 -> 55,036 B | +16 B (the camera) |
| RAM code (`.ram_text`) | 15,488 B | 15,504 B | ±0 |
| Pool | 245,848 B | 261,912 B | ±0 |

Host: a move is ~24 frames at 20 ms a frame; each shot's integer path = the 16.16 sampler; every move stays in the
world and its bands' world rects in the canvas's spare rows.

On hardware, an iPhone streaming (on shuffle: track changes fall inside the windows), the 5 min FX load (side A given
every verdict: three rounds, the crew knocked out, a rematch; the camera moving every round):
- camera only (A9F489AA, the old 4-round rules): `maxus` **3,377 us**, BT ovrms / und / lost **0 / 0 / 0** at 5 and at
  10 min up, dropouts 0, crashes 0.
- open rounds (CDC5F552): `maxus` **3,351 us, 422 us under the 3,773 us gate**; BT **0 / 0 / 0** at 5 and at 10 min
  up: the BT gate passes; dropouts 0, crashes 0, `late` 1; CPU0 ~39% under load, CPU1 13%; the longest main-loop pass
  25.6 / 23.3 ms. Each clash ended on the third round and rematched.
- The crew's groove (plain E4398439, receiver C8732B67): on side B those standing play their idle; on side A's turn
  they hold frame 0 until side A's stamps + pull-ups, less its repeat penalty, reach 2 (`SC_ART_HYPE_UNLOCK`); no
  clash on: they groove. Flash +112 B, RAM ±0 (a probe byte in padding), no art bytes. It only removes steps.
  Hardware (C8732B67, iPhone streaming, a 4.5 min load with two pull-ups in each round 1): `maxus` **3,263 us**, BT
  0 / 0 / 0, dropouts 0, crashes 0, TIMER5 `gap` 128 us (no first-window spike this time). Seen on the screen: the
  stare-down, the unlock on the second pull-up, side B's groove, the knocked out hidden.
- The stage's attacks (plain DAD8EC04, receiver EF2A87EA): Player1's Attack1 on each side A round win (the camera
  wide and at rest first, the knock-out after it); the MC's attack on side B's bars 1, 5, 9, 13 (the camera on the
  crew, at rest). Never on a pass a move or cut draws; split steps banded as before. Flash +704 / +732 B, RAM +16 B.
  Hardware (EF2A87EA, 5 min load): `maxus` **3,231 us**, BT 0 / 0 / 0 at 5 and 10 min, dropouts 0, crashes 0.
- Player1's walk-in (plain F208577B, receiver 1279C172): the stage up with no clash on, Player1 from 106 px right
  (off the screen) to its place, 9 px every 100 ms, its idle on; the clash started midway snaps it in place. Largest
  step 7,360 px in 2 bands. Flash about +740 B, RAM ±0.
- Player1's footwork (plain 303E618E, receiver 7F5E5631): at home in the wide shot, at rest, 0 / -4 / 0 / +6 / +12 /
  +6 / 0 px a step, a random hold of 0.4-0.9 s at each end, a random dwell of 1.5-3.5 s between; off in side B's
  shot, walks, attacks and fades (home first, a pass of its own). Largest step 7,360 px in 2 bands. Flash about
  +1 KB, RAM ±0. Hardware (7F5E5631, 5 min load): `maxus` **3,043 us**, BT 0 / 0 / 0, crashes 0; one audio dropout
  about 12 s in, likely the iPhone stream paused then (the user paused it around then); not seen again in a
  repro of 8 pull-ups over 4 clashes, a pause included.
- Player1's combo attacks (plain AEAAEE6F, receiver 88E65B51): Attack2 and Attack3 baked (run-length 9,462 + 9,816
  B, tables +74 B: art 104,152 B of `SC_ART_BYTES` 102 KiB = 104,448 B; flash data 230 KiB of `SC_FLASH_DATA_CAP` 231
  KiB). Side A's hype tiers, once each a round: 1 / 2 / 3 without a riddim bank (stamps refused: three pull-ups are
  all a round has; seen refused on the FM-1 too), 3 / 4 / 5 with one. Each: a 2x integer zoom on Player1 (window x
  113..233, y 109..192), the attack once the camera rests, then wide; side A's round over (JUDGE, side B, abort):
  its idle first, a pass of its own. A step at 2x: <= 6 bands. Flash +19,928 B (plain) / +19,972 B (receiver), of
  it art 19,352 B; RAM, `.ram_text`, pool ±0. Hardware (88E65B51): the load ran before the phone had reconnected
  after the install (`ppm` 0: no stream): dropouts 0 over 102 readings, crashes 0, all three zoomed tiers each
  round 1; streaming later (snapshots 3..5, no load): `maxus` **3,263 us**, BT 0 / 0 / 0. A load while streaming
  is owed.
- The ~17,200 us TIMER5 `gap` (88E65B51's snapshots): absent while nothing streamed (167 / 1,987 us), there in the
  window the phone connected (`ppm` 0 -> 365) and the next, gone after (132 us): the phone connecting, not the stage.
- Dub plates (plain BF23D05C, receiver 71E30F6C; host and Node only): a pattern record (engine/patrec.h, 26 + 66 a
  bar + 4 B, 8 bars at most: 558 B) sent over SysEx (APP_SYSEX: app.c, main loop, chunked, CRC-32, replies only with
  queue room), decoded into the RAM slot the audio thread is not playing, handed over at a bar line by one word
  (sc_groove_rec); the groove's voices play it (SC_GROOVE_REC). No heap, no store writes, no render (DSP) code
  changed: the sequencer step picks the plate's bar. RAM +2,016 B (.bss: the record 558 B and two 8-bar slots),
  flash +2,556 B (plain) / +2,764 B (receiver); `.ram_text`, pool, art (296 B spare) and `SC_FLASH_DATA_CAP`
  unchanged. ELF (llvm-size -A): plain .text 303,060, .ram_text 15,488, .data 2,956, .bss 46,364, .pool 245,848,
  .noinit 2,236; receiver .text 344,076, .ram_text 15,504, .data 3,180, .bss 53,868, .pool 261,912, .noinit 2,236.
- Record crate (plain C9A59959, receiver 90790063; host and Node only): engine/plate.* renamed engine/patrec.*
  (`sc_patrec_*`, `SC_GROOVE_REC`) so "plate" stays the clash's dub stamps. A fixed RAM crate of 4 records
  (`sc_patrec_crate`, 2,260 B .bss) keeps each received plate as its checked record (encoded: an 8-bar plate 558 B,
  not the 730 B it decodes to), beside the active/staging decoded pair; SysEx END [slot] keeps it (none/7F: first
  empty, else the oldest), 05 RECALL slot decodes it into staging for the bar-line handoff (at once when still),
  06 CLEAR slot (7F: all). Main loop only: no heap, store writes, logging or audio-thread work; no DSP changed.
  RAM +2,272 B (plain .data+.bss 51,612) / +2,292 B (receiver 59,340); flash +476 B (plain 321,980; receiver
  363,236); pool, `.ram_text`, art (296 B spare) and `SC_FLASH_DATA_CAP` unchanged. No CC recall: CCs 102-119 are
  all taken. Deferred: a shared voicing table for 8-bar plates (chords as indices) needs a record v2 and the
  page's encoder; the encoded crate already saves 172 B a full slot.
- Open: TIMER5 `gap` ~17,200 us in the first 5 min of each of the last three installs (134-141 us after); GLO toggles
  do not reproduce it (171-193 us). Probably the boot or the phone connecting; not audio (no dropouts).

## Measured: the Clash stage cast, combat subset (a) (plain 960ACCF8, receiver EE6B7841, vs 69ee582; hardware 2026-12-21)

Baked: the four idles + Player1 Attack1 + MC Attack (nothing plays them yet: the next step wires triggers); the other
attacks and Defense stay manifest entries. Frames are run-length coded in flash (`art.h`: a u16 row offset per row,
then runs of up to 16 px, one byte each: `(length - 1) << 4 | colour`). The Selector stands on the crew's ground line
(feet at row 190, y 128-190). The no-overlap rule is the idles'; attacks layer over a neighbour (MC Attack to x 136,
Player1 Attack1 from x 116). The stack behind the Speaker (x 0-48, rows 118-197) is one shade darker in the background
(1,644 px, 0 B; rows >= 198 and 26..31 checked unchanged by the converter); no dancer silhouettes yet.

A main-loop pass redraws one band of at most `SC_ART_REDRAW_PX` (6,715 px): a larger step (Attack1's, up to 10,413
px) goes in bands over consecutive passes, the other characters held until it is done; the stage's whole paint goes
the same way (7 bands of 27 rows, 6,480 px; before, two strips of 19,920 px in one pass). Host: the largest band 6,696
px, and banded steps of the idles and both attacks = full repaints.

| Store | Plain | Receiver | Δ |
|---|---|---|---|
| Flash: app image | 273,608 -> 294,552 B | 314,496 -> 335,544 B | +20,944 / +21,048 B (the art +20,899 B) |
| RAM (`.data` + `.bss`) | 47,276 -> 47,292 B | 55,004 -> 55,020 B | +16 B (the pending band rect) |
| RAM code (`.ram_text`) | 15,488 B | 15,504 B | ±0 |
| Pool | 245,848 B | 261,912 B | ±0 |

Caps: `SC_ART_BYTES` 64 -> 84 KiB (84,800 B in use: run-length sprites 56,238, tables 418, background 28,080,
palettes 64; 1,216 B left), `SC_FLASH_DATA_CAP` 204 -> 212 KiB. Run-length coding: the idles 35,485 -> 27,294 B.

On hardware (receiver EE6B7841, stage view on, an iPhone streaming, `bt 19`, the 5 min FX load, 104 readings):
`maxus` **3,391 us, 382 us under the 3,773 us gate** (3,323 us on 69ee582). Dropouts 0, crashes 0, `late` 1; CPU0
25-43%, CPU1 13%; the longest main-loop pass 22.9 / 23.1 ms. BT ovrms / und / lost **0 / 0 / 0 at 5 min up**, 0 / 1 / 0
at 10: one underrun, so the BT gate still fails (the known receiver issue, docs/BT_RX_CHECKLIST.md). TIMER5 `gap`
17,269 us in the first 5 min (boot, the phone connecting, the view put up by hand), 138 us in the next; four GLO
toggles after the run read 171-193 us each, so the stage's paint is not what stalls it.

## Measured: the Clash stage cast, idles (plain DE903134, receiver 2F8076B9, vs f6e6698; host and hardware 2026-12-21)

The turning sound man is gone. The stage now has a cast of four: the NPC crew (Speaker, Selector, MC) on the left at
half scale, standing on the ground (x 0-42, 39-83, 78-130; they overlap each other by 3-5 px and composite back to
front), and Player1 at 1:1, waist-up, in the old sprite's place (x 134-217, y 118-198). Each plays its idle (5 frames,
200 ms), a quarter frame after the one before (player, speaker, selector, MC), and a main-loop pass steps at most one
of them: a step redraws one character's dirty rectangle with the background and the whole cast in it, **6,640 px at
most** (6,715 before; 15,279 if all four stepped at once). Rows 26..31 and the band from row 198 are never drawn. The
render has no new code. The converter (`.staging/convert_clash_chars.py`, its manifest in `.staging/characters/`) keeps
the background and both palettes byte for byte, crops each frame to its own box, shares frames by content across clips
and drops tail frames equal to frame 0. Attack / Defense clips are parsed with their frame counts but bake no pixels.

| Store | Plain | Receiver | Δ |
|---|---|---|---|
| Flash: app image | 259,544 -> 273,608 B | 299,952 -> 314,496 B | +14,064 / +14,544 B (the art +13,875 B; code and alignment 189 / 669 B) |
| RAM (`.data` + `.bss`) | 47,260 -> 47,276 B | 54,988 -> 55,004 B | +16 B (each character's clip, step and due time) |
| RAM code (`.ram_text`) | 15,488 B | 15,504 B | ±0 |
| Pool | 245,848 B | 261,912 B | ±0 |

Caps: `SC_ART_BYTES` 52 -> 64 KiB (63,901 B in use: sprites 35,485, tables 272, background 28,080, palettes 64), so
`SC_FLASH_DATA_CAP` 192 -> 204 KiB (MC bank 128 KiB + art 64 KiB). The app slot keeps 280 KB free on the receiver.

| Clip | GIF | RGB565 raw | 4-bit cropped | deduplicated | in flash |
|---|---|---|---|---|---|
| Speaker idle / attack | 21,330 / 39,988 | 324,000 / 583,200 | 6,594 / 12,881 | 6,594 / 11,579 | 6,594 / 0 |
| Selector idle / attack | 15,419 / 30,327 | 295,840 / 532,512 | 6,279 / 13,216 | 6,279 / 11,977 | 6,279 / 0 |
| MC idle / attack | 19,232 / 34,080 | 324,000 / 583,200 | 7,778 / 13,795 | 7,778 / 12,331 | 7,778 / 0 |
| Player1 idle | 16,892 | 324,000 | 14,834 | 14,834 | 14,834 |
| Player1 defense / attack 1-3 | | | 22,465 / 36,303 / 17,974 / 16,822 | 22,465 / 33,565 / 15,236 / 14,084 | 0 |
| All | 270,101 | 4,787,776 | 168,941 | 156,722 | **35,485** |

An attack shares its frame 0 with the idle; no clip had tail frames equal to frame 0; Defense (a 192 px canvas) shares
nothing. Diffs against frame 0 saved under 3% (the whole body sways), so frames are stored whole. Steps on a future
attack clip would redraw up to 10,413 px (Attack1), over the 6,715 px baseline: stagger or split them when wired.

On hardware (receiver 2F8076B9 installed, stage view on with the four idles playing, an iPhone streaming, `bt 19`
throughout, a 5 min load with the FX bus on CPU1, 104 readings; stats at 5 and 10 min up): `maxus` **3,323 us, 450 us
under the 3,773 us gate** (3,617 us the most before). Dropouts 0, crashes 0, `late` 1 (the boot window); CPU0 25-43%
(about 38% under load), CPU1 13%; the longest main-loop pass 25.6 ms (24.2 ms in the second 5 min).
BT ovrms / und / lost 0 / 1 / 2 at 5 min up, 0 / 1 / 3 at 10: **the BT 0/0/0 gate fails again**, as in f6e6698's
runs (with the stage view on and off). It stays the known, separate receiver issue (docs/BT_RX_CHECKLIST.md).

## Measured: the Clash stage view, prototype (plain 308882F4, receiver E8AC3449, vs 6e8eec9; hardware 2026-12-20)

GLO on the clash page swaps the text HUD (the default) for a stage view: a 240 x 240 background, the sound man turning
(8 frames, 200 ms each) and a HUD band. The art is 4 bits a pixel in flash (`ui/clash_art.h`), unpacked by the main
loop into the existing canvas (`ui/art.h`). A turn redraws only the two frames' boxes, 6,715 px at most (of 57,600).
The render has no new code. Rows 26..31 stay the meter's.

| Store | Plain | Receiver | Δ |
|---|---|---|---|
| Flash: app image | 208,112 -> 259,544 B | 248,564 -> 299,952 B | +51,432 / +51,388 B (the art 50,026 B; code and alignment 1,406 / 1,362 B) |
| RAM (`.data` + `.bss`) | 47,260 B | 54,988 B | ±0 |
| RAM code (`.ram_text`) | 15,488 B | 15,504 B | ±0 |
| Pool | 245,848 B | 261,912 B | ±0 |

Art sizes at 4 bits: background 28,800 B (28,080 without the meter's rows); frames 65,536 B full, 32,000 B cropped to
the waist up in one box, 21,834 B with each frame in its own box (used).

Hardware (E8AC3449 on FM-1_2400, a fresh install, one 5 min run of B6's load, the stage view up, **no phone**): `maxus`
**2,807 us**, 966 us under the 3,773 us gate (2,828 us before, same load). `gap` 187 us, `late` 1 (in the first 5 s),
dropouts 0 after boot over 103 readings, no crashes; CPU0 30% on average, 45% at most, CPU1 13%; the longest main-loop
pass 24.7 ms.

With a phone streaming (same install, `bt 19` throughout, a full 5 min load, 104 readings): `maxus` **3,617 us**, **156 us
under the gate** (3,459 us, 314 us under, before the stage view).
BT ovrms / und / lost 0 / 0 / **1**: one packet lost, no underrun. `late` 1 (first 5 s), dropouts 0 after boot, no
crashes; CPU0 41% on average, 57% at most, CPU1 13%; the longest main-loop pass 29.2 ms.

Then a back-to-back pair with a phone streaming (receiver 68423F61, the same code; a restart before each, a 5 min load,
103 readings each, counters read at 10 min up, after the load):

| | Stage view off | Stage view on |
|---|---|---|
| `maxus` (gate 3,773 us) | 3,499 us, 274 us under | 3,491 us, 282 us under |
| BT ovrms / und / lost | 0 / 0 / 0 | **73 / 2 / 3** (0 / 0 / 0 at 5 min up) |
| Dropouts after boot / crashes | 0 / 0 | 0 / 0 |
| CPU0 average / most; CPU1 | 39% / 56%; 13% | 39% / 56%; 13% |
| Longest main-loop pass, to 5 min / 5 to 10 min | 35.0 / 32.0 ms | 38.8 / 18.4 ms |

- The stage view adds nothing measurable to the render peak here. The 3,617 us above did not repeat; **plan on 156 us**.
- **The stage-view run fails the gate (BT 0 / 0 / 0).** Its errors came between 5 and 10 min up: the load's last 3 min or
  the 2 min after it. The longest main-loop pass in that time was 18.4 ms, against ~93 ms of buffer, so a stalled
  main loop does not explain them. The song was on a loop; the cause is not shown.

Then one 35 min session without a restart (2026-12-20/21): one continuous mix, six blocks on the 5 min snapshots, each with
272 s of load. BT counts are what each block added; `maxus` is the most since the start (3,491 us before):

| Block | Stage view | `maxus` | ovrms / und / lost | Longest main-loop pass |
|---|---|---|---|---|
| 1 | off | 3,504 us | 0 / 0 / 0 | 34.6 ms |
| 2 | on | 3,504 us | 0 / 0 / 0 | 26.0 ms |
| 3 | off | 3,504 us | 0 / 0 / 0 | 36.1 ms |
| 4 | on | 3,504 us | 0 / **1** / 0 | 31.7 ms |
| 5 | off | 3,526 us | 0 / **1** / 0 | 35.1 ms |
| 6 | on | 3,526 us | 0 / 0 / 0 | 40.7 ms |

- Dropouts after boot 0, crashes 0; CPU0 39% on average, 56% at most, in every block.
- **Block 4 fails the gate (BT 0 / 0 / 0).** Block 5 failed the same way with the stage view off, so the stage view is
  not needed for an underrun: 1 in 3 blocks either way. An earlier receiver (6A7FAA02) had 2 in 35 min too.
- Committed with that exception, by decision (2026-12-21). The underrun is a separate, pre-existing receiver issue, to
  look at next: docs/BT_RX_CHECKLIST.md, open items.

## Measured: the FX bus on the second core, and the CPU readout (vs B6, 3df730d; hardware 2026-12-20)

`fm1.toml cpu2 = true, cpu2_fallback = true`. `sc_engine_fx_job` (the echo, then the spring) is CPU2's job for each
32-sample block, while CPU0 renders the dry block; CPU0 waits for it before the bus sums. The job hears the dry signal
exactly one block (0.73 ms) late, on one core or two, so the output is bit-identical running, fallen back or barred.
It touches only `fx_in`, `fx_ret`, the echo and the spring, which CPU0 changes only before the handoff or after the
wait. A dropped job is redone on CPU0. The Bluetooth feed stays CPU0's.

The header shows both cores' load and the dropouts on every page (`app.c` `cpu_poll`): now / the most of 5 s, and the
renders late since 5 s after power-on. The screen reader's whole-screen reading has them too.

| Store | Plain | Receiver | Δ |
|---|---|---|---|
| Flash: app image | 204,940 -> 208,112 B | 245,588 -> 248,564 B | +3,172 / +2,976 B (the readout: 596 / 488 B) |
| RAM (`.data` + `.bss`) | 43,848 -> 47,260 B | 51,580 -> 54,988 B | +3,412 / +3,408 B (2,816 B is CPU2's stack) |
| RAM code (`.ram_text`) | 15,208 -> 15,488 B | 15,220 -> 15,504 B | +280 / +284 B of 32,768 |
| Pool | 245,848 B | 261,912 B | ±0 |

Hardware (receiver builds on FM-1_2400, a fresh install each, B6's load: USB stream routed, three heads + PUSH, spring
at DECAY 127, B4 swept, vocal cancel on, clash rounds running):

| Run | `maxus` | Gate (3,773 us) |
|---|---|---|
| B6, repeated the same day | 3,589 us | 184 us under |
| FX bus on CPU2 | 2,810 us | 963 us under |
| The same, with the readout | **2,828 us = 48.7%** | **945 us under** |
| The same, plus a phone streaming (A2DP SBC) | **3,459 us = 59.6%** | **314 us under** |

- Load read from the header, no phone, 103 readings: CPU0 30% on average, 45% at most; CPU1 13%. Both are smoothed over ~16
  renders, so they read lower than `maxus`.
- Audio dropouts 0 after boot (header; `stats` late 0, 0 and 1, the 1 in the first 5 s). No crashes. CPU2 on, never
  gave up; 420 B of its stack used.
- With the phone streaming (89885cd, one 5 min run, 96 readings): CPU0 39% on average, 56% at most; CPU1 13%. BT
  ovrms / und / lost 0 / 0 / 0 with `bt 19` (connected, SBC, playing into the mix), trim -357 ppm; audio dropouts 0
  after boot (`stats` late 1, in the first 5 s); no crashes; CPU2 never gave up.
- **Headroom: plan on 314 us, not 945.** Bluetooth adds ~630 us to the worst render, all on CPU0. B6 was not measured
  with a phone, so CPU2's gain in that case is not known.
- The run was short: the earlier 35 min receiver test (6A7FAA02) had 2 underruns, both after the 25 min mark, so a
  long run with CPU2 on is still owed.
- `fm1_remote.py log`'s "gap / late" is TIMER5's (the key and light scan's gaps over 300 us), not the audio's. It
  reads ~2,000 us / 2 once, 280-330 s after a start, on B6 and on this build alike: probably the 5-minute stats write.

## Measured: Stage B6 L-R vocal cancel (plain BC7080CB vs 367E60BF, receiver 2EF3DC22 vs 9759FE11; hardware 2026-12-20)

`app/engine/vcancel.h` (header only, inline in both folds) cancels the centre of a stereo source where it folds to
mono: the Bluetooth ring (`btin.c fold`) and the USB route (`sc_usbroute_fold`, which replaces app.c's own loop).
Cancelled, the output is the side signal (L - R) / 2 plus the mid through a 90 Hz Butterworth low-pass (the
isolator's crossover), so the kick and bass stay. It works in 24-bit scale (the Bluetooth int16 << 8), so the
90 Hz states keep sub-LSB precision.

It is OFF by default. While off, the fold is `(L + R) >> 1`, bit-exact, with no other work. Each change crossfades
over 441 frames (10 ms), and the low-pass starts clear when engaged. CC 17 (>= 64 on) sets both inputs. JUDGE and
ABORT fade it off, as with B4; a panic snaps it off. A mono source (L = R) keeps only its low end while on.

| Store | Plain | Receiver | Δ |
|---|---|---|---|
| Flash: app image | 203,748 -> 204,940 B | 244,988 -> 245,588 B | +1,192 / +600 B |
| RAM (`.data` + `.bss`) | 43,768 -> 43,848 B | 51,484 -> 51,580 B | +80 / +96 B (two `sc_vcancel`) |
| Pool, RAM code (`.ram_text`) | ±0 | ±0 | ±0 (the folds stay in XIP) |

Host (`test_engine.c`, `usbroute.txt`):
- Off: the plain fold, bit-exact; the USB fold is `sat16((L + R) >> 9)`, as app.c had it.
- On, a centre tone: -41.9 dB at 1 kHz, -61.5 dB at 3 kHz; 50 Hz is kept (-0.40 dB). The side passes at 0.00 dB.
- The Bluetooth fold cancels a centre tone by 41.9 dB, with no clips.
- Engaging and releasing don't click (d2 at the signal's own). The filter rests 441 frames after the release.
- The CC, JUDGE / ABORT and panic work.
- `usbroute.txt`: a routed L = R tone falls from ~2,900 to 303 on the smoothed RMS within 1.5 s, the meter's own
  decay, and comes back. Its test tone is now 8 s long.

Hardware (2EF3DC22 on FM-1_2400, a fresh install and a single run, the B4/B5 streaming load plus CC 17 on):
- `maxus` **3,582 us = 61.7%**, against the 3,503 us baseline (+79 us with the cancel running on the routed
  stream) and **191 us under the 3,773 us gate**.
- `gap` 172 us; `late` 17 (boot only); BT ovrms / und / lost 0; no crashes.
- Recording the USB input with a routed centred 1 kHz tone: -33.0 dBFS, then -75.0 dBFS with CC 17 on (42 dB),
  then -33.0 again. Max |d2| at both switches is 23, the tone's own: no click.
- The one larger step (|d2| 137, at a sample near 0) came at the computer's stream start, with the route opening at
  the same moment. It isn't B6.

## Measured: synth silent-voice skip + the groove layers in RAM (plain 367E60BF vs 1CA30D47, receiver 9759FE11 vs ECF23D2F; hardware 2026-12-20)

Two passes that leave the output bit-exact, both from a profile on hardware: a temporary build timed each render
section with the BSP's `fm1_ticks`. The heaviest render was 3,675 us under the B4/B5 streaming load. The groove
took ~1,200 of it (organ 670, drums 252, bass 115, siren ~100), all in XIP. The preamp took 730 when engaged, the
spring 557 and the synth 415, the synth's cost the same with its voices silent. B4 took 63-78 us engaged and ~2
off, so it stays un-gated.

1. `synth.c render_chunk` skips a voice whose amp ramp has landed on 0 with no note pending. Such a voice would add
   exactly 0 (`sc_mul_q15(x, 0)`); its phase still advances by `inc x n`.
   `test_engine.c` checks it against a reference copy of the old voice loop, sample for sample, with phases and
   ramps equal. The run covers chords, releases, steals with pending retriggers, wave crossfades, release-all and
   odd block sizes. A deliberately broken skip (no phase advance) fails the check.
2. `SC_HOT` now also covers the groove layers' renders `sc_bass_render`, `sc_drums_render`, `sc_skank_render` and
   `sc_siren_render`, plus the helpers they reach (`take_wave`, `let_go`, `gain_next`, `tone_next`). The groove
   calls them through `SC_FAR`. `sc_skank_quiet` moved to `skank.h` as `SC_AI`, since both the RAM render and the
   XIP groove ask it. The guitar stays in XIP (4 us at the peak).

| Store | Plain | Receiver | Δ |
|---|---|---|---|
| Flash: app image | 203,080 -> 203,748 B | 244,324 -> 244,988 B | +668 / +664 B |
| RAM (`.data` + `.bss`), pool | ±0 | ±0 | ±0 |
| RAM code (`.ram_text`) | 12,904 -> 15,208 B | 12,920 -> 15,220 B | +2,304 / +2,300 B: 17,548 B of 32,768 left |

Hardware (9759FE11 on FM-1_2400, a fresh install and a single run, the B4/B5 streaming load: three heads + PUSH +
spring at DECAY 127 + riddim, groove and isolator, B4 BP at Q 4 retuned every ~1.5 s, the route mixing the Mac's
stream): `maxus` **3,503 us = 60.3%** (was 3,751 us = 64.6%), **270 us (4.7%) under the 3,773 us gate**. `gap`
172 us; `late` 17 (boot only); BT ovrms / und / lost 0; no crashes. The load holds a 3-note chord, so the synth's
saving here is one idle voice. With no keys held (most clash play) the skip saves up to ~415 us more.

## Measured: the synth voices and the bus sum in RAM (plain 1CA30D47 vs FAC95400, receiver ECF23D2F vs A69ACC2F; hardware 2026-12-20)

`SC_HOT` now also covers the synth's `sc_synth_render`, `render_chunk`, `trigger`, `xf_begin` and its oscillators
(`osc.h`, now `SC_AI`). On the bus, the per-sample loops moved to RAM: the gain sum, the DC blocker, and the
soft clip with its meter (`voice_bus.c` `bus_acc` / `bus_dc` / `bus_clip`). `sc_bus_render` itself stays in XIP,
because it calls the sources and the insert through pointers, which RAM code may not follow (`ramcode.py`), and
the shot and overdub sources are XIP code. The output is bit-for-bit the same: the host checks are unchanged.

| Store | Plain | Receiver | Δ |
|---|---|---|---|
| Flash: app image | 203,020 -> 203,080 B | 244,260 -> 244,324 B | +60 / +64 B |
| RAM (`.data` + `.bss`), pool | ±0 | ±0 | ±0 |
| RAM code (`.ram_text`) | 11,716 -> 12,904 B | 11,732 -> 12,920 B | +1,188 B: 19,848 B of 32,768 left |

Hardware (ECF23D2F on FM-1_2400, a fresh install and a single run, B4/B5's streaming load): `maxus` 3,751 us =
64.6% (B4/B5 <= 3,769 us); `gap` 188 us; `late` 16 (boot only); BT ovrms / und / lost 0; no crashes.
**About 18 us gained, 22 us (0.4%) under the gate.** Neither the synth (4 voices) nor the bus's loops were where
the time goes. The remaining render work in XIP is the riddim, groove and section mixes, the shot and overdub
sources, the Bluetooth input and `sc_engine_render`'s own loop. B6 needs margin found there, or a cheaper B4, before
it adds anything.

## Measured: Stage B4 sweep filter + B5 USB route, with the hot loops in RAM (plain FAC95400 vs AA0F07F8, receiver A69ACC2F vs 298572B1; hardware 2026-12-20)

**RAM promotion (`app/engine/hot.h`).** `SC_HOT` puts the render's inner loops in `.app_ram`, a single copy in the
32 KiB RAM code region that is copied once at boot. It covers `sc_echo_process`, `sc_spring_process`,
`sc_preamp_insert`, `sc_sweep_process`, `sc_usbroute_mix`, the echo's source and the bus insert, plus their
`static` helpers. This happens on the device only: `fm1.toml o2_cflags` defines `SC_RAM_HOT`, and host and web
builds (`PLAT_HOST`) ignore it. `ramcode.py` checks that RAM code calls only RAM code. The shared helpers in
`fx.h`, `hb.h`, `ramp.h`, `delay.h` and the module headers are `SC_AI` (always_inline), so they are never
outlined into flash. Cold callers in flash (init, setters, `sc_engine_render` -> `sc_usbroute_mix`) reach RAM code
through `SC_FAR`, a volatile pointer like `PLAT_FAR`. `tools/rx_build.sh` now adds its `-fwrapv` to the app's
`o2_cflags` instead of refusing them.
Measured alone (receiver 5CEFA8C5, B3's code otherwise, B2's load): `maxus` 3,672 -> 3,561 us (63.3% -> 61.3%).

**B4 (`app/engine/sweep.*`).** An optional BAND-PASS or NOTCH on the bus after the preamp. It is a TPT SVF
(`fx.h`) in Q8 with a 17-point log table each for the centre (200 Hz-5 kHz) and Q (0.7-4). Each setting glides
1/8 of the way per block, with one coefficient design per block. It is OFF by default and does no work while off,
so the output is bit-exact. Engaging, releasing or switching between BP and NOTCH fades the wet signal out or in
over 10 ms (441 samples); once fully wet it skips the mix multiply. JUDGE and ABORT fade it off; a panic snaps it
off. CCs: 14 mode, 15 centre, 16 Q.

**B5 (`app/engine/usbroute.*`, `app.h APP_USB_ROUTE`).** CC 3 is a runtime opt-in. It is off by default and not
saved, and while off the platform plays the computer's audio after the render as before. When on, the audio is
mixed into the dry block at -6 dB, so the preamp, sweep, echo and spring hear it. The platform's
`plat_usb_audio_route` switch is hard, so each hand-over is two 441-sample fades with no step:
- Turning on: the platform's playback (`plat_usb_play_gain`, stepped once a block) falls to 0, the route opens,
  and the engine's input rises once the first frames arrive.
- Turning off: the reverse.
A panic closes the route at once. `sc_engine_quiet` waits while routed.

| Store | Plain | Receiver | Δ |
|---|---|---|---|
| Flash: app image | 200,724 -> 203,020 B | 242,136 -> 244,260 B | +2,296 / +2,124 B |
| RAM (`.data` + `.bss`) | 43,144 -> 43,768 B | 50,876 -> 51,484 B | +624 / +608 B (`sc_sweep`, `sc_usbroute`, 512 B mono block) |
| Pool | 243,800 -> 245,848 B | 259,864 -> 261,912 B | +2,048 B (the build's pool figure; no new pool buffer) |
| RAM code (`.ram_text`) | 3,752 -> 11,716 B | 3,752 -> 11,732 B | +7,964 / +7,980 B of 32,768 (13 functions) |

Host: `test_engine.c` and `app/tests/usbroute.txt`.
- Sweep: off is bit-exact; BP is unity at the centre and -16.2 dB two octaves off; the range ends are unity at
  200 Hz and 5 kHz; the -3 dB band edges match Q 0.7 and Q 4 within 0.05 dB; the NOTCH is -77 dB at the centre and
  -0.1 dB two octaves off; BP -> NOTCH takes two 441-sample fades; engaging, a full-range glide and releasing on a
  held tone don't click (d2 at the tone's own); the CCs work, and JUDGE / ABORT / panic turn it off.
- Route: the hand-over order and timing, no step (the largest sample step is within one ramp step), the panic,
  and the CC. The host simulator plays a -12 dBFS tone over USB through the hand-over each way.
The render-path nm check now also covers sweep and usbroute.

Hardware: receiver builds on FM-1_2400, B2's load (three heads + PUSH + spring at DECAY 127 + riddim, groove and
isolator). In addition, B4 BP at Q 4 had its centre retuned every ~1.5 s, and the route was on. Each run was a
fresh install, read at the 5 min snapshot.

| Run | `maxus` | Gate (65% = 3,773 us) |
|---|---|---|
| A69ACC2F, no USB stream | 3,744 us = 64.5% | met |
| A69ACC2F, plus the Mac streaming 220 Hz + noise at -12 dBFS (route mixing) | <= 3,769 us = 64.9% | met (the counter held run 1's max: not a clean single-run figure) |
| 00B2EA35 (no fully-wet fast path), the same with the stream | 3,817 us = 65.8% | **over** |

Other readings:
- `late` 12-14 (boot only); BT ovrms / und / lost 0; no crashes.
- `gap` was 2,005 us in the stream run, the same as B3's 2,002 us from the load's screen reads. Short trials read
  with `fm1_remote.py log` (stream with route off, stream with route toggled every 2 s, idle) stayed at 152-187 us.
- Recording the FM-1's USB input with the route toggled: silent while off (the computer's playback isn't
  recorded), the tone at -33 dBFS while on, max |d2| 23 across both hand-overs (no click).
**Headroom: B4 engaged + the route mixing leaves <= 4 us (0.1%) under the gate.** The next stage needs new margin
before it adds render work.

## Measured: Stage B3 meters and CLIP readout (plain AA0F07F8 vs 967F37B3, receiver 298572B1 vs 68EE91E6; hardware 2026-12-20)

`app/ui/meter.h` + `app.c`: an output meter strip (RMS bar, peak-hold tick, pre-clip drive), fixed green / amber /
red / HOLD colours, a 2 s red latch on any hard clip, a rate-limited "CLIP" for the screen reader (docs/METERS.md).
Main loop only: no file under `app/engine/` changed, so the render path is the B2 code byte for byte (`.ram_text`
±0); the strip (240 x 6 px) is blitted at most 20 times a second. The dB scale is a 48-entry table in flash.

| Store | Plain | Receiver | Δ |
|---|---|---|---|
| Flash: app image | 199,876 -> 200,724 B | 240,524 -> 242,136 B | +848 / +1,612 B |
| RAM (`.data` + `.bss`) | 43,112 -> 43,144 B | 50,812 -> 50,876 B | +32 / +64 B (`sc_mon`) |
| Pool | 243,800 B | 259,864 B | ±0 |
| RAM code (`.ram_text`) | 3,752 B | 3,752 B | ±0 |

Host (test_engine.c): the dB steps and bands; the knee red unlatched; each hard-clip counter latches 2 s from the
last clip; "CLIP" once per 5 s; a wrapped counter still reads; redraw throttling; the echo at INTENSITY 1.1 + PUSH
held by its tanh (tape 20,393, output 15,493: amber) never turns it red; HOLD shows its colour.

Hardware (298572B1 on FM-1_2400, 10 min up, B2's load: three heads + PUSH + the spring at DECAY 127 + the riddim,
groove and isolator, the strip redrawing as the level moves): `maxus` 3,672 us = 63.3% (B2 3,656 us: the render
code is the same, +16 us is run-to-run spread); `late` 11 (boot only); TIMER5 `gap` 2,002 us (B2 1,994, the same
screen reads); BT ovrms / und / lost 0; no crashes. By eye (the user): green (one quiet note), amber (two loud),
knee red (four loud), hard-clip red held ~2 s after the sound stopped, the echo saturating at INTENSITY 1.1 + PUSH
amber and never red, cyan on HOLD. Screen reader: one "CLIP" for a run of hard clips, ". CLIP" in the screen
reading while latched, gone ~2 s after the last clip. The first pass's `fm1_remote.py listen` recorded only the
opening screen reading, not the "CLIP"; a repeat with screen reads caught it.

## Measured: Stage B2 spring tank (plain 967F37B3 vs 1F4E459F, receiver 68EE91E6 vs ABC0EA5F; hardware 2026-12-20)

`app/engine/spring.*`: three springs at 22.05 kHz (one 1024-sample int16 pool line each), 8 stretched all-passes
per spring for the dispersion, DARK / BRIGHT parameter sets, DECAY 0.4-3.5 s, fed the dry send + the echo's return
and summed into the echo's bus source (no new bus slot: 4 of 4 were in use). `hb.h` now holds the half-band pair the
echo and the spring share (the echo's output is unchanged: every B1 check passes as before). The SPACE macro (CC 86)
sets the spring send, DECAY and the echo's new tone together; CCs 87 / 89 / 90 set each spring control alone.
Pool caps: `SC_SPRING_BYTES` 8 KiB (6 KiB in use), `SC_POOL_CAP` 160 -> 168 KiB, `SC_POOL_TOTAL` 168 of 168 KiB,
`SC_POOL_IN_USE` 160 -> 166 KiB. `sc_spring` 520 B, `sc_echo` 304 -> 312 B, `sc_engine` 3,536 B on the 64-bit host
(cap 4 KiB). `sc_engine_quiet` (the flash-write safe boundary) now also waits for the echo's tape and the spring to
fall silent. Checks pass (no external calls, no 64-bit or float type in echo / spring / hb / fx_tab; tables read-only).

| Store | Plain | Receiver | Δ |
|---|---|---|---|
| Flash: app image | 195,808 -> 199,876 B | 236,868 -> 240,524 B | +4,068 / +3,656 B |
| RAM (`.data` + `.bss`) | 42,600 -> 43,112 B | 50,300 -> 50,812 B | +512 B (`sc_spring` in `sc_eng`) |
| Pool | 237,656 -> 243,800 B | 253,720 -> 259,864 B | +6,144 B (the springs) |
| RAM code (`.ram_text`) | 3,752 B | 3,752 B | ±0 |

Host (test_engine.c): first returns at 2 x the shortest spring (33.2 ms DARK, 24.5 ms BRIGHT), nothing before; the
4 kHz - 1 kHz group delay of the first trip 23.0 / 26.1 samples against the all-passes' 22.1 / 28.0 (±30%), about
twice that on the second trip; RT60 0.38 s at DECAY 0 and 2.62 s at DECAY 127 (3.5 s design at DC: the damping
shortens the highs); full-scale dry + echo bounded by the tanh (<= 32,745); a DECAY 127 tail settles to exact zeros
3.72 s after its input stops (send held), asleep once the send closes; a set change while ringing fades 10 ms with
no click; the spring stays up while the echo's tape holds a tail above -54 dBFS; ABORT and JUDGE tails ring; PANIC
clears the tank at once. The B1 baselines rebuilt here (1F4E459F / ABC0EA5F) give RAM 42,600 / 50,300 B, 4 B over
the 42,596 / 50,296 B recorded for B1 below.

Hardware (68EE91E6 on FM-1_2400, 10 min up, CoreAudio captures): render peak `maxus` 3,656 us = 63.0% of the 5,805
us block (B1 3,044 us, 52%) with three heads + PUSH + the spring at send 127 / DECAY 127 / SPACE 127 + the riddim,
groove and isolator: under the 65% `.ram_text` gate, with ~2 points left. DMA `late` 11 at both records (boot only);
BT ovrms / und / lost 0; no crashes; TIMER5 `gap` 1,994 us in the window with screen reads (as B1). Captures: 0
full-scale samples; idle and sends-off stretches are digital silence. RT60 (a short blip, broadband): DARK 0.30 /
1.30 / 2.90 s at DECAY 0 / 64 / 127, BRIGHT 1.50 s at 64. DARK <-> BRIGHT four times on a held A4: d2 unchanged
(-71.2 dBFS), HF (> 6 kHz) at most -92.4 dBFS (-98.9 steady, 64 dB under the tone; B1 accepted HOLD's -91), the
level within 1 dB through the fade. CC 86 swept 0 -> 127 -> 0 in 8 s with the echo on: HF -95.1 dBFS, no step.
ABORT: the tail falls -33 -> -100 dBFS over 4 s (the riddim stopped), no transient but its hats; JUDGE: ~15.5 dB/s
from -28 to -97 dBFS over 4.5 s, then exact zeros (both settled); PANIC: digital silence at once, the next note
dry (77 ms, no echo or spring).

## Measured: Stage B1 Space Echo (plain DB8F46CC vs B2045950, receiver AFC3BC0E vs 99BF67D4; hardware 2026-12-20)

`app/engine/echo.*`: the dub send is the Space Echo (22.05 kHz int16 tape, 31-tap half-bands, three heads, motor
lag, tape filters, tanh in the loop, PUSH / HOLD, JUDGE / ABORT ring, PANIC clears). Pool caps: dub send 32 -> 64
KiB (its line 16,384 -> 32,768 samples), overdub 96 -> 64 KiB (its line unchanged at 32,768); `SC_POOL_CAP` stays
160 KiB, every cap now full. `sc_echo` 304 B, `sc_engine` 3,008 B on the 64-bit host (cap 4 KiB). Tanh table 514 B
in flash. Checks pass (no external calls, no 64-bit or float type in echo / delay / fx_tab).

| Store | Plain | Receiver | Δ |
|---|---|---|---|
| Flash: app image | 192,356 -> 195,808 B | 233,168 -> 236,868 B | +3,452 / +3,700 B |
| RAM (`.data` + `.bss`) | 42,328 -> 42,596 B | 50,028 -> 50,296 B | +268 B |
| Pool | 204,888 -> 237,656 B | 220,952 -> 253,720 B | +32,768 B (the tape) |
| RAM code (`.ram_text`) | 3,752 B | 3,752 B | ±0 |

Hardware (AFC3BC0E on FM-1_2400, 20 min up, CoreAudio captures): render peak `maxus` 3,044 us = 52% of the 5,805 us
block (Stage A 2,857 us) with three heads + PUSH + the riddim, groove and isolator: under the 65% `.ram_text` gate.
DMA `late` 11 at every record from 5:00 to 20:00 (boot only: 0 under load); BT ovrms / und / lost 0; 0 full-scale
samples. Heads: 174.5 ms (head 1 slow), 176.7 / 336.0 / 505.7 ms free, 251.3 / 501.4 / 751.5 ms at 1/8 sync.
Glide / PUSH: HF (> 6 kHz) within ~2 dB of the steady tone; HOLD on: a -91 dBFS HF trace (63 dB under the tone).
HOLD holds the level to 0.0 dB; ABORT and JUDGE tails ring out (JUDGE: ~15 dB/s over 4.5 s, the riddim stopped);
PANIC: digital silence, the next note dry. TIMER5 `gap` 2,033 us appeared in the window with screen reads every
1.5 s and was not passed in a window without them; it is a held maximum (dbgstats.c), so the cause is unproven.
USB audio from the host is not routed into the engine in this build (B5's opt-in); Bluetooth in was not connected.

## Measured: Stage A preamp (plain B2045950 vs 466E25AD, receiver 99BF67D4 vs 00A0CEBE; host only, not flashed)

`app/engine/preamp.*`: the bus insert before the soft clip (11-step HPF, 4-band LR4 isolator), bus meters before
and after the clip, the panic tail's saturating add counted (`bus.post_clips`). `SC_STATE_RAM_BYTES` 3 -> 4 KiB
(`sc_engine` 2,744 B on the 64-bit host, `sc_preamp` 220 B). Checks pass (no 64-bit multiply beside a load, no
soft-double).

| Store | Plain | Receiver | Δ |
|---|---|---|---|
| Flash: app image | 188,532 -> 192,356 B | 229,344 -> 233,168 B | +3,824 B |
| RAM (`.data` + `.bss`) | 42,040 -> 42,328 B | 49,756 -> 50,028 B | +288 / +272 B |
| Pool | 204,888 B | 220,952 B | ±0 |
| RAM code (`.ram_text`) | 3,752 B | 3,752 B | ±0 |

CPU on hardware has not been measured yet. Watch `xruns` with the isolator engaged.

## Measured: A2DP sink on hardware, ring 16 -> 32 KiB (plain 9090FE1B, receiver 6A7FAA02)

Hardware (2026-12-19, iPhone SBC 44.1 kHz into the receiver build, docs/BT_RX_CHECKLIST.md). Stats layout
`bt ovrms und lost ppm`; `bt` bit 16 = trim negative.

| Build | Run | ovrms | und | lost | trim | Longest main-loop pass |
|---|---|---|---|---|---|---|
| 6AA50308 (16 KiB) | 10 min, with walk-away + power cycle | ~934 ms (41,190 frames) | 152 | not counted | −287..−780 ppm | 43.7 ms |
| 530C91F1 (16 KiB) | 15 min steady | 0 | 4 | 0 | −327..−349 ppm | 24.7–35.9 ms |
| 530C91F1 (16 KiB) | + walk-away and back | 1,262 | 93 | 120 | −209 ppm | 26.0 ms |
| 6A7FAA02 (32 KiB) | 35 min steady | 0 | 0 to 0:25, 2 by 0:35 | 0 | −371..−451 ppm | — |

What the counters say:
- Steady play loses nothing before the ring.
- The walk-away is what produces the drops (the phone sends its backlog after the gap) and the lost packets.
- The steady underruns line up with main-loop passes of 25–43 ms, against the 16 KiB ring's 46 ms of headroom. A host
  model gives 82 underruns in 10 min at 16 KiB and none at 32 KiB.
- The steady −349 ppm trim, with nothing lost, looks like a clock offset between the phone and the FM-1. Android
  will tell whether it is the FM-1's own clock.
- No crashes, `late` 0–2, `maxus` ≤ 1,350 µs throughout.

So `SC_BTIN_RING_BYTES` goes from 16 to 32 KiB (8,192 frames, half ≈ 93 ms; the servo's span scales with it).
`SC_POOL_TOTAL` caps are now **160 of 160 KiB, with no room left**, and in use is 128 KiB.

| Build | Image | `.data`+`.bss` | Pool |
|---|---|---|---|
| plain 9090FE1B | 185,100 B | 41,816 B | 204,888 B (+16,384) |
| receiver 6A7FAA02 | 222,996 B | 49,356 B | 220,952 B of 344,064 (+16,384) |

**Follow-up:** find and shorten the 25–43 ms main-loop pass (dbgstats `pstage` says which stage it ended in).
Until then the 32 KiB ring covers it.

## Measured: reader-side drift correction, 44.1 kHz-only sink plan (build DB5DA8CD, vs 3D329615)

`app/engine/asrc.*`: DUB CLASH's own 16-tap × 32-phase fractional-delay table (`sc_asrc_fir`, 1,056 B, flash) and
an occupancy servo, used by `sc_btin_mix`. With it, the A2DP sink needs none of the donor's `BTR_FIR_44`/`BTR_FIR_48`
(24,960 B `.data`), `btr_output` (16 KiB) or `btr_pcm` (8–32 KiB). The decoder writes straight into `sc_btin_buf`.
The 8 KiB `SC_BTIN_PCM_BYTES` reservation is released, so the `SC_POOL_TOTAL` caps are back to 144 of 160 KiB, and
in use stays 112 KiB. Checks passed (no 64-bit multiply beside a load, no soft-double).
`tests/run_tests.sh` also checks that `btin.c` and `asrc.c` call no external symbol.

| Store | 3D329615 | DB5DA8CD | Δ |
|---|---|---|---|
| Flash: app image | 183,852 B | 185,100 B | +1,248 B (ASRC code + 1,056 B table) |
| RAM (`.data` + `.bss`) | 41,720 B | 41,816 B | +96 B (`sc_bt` 152 B: history, phase, trim) |
| Pool | 188,504 B | 188,504 B | ±0 |
| RAM code (`.ram_text`) | 3,752 B | 3,752 B | ±0 |

Pool after the receiver lift (exact figures, base's BR stack added): 188,504 + `bti_ring` 11,648 + `bti_tab` 4,352 =
**204,568 of 344,064 B (139,496 B free, 40.5%)**. The receiver adds no pool of its own.

## Measured: own Bluetooth stack (build 3D329615, vs E5B3AF81)

`fm1.toml`: `ble_stack = "own"` + `ble_pairing = true` (central kept, `ble_diag` kept). This is plan item 1 in
docs/BT_SBC_LIFT.md. JieLi's heap, `tasks` and `bd_base` are gone from RAM, and its three task stacks are gone from
the pool. The baseline was rebuilt from the same tree and reproduced E5B3AF81 exactly. All build checks pass, and
nothing of JieLi's is linked. `budgets.h` now reserves `SC_BTIN_PCM_BYTES` (8 KiB, not linked yet), so the
`SC_POOL_TOTAL` caps are 152 of 160 KiB. In use stays 112 KiB.

| Store | Device total | E5B3AF81 | 3D329615 | Free | Δ |
|---|---|---|---|---|---|
| Flash: app image | 594,944 B | 261,676 B | 183,852 B | 411,092 B (69.1%) | −77,824 B |
| RAM (`.data` + `.bss`) | 98,304 B | 77,908 B | 41,720 B | 56,584 B (57.6%) | −36,188 B |
| Pool | 344,064 B | 213,080 B | 188,504 B | 155,560 B (45.2%) | −24,576 B |
| RAM code (`.ram_text`) | 32,768 B | 7,604 B | 3,752 B | 29,016 B (88.5%) | −3,852 B |

Pool after the receiver lift (projected): 188,504 + `btr_pcm` 8,192 (plan item 3) + `bti_ring`/`bti_tab` 16,064
(donor `.pool`) = **212,760 of 344,064 B (131,304 B free, 38.2%)**. DUB CLASH's share is 120 of its 152 KiB
caps. `btr_output` adds nothing: it is replaced by `sc_btin_buf`, which is already counted. Hardware checks owed
before release: BLE MIDI peripheral, then central (one BLE link at a time on the own stack; docs/BT_RX_CHECKLIST.md).

## Measured: Bluetooth-in ring in the pool (build E5B3AF81, vs fea49a9)

`sc_btin_buf` is 4,096 stereo int16 frames, 16,384 B, `PLAT_POOL` (`SC_BTIN_RING_BYTES`). `SC_POOL_TOTAL` caps
are now 144 KiB of 160 KiB, and in use is 112 KiB. `btin_feed.c` adds the CPU2/CPU0 feeder. No source is bound on
the device yet (docs/BT_SBC_LIFT.md).

| Store | fea49a9 | E5B3AF81 | Δ |
|---|---|---|---|
| Flash: app image | 261,004 B | 261,676 B | +672 B |
| RAM (`.data` + `.bss`) | 77,796 B | 77,908 B | +112 B |
| Pool | 196,696 B | 213,080 B | +16,384 B |
| RAM code (`.ram_text`) | 7,604 B | 7,604 B | ±0 |

## Measured: RAM headroom audit for Bluetooth audio (build AE990DFB)

Same setup as 4F1B5E0F (no baked riddim bank). Applied: `APP_STORE_BOUNCE 1` (app.h). fm1-base's store now keeps
one 256 B page as its driver buffer (`st_buf` 3,840 -> 256 B) instead of a whole payload. The flash format and
results stay the same, and base's storage_test runs it both ways. Saves happen off the audio path, so render is
unchanged. Revert by removing the define. Needs `backup` off, which it is. Hardware check still owed: one settings
save/load and one companion file read.

| Store | Device total | 4F1B5E0F | Free | AE990DFB | Free | Δ |
|---|---|---|---|---|---|---|
| Flash: app image | 594,944 B | 260,988 B | 333,956 B (56.1%) | 261,132 B | 333,812 B (56.1%) | +144 B (paged CRC) |
| RAM (`.data` + `.bss`) | 98,304 B | 81,380 B | 16,924 B (17.2%) | 77,796 B | 20,508 B (20.9%) | −3,584 B |
| Pool | 344,064 B | 196,696 B | 147,368 B (42.8%) | 196,696 B | 147,368 B (42.8%) | ±0 |
| RAM code (`.ram_text`) | 32,768 B | 7,604 B | 25,164 B (76.8%) | 7,604 B | 25,164 B (76.8%) | ±0 |

Trial builds, not committed:
- `ram_layout = "packed"`: builds and passes base's checks. One SRAM budget: 285,696 of 475,136 B used, 189,440 B
  free (39.9%, 8,192 B spare kept). Flash, RAM and pool bytes are unchanged; it adds no bytes. It lets `.bss` grow
  past 96 KiB into the pool's free space. Not enabled until a hardware audio and Bluetooth check passes.
- `boot_pack = true` (LZMA): `.ram_text` + `.data` take 4,600 B of flash instead of 9,472 B (−4,872 B); no static
  RAM or pool change. `boot_pack = "upkr"` was not measured: `upkr` is not installed (cargo install needed).

Candidates still to measure on hardware:
- `ble_heap_kb = 20` (−4,096 B) or `16` (−8,192 B). The heap peaked at 11,352–11,488 of 24,576 B, measured with
  peripheral links only. Measure again with a central link to a Bluetooth MIDI device up before trimming.
- `usb_audio_mem = "app"`: lend `uo_ring` + `ua_ring` (10,240 B) from a `PLAT_POOL` block. This moves them from RAM
  to the pool and needs an app hook plus a hardware USB audio in/out check.
- Bluetooth audio: fm1-base offers an A2DP **source** only (`bt_audio`, needs `ble_stack = "own"`). It has no
  sink. The own stack would also drop JieLi's heap (24,576 B), `tasks` (8,464 B) and `bd_base` (4,196 B) from RAM.
  `ble_diag = false` (~2.4 KB) applies to the own stack only.
- App statics are already small: `sc_eng` 2,060 B (2.1% of RAM), `sc_router` 1,408 B (1.4%), `sc_keys_q` 780 B (0.8%),
  `sc_out` 512 B (0.5%). Pool: `sc_overdub_buf` 65,536 B (19.0% of pool), `sc_dub_buf` 32,768 B (9.5%). The engine
  attaches both, and neither is zero-length.

## Measured: 3cc7a6b (build 2433B30F) and the out-queue trim (build 4F1B5E0F)

Same setup as 30BF34C1 (no baked riddim bank; `app/engine/riddims.*` absent). Checks passed (no 64-bit multiply beside
a load, no soft-double). Trim: the three MIDI out queues (`sc_evq_out`, `SC_EVQ_OUT_LEN`) go from 64 to 16 events. Their
only producer is thru (`thru_mask` 0 in app.c) and nothing drains them yet, so the device never fills them; 16 keeps 8
slots past the 8-slot note-off reserve (asserted in `midi_route.c`), and the host tests cover room, reserve, drops and
drain at the new depth. Keys and MIDI in stay at 64 (`SC_EVQ_LEN`). One ring core in `evq.c` serves both depths. Also
asserted at compile time: `SC_RIDDIM_DUCK_Q15 == SC_RIDDIM_CC_Q15(32)` (`riddim.h`). The audio path is unchanged: the
same duck, the same CC 107/108/111/116/120/123 handling, `sc_overdub_buf` kept.

| Store | Device total | 3cc7a6b (2433B30F) | Free | Trim (4F1B5E0F) | Free | Δ |
|---|---|---|---|---|---|---|
| Flash: app image | 594,944 B | 260,940 B | 334,004 B (56.1%) | 260,988 B | 333,956 B (56.1%) | +48 B (ring core takes a depth) |
| Package (`dubclash.fwsc`) | — | 616,895 B | — | 616,895 B | — | ±0 |
| RAM (`.data` + `.bss`) | 98,304 B | 83,108 B | 15,196 B (15.5%) | 81,380 B | 16,924 B (17.2%) | −1,728 B (`sc_router` 3,136 -> 1,408 B) |
| Pool | 344,064 B | 196,696 B | 147,368 B (42.8%) | 196,696 B | 147,368 B (42.8%) | ±0 (`sc_overdub_buf` 64 KiB kept) |
| RAM code (`.ram_text`) | 32,768 B | 7,604 B | 25,164 B (76.8%) | 7,604 B | 25,164 B (76.8%) | ±0 |

3cc7a6b vs 3F5170DD: flash +144 B, RAM +16 B (`sc_eng` 2,048 -> 2,060 B: the duck ramp). The build's `sizes.json`
gives the app slot as 581,564 B (320,576 B free after the trim, 55.1%); the rows above keep this page's 594,944 B.
Largest RAM owners after the trim (of 81,380 B): fm1-base's heap 24,576 (30.2%), tasks 8,464 (10.4%), `uo_ring` 8,192
(10.1%); DUB CLASH: `sc_eng` 2,060 (2.5%), `sc_router` 1,408 (1.7%), `sc_keys_q` 780 (1.0%), `sc_out` 512 (0.6%). Pool:
`cv_px` 69,120 (35.1%), `sc_overdub_buf` 65,536 (33.3%), `sc_dub_buf` 32,768 (16.7%). Flash: fonts lead (L 19,776 B,
7.6%); `sc_*` code is ~18.7 KB (7.2%), engine read-only data ~276 B. `.ram_text` holds no DUB CLASH code.

## Measured: v0.2 Slice 7, build 30BF34C1 (bank-backed section cues, guitar chop layer)

Same setup as 686E10F1 (no baked riddim bank). Checks passed (no 64-bit multiply beside a load, no soft-double).
`.ram_text` unchanged. Round sections (`section.h`): a round start (and a pull-up's restart) fires a bank callout,
each 4-bar phrase downbeat inside the round fires a bank stab. Both are the bank's non-loop entries: the callout the
first, the stab the second (or the first again). They play on their own one-shot player, so a stamp is never
stolen, at -9 dB into dry, where the dub send hears them. With no bank, no non-loop entry, a slot missing after a
bank change, or level 0, nothing sounds and the cue is counted. A reload or abort stops them (ramped), a round end
lets the last cue ring, a panic silences at once. A guitar chop joins the groove (`guitar.h`): a three-note
PolyBLEP-saw stab with a pick scratch, band-passed (~650 Hz to 4 kHz), <= -17 dBFS, plus a muted stuck line
<= -22 dBFS. One drop chops a sixteenth after 2 and 4 with the line on steps 1 and 9; steppers chops a sixteenth after
2 and 4 too (`0x2020`, off its kick / snare / keys backbeats) with the line on steps 3 and 11. It never lands on an organ skank. A groove stop chokes it in ~6 ms and a panic
silences it. Headroom on the host over 17 bars: one drop's peak stays -5.3 dBFS (17,746, +0 LSB); steppers goes
21,610 -> 21,831 (+0.09 dB), under the soft-clip knee, 0 dry clips. The organ / keys and the guitar share one chop
envelope (`chop.h`).

New controls on the one-shot channel: CC 115 sets the guitar's level inside the groove, CC 116 the section cues'
level (0 off, 127 unity; `groove.h` `SC_CC_GROOVE_GUITAR`, `section.h` `SC_CC_SECTION_LEVEL`). New host probes:
`sc_guitar` (chops played), `sc_callouts`, `sc_stabs`, `sc_cues_missing` (cues with no bank sample). CCs 102-114,
120 and 123 are unchanged, and so are the buttons and the HUD.

Cap change: `SC_STATE_RAM_BYTES` (placeholder) goes from 2 to 3 KiB, so `SC_RAM_TOTAL` goes from 10,064 B to 11,088 B,
under `SC_RAM_CAP` 16 KiB. `sc_engine` is 2,192 B in the 64-bit host test, which asserts the cap (1,888 B before),
and 2,032 B on the device (`sc_eng` in the ELF). The device would still fit 2 KiB, with 16 B to spare, but the host
assert would not. The section player borrows the riddim deck's block as scratch (no new buffer).

On hardware (flashed d30b734, FM-1_2400 running; CoreAudio, MASTER pinned to 4096 = unity by `fm1_remote.py master
4096`, one SEQ clash round, no bank, CC 115 toggled per 2-bar window): 0 clipped samples. The take peaks at
-4.2 dBFS, RMS -20.8 dBFS. One drop peaks at -5.6 dBFS with the guitar on and off. Steppers peaks at -4.7 dBFS on,
-5.5 off. Bars sit on a 2.000 s grid and the round lasts 32.0 s. No click outliers (second-difference peaks
<= 2.2x their 99.9th percentile in every bar) and no zero run over 85 ms (one drop's silent beat 1). In 60 ms after
each chop step the guitar adds +9 to +10 dB in 300 Hz-5 kHz in one drop and +1 to +2 dB in steppers (with the
keys). Over whole bars it adds <= +0.9 dB in any band. With no bank, no callout or stab sounds, and the output is
digital silence (0 LSB) after the round end and a CC 120 panic. No crashes saved; heap 11,488 of 24,576 B;
BT late 0/0.

| Store | Device total | Whole firmware | Free | vs Slice 6d (686E10F1) |
|---|---|---|---|---|
| Flash: app image | 581 KB slot (594,944 B) | 260,732 B | 334,212 B | +2,720 B (guitar voice, pattern guitar data, section cues, CC 115/116, probes) |
| Package (`dubclash.fwsc`) | — | 616,895 B | — | ±0 |
| RAM (`.data` + `.bss`) | 98,304 B | 83,076 B | 15,228 B | +272 B (engine: guitar tones and filters, section player, counters) |
| Pool | 344,064 B | 196,696 B | 147,368 B | ±0 |
| RAM code (`.ram_text`) | 32,768 B | 7,604 B | 25,164 B | ±0 |
| Polish, build 3F5170DD (CC 120 declick tail, steppers keys −2 dB): flash image / RAM | 594,944 B / 98,304 B | 260,796 B / 83,092 B | 334,148 B / 15,212 B | +64 B / +16 B (engine `sc_eng` 2,048 B of 3 KiB: tail ramp + last sample); package, pool, `.ram_text` ±0 |

Build 684D6378 (67b44bc: steppers guitar chop moved to a sixteenth after 2 and 4, `0x2020`, off the kick / snare /
keys stack). Host steppers peak 21,730 -> 21,500 (-3.64 dBFS), under the soft-clip knee. On hardware (no bank;
CoreAudio, MASTER at unity, restored to the knob after; no flash / RAM row was recorded for 684D6378; capture-specific
run metadata beyond the 684D6378 metrics is not separately documented from d30b734): take peak -3.77 dBFS, RMS -20.8 dBFS, 0 clipped
samples. Guitar chop band lift +10.0 dB in 1-2.5 kHz and +5.7 dB in 2.5-5 kHz, measured as the CC 115 toggle A/B
delta (guitar-on minus guitar-off windows, fill and siren bars excluded), not a whole-mix level change.

3cc7a6b riddim auto-duck, scratch build F30EBFF5 (local `.staging/riddims_test` bank baked with `--normalize`,
88,048 B, never committed; CC 116 = 48, CC 107 left at its default; CoreAudio, MASTER pinned to 4096 (unity), restored
to the knob after; no flash / RAM row was recorded for F30EBFF5). One take, 0 clipped samples throughout:
A groove ON (CC 111 = 127) + bank -3.64 dBFS peak / -20.67 dBFS RMS (vs -3.72 with CC 107 lowered to 32 by hand
before the duck); B AUTO + bank + cues -5.95 / -22.25 (unducked baseline); C groove ON -3.63, CC 120 panic mid-round:
linear ramp to digital silence, no click (2nd-difference max 0.67x the program's 99.9th percentile), duck ceiling
reset; D AUTO after the panic -5.95, matching B within 0.0 dB in every band. Worst per-round click ratio 2.37x.
Telemetry: no crashes, heap peak 11,352 / 24,576 B, BT late 0/0.

## Measured: v0.2 Slice 6d, build 686E10F1 (dub siren FX layer; not yet flashed)

Same setup as C8E2E3F7 (no baked riddim bank). Checks passed (no 64-bit multiply beside a load, no soft-double).
`.ram_text` unchanged. A dub siren joins the groove (`siren.h`): one sine falling A5 -> A4 over ~1 s under a 6 Hz
triangle wobble (+-3 semitones), <= -17 dBFS, fired from beat 3 of the last bar of every second phrase (bars 8, 16,
...), released at the next downbeat (~46 ms), self-released after ~2 s at any tempo; a groove stop takes it out in
~6 ms, a panic at once. New control: CC 114 on the one-shot channel, the siren's level inside the groove (0 off,
127 unity; `groove.h` `SC_CC_GROOVE_SIREN`). New host probe `sc_sirens` (siren throws fired). CCs 102-113, 120, 123
unchanged.

Slice 6c on hardware (C8E2E3F7, CoreAudio, MASTER pinned to 4096 by `fm1_remote.py master 4096`, a SEQ round):
organ CC 112 = 64 is -5.9 dB from 127, removing the organ drops the 200-700 Hz band 5.2 dB; keys CC 113 = 64 is
-5.8 dB from 127 and the keys lift 700 Hz-2 kHz by 10.1 dB; peak -4.4 dBFS, 0 clipped samples, bars on a 2.000 s
grid; silent after a CC 120 panic. No crashes; BT late 0/0, heap 11,488 of 24,576 B.

| Store | Device total | Whole firmware | Free | vs Slice 6c (C8E2E3F7) |
|---|---|---|---|---|
| Flash: app image | 581 KB slot (594,944 B) | 258,012 B | 336,932 B | +880 B (siren voice, groove trigger, CC 114, probe) |
| Package (`dubclash.fwsc`) | — | 616,895 B | — | ±0 |
| RAM (`.data` + `.bss`) | 98,304 B | 82,804 B | 15,500 B | +64 B (engine: the siren's phases, glide, two ramps) |
| Pool | 344,064 B | 196,696 B | 147,368 B | ±0 |
| RAM code (`.ram_text`) | 32,768 B | 7,604 B | 25,164 B | ±0 |

## Measured: v0.2 Slice 6c, build C8E2E3F7 (organ balance pass, piano-chop keys lane)

Same setup as FF899881 (no baked riddim bank). Checks passed (no 64-bit multiply beside a load, no soft-double).
`.ram_text` unchanged. The organ is lifted again: chord <= -5 dBFS (+4 dB), bubble <= -9 dBFS (+3.5 dB); CC 112 = 64
sits >= 3 dB over Slice 6b's 64. A keys lane joins the organ voice (`skank.h`, same tones, filters, release and
silence: gated by groove start / stop / panic): a three-note piano chop <= -13 dBFS, on the offbeat eighths in one
drop and on the backbeats in steppers, never on an organ stab or (one drop) the kick. New control: CC 113 on the
one-shot channel, the keys' level inside the groove (0 off, 127 unity; `groove.h` `SC_CC_GROOVE_KEYS`). New host
probe `sc_keys` (keys stabs played). CCs 102-112, 120, 123 unchanged.

Host vs. hardware level (no change made): the engine has no master trim below unity (engine master and the
groove's -3 dB `SC_GROOVE_LEVEL_Q15` are the same on both). The ~12 dB gap is MASTER: base's `APP_GAIN(m)` is
square-law (`fm1b_config.h`), `app_render` maps it Q12 -> Q15 (`master_q12 * 8`, `app.c`), and the int16 -> 24-bit
shift (`* 256`) is full scale. MASTER at mid travel (2048) gives 1024/4096 = -12 dB; full travel is unity. Host
captures that set `master 4096` (or a USB tap with `uac_full`) read 12 dB hotter than a device at mid MASTER.

| Store | Device total | Whole firmware | Free | vs Slice 6b (FF899881) |
|---|---|---|---|---|
| Flash: app image | 581 KB slot (594,944 B) | 257,132 B | 337,812 B | +848 B (keys lane, pattern keys data, CC 113, probe) |
| Package (`dubclash.fwsc`) | — | 616,895 B | — | ±0 |
| RAM (`.data` + `.bss`) | 98,304 B | 82,740 B | 15,564 B | +112 B (engine: three keys tones, a low-pass, a level ramp) |
| Pool | 344,064 B | 196,696 B | 147,368 B | ±0 |
| RAM code (`.ram_text`) | 32,768 B | 7,604 B | 25,164 B | ±0 |

## Measured: v0.2 Slice 6b, build FF899881 (organ +6 dB, percussion lanes and phrase-end timbale fills)

Same setup as 1475E4EB (no baked riddim bank). Checks passed (no 64-bit multiply beside a load, no soft-double).
`.ram_text` unchanged. The organ is 6 dB hotter (chord <= -9 dBFS, bubble <= -12.5 dBFS; CC 112 = 64 now equals
Slice 6's full level). The drums grow table-driven shaker / woodblock / timbale lanes; a timbale roll ends every
4-bar phrase; a groove stop chokes the drums and releases the organ (~12 ms, no click). New host probe `sc_fills`
(fills played). No new CC.

| Store | Device total | Whole firmware | Free | vs Slice 6 (1475E4EB) |
|---|---|---|---|---|
| Flash: app image | 581 KB slot (594,944 B) | 256,284 B | 338,660 B | +480 B (three percussion lanes in the drum tables, fills, choke) |
| Package (`dubclash.fwsc`) | — | 616,895 B | — | ±0 |
| RAM (`.data` + `.bss`) | 98,304 B | 82,628 B | 15,676 B | +160 B (engine: three more drum lanes, their increments, fill tunings) |
| Pool | 344,064 B | 196,696 B | 147,368 B | ±0 |
| RAM code (`.ram_text`) | 32,768 B | 7,604 B | 25,164 B | ±0 |

## Measured: v0.2 Slice 6, build 1475E4EB (skank / bubble organ layered with the groove)

Same setup as 365688CC (no baked riddim bank). Checks passed (no 64-bit multiply beside a load, no soft-double).
`.ram_text` unchanged (the organ renders XIP inside the groove). New control: CC 112 on the one-shot channel, the
organ's level inside the groove (0 off, 127 unity; `groove.h` `SC_CC_GROOVE_ORGAN`). Organ headroom: chord stab
<= -15 dBFS, bubble <= -18.5 dBFS before the groove level.

| Store | Device total | Whole firmware | Free | vs Slice 5 (365688CC) |
|---|---|---|---|---|
| Flash: app image | 581 KB slot (594,944 B) | 255,804 B | 339,140 B | +1,312 B (organ voice, pattern skank/chord/bubble data, CC 112) |
| Package (`dubclash.fwsc`) | — | 616,895 B | — | ±0 |
| RAM (`.data` + `.bss`) | 98,304 B | 82,468 B | 15,836 B | +160 B (engine: four organ tones, two low-passes, level ramp) |
| Pool | 344,064 B | 196,696 B | 147,368 B | ±0 |
| RAM code (`.ram_text`) | 32,768 B | 7,604 B | 25,164 B | ±0 |

## Measured: v0.2 Slice 5, build 365688CC (gain-staging guard, sub/bass monosynth, synthesized dub drums)

Same setup as DAC0E210 (no baked riddim bank). Checks passed (no 64-bit multiply beside a load, no soft-double).
The engine stays XIP (its bus calls sources through pointers, which RAM code may not): `.ram_text` unchanged.

| Store | Device total | Whole firmware | Free | vs Slice 4 (DAC0E210) |
|---|---|---|---|---|
| Flash: app image | 581 KB slot (594,944 B) | 254,492 B | 340,452 B | +2,720 B (bus DC blocker + soft clip, bass, drums, groove patterns) |
| Package (`dubclash.fwsc`) | — | 616,895 B | — | ±0 |
| RAM (`.data` + `.bss`) | 98,304 B | 82,308 B | 15,996 B | +320 B (engine: groove state and its 32-bit block) |
| Pool | 344,064 B | 196,696 B | 147,368 B | ±0 |
| RAM code (`.ram_text`) | 32,768 B | 7,604 B | 25,164 B | ±0 |

## Measured: v0.2 Slice 4 with a test bank, build 2F08FD8A (DAC0E210's source plus a local riddim bank)

The DAC0E210 source plus an untracked smoke-test bank (`tools/bake_riddims.py`: 3 synthetic 16 kHz mono samples,
88,048 B of the 131,072 B cap). Not a release build: the bank's sources stay in `.staging/` and are not committed.
Checks passed (no 64-bit multiply beside a load, no soft-double).

| Store | Device total | Whole firmware | Free | vs DAC0E210 |
|---|---|---|---|---|
| Flash: app image | 581 KB slot (594,944 B) | 339,836 B | 255,108 B | +88,064 B (embedded bank 88,048 B + 16 B alignment) |
| Package (`dubclash.fwsc`) | — | 616,895 B | — | ±0 |
| RAM (`.data` + `.bss`) | 98,304 B | 81,988 B | 16,316 B | ±0 (the bank is read in place from flash) |
| Pool | 344,064 B | 196,696 B | 147,368 B | ±0 |
| RAM code (`.ram_text`) | 32,768 B | 7,604 B | 25,164 B | ±0 |

## Measured: v0.2 Slice 4, build DAC0E210 (riddim / stamp slot selection, callsign edits, full-word dub callout)

Same setup as Slice 3 (no baked riddim bank). Checks passed (no 64-bit multiply beside a load, no soft-double).

| Store | Device total | Whole firmware | Free | vs Slice 3 (4298D105) |
|---|---|---|---|---|
| Flash: app image | 581 KB slot (594,944 B) | 251,772 B | 343,172 B | +2,064 B (SEL commands, callsign edit, clash-page knobs, callouts) |
| Package (`dubclash.fwsc`) | — | 616,895 B | — | ±0 |
| RAM (`.data` + `.bss`) | 98,304 B | 81,988 B | 16,316 B | +16 B (UI: selection and callsign cursor state) |
| Pool | 344,064 B | 196,696 B | 147,368 B | ±0 |
| RAM code (`.ram_text`) | 32,768 B | 7,604 B | 25,164 B | ±0 |

## Measured: v0.2 Slice 3, build 4298D105 (repeat riddims, hype penalties, dubplate stamp metadata; HUD lines)

Same setup as Slice 2 (no baked riddim bank). Checks passed (no 64-bit multiply beside a load, no soft-double).

| Store | Device total | Whole firmware | Free | vs Slice 2 (4E320C7C) |
|---|---|---|---|---|
| Flash: app image | 581 KB slot (594,944 B) | 249,708 B | 345,236 B | +1,232 B (clash rules, dub/repeat HUD lines) |
| Package (`dubclash.fwsc`) | — | 616,895 B | — | ±0 |
| RAM (`.data` + `.bss`) | 98,304 B | 81,972 B | 16,332 B | +128 B (`sc_clash`: riddim/plate masks, penalties, last dub, tags) |
| Pool | 344,064 B | 196,696 B | 147,368 B | ±0 |
| RAM code (`.ram_text`) | 32,768 B | 7,604 B | 25,164 B | ±0 |

## Measured: v0.2 Slice 2, build 4E320C7C (riddim deck: preamp, low-pass, reload fade; HUD lines)

Same setup as Slice 1, built without a baked riddim bank (`riddims.*` untracked): the bank's 128 KiB flash cap is
not spent here. Checks passed (no 64-bit multiply beside a load, no soft-double).

| Store | Device total | Whole firmware | Free | vs Slice 1 (1EC220C0) |
|---|---|---|---|---|
| Flash: app image | 581 KB slot (594,944 B) | 248,476 B | 346,468 B | +1,792 B (riddim deck, HUD lines) |
| Package (`dubclash.fwsc`) | — | 616,895 B | — | ±0 |
| RAM (`.data` + `.bss`) | 98,304 B | 81,844 B | 16,460 B | +192 B (`sc_riddim` in the engine: deck, 3 ramps, block) |
| Pool | 344,064 B | 196,696 B | 147,368 B | ±0 |
| RAM code (`.ram_text`) | 32,768 B | 7,604 B | 25,164 B | ±0 |

## Measured: v0.2 Slice 1, build 1EC220C0 (clash page + button bindings)

Same `./build.sh` setup as below, identity FM-1_2400. Free space is the device total less the whole firmware.

| Store | Device total | Whole firmware | Free | vs v0.1 (f669f12 build) |
|---|---|---|---|---|
| Flash: app image | 581 KB slot (594,944 B) | 246,684 B | 348,260 B | +3,456 B (clash HUD, bindings) |
| Package (`dubclash.fwsc`) | — | 616,895 B | — | ±0 |
| RAM (`.data` + `.bss`) | 98,304 B | 81,652 B | 16,652 B | ±0 |
| Pool | 344,064 B | 196,696 B | 147,368 B | ±0 |
| RAM code (`.ram_text`) | 32,768 B | 7,604 B | 25,164 B | ±0 |

## Measured: FM-1 device build after f669f12 (crash history + debug stats on)

`./build.sh` (JieLi pi32v2 toolchain in the pinned container; fm1.toml ble + ble_central + companion + crash_history + debug_stats; app_init turns the stats' 5-minute snapshots on). Totals are
the build's own report; DUB CLASH's share is the `sc_*` symbols in `app/build/dubclash.elf`.

| Store | Device total | Whole firmware | DUB CLASH's share |
|---|---|---|---|
| Flash: app image | 581 KB slot | 243,228 B (+6,208 B for the crash history and stats, vs 237,020 B at 1317362) | `engine/` + `midi/` `.text` ≈ 6.3 KB (plus `app.c` and its UI) |
| Package (`dubclash.fwsc`) | — | 616,895 B | — |
| RAM (`.data` + `.bss`) | 98,304 B | 81,652 B (+16 B) | 5,094 B (router 3,136, keys queue 780, engine 620, output block 512) |
| Pool | 344,064 B | 196,696 B | 98,304 B (overdub 65,536 + dub 32,768) |
| RAM code (`.ram_text`) | 32,768 B | 7,604 B | — |

The build's checks passed: no 64-bit multiply inlined beside a load, no soft-double routines, register access in
felucca-bsp only. The crash records and stats live in the update's staging area (0xE2000..0xE4EFF), outside the
app slot; an install erases them.

## Caps

| Store | Device total | Template uses (ble + ble_central) | DUB CLASH ceiling |
|---|---|---|---|
| Flash (app slot) | 581 KB | 209 KB | 192 KiB for data, rest for code |
| RAM (`.data` / `.bss`) | 96 KB | 73 KB | 16 KiB |
| Pool (big RAM buffers) | 336 KB | 92 KB | 168 KiB (B2: 160 -> 168) |

| Cap | Store | Size | Status |
|---|---|---|---|
| Unioned scratch | RAM | 4 KiB | measured: 0 B in use (nothing uses it yet) |
| Event queues (2 × 64 events: keys, MIDI in; 3 × 16: MIDI out) | RAM | 2,192 B | measured (4F1B5E0F): 2 × 780 + 3 × 204 = 2,172 B (3,900 B before: 5 × 64); size of `sc_event` (12 B) is checked in a test |
| Engine state and counters | RAM | 3 KiB (2 KiB before Slice 7) | measured (v0.2 Slice 7, 30BF34C1): engine 2,032 B on the device (`sc_eng`; 2,192 B in the 64-bit host test that asserts the cap; 940 B at Slice 4), router state 16 B, cpu2 20 B, master ramp 12 B |
| **RAM total** | RAM | 9,360 B (~9.1 KiB) of 16 KiB (11,088 B before the out-queue trim) | asserted; measured 4,760 B (4F1B5E0F: router 1,408, keys queue 780, engine 2,060, output block 512; 6,488 B at 3cc7a6b) |
| Dub send (the Space Echo's tape, B1) | pool | 64 KiB cap, 64 KiB in use | measured: 65,536 B |
| Overdub ring (clash state staged here, committed at safe boundaries) | pool | 64 KiB cap, 64 KiB in use | measured: 65,536 B |
| Bluetooth in ring (`btin.h`) | pool | 32 KiB cap, 32 KiB in use | measured: 32,768 B |
| Spring tank (`spring.h`, B2) | pool | 8 KiB cap, 6 KiB in use (3 x 1024 int16) | measured: 6,144 B |
| **Pool total** | pool | caps 168 of 168 KiB ceiling; 166 KiB in use (`SC_POOL_IN_USE`) | asserted; measured 169,984 B |
| Clash stage art (`ui/clash_art.h`, read in place, no pool copy) | flash | 52 KiB | measured: 50,026 B (background 28,080, frames 21,834, two palettes 64, frame table 48); asserted in `ui/art.h` |
| **Flash data total** | flash | 180 of 192 KiB | asserted |

The 166 KiB in use is app.c's power-of-two lines (64 KiB echo tape + 64 KiB overdub + 32 KiB Bluetooth in + 6 KiB
springs), a sub-usage of the 168 KiB of caps, which equal the 168 KiB pool ceiling.

(v2-slim: the riddim bank, its player and the one-shots are gone; channel 10 carries the clash CCs only.)

## MIDI controls and host probes

This table is the one place that lists them all; the headers named here hold the values. Clash CCs follow the
one-shot track's channel (channel 10 by default, `midi_route.h`). Press CCs fire on a value >= 64. Level CCs map
0 to off and 127 to unity, ramped.

| CC | Control | Header |
|---|---|---|
| 3 | USB audio routed into the engine (>= 64 on; off by default, not saved; 441-sample hand-overs) | `usbroute.h` |
| 17 | L-R vocal cancel on the Bluetooth and USB inputs (>= 64 on; off by default; 10 ms crossfades) | `vcancel.h` |
| 14 / 15 / 16 | sweep filter mode (0-42 off, 43-85 BAND-PASS, 86-127 NOTCH) / centre 200 Hz-5 kHz / Q 0.7-4 | `sweep.h` |
| 102 / 103 / 106 | clash START / RELOAD / ABORT (press); 104 (STAMP) retired in v2-slim | `clash.h` |
| 105 | VERDICT: the value names the winner (0, 1; 2 a draw) | `clash.h` |
| 108 / 109 / 110 | dub siren TUNE (thirds: LOW, MID, HIGH) / MODE (quarters: A SINE 1, B SINE 2, C TEST, D SQUARE) / LFO RATE (quarters: SLOW, MEDIUM, FAST, MANUAL), FX channel | `engine.h`, `siren.h` |
| 111 / 112 | dub siren MANUAL MODULATION down / up (>= 64 held; a CC 18 release lets them go) | `engine.h` |
| 107 | the fader the REWIND + slam combo reads (`SC_CC_SLAM`; no level of its own since v2-slim) | `engine.h` |
| 120 (channel mode) | all sound off: panic, hard silence, clash reset | `evq.h` |
| 123 (channel mode) | all notes off: ramped release and stop of every layer | `evq.h` |

Host probes (`expect NAME N` in `app/tests/*.txt`, `app.c`): `sc_scrub_pulls` (pull-ups taken), `sc_sweep_mode` / `sc_sweep_on` (B4), `sc_usb_route` /
`sc_usb_state` / `sc_usb_play` / `sc_usb_in` (B5), `sc_vcancel` (B6), with the
older `sc_clips`, `sc_dry_clips`, `sc_drops` and `sc_clash*` probes.

WAVE: app.c's setting (sine/triangle) reaches the synth as an `SC_EV_WAVE` event; changes crossfade over
`SC_RAMP_LEN`, and every wave keeps the 4-voice headroom.

Rules:
- No heap, flash/store writes, logging or blocking waits on the audio path or the CPU2 worker; full queues drop
  and count.
- Store writes go through fm1-base's store, outside the audio path, within its `app_end` and store layout.
- Only stable fm1-base and felucca-bsp APIs at the pinned submodule commits: no experimental BSP dependencies.
  Any workaround goes in `platform/*.patch`, never in `base/` or `base/bsp/`.
