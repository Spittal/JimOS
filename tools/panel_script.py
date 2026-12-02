#!/usr/bin/env python3
"""The panel controller's bus script (SAFETY.md S8) from an op1emu pin trace.

usage:
  panel_script.py generate <pins.trace> <twi.trace> <tag> [variant]
                                                           print one script of panel_sequence.def
                                                           (variant: DEFAULT, A, B or C2; SAMSUNG from
                                                           a trace with the codec answering, E25)
  panel_script.py decode <pins.trace> [twi.trace]          print the panel's bus transactions and
                                                           the panel's I2C writes, one a line
  panel_script.py compare <reference pins> <reference twi> <pins> <twi>
                                                           exit 0 if the second pair put the same
                                                           steps on the buses, in the same order,
                                                           never sooner after the step before
  panel_script.py none <pins> <twi>                       exit 0 if nothing was sent to the panel
  panel_script.py display <reference mmr.trace> <mmr.trace>
                                                           exit 0 if the second wrote the same timer,
                                                           PPI and DMA configuration values as the
                                                           reference (op1emu patch 0010)
  panel_script.py prefix <reference pins> <reference twi> <pins> <twi>
                                                           exit 0 if the second pair's steps are the
                                                           start of the reference's: a driver that
                                                           stopped where TE-BOOT took another path,
                                                           and never handed the bus to the PPI

A pin trace is op1emu's OP1EMU_PIN_TRACE output (patches/op1emu/0005): every core
load and store to GPIO ports F and G and the pin function registers, with the
guest cycle; a TWI trace is OP1EMU_TWI_TRACE's (patch 0001), in guest
nanoseconds. The panel's bus is bit-banged there: data on PORTF, and on PORTG
register select PG2, read PG4, chip select PG5 and write PG11, all active low.
A write is latched at the write strobe's rising edge.

`generate` turns TE-BOOT's traces into the steps the guarded driver may send, in
order: the bus pin set-up, the ID reads, each write (RS high or low) and whether a
read follows it, runs of identical writes, the panel's I2C writes in between
(every two-byte write after TE-BOOT's start-up, STARTUP_TWI, which INIT makes on
the real boot path: the expanders' set-up, the power manager's register 2 and the
expander output that switches the panel's supply and reset), the pauses
TE-BOOT made (rounded up to the next millisecond), and the switch of the pins to
the PPI, and the port H pin TE-BOOT drives low first (PH9, PORTH_LOW). A
command followed by parameter words in the same chip select becomes
CMD_PARAMS, PARAM or PARAM_RUN for each run of equal words, and END. Transactions
after the switch to the PPI are TE-BOOT's per-frame command (variant A's memory
write): one FRAME_CMD. Each step's source is the tag and the transaction's number
in the trace.
`decode` and `compare` check that a driver put exactly that traffic on the buses.

Reads a local trace; writes only to stdout. Standard library only.
"""
from __future__ import annotations

import os
import sys
from dataclasses import dataclass

PORTFIO, PORTFIO_DIR, PORTFIO_INEN = 0xFFC00700, 0xFFC00730, 0xFFC00740
PORTGIO_CLEAR, PORTGIO_SET, PORTGIO_DIR = 0xFFC01504, 0xFFC01508, 0xFFC01530
PORTF_FER, PORTG_FER, PORTF_MUX, PORTG_MUX = 0xFFC03200, 0xFFC03204, 0xFFC03210, 0xFFC03214
PORTHIO_CLEAR, PORTHIO_DIR = 0xFFC01704, 0xFFC01730
PORTH_FER, PORTH_MUX = 0xFFC03208, 0xFFC03218
# The multiplexers: no start-up sets them, so where TE-BOOT leaves them is where the image must (E28). (The pin
# function registers differ by start-up: INIT sets PORTH_FER, a host-loaded TE-BOOT does not.)
PIN_MUXES = (PORTF_MUX, 0xFFC03214, PORTH_MUX)
PORTH_FROM = 1_000_000  # port H writes before this are TE-BOOT's start-up (INIT's, on the real boot path)
RS, RD, CS, WR = 0x0004, 0x0010, 0x0020, 0x0800
BUS_PINS = RS | RD | CS | WR
CYCLES_PER_MS = 400_000
PAUSE_MIN = 100_000  # a gap this long (0.25 ms) between transactions is one of TE-BOOT's pauses
# I2C writes that belong to the panel's power-up (docs/hardware/display.md): (device, register).


