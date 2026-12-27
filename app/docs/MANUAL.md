# DUB CLASH

DUB CLASH is firmware for the M-VAVE FM-1: a dub sound system that clashes. Riddims play on the FM-1's groove
voices through the Dub Preamp, the Space Echo, the reverbs, the phaser and the sweep, with a dub siren on LFO. You
clash against side B and the three NPC sound systems, and keep your sound in a 32-slot preset bank.

![The DUB CLASH screen at rest](img/screen-ready.png "DUB CLASH at rest")

---

## Contents

1. Install
2. The screen
3. Controls
4. Saving
5. MIDI and audio
6. The screen reader
7. Troubleshooting
8. MIDI channels, dub FX and the combo
9. Getting around, SAVE and the preset bank
10. Callouts and SFX

---

## 1. Install

To try it first, open the emulator. It runs the same code in your browser, with sound, and you can play it with a
mouse, a touch screen or your computer keyboard.

To install it from the browser, use Chrome or Edge. Connect the FM-1 by USB, open the installer and press Install.
The browser asks once to allow MIDI, so allow it. Don't unplug the cable while it writes.

To install it from a terminal, run `python3 tools/fm1_install.py template-VERSION.fwsc`.

To go back to the stock firmware, use the installer's last section, which writes M-VAVE's own firmware back. You
can recover an FM-1 that doesn't start, too. For details, see felucca-bsp's `tools/fm1_rescue.sh`.

---

## 2. The screen

![DUB CLASH while a key is held: C4 in the header with V 90 P 64, FX lit among the buttons, K3 at 3, the key filled on the keyboard](img/screen-playing.png "A key held, FX pressed, K3 turned")

| Part | What it shows |
| --- | --- |
| Header | The name, and BLE, which lights while a computer or tablet is connected over Bluetooth. While you play a key, it shows the note, the velocity it landed at (V) and how hard you're pressing it (P). After a change, a message shows here for a moment. |
| Buttons | All 14, by their names. A button lights while you hold it. |
| Knobs | The seven encoders, each with a count of its turns. A knob lights for a moment as you turn it. |
| Keys | The 27 keys, black above white. A held key fills up to its velocity, and white over that shows its pressure. |
| Bottom line | The octave, the synth (MELODICA) and the volume (MASTER). |

---

## 3. Controls

