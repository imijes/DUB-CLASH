// SPDX-License-Identifier: MPL-2.0
// Speech callouts' build switches and catalog. The committed app/ bakes no words: every callout is a no-op. A local
// receiver image opts in (tools/rx_build.sh RX_SPEECH_HDR=FILE): it copies FILE (.staging/speech/encode.py's
// callouts.h) in as speech_local.h and turns the two switch lines below on in its copy. Host tests may -D them.
#ifndef SC_SPEECH_CFG_H
#define SC_SPEECH_CFG_H
/* #define SC_SPEECH_HDR "speech_local.h" */
/* #define SC_SPEECH_AUDITION 1 */
#ifndef SC_SPEECH_AUDITION
#define SC_SPEECH_AUDITION 0      // 1: CC SC_CC_CALLOUT auditions callouts (QA; strip before a release)
#endif
#define SC_CC_CALLOUT 43u         // (audition builds only) 0 stops; 1..SC_CALL_N-1 says that one now; above: the next baked
#define SC_CALL_VARIANTS 4u       // phrases a callout may have (with its sfx, engine.c's cues: one at random, not the last again)
#define SC_SPEECH_ROM_CAP 16384u  // the baked callouts' bytes, at most (the generated header's SC_CALL_BYTES)
// The catalog: 0 none, 1.. a callout. Tricks, combos and clash events name one of these; a bake fills any of them with
// up to SC_CALL_VARIANTS phrases (encode.py ID=TEXT, an id again for another), and an id it leaves out (or out of
// range) says nothing.
enum { SC_CALL_NONE = 0,
       SC_CALL_PULL_UP,          // a pull-up (REWIND), as its backspin ends ("PULL UP", "REWIND", "REWIND SELECTA")
       SC_CALL_FORWARD,          // a round's volley starts
       SC_CALL_TIME,             // side B's volley ends (the round into its judge)
       SC_CALL_KNOCKOUT,         // side A wins a round: an NPC knocked out
       SC_CALL_MURDER,           // the crew all knocked out: side A's clash
       SC_CALL_WHEEL,            // the WHEEL combo, and the REWIND + fader slam
       SC_CALL_TUBBY,            // the TUBBY combo
       SC_CALL_BLACK_ARK,        // the BLACK ARK combo
       SC_CALL_BIG_TUNE,         // the other combos
       SC_CALL_BOOM,             // signature singles (SLAM BACK)
       SC_CALL_READY,            // the clash page entered (SEQ): "READY PLAYER ONE", then the air horn (engine.c's cues)
       SC_CALL_CHOP_THROW,       // the CHOP THROW combo
       SC_CALL_SIREN_CHOP,       // the SIREN CHOP combo
       SC_CALL_COUGH,            // the smoke-out: as the bong hit ends ("COUGH, COUGH"); the next callout waits for it
       SC_CALL_N };
#endif
