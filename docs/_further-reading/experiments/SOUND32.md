# SOUND32 (2026-12-07, platform lane; the owner: "the bug fixes and the new recording stuff ... ready to flash")

**`SOUND32.OP1`** (package sha256 d790f6b5…, image 8309e21a…, main at c82fce9): SOUND31, the bug-fix lane's six
(82d0e12..a42e14b: the tape's count-in, the sequencers on the clock's grid, centred synth voices, the metronome remap,
the key icons, the sequencer key, Fabric at the top), E190 (the screen stream at 42 a second, the I²C timeout fix), and
`jimos record`'s turns. Checks: `check.sh --device` (104 host, 67 Blackfin); a dry run from RAM (mounted in 0.84 s,
the setup restored, high speed, no warning, 0 late; recorded twice from it, the stream 0 dropped, turns logged; the
stack's least free 404 bytes while streaming, 760 before); the emulator gate. The nets skipped (the owner: big
milestones only). Not installed: the owner's copy.
