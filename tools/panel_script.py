#!/usr/bin/env python3
"""The panel controller's bus script (SAFETY.md S8) from an op1emu pin trace.

usage:
  panel_script.py generate <pins.trace> <twi.trace> <tag>  print panel_sequence.def's body
  panel_script.py decode <pins.trace> [twi.trace]          print the panel's bus transactions and
                                                           the panel's I2C writes, one a line
  panel_script.py compare <reference pins> <reference twi> <pins> <twi>
                                                           exit 0 if the second pair put the same
                                                           steps on the buses, in the same order,
                                                           never sooner after the step before
  panel_script.py prefix <reference pins> <reference twi> <pins> <twi>
                                                           exit 0 if the second pair's steps are the
                                                           start of the reference's: a driver that
                                                           stopped where TE-BOOT took another path

A pin trace is op1emu's OP1EMU_PIN_TRACE output (patches/op1emu/0005): every core
load and store to GPIO ports F and G and the pin function registers, with the
guest cycle; a TWI trace is OP1EMU_TWI_TRACE's (patch 0001), in guest
nanoseconds. The panel's bus is bit-banged there: data on PORTF, and on PORTG
register select PG2, read PG4, chip select PG5 and write PG11, all active low.
A write is latched at the write strobe's rising edge.

`generate` turns TE-BOOT's traces into the steps the guarded driver may send, in
order: the bus pin set-up, the ID reads, each write (RS high or low) and whether a
read follows it, runs of identical writes, the panel's I2C writes in between
(PANEL_TWI: the power manager's register 2 and the expander output that switches
the panel's supply and reset, from the power manager's first write on), the pauses
TE-BOOT made (rounded up to the next millisecond), and the switch of the pins to
the PPI. Each step's source is the tag and the transaction's number in the trace.
`decode` and `compare` check that a driver put exactly that traffic on the buses.

Reads a local trace; writes only to stdout. Standard library only.
"""
from __future__ import annotations

import sys
from dataclasses import dataclass

PORTFIO, PORTFIO_DIR, PORTFIO_INEN = 0xFFC00700, 0xFFC00730, 0xFFC00740
PORTGIO_CLEAR, PORTGIO_SET, PORTGIO_DIR = 0xFFC01504, 0xFFC01508, 0xFFC01530
PORTF_FER, PORTG_FER, PORTF_MUX, PORTG_MUX = 0xFFC03200, 0xFFC03204, 0xFFC03210, 0xFFC03214
RS, RD, CS, WR = 0x0004, 0x0010, 0x0020, 0x0800
BUS_PINS = RS | RD | CS | WR
CYCLES_PER_MS = 400_000
PAUSE_MIN = 100_000  # a gap this long (0.25 ms) between transactions is one of TE-BOOT's pauses
# I2C writes that belong to the panel's power-up (docs/hardware/display.md): (device, register).
PANEL_TWI = {(0x09, 0x02), (0x20, 0x15)}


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