@dataclass
class Txn:
    """One CS-low..CS-high transaction: its writes (RS level, word) and the number of reads."""
    start: int
    end: int
    writes: list[tuple[bool, int]]
    reads: int


def load(path: str) -> list[tuple[int, str, int, int]]:
    rows = []
    for line in open(path):
        t, op, addr, value = line.split()
        rows.append((int(t), op[0], int(addr, 16), int(value, 16)))
    return rows


def transactions(rows) -> tuple[list[Txn], list[tuple[int, str, int, int]]]:
    """The transactions, and the accesses outside them (pin set-up), in order."""
    txns: list[Txn] = []
    outside = []
    g = 0xFFFF
    data = 0
    cur: Txn | None = None
    for t, op, addr, value in rows:
        if op == "W" and addr == PORTFIO:
            data = value
        if op == "W" and addr == PORTGIO_CLEAR:
            if value & CS and cur is None:
                cur = Txn(t, t, [], 0)
            g &= ~value
        elif op == "W" and addr == PORTGIO_SET:
            if value & WR and not g & WR and not g & CS and cur is not None:
                cur.writes.append((not g & RS == 0, data))
            g |= value
            if value & CS and cur is not None:
                cur.end = t
                txns.append(cur)
                cur = None
                continue
        elif op == "R" and addr == PORTFIO and cur is not None and not g & CS:
            cur.reads += 1
        if cur is None:
            outside.append((t, op, addr, value))
    return txns, outside


# TE-BOOT's I2C start-up, which INIT makes on the real boot path before an application runs (E19): stripped
# from the front of a trace, so a script holds TE-BOOT's writes after it, from every device.
STARTUP_TWI = [
    (0x20, 0x0A, 0x20), (0x20, 0x0C, 0x23), (0x20, 0x0D, 0x00), (0x20, 0x14, 0x00), (0x20, 0x15, 0x00),
    (0x20, 0x00, 0xEF), (0x20, 0x01, 0xC0), (0x20, 0x04, 0xCB), (0x20, 0x05, 0x00),
    (0x58, 0x01, 0x03), (0x58, 0x02, 0x3F), (0x58, 0x03, 0x01), (0x58, 0x04, 0x00), (0x58, 0x05, 0x10),
    (0x58, 0x06, 0x74), (0x58, 0x07, 0x03),
    (0x25, 0x0A, 0x60), (0x25, 0x0C, 0xFF), (0x25, 0x0D, 0xFF), (0x25, 0x04, 0x00), (0x25, 0x05, 0x00),
]


# The same start-up on a Samsung-panel board (INIT reads the codec too; E25): expander 0x20 set up differently.
STARTUP_TWI_SAMSUNG = [
    (0x20, 0x0A, 0x20), (0x20, 0x0C, 0x03), (0x20, 0x0D, 0x00), (0x20, 0x14, 0x00), (0x20, 0x15, 0x08),
    (0x20, 0x00, 0xCF), (0x20, 0x01, 0xD0), (0x20, 0x04, 0xCB), (0x20, 0x05, 0x00),
] + STARTUP_TWI[9:]


