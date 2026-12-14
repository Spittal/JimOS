# SOUND29: the release checks (2026-12-07, platform lane; the owner: "a flashable image ready to go")

**`SOUND29.OP1`** (package sha256 210f6d6b…, image 2798a254…, main at e8feae7): since SOUND27, E178-E187 (Gears'
speed by level and pitch, the frame lock's pages measured, the chord at 42 by the split-phase encoder read, the tape at
rest, USB at high speed with MIDI on endpoint 5, USB audio both ways and "usb in", settings' "usb out", `jimos record`
in the simulator), the UI kit's blocks, Belt's and Toad's screens, and the Collage and Fabric prototypes. Checks, from
e8feae7: `check.sh --device --full` (103 host with 52 UI sessions, 87 Blackfin); the four nets from RAM (hang: "no
clean restart: hung, or power"; NMI: its NMIs counted, 2 by 10 s, then the same; crash: "misaligned data access";
stall: "the audio stopped for 2 s"), each back in the installed SOUND27 by itself; the bursttest (20 lines, every one
`amgctl 01F2 ppi 00080800`, the picture still); a dry run from RAM (mounted in 0.84 s, the setup restored, high speed,
0 late, stack least free 868 bytes, no crash); Collage and Fabric played on the unit (0 late, Fabric's present 15.8
ms); the emulator gate (the panel's 106 steps and the display's 27 values as TE-BOOT). Not installed: the owner's copy.

**Disk mode on this Mac, a problem found and not from this release:** from RAM, and the same from the installed
SOUND27, the Mac sent 46 commands, read no sector and ejected the volume 1.8 s after disk mode started (the unit's log:
"ejected: saving", nothing written). E159 had mounted it on 2026-12-06. Not explained yet: the Mac's own log isn't
readable from the tools here; a removable-storage policy, or a change since E159, are the leads.
