# SOUND31 (2026-12-07, platform lane; the owner: "make a sound 31 ... skip the safety")

**`SOUND31.OP1`** (package sha256 dea2d959…, image 468384 bytes, main at fd51fad): SOUND30 and the stack's fix
(b8428f3: box()'s arrays static; ADR 0015's note after). The owner skipped the nets and the bursttest; the change is
modules/stack only, and SOUND30's nets passed on the platform code it shares. Checks: `check.sh --device`; this image
from RAM (b8428f3's build): the stack open and turned 10 s, least free bytes 556 (SOUND30: 324), 42 a second, 0 late;
the emulator gate. Not installed: the owner's copy.