| Control | What it does |
| --- | --- |
| Keys | Play the melodica: velocity is how hard you blow as the note starts, and pressing a held key harder blows harder (louder and brighter; GLO SYNTH's BREATH sets how much). Each key also sends its note with its velocity over USB and Bluetooth, on channel 1. Press a held key harder to send aftertouch. The last key you pressed is the one that sounds. |
| OCT− · OCT+ | On GLO SYNTH, set the octave, from −2 to +2. On other pages they do their page's job, or nothing. |
| MASTER | Sets the volume. |
| SAVE | Saves the octave, the melodica's knobs, whether Bluetooth is on or off, the GLO channels and every FX, PREAMP and MIXER knob, at once (even while audio plays). SAVE lights while there's something to save. |
| REC | Press it to find and connect a Bluetooth MIDI device. Hold it for a second to switch Bluetooth off or on. For details, see MIDI and audio. |
| Every other button and knob | Shows its name on the screen, and does nothing else. This is where you wire up your own firmware. |

---

## 4. Saving

**Hold SAVE for a second** to save every panel setting to the active preset slot at once, even while audio plays
(the sound may drop out for a moment). **A tap never saves:** it opens the preset bank (section 9). The active slot
is what the FM-1 starts with next time. SAVE stays lit while there are changes to save.

![SAVE waiting after a change](img/screen-settings.png "Changed, not saved yet")

---

## 5. MIDI and audio

MIDI comes in over USB, Bluetooth and the TRS jack. A note on any channel plays the voice, and a note off releases
it. The keys send notes with their velocity, and poly aftertouch, out over USB and Bluetooth.

Over Bluetooth, DUB CLASH shows up as "FM-1". On a Mac, open Audio MIDI Setup, choose Window > Show MIDI Studio,
click the Bluetooth button, then click Connect next to FM-1. On an iPad or iPhone, connect from a music app's
Bluetooth MIDI settings.

To switch Bluetooth off, hold REC for a second. The screen says BLUETOOTH OFF, and the FM-1 stops advertising and
drops any connection. Hold REC again to switch it back on. To keep your choice for the next time the FM-1 starts,
press SAVE.

To connect DUB CLASH to a Bluetooth MIDI device, such as a keyboard or a controller, first put the device in its
pairing or advertising mode. Then press REC, and the screen says BLE SCANNING. Turn ALGORITHM to pick the device
by its name, and press REC again to connect. DEV in the header lights while it's connected, and the bottom line
shows the last message it sent. To disconnect, press REC once more.

The keys sense how hard you play them, with no change to the FM-1. The 20 lowest keys
(F3 to C5) give velocity and pressure. The top seven give velocity only.

Over the USB cable, the FM-1 is also a sound card. Your computer can record what it plays from an input named
"DUB CLASH FM-1". It can also play through the FM-1: choose "DUB CLASH FM-1" as the output, and you'll hear it from
the FM-1's speaker and headphones, mixed with the FM-1's own sound, at MASTER's volume.

---

## 6. The screen reader

DUB CLASH tells a screen reader what's on its screen, through the
[FM-1 Screen Reader](https://charlesvestal.github.io/fm1-reader/). When the reader starts listening, it hears the
name and the settings, and then each change as it happens. The emulator does the same, with your own screen
reader or with its built-in voice.

---

## 7. Troubleshooting

If you hear no sound, turn MASTER up. The voice plays only while you hold a key.

If the installer doesn't find the FM-1, use Chrome or Edge, and allow MIDI when the browser asks. Close any other
programs that use the FM-1's MIDI port.

If the FM-1 doesn't start after an install, it starts in SAFE MODE after two failed starts. There's no sound, but
USB works, so the web installer can reach it. Install again, or put the stock firmware back from the same page.
Press PLAY to try starting the firmware again. If even safe mode fails twice, the FM-1 drops into the chip's own
update mode.

To put the FM-1 in update mode, hold REC while you switch it on. If you installed m-bootloader with the web
installer, the installer can reach the FM-1 from there, and holding PLAY instead opens m-bootloader's recovery
menu. Without m-bootloader, REC starts the chip's own update mode, which only the rescue can reach. For details,
see felucca-bsp's `tools/fm1_rescue.sh`.

---

## 8. MIDI channels, dub FX and the combo

**GLO subpages.** Tap GLO to step through SYNTH, SPEAKER, MIDI and GLOBAL, then round to SYNTH again; FX, ENV or
EDIT leave it.

- **SYNTH** is the melodica, the keys' one voice. K1 FILTER FREQ (200 Hz to 19 kHz, about 14 kHz as made), K2 FILTER Q
  (0.3 to 9.0), K3 BREATH (0 to 10: how much a key's pressure, or the mod wheel, blows harder), SELECT LEVEL (0 to 20).
  K4 VELOCITY sets the keys' touch: SOFT (more for less), NORMAL, HARD, or OFF (every press at 100). OCT− and OCT+ set
  the octave here, and only here. PRESET picks a melodica preset: STANDARD, FAR EAST (Augustus Pablo: reedy and
  nasal), ROCKERS (round and soft), BREATHY, DANCEHALL (raw buzz), WORN REEDS (an old, detuned one), HONKY, SKANK
  (quick in and out, for the offbeat), DUB WAH (resonant: the breath sweeps it) and DARK ROOM. Picking one puts every knob
  on the page (K1-K3, K4 VELOCITY, SELECT LEVEL) and the reed's voicing back to the preset's; adjust them from
  there, and SAVE keeps it. Turning past the first or last preset puts that one back again.
- **SPEAKER**: SELECT the speaker EQ (FLAT, BASS+, OFF), K1 to K4 BASS+'s LEVEL, DRIVE, TUNE and KICK.
- **MIDI**: K1 to K4 the SYNTH, CLASH, FX and GROUP channels: OFF, OMNI, or 1 to 16. GROUP has no OMNI. Tracks that
  share a channel each hear it.
- **GLOBAL**: K1 BOOT TIPS on or off. K2 USB AUDIO IN on (the default) or off, saved with SAVE. On, audio a
  computer or phone plays over USB goes through the preamp and FX like Bluetooth (no REWIND, NEXT or PLAY/STOP
  for it) and takes priority over Bluetooth. Off, USB audio in is not heard at all and Bluetooth stays the
  source; USB audio out still works, so you can record a dub session over USB while the music plays over Bluetooth.
  K3 CALLOUTS: ON (the default), ROBOT OFF, SFX OFF or BOTH OFF. It mutes only the callouts that tricks and
  combos (and the clash) set off: ROBOT OFF their robot voice, SFX OFF their sound effects (the air horn, the
  ricochet, the siren presets). A callout left with nothing to play is skipped, music not ducked. The dub siren,
  the melodica, the PULL-UP's backspin, the DUBPLATE SLAM and the smoke-out's bong hit are never muted by it.
  K4 CALLOUT VOLUME: 0 to 10 (10, the default, is the level as tuned), the callouts' voice and SFX together; 0
  skips them like BOTH OFF. Both are saved with SAVE.

SAVE keeps all of them.

**Boot tips.** If the Home scene sits silent and untouched for 4 seconds after startup, a two-screen card opens: how
to get sound in (pair Bluetooth audio or plug in USB, start a playlist), then the clash in one line a button. OCT+
goes to the next screen (DONE on the last), OCT- closes it; any other button or knob closes it and does its own job,
and it closes by itself when audio starts. It shows once per startup. Turn K1 on GLO GLOBAL to switch it
OFF or ON (default ON); SAVE keeps it.

**Home, SEQ and HOME.** After the startup screen, the FM-1 opens on the Home scene: Player1 in the redwood clearing,
filling the screen under the header. In silence Player1 stands, looping its idle; when audio plays it sits down
(and stands back up into the idle when it stops). Audio means the riddims, the synth, or a Bluetooth or USB stream that isn't silent (the 2 s silence gate, as
below). SEQ goes straight to the clash page's stage view, and back. HOME goes back to the Home scene from any screen
when no round is on. In a round, a tap does nothing, and holding HOME for a second aborts the clash.

**The smoke-out.** Going between the Home scene and the clash page (SEQ, a HOME tap, or a HOME hold's abort) is a long
bong hit: the music ducks under it, and the room slowly fills with smoke for the bong hit's 4.3 s. Then the smoke
clears onto the new page, and the music
comes back once it is drawn whole. SEQ and HOME wait while it runs.

**Venues.** Each NPC has its own backdrop. Each time the clash page loads, it picks another venue at random while the
smoke fully covers the screen, never the same one twice running, with that venue's NPC on the stage. A clash then
plays in that venue: the backdrop never changes in view. NPC1 has the sound system in the sequoias, NPC2 the cannabis field with the UFO, and NPC3
the original stage until its own is made.

**The walk-up.** Entering the clash page, you hear the sound system from a distance: only the kick's sub comes
through, with the bass, mids and tops dropped to barely audible (your EQ knobs keep their settings). Two seconds later
Player1 walks in. Five seconds after Player1 is in place, the MATCH SETUP card comes up. Press PLAY at any time to
bring it up sooner. The mix stays distant through the walk and the setup. PLAY GO starts an arcade countdown on the
beat: 3, 2, 1 (big on the stage, a blip each), then GO! (a higher tone) as round 1 starts, and the full mix drops back
in with your EQ as it is set now. Leave the page (HOME) before that and the mix comes back as you left it.

**Match setup.** PLAY between clashes, or the walk-up's end, opens the MATCH SETUP card over the stage. It slides
down from the top of the stage, and when PLAY starts the clash it slides on down off the screen. Once PLAY
starts the clash, one NPC stands on the stage at a time, centre stage: the one battling (between clashes, the
venue's). In 2 V 1 and 3 V 1 the next round's NPC swaps in once side B's round is judged: the music drops to the
walk-up's distant mix, the old NPC fades out (a knocked-out one is already gone) and the new one fades in, then the
next song starts (the round's NEXT waits for the swap) and the full mix comes back with your EQ for side A. Player1
always stands in the same place. When the camera zooms in, the header and the HUD at the foot fade to solid black first;
back at the wide shot they fade back to their see-through. SEL moves to the next row, OCT- / OCT+ change it, PLAY starts the clash:

| Row | Choices | Default |
|---|---|---|
| FORMAT | 1 V 1, 2 V 1, 3 V 1: you alone against that many NPCs, drawn at random (never the same one twice) | 3 V 1 |
| SONGS | 1 to 10; a song is one full round, your volley then the NPC's (2 turns) | 5 (10 rounds) |

For the first moment after the card opens its buttons do nothing, so the press that opened the page (or cut the air
horn short) can't start a clash by accident. The card keeps your picks until power-off. MIDI START (CC 102) skips
the card and plays with the last picks. A volley is always 16 bars: any longer and a song could end, and the next
start, in the middle of the NPC's turn. Combos and their windows (CHOP THROW included) and the judging are timed in
bars and beats.

**The dub siren.** LFO is its trigger, and pressing it puts the siren's own panel on the knobs (the header shows
the siren's tone; FX, ENV, EDIT or GLO take the knobs back). Tap LFO and the siren sounds while you hold
it (momentary). Hold it for half a second or more and it stays on when you let go (LATCH in the header) until you
press LFO again.

| Control | What it does |
|---|---|
| K1 TUNE | the oscillator's base pitch: LOW, MID (default), HIGH |
| K2 MODE | the tone: SINE 1 (the classic tone, round and fat), SINE 2 (rawer and thinner, with more bite), TEST TONE (the beep, keyed on and off by the LFO), SQUARE (high-low: the pitch switched up and back). Then the lickshots, one shot each LFO cycle: LASER (a zap falling from two octaves up), MACHINE GUN (a burst of shots, 16 a second), AIR HORN (the synth air horn, each blast falling onto the pitch), RICOCHET (a crack, then the whistle falling away), and CLASSIC (the original LFO siren: a sine falling an octave in a second under a wobble at the LFO RATE) |
| ALGO FINE | fine-tunes the oscillator: a quarter semitone a detent, about 5 semitones either way of TUNE's pitch (0 default) |
| PRESET | the siren presets: CLASSIC, WAIL (default), RAW WAIL, TEST BEEP, HI-LO, LASER, PEW PEW, MACHINE GUN, AIR HORN, RICOCHET. Each sets TUNE, MODE, LFO RATE, TEMPO SYNC and FINE; every knob then works on it from there |
| K3 LFO RATE | SLOW, MEDIUM (default), FAST, or MANUAL: the LFO stops and the two manual switches play the pitch. With TEMPO SYNC on, SLOW, MEDIUM and FAST become 1/4, 1/8 and 1/16 |
| SELECT TEMPO SYNC | OFF (default) or ON (turn right): the LFO runs one cycle per 1/4, 1/8 or 1/16 note at the clock's tempo, locked to the beat, and follows tempo changes. Each trigger starts on the grid. MANUAL ignores it |
| K4 VOLUME | its level (the same as the MIXER's siren level, CC 19) |
| OCT- / OCT+ | the MANUAL MODULATION switches (in MANUAL). SINE 1 and SQUARE take both: OCT+ held takes the pitch up (an octave on SINE 1, gliding; a fifth on SQUARE), OCT- down (an octave or a fifth under), neither back to the base. SINE 2 and TEST TONE take OCT+ alone: held, SINE 2 jumps an octave up, TEST TONE beeps. The lickshots in MANUAL: a trigger plays one shot and each OCT+ press another; on LASER, OCT- fires a rising zap; on MACHINE GUN, holding OCT+ keeps firing; AIR HORN holds its blast while triggered (OCT+ re-blasts); on CLASSIC, OCT+ falls again from the top |

The siren holds for as long as it's triggered (latched, with no time limit). SAVE keeps TUNE, FINE, MODE, LFO RATE, TEMPO SYNC
and VOLUME with the rest of the panel.

**Rounds, CONTINUE? and the high score.** A clash lasts until you knock out every NPC you drew, or its songs (2
rounds each: 10 rounds by default) at most. After the last song with an NPC still standing it asks CONTINUE? with a
count from 9: PLAY plays as many songs again (your knock-outs kept, the VS bar back to 0); SEL, or the count running
out, ends the clash. Your score at CONTINUE? and
when a clash is won or ended counts toward the high score, shown centred at the top of READY PLAYER 1 and kept through
power-off. An aborted clash (HOME held) never counts.

**The FINAL card.** When a clash ends, the card names the overall winner ("WINS!", or DRAW), and the camera goes
straight to the winner's face close up (the header and HUD going dark first) for the card's 10 s: Player1's if you
won, the NPC's if it did. A last knock-out still happens, off the shot. On a draw the camera stays wide.

**CHOP THROW (combo).** Kill MIDS (K3 on the kill page, or CC 22), let it through for a moment (SLAM BACK), then kill
it again within 1.5 s (DROP-OUT), so a vocal chop gets caught in a long, repeating echo. It only counts while the
echo is set long and intense: the longest head playing at least 300 ms late (a MODE with head 2 or 3, RATE slow, or
a TEMPO SYNC) and INTENSITY at 80 or more (or PUSH held). It scores 700 base points (DUB WISE, a THROW), says
"CHOP THROW" in receiver images, and follows the clash's rules: 3 a round, each worth less, and a DROP-OUT's cap
counts both kills, which must be at least 0.8 s apart (a DROP-OUT's cooldown).

**SIREN CHOP (combo).** With the siren's LFO RATE on MANUAL, hold a manual modulation switch that bends the tone
(OCT- or OCT+ on A and D, OCT+ on B and C) and tap LFO three times quickly: each tap held under 0.25 s, each within
0.45 s of the last. The siren is chopped while its pitch bends. Slow taps, held or latched sirens, taps with no switch
held, or a switch that bends nothing don't count. It scores 700 base points (SOUND SYSTEM, a RESET), takes the place
of the last tap's SIREN STAB, says "SIREN CHOP" in receiver images, and follows the clash's rules: 3 a round, each
worth less, and at most one every 4 s (the combos' cooldown).

**TUBBY DROP (combo).** Set a long, intense echo first (delay 300 ms or more on the heads in use, INTENSITY 80 or
more: CHOP THROW's threshold), then kill SUB, BASS, MIDS and TOPS (PREAMP MUTES K1-K4, or CC 20-23) with the four
kills inside 2 s. The mix strips out to the ringing echo: PUSH comes on for a bar so the tail rings on, then the kills,
the EQ levels and PUSH go back to how they were before the strip (nothing is left muted). Open a band yourself and it
ends early (PUSH back, your other kills stay). Each kill still scores its own DROP-OUT. With no long echo set, or the
kills spread over more than 2 s, they stay four plain DROP-OUTs. It scores 900 base points (KING TUBBY, a TAKEAWAY),
says "TUBBY" in receiver images, and follows the clash's rules. In a clash it works only in your own volley (side A),
once a volley, never in a reload or under live DAW MIDI; in HOME once every 4 s. A PULL-UP or a DUBPLATE SLAM during
it, the volley's end, or leaving the clash cancels it at once and puts everything back (the slam's new tune lands at
full level).
(Cost: receiver image +1,048 B flash, +128 B RAM; plain image +1,560 B flash, +112 B RAM; `.ram_text` and the pool
unchanged.)

**The top row.** FX, SEL, ENV and LFO never change the screen. They only change what K1 to K4 control, and the
header shows it: the knobs' bank on top (the FX page's name, PREAMP with the bands killed, or the siren's tone), SEL's deck
trick under it, and each knob's turn with its value for a moment. GLO is the exception: its settings subpages fill
the screen.

**FX and SEL (either page).** Tap FX to step through ECHO (K1 rate, K2 intensity, K3 FEEDBACK (the loop's gain x 0.5 to 1.5, noon as modelled), K4 WOW-FLUT (noon both as
modelled, left more slow wow and less flutter, right the reverse; WOW, CC 79, sets the depth); SELECT the RE-201 MODE 1-12, PRESET the send band-pass's Q
(0 OFF, then 0.5 to 8), ALGO its centre (100 Hz to 8 kHz); hold OCT- to PUSH, tap OCT+ for HOLD), ECHO VOICE (SELECT the EQ TILT, bass and treble on one knob: left more bass, noon flat, right more treble; PRESET the
ECHO DRIVE, the tape's input -12 to +12 dB; ALGO the echo's own SPRING level; Bass Something 2's, 64 as modelled: K1 MULTI-HEAD, the loop x 0.5 to 1.5
while two or more heads play; K2 SATURATION, the tape's knee x 0.25 to 4; K3 SPRING DRIP and K4 SPRING DECAY, the echo's own spring), REVERB (SELECT the TYPE: ROOM, PLATE, HALL, CHAMBER, GATED, SPRING (a second RE-201 spring, apart from the echo's:
K1 DECAY, K2 TONE, K3 DRIP); K1-K4 the type's own four, e.g. DECAY, TONE,
INPUT TONE and PRE-DELAY on ROOM (K4: PRE-DELAY on ROOM, CHAMBER and GATED, MOD DEPTH on PLATE and HALL, DWELL on SPRING;
0 as modelled); PRESET and ALGO its own send band-pass (Q, centre); hold OCT- to THROW, tap OCT+ to KILL TAIL), and PHASER (K1 stages, K2 rate, K3 depth, K4 FEEDBACK;
SELECT the sweep filter's mode OFF, BAND-PASS or NOTCH, PRESET its Q, ALGO its centre), then round to ECHO again (ENV, EDIT, HOME or SEQ take the knobs away). LFO is the dub
siren's trigger (see **The dub siren** below). It still stops on JUDGE, ABORT, all-notes-off and panic. Tap ENV for the PREAMP page: MUTES first (the band kills on K1-K4), tap again for EQ LEVELS (K1-K4 the SUB, BASS, MIDS and
TOPS levels, CC 54-57: 0 off, noon 0 dB, 127 +6 dB; a mute still cuts its band), and again back to MUTES (FX, EDIT,
HOME or SEQ close it). On both, PRESET is the Space Echo send's HPF (CC 25) and ALGO the reverb send's (CC 91), and OCT- turns the VOCAL CANCEL on or off (CC 17, on Bluetooth and USB audio). K1 to K4 kill SUB, BASS, MIDS and
TOPS: turn right to kill a band, left to open it. These are the preamp's band kills (CC 20 to 23), in the mixer before the FX chain: they cut the
riddims and Bluetooth or routed USB audio alike, each over 10 ms with no click, while the Space Echo and
reverb tails ring on. The melodica bypasses them: kill the music under it and it plays on, whole. The mixer's order: the band kills on the music (the melodica and the dub siren join after them, so they never cut either), then two parallel
sends, each through its own stepped HPF (Flat, then 70 Hz to 7.5 kHz) into the Space Echo or the reverb, and the
sweep and the phaser last, on the whole mix.
K1 to K3 turn the shown controls, over the clash page's knobs while a page is open. Each control shows the
engine's own value beside it, or the knob's value where the engine keeps none. Tap SEL to step through the deck
tricks, PULL-UP and DUBPLATE SLAM, and hold SEL for half a second to fire the one shown.
- **PULL-UP** (in a volley): a record's backspin plays, the Bluetooth tune rewinds, and the stream ducks for the
  rewind, then comes back. Keep SEL held and the tune keeps rewinding until you let go (at most 20 s), then a beat
  later the stream comes back.
- **SATAN'S SCRUB (combo)**: keep SEL held on a PULL-UP for 5 s. It scores 900 base points (SOUND SYSTEM, a RESET),
  says "BIG TUNE" in receiver images, and follows the clash's rules: 3 a round, each worth less, at most one every 4 s.
- **DUBPLATE SLAM**: a needle crack and a low thump. In your own volley (side A) it cuts straight to the phone's next
  track, once a volley: the new tune plays on through side B's volley, and the round's end still moves on to the next
  song as usual. A pull-up in progress is let go, so the cut comes in at full level. Between volleys it asks for the
  next track as NEXT always did.
Neither works during a reload or under live MIDI; a refused trick is said. On the clash page, FX, SEL, ENV and LFO
no longer reload or judge: CC 105 judges (0 gives side A the round, 1 side B). At CONTINUE?, CC 102 (START) continues and CC 104 ends the clash, as PLAY and SEL do.

**MIXER (EDIT, either page).** Tap EDIT for LEVELS, again for SENDS (K1 the echo send, K2 the reverb send, K3 the echo's TEMPO SYNC: FREE, 1/16, 1/8, 1/8D, 1/4, 1/4D or 1/2 at the
engine's tempo, the internal clock's or an external MIDI clock's (a later BT / USB audio BPM will set the internal one);
K4 SPACE, CC 86; SELECT the echo's WOW depth, CC 79), again back to LEVELS (FX, ENV, HOME or
SEQ close it). LEVELS: SELECT the external
audio (Bluetooth and routed USB, CC 9), K1 the Space Echo's return (its VOLUME, as the ECHO page's K3), K2 the reverb's
LEVEL, K3 the dub siren's level, K4 the internal stream's (the synth and the MIDI riddim's instruments, groove and cues; CC 53,
127 unity). PRESET, ALGO and OCT-/OCT+ are free. (On the clash page EDIT no longer
gives the draw: CC 105 = 2 does.)

**FX-channel CCs.** These are taken only on the FX channel (or the one-shots' channel, with FX CH OFF):

| CC | What it does |
| --- | --- |
| 18 | Dub siren: 64 or more fires it, under 64 releases it. The Space Echo and reverb sends (CC 26, 87) carry it. It stops on JUDGE, ABORT and all-notes-off. |
| 19 | Dub siren level. |
| 108 / 109 / 110 | Dub siren TUNE with FINE (0-41 LOW, 42-83 MID, 84-127 HIGH; within each 42, the value less 21 is FINE in quarter semitones) / MODE (14 values each: 0-13 A, 14-27 B, ... 112-127 I) / LFO RATE (SLOW, MEDIUM, FAST, MANUAL, in the same quarters; the upper half of each quarter turns TEMPO SYNC on, e.g. 0-15 SLOW, 16-31 1/4). |
| 111 / 112 | Dub siren MANUAL MODULATION down (OCT-) / up (OCT+): 64 or more held, under 64 let go. A release of CC 18 lets them go too. |
| 26-31, 85 | Space Echo (Bass Something 2's RE-201 tape): send, REPEAT RATE (0 slow, 175 ms .. 127 fast, 60 ms), INTENSITY (unity near 90), heads (v / 16: bit 0 head 1, bit 1 head 2, bit 2 head 3), PUSH (64 or more), HOLD (64 or more), tempo sync (0-15 free, then 1/16 .. 1/2, folded into 60-175 ms). |
| 75-80 | Space Echo: ECHO VOLUME, INPUT (-12 .. +12 dB), BASS, TREBLE (64 flat), WOW, REVERB VOLUME (the RE-201's own spring, beside the tape; 0 off). |
| 83 | Space Echo MODE (v * 12 / 128), the RE-201's selector: 1-4 one head each, or heads 2 + 3 (no spring); 5-11 heads with the spring; 12 the spring alone. It sets CC 29's heads. |
| 87, 89, 90 | Reverb (Bass Something 2's MIX REVERB): send, DECAY (GATED: LENGTH), TONE (PLATE: DAMPING, HALL: SIZE). 64 is as modelled. |
| 81, 82 | Reverb TYPE (ROOM, PLATE, HALL, CHAMBER, GATED, SPRING; v * 6 / 128) and its third knob (ROOM: INPUT TONE, PLATE and HALL: PRE-DELAY, CHAMBER: EARLY, GATED: DENSITY, SPRING: DRIP). |
| 59-62 | Send band-passes, before each effect: echo Q (0 off, then 0.5 to 8) and centre (100 Hz to 8 kHz), reverb Q and centre. |
| 48-52, 63 | ECHO VOICE MULTI-HEAD, SATURATION, SPRING DRIP, SPRING DECAY (64 as modelled); phaser FEEDBACK (0 to 0.75); reverb K4 (0 as modelled). |
| 8, 58 | Echo FEEDBACK (loop gain x 0.5 + v / 128) and WOW-FLUT (0 wow x 2 / flutter 0, 64 both x 1, 127 wow 0 / flutter x 2). |
| 53 | Internal stream level (synth, riddim instruments, groove, cues): 127 unity (v * 258). |
| 9 | External audio level (Bluetooth plus routed USB): 127 unity (v * 258). |
| 84, 12, 13 | Reverb LEVEL (64 as modelled, 127 +6 dB); THROW (64 or more held: the send at unity); KILL TAIL (64 or more: faded out over 10 ms, then cleared). |
| 86 | SPACE: the reverb send, DECAY and the echo's TREBLE together. |
| 92 | REWIND, at 64 or more (as the page command). Taken between volleys only; mid-volley or in a reload it's held back. |
| 93 | Phaser stages: under 64, four; 64 or more, six (crossfaded, no click). |
| 94 | Phaser rate. |
| 95 | Phaser depth. 0 bypasses it. |

**REWIND + fader slam.** After a REWIND is taken, slam the riddim fader (CC 107) from 8 or less to 120 or more within
a sixteenth, inside a bar of the REWIND, and the next riddim comes in. Between volleys it comes in at once.
Mid-volley it waits for the A-to-B handoff, which serves it. Under live MIDI, or during a reload, it's held back and
dropped: it doesn't fire after the reload ends.

**Live MIDI.** A note-on from a DAW or controller claims its port. While it holds, other ports' notes and CCs are
refused; clock, transport and SysEx always pass. Live ends 4 s after the last message with no note held, or after
8 holds with notes stuck (then all-notes-off). CCs alone never claim it. While live, the crate deal and
NEXT/BACK/REWIND are held. Bluetooth or USB audio comes first: their streams cut live note-ons (the FM-1's own keys
still play).

**USB audio and live notes.** Live notes duck under USB audio only while USB AUDIO IN is on. With it off, a
USB stream doesn't touch live notes. With it on, a USB stream silent for 2 s stops cutting them, as a paused
Bluetooth stream does.

---

## 9. Getting around, SAVE and the preset bank

**The opening.** At power-on, Player1 walks into the redwoods and plays the theme on the melodica. While it plays,
the credits run along the bottom: "a four2oh music production" slides in from the right, "github.com/imijes" slides
in under it, and both drift off to the left before the theme's last note. An iris closes on Player1's mouth, then the
DUB CLASH title, READY PLAYER 1 and PRESS ANY BUTTON. After READY PLAYER ONE and its air horn, the firmware's version
is stamped in glowing red over the top right corner (VERSION over the number, both edge to edge), with a bass thud. Any button skips ahead.

**Pages.** The FM-1 starts on the Home scene. SEQ opens the clash page (the stage view) and goes back. HOME goes
back to the Home scene from any screen when no round is on. In a round a HOME tap does nothing and a 1 s hold aborts
the clash (back to the main page). SEQ in the middle of a round keeps the clash page: the screen says CLASH ON,
HOLD HOME: ABORT, and READY does not play again.

**SAVE: hold or tap.** A 1 s hold saves to the active slot. A tap opens the bank's browser and never saves.

**The bank.** 32 slots, shown 1 to 32. Slots 1 to 29 are yours. A fresh install comes with two in them, 01 WET and 02 DRY (simple, good for testing), and starts on 01 WET; they are yours like any other slot, to store over, rename or erase. Slots 30, 31 and 32 are the NPCs' (TUBBY-BOT,
ARK-201, PROF-VOX): read-only, and LOCKED until you beat that NPC in a clash; then the screen says PRESET UNLOCKED
and the slot loads. An unlock is never lost: not by a reset, nor by putting a backup back. A preset keeps every panel
setting: the FX, PREAMP and MIXER knobs, the band kills, the echo's HOLD, OCTAVE, the melodica's knobs, the GLO channels and group,
and BPM SYNC (an NPC's preset keeps none of OCTAVE, the melodica, the channels or BPM SYNC: they stay as they are). It does not keep MASTER or whether Bluetooth is on.

**Side B.** While side B plays, its knobs are the NPC's set: the header says SIDE B KNOBS LOCKED, and a SAVE hold
says SAVE LOCKED, NPC'S SET and writes nothing.

**Backup.** The site's Backup page saves the settings (the active slot's knobs, the channels, BPM SYNC) and the
preset bank (slots 1 to 29, their names, the active slot) and the unlocks in one file; slots 30 to 32 come with the
firmware. To put a backup back, stop playing (no sound, no round on; else the FM-1 says STOP FIRST) and choose the
file: the page checks it whole, then the FM-1 asks RESTORE FROM USB? Press SEL to restore, HOME to keep what you
have. Nothing changes before SEL; then all of it does, and the screen says RESTORED. A restore never locks an NPC
preset again. An older settings-only backup (a zip from before the full backup) goes back through the site's
companion/ page instead; it holds no presets.

---

## 10. Callouts and SFX

A cue (READY on SEQ into the clash page, a volley, a pull-up, a KO) picks at random from spoken phrases and SFX,
sometimes a phrase then an SFX. READY is "READY PLAYER ONE", then the air horn. The SFX include every dub siren
preset, played on a siren of their own (yours keeps its settings and keeps playing):

- the WHEEL: the air horn, CLASSIC or AIR HORN;
- the other combos (BIG TUNE, SATAN'S SCRUB too): the air horn, WAIL, RAW WAIL or MACHINE GUN;
- SLAM BACK (BOOM): the gunshot ricochet, RICOCHET, LASER or PEW PEW;
- SIREN CHOP: TEST BEEP or HI-LO.

- **Spoken callouts** play dry, over the whole mix, and the mix ducks while they talk. They wait while a NEXT is
  pending, so a duck is never taken for the end of a song.
- **SFX** (air horn, ricochet, backspin) go through the FX like the music, and only the dry music ducks under them.
- **Release images** (the Install page) carry no spoken words: every callout is silent and the CC 43 audition is off.
  The SFX play. Spoken callouts are in locally built receiver images only (`RX_SPEECH_HDR=... tools/rx_build.sh`;
  the CC 43 audition only with `RX_SPEECH_AUDITION=1`, for testing).
