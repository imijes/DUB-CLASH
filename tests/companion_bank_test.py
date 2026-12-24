#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
"""The preset bank (OBJ_PRESETS) as a companion file (app.h APP_FILE_OBJS), through the host simulator's --serve with
fm1-base's tools/fm1_companion.py: SAVE held makes the bank; a file with an unlock adds it; one with fewer never
locks an NPC preset again (the merged copy written back at a quiet moment); a file that is no bank keeps them.
Run from the repository's root by tests/run_tests.sh (after ./build.sh --host)."""
import sys
sys.path.insert(0, "base/tools")
from fm1_companion import Client, ServeLink

link = ServeLink(["app/build/host/dubclash_host", "--serve", "app/build/host"])


def do(line):                                              # a --serve line; any failure ends the test
    out = link.cmd(line)
    bad = [s for s in out if "FAIL" in s or s.startswith("fail")]
    if bad:
        sys.exit(f"FAIL companion presets file: {line}: {bad}")


do("run 600")
do("buttons 128"); do("run 1300"); do("buttons 0"); do("run 300")   # SAVE (button 7) held: the bank saved
c = Client(link)
i = c.index_of("presets")["index"]
bank = bytearray(c.read(i))
if not bank:
    do("run 7000"); bank = bytearray(c.read(i))
assert bank[:4] == b"DCPB", bank[:4]
do("expect pb_unlock 0")
bank[11] = 0b001; c.write(i, bytes(bank)); do("run 100")
do("expect pb_unlock 1"); do("expect file_restored 3")      # the screen: RESTORED PRESETS
bank[11] = 0; c.write(i, bytes(bank)); do("run 100")       # a file with fewer unlocks
do("expect pb_unlock 1"); do("expect pb_owe 3")
do("run 7000")
do("expect pb_owe 0"); do("expect pb_unlock_set 1")
assert c.read(i)[11] == 1                                  # the store has ours back
junk = bytes(64); c.write(i, junk); do("run 100")           # not a bank: made anew, the unlock kept
do("expect pb_unlock 1"); do("expect file_restored 4")      # RESTORED PRESETS UNREADABLE
do("run 7000"); assert c.read(i)[11] == 1
link.close()
print("ok   companion presets file: a restore adds unlocks, never takes one away; a bad file keeps them")
