# SOUND30: the release checks (2026-12-07, platform lane; the owner: the utility stack in, then an image)

**`SOUND30.OP1`** (package sha256 428be486…, image 0a2cd463…, main at 510dfd4): since SOUND29, E188 (the screen
streamed over USB, the image 457 KB), E189 (`jimos record` from the unit, the frames on the log's clock), the utility
modules (ADR 0015: the safe-area finder and the stack under settings' "utilities", the stack at 42). Checks, from
510dfd4: `check.sh --device --full` (104 host, 88 Blackfin); the four nets from RAM, each back in the installed SOUND29
by itself (hang: "no clean restart: hung, or power"; NMI: "watchdog NMIs: 2" by 10 s, then "no clean restart"; crash:
"misaligned data access"; stall: "the audio stopped for 2 s"); the bursttest (22 `burst on` lines, every one `amgctl
01F2 ppi 00080800`); a dry run from RAM (mounted in 0.85 s, the setup restored, high speed, no warning, 0 late);
utilities: the safe-area finder logged `safe: left 0 top 0 right 316 bottom 146 rect 0,0,317,147`; the stack turned
for 10 s: 422 frames (42 a second), draw mean 6.6 ms, frame wall max 12.1 ms, 0 late; the stack's least free bytes
324 (656 before it opened: 332 for it); the emulator gate (the panel's 106 steps and the display's 27 values as
TE-BOOT). Not installed: the owner's copy.