def load_twi(path: str) -> list[tuple[int, int, int, int]]:
    """Completed I2C writes as (guest cycle, device, register, value), for the PANEL_TWI pairs."""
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
            if cur and len(cur[2]) == 2 and (cur[1], cur[2][0]) in PANEL_TWI:
                out.append((cur[0] * 400 // 1000, cur[1], cur[2][0], cur[2][1]))
            cur = None
    if out:
        first = next(i for i, e in enumerate(out) if e[1] == 0x09)
        out = out[first:]
    return out


def timeline(pins: str, twi: str | None) -> list[tuple[int, int, str]]:
    """(start cycle, end cycle, step) for each bus transaction and panel I2C write, in time order."""
    txns, _ = transactions(load(pins))
    events = [(x.start, x.end, " ".join(("W" if rs else "C") + f"{w:04X}" for rs, w in x.writes) + f" R{x.reads}")
              for x in txns]
    if twi:
        events += [(t, t, f"TWI {d:02X} {r:02X} {v:02X}") for t, d, r, v in load_twi(twi)]
    return sorted(events)


def decode(pins: str, twi: str | None) -> None:
    for n, (start, _, step) in enumerate(timeline(pins, twi), 1):
        print(f"{n} {start} {step}")


def pin_writes(path: str, since: int = 0, upto: int | None = None) -> set[tuple[int, int]]:
    """Distinct (address, value) stores to the panel's pins, outside the data and strobe registers."""
    skip = {PORTFIO, PORTGIO_CLEAR, PORTGIO_SET}
    return {(a, v) for t, op, a, v in load(path)
            if op == "W" and a not in skip and not 0xFFC01400 <= a <= 0xFFC014FF and t >= since
            and (upto is None or t <= upto)}


def compare(ref_pins: str, ref_twi: str, pins: str, twi: str) -> int:
    ref, got = timeline(ref_pins, ref_twi), timeline(pins, twi)
    problems = []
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
    extra = (pin_writes(pins, got[0][0], got[-1][1]) if got else set()) - pin_writes(ref_pins)
    for a, v in sorted(extra):
        problems.append(f"pin register 0x{a:08X} written 0x{v:04X}, which TE-BOOT never wrote")
    for p in problems[:20]:
        print("PROBLEM " + p)
    print(f"panel: {len(got)} steps, {'same as TE-BOOT' if not problems else f'{len(problems)} problems'}")
    return 1 if problems else 0


def generate(path: str, twi_path: str, tag: str) -> None:
    rows = load(path)
    txns, outside = transactions(rows)
    if not txns:
        sys.exit("no panel transactions in the trace")
    twi = load_twi(twi_path)
    lines: list[str] = []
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
        events += [(e[0], "twi", e) for e in twi if lo <= e[0] < x.start]
        if lo == 0:
            events += [(e[0], "twi", e) for e in twi if e[0] < lo]
        for t, kind, e in sorted(events):
            if prev_end is not None and t - prev_end >= PAUSE_MIN:
                lines.append(f"JIM_PANEL_WAIT_MS({-(-(t - prev_end) // CYCLES_PER_MS)}, {src(n)})")
            if kind == "pins":
                lines.append(f"JIM_PANEL_BUS_PINS({src(n)})")
            else:
                lines.append(f"JIM_PANEL_TWI(0x{e[1]:02X}, 0x{e[2]:02X}, 0x{e[3]:02X}, \"{tag} twi {e[0]}\")")
            prev_end = t
        if prev_end is not None and x.start - prev_end >= PAUSE_MIN:
            lines.append(f"JIM_PANEL_WAIT_MS({-(-(x.start - prev_end) // CYCLES_PER_MS)}, {src(n)})")
        if len(x.writes) != 1:
            sys.exit(f"transaction {n}: {len(x.writes)} writes; not a pattern this tool knows")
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
    # After the last transaction: the switch of the pins to the PPI (PORTG_MUX and PORTF_MUX changed).
    after = [r for r in outside if r[0] > prev_end]
    mux = [t for t, op, a, v in after if op == "W" and a in (PORTF_MUX, PORTG_MUX)]
    if mux:
        lines.append(f"JIM_PANEL_WAIT_MS({-(-(mux[0] - prev_end) // CYCLES_PER_MS)}, \"{tag} PPI switch\")")
        lines.append(f"JIM_PANEL_PPI_PINS(\"{tag} PPI switch\")")
    print("\n".join(lines))


def prefix(ref_pins: str, ref_twi: str, pins: str, twi: str) -> int:
    ref, got = [e[2] for e in timeline(ref_pins, ref_twi)], [e[2] for e in timeline(pins, twi)]
    ok = 0 < len(got) < len(ref) and ref[:len(got)] == got
    print(f"panel: {len(got)} steps, {'the start of' if ok else 'NOT the start of'} TE-BOOT's {len(ref)}"
          + (f", stopped before {ref[len(got)]!r}" if ok else ""))
    return 0 if ok else 1


def main(argv: list[str]) -> int:
    if len(argv) == 5 and argv[1] == "generate":
        generate(argv[2], argv[3], argv[4])
        return 0
    if len(argv) in (3, 4) and argv[1] == "decode":
        decode(argv[2], argv[3] if len(argv) == 4 else None)
        return 0
    if len(argv) == 6 and argv[1] == "compare":
        return compare(*argv[2:6])
    if len(argv) == 6 and argv[1] == "prefix":
        return prefix(*argv[2:6])
    print(__doc__)
    return 2


if __name__ == "__main__":
    sys.exit(main(sys.argv))