def load_twi(path: str) -> list[tuple[int, int, int, int]]:
    """Completed two-byte I2C writes as (guest cycle, device, register, value), after the start-up."""
    out = []
    cur = None
    for line in open(path):
        p = line.split()
        t, kind, dev = int(p[0]), p[1], int(p[2], 16)
        if kind == "W":
            if cur is None or cur[1] != dev:
                cur = [t, dev, []]
            cur[2] += [int(b, 16) for b in p[3:]]
        elif kind == "P":
            if cur and len(cur[2]) == 2:
                out.append((cur[0] * 400 // 1000, cur[1], cur[2][0], cur[2][1]))
            cur = None
    for startup in (STARTUP_TWI, STARTUP_TWI_SAMSUNG):
        if [e[1:] for e in out[:len(startup)]] == startup:
            return out[len(startup):]
    return out


SPI_TDBR = 0xFFC0050C


def mmr_path(pins: str) -> str | None:
    """The register trace beside a pin trace (op1emu patch 0010), if there is one."""
    import os
    path = os.path.join(os.path.dirname(pins), "mmr.trace")
    return path if os.path.exists(path) else None


def load_spi(mmr: str | None) -> list[tuple[int, tuple[int, ...]]]:
    """SPI packets, three bytes each, as (guest cycle of the first byte, bytes): SPI_TDBR stores in the trace."""
    if not mmr:
        return []
    stores = []
    for line in open(mmr):
        t, w, a, v = line.split()
        if int(a, 16) == SPI_TDBR:
            stores.append((int(t), int(v, 16) & 0xFF))
    return [(stores[i][0], tuple(b for _, b in stores[i:i + 3])) for i in range(0, len(stores) - len(stores) % 3, 3)]


def ppi_switch(rows) -> int | None:
    """The cycle of the first switch of the bus to the PPI (a PORTF_MUX or PORTG_MUX write), if any."""
    return next((t for t, op, a, v in rows if op == "W" and a in (PORTF_MUX, PORTG_MUX)), None)


def timeline(pins: str, twi: str | None) -> list[tuple[int, int, str]]:
    """(start cycle, end cycle, step) for each bus transaction and panel I2C write, in time order."""
    txns, _ = transactions(load(pins))
    events = [(x.start, x.end, " ".join(("W" if rs else "C") + f"{w:04X}" for rs, w in x.writes) + f" R{x.reads}")
              for x in txns]
    if twi:
        events += [(t, t, f"TWI {d:02X} {r:02X} {v:02X}") for t, d, r, v in load_twi(twi)]
    events += [(t, t, f"PH LOW {v:04X}") for t, op, a, v in load(pins)
               if op == "W" and a == PORTHIO_CLEAR and v & 0x0200]  # PH9 low (TE-BOOT's start-up never clears it)
    events += [(t, t, "SPI " + " ".join(f"{b:02X}" for b in packet)) for t, packet in load_spi(mmr_path(pins))]
    events += [(t, t, f"PH PINS {v:04X} {fer:04X}") for t, fer, v in porth_pins(load(pins))]
    return sorted(events)


def porth_pins(rows) -> list[tuple[int, int, int]]:
    """Port H's multiplexer set after the start-up (E28): (cycle, the pin functions written next, the mux)."""
    out = []
    for i, (t, op, a, v) in enumerate(rows):
        if op == "W" and a == PORTH_MUX and t >= PORTH_FROM:
            fer = next((w for _, o, b, w in rows[i + 1:] if o == "W" and b == PORTH_FER), None)
            out.append((t, fer if fer is not None else 0xFFFF, v))
    return out


def final_value(path: str, address: int) -> int | None:
    """The last value seen (read or written) of one register in a pin trace, or None."""
    last = None
    for t, op, a, v in load(path):
        if a == address:
            last = v
    return last


def final_pin_muxes(path: str) -> dict[int, int]:
    """The last value seen (read or written) of each pin multiplexer register."""
    last = {}
    for t, op, a, v in load(path):
        if a in PIN_MUXES:
            last[a] = v
    return last


# The panel's I2C devices (SAFETY.md S8; M2.1, E3): the power manager, whose register 2 enables the panel's supply,
# and expander 0x20, whose port B switches the panel's supply and reset. The checks below compare only these
# devices' writes; writes to every other device (the key expanders, the amplifier, the codec) are S4's to police
# (the allowlist, enforced by the guarded driver), and may come at any time (the owner's decision, 2026-11-30).
PANEL_TWI_DEVICES = {0x09, 0x20}


def panel_view(events: list[tuple[int, int, str]]) -> list[tuple[int, int, str]]:
    """The events without I2C writes to devices other than the panel's."""
    return [e for e in events if not e[2].startswith("TWI ") or int(e[2].split()[1], 16) in PANEL_TWI_DEVICES]


def setup_and_frames(pins: str, twi: str | None):
    """The timeline split at the switch to the PPI: the set-up, and the per-frame steps after it."""
    events = panel_view(timeline(pins, twi))
    switch = ppi_switch(load(pins))
    if switch is None or any(e[2].startswith("SPI ") for e in events):
        return events, []  # the Samsung path: its SPI packets go on after the video starts; no per-frame steps
    return [e for e in events if e[0] < switch], [e for e in events if e[0] >= switch]


def decode(pins: str, twi: str | None) -> None:
    for n, (start, _, step) in enumerate(timeline(pins, twi), 1):
        print(f"{n} {start} {step}")


def pin_writes(path: str, since: int = 0, upto: int | None = None) -> set[tuple[int, int, int]]:
    """The changes stored to the panel's pins outside the data and strobe registers, as (address, bits
    changed, their new values): the bits differ from the register's last value read or written in the
    trace, or all 16 when it has none (a read-modify-write that sets one bit changes only that bit)."""
    skip = {PORTFIO, PORTGIO_CLEAR, PORTGIO_SET}
    last: dict[int, int] = {}
    out = set()
    for t, op, a, v in load(path):
        if a in skip or 0xFFC01400 <= a <= 0xFFC014FF:
            continue
        if op == "W" and t >= since and (upto is None or t <= upto):
            mask = 0xFFFF if a not in last else (last[a] ^ v) & 0xFFFF
            if mask:
                out.add((a, mask, v & mask))
        last[a] = v
    return out


def uncovered(changes: set[tuple[int, int, int]], ref: set[tuple[int, int, int]]) -> list[tuple[int, int, int]]:
    """The changes no reference change includes: same register, a superset of the bits, same values there."""
    return sorted(c for c in changes
                  if not any(a == c[0] and c[1] & ~m == 0 and v & c[1] == c[2] for a, m, v in ref))


# The one pin setting that is not TE-BOOT's (SAFETY.md S8, the owner's approval, 2026-11-30, E43): on the Samsung
# path, the stock firmware's port G functions as read on the test unit (E23), which hand SPORT0's pins to the codec.
# Accepted only on the Samsung path, only as these exact stores, and only as these final values.
STOCK_AUDIO_PINS = {0xFFC03214: 0x0550, 0xFFC03204: 0x8FFC}  # PORTG_MUX, PORTG_FER
# And PG1 driven high, as the stock firmware's power code does at every start on the same unit (SAFETY.md S8, the
# owner's approval, 2026-12-01, E52): on the Samsung path only, exactly PORTGIO_DIR's bit 1 set (the clear and set
# registers are not pin settings and are not compared).
STOCK_AUDIO_POWER = (PORTGIO_DIR, 0x0002, 0x0002)
# And the power manager's register 1 = 0xFE, the stock firmware's regulator enables (SAFETY.md S4 and S8, the
# owner's approval, 2026-12-01, E54): on the Samsung path only, at most once, after the panel's set-up.
STOCK_PM_ENABLES = "TWI 09 01 FE"
# And, only in a gate run with --diagnostic-inputs (JIM_GATE_DIAG_INPUTS=1): stores to the three ports' input
# enables, for the pin watch diagnostic (SAFETY.md S8, the owner's approval, 2026-12-01, E73). Never released.
DIAG_INPUT_ENABLES = (0xFFC00740, 0xFFC01540, 0xFFC01740)  # PORTFIO_INEN, PORTGIO_INEN, PORTHIO_INEN


def compare(ref_pins: str, ref_twi: str, pins: str, twi: str) -> int:
    (ref, ref_frames), (got, got_frames) = setup_and_frames(ref_pins, ref_twi), setup_and_frames(pins, twi)
    problems = []
    if any(e[2].startswith("SPI ") for e in got):
        enables = [n for n, e in enumerate(got) if e[2] == STOCK_PM_ENABLES]
        if len(enables) > 1:
            problems.append(f"{STOCK_PM_ENABLES} {len(enables)} times; the stock firmware's enables are accepted once")
        elif enables and any(e[2].startswith("SPI ") for e in got[enables[0]:]):
            problems.append(f"{STOCK_PM_ENABLES} before the panel's set-up ended; accepted only after it")
        elif enables:
            print(f"{STOCK_PM_ENABLES}: the stock firmware's regulator enables, after the panel's set-up (SAFETY.md S4, S8, E54)")
            got = got[:enables[0]] + got[enables[0] + 1:]
    if [e[2] for e in ref] != [e[2] for e in got]:
        for n, (a, b) in enumerate(zip(ref, got), 1):
            if a[2] != b[2]:
                problems.append(f"step {n}: TE-BOOT {a[2]!r}, this image {b[2]!r}")
                break
        if len(ref) != len(got):
            problems.append(f"{len(ref)} steps from TE-BOOT, {len(got)} from this image")
    else:
        for n in range(1, len(ref)):
            if got[n][0] - got[n - 1][1] < ref[n][0] - ref[n - 1][1]:
                problems.append(f"step {n + 1} ({got[n][2]}): {got[n][0] - got[n - 1][1]} cycles after the step "
                                f"before, TE-BOOT {ref[n][0] - ref[n - 1][1]}")
    # After the switch to the PPI: only TE-BOOT's per-frame steps, and some if TE-BOOT had some.
    allowed = {e[2] for e in ref_frames}
    # A frame written by the CPU over the bus (op1_panel.h, jim_op1_panel_frame_gpio): TE-BOOT's frame
    # command, then pixel data with RS high and no reads (SAFETY.md S8).
    commands = {a.split()[0] for a in allowed if a.endswith(" R0") and len(a.split()) == 2}
    def gpio_frame(step: str) -> bool:
        words = step.split()
        return (len(words) > 2 and words[0] in commands and words[-1] == "R0"
                and all(w.startswith("W") for w in words[1:-1]))
    for e in got_frames:
        if e[2] not in allowed and not gpio_frame(e[2]):
            problems.append(f"after the switch to the PPI: {e[2][:60]!r}, which TE-BOOT never sent there")
            break
    if allowed and not got_frames:
        problems.append("no per-frame command after the switch to the PPI; TE-BOOT sent one each frame")
    whole = got + got_frames
    samsung = any(e[2].startswith("SPI ") for e in got)
    allowed_pins = pin_writes(ref_pins)
    if samsung:
        allowed_pins |= {(a, 0xFFFF, v) for a, v in STOCK_AUDIO_PINS.items()} | {STOCK_AUDIO_POWER}
    extra = uncovered(pin_writes(pins, whole[0][0], whole[-1][1]) if whole else set(), allowed_pins)
    if os.environ.get("JIM_GATE_DIAG_INPUTS") == "1":
        diag = [x for x in extra if x[0] in DIAG_INPUT_ENABLES]
        if diag:
            print(f"input enables stored {len(diag)} ways: the pin watch diagnostic (SAFETY.md S8, E73; never released)")
        extra = [x for x in extra if x[0] not in DIAG_INPUT_ENABLES]
    for a, m, v in extra:
        problems.append(f"pin register 0x{a:08X}: bits 0x{m:04X} set to 0x{v:04X}, a change TE-BOOT never made")
    # Where the multiplexers end up: as TE-BOOT leaves them (E28).
    ref_last, got_last = final_pin_muxes(ref_pins), final_pin_muxes(pins)
    for a in sorted(ref_last):
        if samsung and a in STOCK_AUDIO_PINS and got_last.get(a) == STOCK_AUDIO_PINS[a]:
            print(f"pin register 0x{a:08X} ends 0x{got_last[a]:04X}: the stock firmware's audio pins (SAFETY.md S8, E43)")
            continue
        if got_last.get(a, 0) != ref_last[a]:
            problems.append(f"pin register 0x{a:08X} ends 0x{got_last.get(a, 0):04X}, TE-BOOT left it 0x{ref_last[a]:04X}")
    # Port G's directions at the end of the run (any time, not only during the set-up): TE-BOOT's, plus PG1 as an
    # output on the Samsung path only (SAFETY.md S8, E52).
    ref_dir, got_dir = final_value(ref_pins, PORTGIO_DIR), final_value(pins, PORTGIO_DIR)
    want_dir = ref_dir | STOCK_AUDIO_POWER[1] if samsung and got_dir is not None and got_dir & STOCK_AUDIO_POWER[1] else ref_dir
    if got_dir != want_dir:
        problems.append(f"PORTGIO_DIR ends 0x{got_dir or 0:04X}, expected 0x{want_dir or 0:04X} (TE-BOOT's"
                        + (", plus PG1, the stock firmware's audio power" if samsung else "") + ")")
    elif samsung and got_dir != ref_dir:
        print(f"PORTGIO_DIR ends 0x{got_dir:04X}: TE-BOOT's plus PG1, the stock firmware's audio power (SAFETY.md S8, E52)")
    for p in problems[:20]:
        print("PROBLEM " + p)
    print(f"panel: {len(got)} steps, {'same as TE-BOOT' if not problems else f'{len(problems)} problems'}"
          + (f"; {len(got_frames)} frame commands" if got_frames else ""))
    return 1 if problems else 0


VARIANTS = ("DEFAULT", "A", "B", "C2", "SAMSUNG")


def runs(words: list[int]) -> list[tuple[int, int]]:
    """(word, count) for each run of equal words."""
    out: list[tuple[int, int]] = []
    for w in words:
        if out and out[-1][0] == w:
            out[-1] = (w, out[-1][1] + 1)
        else:
            out.append((w, 1))
    return out


def generate(path: str, twi_path: str, tag: str, variant: str = "DEFAULT") -> None:
    if variant not in VARIANTS:
        sys.exit(f"variant: one of {', '.join(VARIANTS)}")
    rows = load(path)
    txns, outside = transactions(rows)
    if not txns:
        sys.exit("no panel transactions in the trace")
    switch = ppi_switch(rows)
    frames = [x for x in txns if switch is not None and x.start >= switch]
    txns = [x for x in txns if switch is None or x.start < switch]
    twi = load_twi(twi_path)
    # Port H after start-up and before the PPI switch: only "drive a pin low" (CLEAR, then DIR |= it).
    porth = [(t, a, v) for t, op, a, v in rows if op == "W" and 0xFFC01700 <= a <= 0xFFC0174F
             and PORTH_FROM <= t and (switch is None or t < switch)]
    porth_lows = []
    i = 0
    while i < len(porth):
        t, a, v = porth[i]
        if a == PORTHIO_CLEAR and i + 1 < len(porth) and porth[i + 1][1] == PORTHIO_DIR and porth[i + 1][2] & v == v:
            porth_lows.append((t, v))
            i += 2
            continue
        sys.exit(f"port H write 0x{a:08X} = 0x{v:04X} at {t}: not a pattern this tool knows")
    lines: list[str] = [f'JIM_PANEL_SCRIPT({variant}, "{tag} script")']
    src = lambda n: f'"{tag} #{n}"'

    def setup_groups(lo: int, hi: int) -> list[int]:
        """Start cycles of TE-BOOT's bus set-up (PORTF_FER cleared) between two cycles."""
        return [t for t, op, a, v in outside if lo <= t < hi and op == "W" and a == PORTF_FER and v == 0]

    prev_end = None
    n = 0
    i = 0
    while i < len(txns):
        x = txns[i]
        n = i + 1
        lo = prev_end if prev_end is not None else 0
        events = [(t, "pins", None) for t in setup_groups(lo, x.start)]
        events += [(t, "porth", m) for t, m in porth_lows if lo <= t < x.start]
        events += [(e[0], "twi", e) for e in twi if lo <= e[0] < x.start]
        for t, kind, e in sorted(events):
            if prev_end is not None and t - prev_end >= PAUSE_MIN:
                lines.append(f"JIM_PANEL_WAIT_MS({-(-(t - prev_end) // CYCLES_PER_MS)}, {src(n)})")
            if kind == "pins":
                lines.append(f"JIM_PANEL_BUS_PINS({src(n)})")
            elif kind == "porth":
                lines.append(f"JIM_PANEL_PORTH_LOW(0x{e:04X}, \"{tag} porth {t}\")")
            else:
                lines.append(f"JIM_PANEL_TWI(0x{e[1]:02X}, 0x{e[2]:02X}, 0x{e[3]:02X}, \"{tag} twi {e[0]}\")")
            prev_end = t
        if prev_end is not None and x.start - prev_end >= PAUSE_MIN:
            lines.append(f"JIM_PANEL_WAIT_MS({-(-(x.start - prev_end) // CYCLES_PER_MS)}, {src(n)})")
        if len(x.writes) > 1:
            # A command, then its parameters, in one chip select.
            if x.reads or x.writes[0][0] or not all(rs for rs, _ in x.writes[1:]):
                sys.exit(f"transaction {n}: several writes, but not a command and its parameters")
            lines.append(f"JIM_PANEL_CMD_PARAMS(0x{x.writes[0][1]:04X}, {src(n)})")
            for word, count in runs([w for _, w in x.writes[1:]]):
                if count > 1:
                    lines.append(f"JIM_PANEL_PARAM_RUN(0x{word:04X}, {count}, {src(n)})")
                else:
                    lines.append(f"JIM_PANEL_PARAM(0x{word:04X}, {src(n)})")
            lines.append(f"JIM_PANEL_END({src(n)})")
            prev_end = x.end
            i += 1
            continue
        if not x.writes:
            sys.exit(f"transaction {n}: no write; not a pattern this tool knows")
        rs, word = x.writes[0]
        if x.reads > 1:
            if rs:
                sys.exit(f"transaction {n}: several reads after an RS-high write")
            lines.append(f"JIM_PANEL_ID(0x{word:04X}, {x.reads}, {src(n)})")
        elif x.reads == 1:
            lines.append(f"JIM_PANEL_{'WRITE' if rs else 'CMD'}_READ(0x{word:04X}, {src(n)})")
        else:
            run = 1
            while (i + run < len(txns) and txns[i + run].writes == x.writes and txns[i + run].reads == 0
                   and txns[i + run].start - txns[i + run - 1].end < PAUSE_MIN):
                run += 1
            if run > 1:
                lines.append(f"JIM_PANEL_{'WRITE' if rs else 'CMD'}_RUN(0x{word:04X}, {run}, {src(n)})")
            else:
                lines.append(f"JIM_PANEL_{'WRITE' if rs else 'CMD'}(0x{word:04X}, {src(n)})")
            i += run - 1
            x = txns[i]
        prev_end = x.end
        i += 1
    # The switch of the pins to the PPI (PORTG_MUX and PORTF_MUX changed).
    if switch is not None:
        lines.append(f"JIM_PANEL_WAIT_MS({-(-(switch - prev_end) // CYCLES_PER_MS)}, \"{tag} PPI switch\")")
        lines.append(f"JIM_PANEL_PPI_PINS(\"{tag} PPI switch\")")
    # After it, the command TE-BOOT sent before each frame, if any: one, the same every frame.
    if frames:
        kinds = {tuple(x.writes) + (x.reads,) for x in frames}
        if len(kinds) != 1 or len(frames[0].writes) != 1 or frames[0].writes[0][0] or frames[0].reads:
            sys.exit("after the switch to the PPI: not one command repeated each frame")
        lines.append(f"JIM_PANEL_FRAME_CMD(0x{frames[0].writes[0][1]:04X}, "
                     f"\"{tag} #{len(txns) + 1}-{len(txns) + len(frames)}\")")
    print("\n".join(lines))


# The frame-streaming registers whose values must equal TE-BOOT's: the timers, the PPI, and DMA channel 0's
# configuration (not its addresses or row stride, which follow each program's frame buffer).
DISPLAY_REGS = set(range(0xFFC00600, 0xFFC0068C)) | set(range(0xFFC01000, 0xFFC01014)) | {
    0xFFC00C08, 0xFFC00C10, 0xFFC00C14, 0xFFC00C18, 0xFFC00C2C}


def display_writes(path: str) -> set[tuple[int, int]]:
    out = set()
    for line in open(path):
        t, op, a, v = line.split()
        if int(a, 16) in DISPLAY_REGS:
            out.add((int(a, 16), int(v, 16)))
    return out


# The one frame-streaming value the image writes differently, by decision (SAFETY.md S8, E32/E33): the PPI's delay
# after the line sync, 0 instead of TE-BOOT's 29, so the Samsung panel's 160 rows show samples 0-159.
DISPLAY_CHANGES = {(0xFFC0100C, 29): (0xFFC0100C, 0)}


def display(ref_mmr: str, mmr: str) -> int:
    """Exit 0 if the image wrote the same frame-streaming register values as TE-BOOT (but DISPLAY_CHANGES), no more,
    no fewer."""
    teboot = display_writes(ref_mmr)
    ref = {DISPLAY_CHANGES.get(w, w) for w in teboot}
    got = display_writes(mmr)
    for a, v in sorted(got - ref):
        print(f"PROBLEM display register 0x{a:08X} = 0x{v:X}, which TE-BOOT never wrote")
    for a, v in sorted(ref - got):
        print(f"PROBLEM display register 0x{a:08X} = 0x{v:X} written by TE-BOOT, not by the image")
    ok = ref == got and bool(ref)
    changed = sorted(new[0] for old, new in DISPLAY_CHANGES.items() if old in teboot and new in got)
    note = "".join(f" (0x{a:08X} as SAFETY.md S8 allows)" for a in changed)
    print(f"display: {len(got)} timer, PPI and DMA values, {'same as TE-BOOT' if ok else 'NOT the same as TE-BOOT'}"
          f"{note}")
    return 0 if ok else 1


# Register stores that mark the Samsung path's composite steps (E25): (first store, last store) of each.
SAMSUNG_MARKS = {
    "RGB_TIMERS": ((0xFFC00684, 0x0080), (0xFFC01000, 0xB81E)),  # timer 7 stopped .. the PPI configured
    "SPI_PINS": ((0xFFC00500, 0x0400), (0xFFC00500, 0x1008)),    # SPI off .. its mode set
    "RGB_START": ((0xFFC00C08, 0x74B4), (0xFFC01000, 0x381F)),   # the DMA loop .. the PPI enabled
}


def generate_samsung(path: str, twi_path: str, tag: str) -> None:
    """The SAMSUNG script from a TE-BOOT trace with the codec answering (op1emu 0012): I2C writes after the
    start-up, PH9 low, the composite steps, the SPI packets, and the pauses between them."""
    mmr = mmr_path(path)
    if not mmr:
        sys.exit("no mmr.trace beside the pin trace (op1emu patch 0010)")
    events: list[tuple[int, int, str]] = []
    for t, dev, reg, val in load_twi(twi_path):
        events.append((t, t, f'JIM_PANEL_TWI(0x{dev:02X}, 0x{reg:02X}, 0x{val:02X}, "{tag} twi {t}")'))
    for t, op, a, v in load(path):
        if op == "W" and a == PORTHIO_CLEAR and v & 0x0200 and t >= PORTH_FROM:
            events.append((t, t, f'JIM_PANEL_PORTH_LOW(0x0200, "{tag} porth {t}")'))
    for t, fer, mux in porth_pins(load(path)):
        events.append((t, t, f'JIM_PANEL_PORTH_PINS(0x{mux:04X}, 0x{fer:04X}, "{tag} porth_pins {t}")'))
    for t, packet in load_spi(mmr):
        b = ", ".join(f"0x{x:02X}" for x in packet)
        events.append((t, t, f'JIM_PANEL_SPI({b}, "{tag} spi {t}")'))
    stores = [(int(l.split()[0]), int(l.split()[2], 16), int(l.split()[3], 16)) for l in open(mmr)]
    for name, (first, last) in SAMSUNG_MARKS.items():
        start = next((t for t, a, v in stores if (a, v) == first), None)
        end = next((t for t, a, v in stores if (a, v) == last and start is not None and t >= start), None)
        if start is None or end is None:
            sys.exit(f"{name}: its stores are not in the trace")
        events.append((start, end, f'JIM_PANEL_{name}("{tag} {name.lower()} {start}")'))
    events.sort()
    lines = [f'JIM_PANEL_SCRIPT(SAMSUNG, "{tag} script")']
    prev_end = None
    for start, end, step in events:
        if prev_end is not None and start - prev_end >= PAUSE_MIN:
            lines.append(f'JIM_PANEL_WAIT_MS({-(-(start - prev_end) // CYCLES_PER_MS)}, "{tag} pause {start}")')
        lines.append(step)
        prev_end = end
    print("\n".join(lines))


def none(pins: str, twi: str) -> int:
    """Exit 0 if the run put nothing on the panel: no bus step, I2C write after the start-up, SPI packet or
    hand-over to the PPI (an owner-confirmed image on a board whose codec says otherwise, SAFETY.md S8)."""
    got = panel_view(timeline(pins, twi))
    ok = not got and ppi_switch(load(pins)) is None
    print(f"panel: {len(got)} steps{'' if ok else ', expected none'}" + ("" if ok else f": {got[0][2][:60]!r}..."))
    return 0 if ok else 1


def prefix(ref_pins: str, ref_twi: str, pins: str, twi: str) -> int:
    ref = [e[2] for e in panel_view(timeline(ref_pins, ref_twi))]
    got = [e[2] for e in panel_view(timeline(pins, twi))]
    ok = 0 < len(got) < len(ref) and ref[:len(got)] == got
    print(f"panel: {len(got)} steps, {'the start of' if ok else 'NOT the start of'} TE-BOOT's {len(ref)}"
          + (f", stopped before {ref[len(got)][:60]!r}" if ok else ""))
    if ppi_switch(load(pins)) is not None:
        print("PROBLEM the bus was handed to the PPI after the script stopped")
        ok = False
    return 0 if ok else 1


def main(argv: list[str]) -> int:
    if len(argv) == 6 and argv[1] == "generate" and argv[5] == "SAMSUNG":
        generate_samsung(*argv[2:5])
        return 0
    if len(argv) in (5, 6) and argv[1] == "generate":
        generate(*argv[2:])
        return 0
    if len(argv) in (3, 4) and argv[1] == "decode":
        decode(argv[2], argv[3] if len(argv) == 4 else None)
        return 0
    if len(argv) == 6 and argv[1] == "compare":
        return compare(*argv[2:6])
    if len(argv) == 4 and argv[1] == "none":
        return none(argv[2], argv[3])
    if len(argv) == 4 and argv[1] == "display":
        return display(argv[2], argv[3])
    if len(argv) == 6 and argv[1] == "prefix":
        return prefix(*argv[2:6])
    print(__doc__)
    return 2


if __name__ == "__main__":
    sys.exit(main(sys.argv))
