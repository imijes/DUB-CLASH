# DUB CLASH

DUB CLASH turns the M-VAVE FM-1 into a dub sound system that clashes. Riddims play on the FM-1's own groove voices
through a Dub Preamp (band kills and EQ levels), an RE-201-style Space Echo, a spring and five more reverbs, a phaser
and a sweep filter, with a dub siren on LFO. Start a clash with SEQ, trade volleys with side B, pull up, rewind, and
beat the three NPC sound systems (TUBBY-BOT, ARK-201, PROF-VOX) to unlock their presets.

![DUB CLASH while a key is held](manual/img/screen-playing.png "DUB CLASH on the FM-1's screen")

This is version {{VERSION}}, package identity **FM-1_24** (dev builds FM-1_2400; releases FM-1_24 and six digits).
You install it at your own risk, and the installer can put M-VAVE's own firmware back.

- [Try it in the browser](emu/). It runs the same code as the FM-1, with sound.
- [Install](install/) it from Chrome or Edge, with the FM-1 connected by USB. This is the plain release image.
- [Riddims](dubplate/): make a riddim (a dub plate) from a MIDI file or a chord chart, see its parts, BPM and how
  each track maps to the groove, and send it to the FM-1 over Web MIDI, a frame at a time, each one answered.
- [Backup](backup/): save DUB CLASH's settings and its preset bank to one file, and put it back: the FM-1 asks
  first (SEL yes, HOME no) and says RESTORED. NPC unlocks are never lost.
- The [Manual](manual/) explains the pages, SAVE and the 32-slot preset bank, the clash, callouts and MIDI.
- [Download {{PKG}}](firmware/{{PKG}}) for the command-line installer: `python3 tools/fm1_install.py {{PKG}}`.

## Release notes

- **Speech callouts:** release images carry no baked words, so every spoken callout is silent and the CC 43
  audition is off. The SFX (air horn, ricochet, backspin) still play, through the FX. Callouts are a receiver-image
  opt-in for now (built locally, not offered here).
- **Budgets:** every cap holds. The plain image is about 412 KB of flash, RAM .data+.bss 57,980 of 98,304 B, pool
  267,884 of 344,064 B, RAM code 24,664 of 32,768 B. DUB CLASH's own pool and flash-data caps (SC_POOL_CAP,
  SC_FLASH_DATA_CAP) are not raised in this release.

The [Source](https://github.com/imijes/DUB-CLASH) is under MPL-2.0, built on fm1-base by Charles Vestal and
felucca-bsp, which come from Felucca by Leo Kuroshita, Hügelton Instruments.

M-VAVE and FM-1 are trademarks of their owners. DUB CLASH is not affiliated with M-VAVE.
