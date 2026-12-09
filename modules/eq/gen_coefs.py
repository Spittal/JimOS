#!/usr/bin/env python3
"""Generate modules/eq/coefs.c: the EQ's analog-matched band coefficients (E97).

Each band's analog prototype (the RBJ cookbook's analog shelves and bell) at each whole dB from -12 to +12 is turned
into a digital biquad the way Vicanek's "Matched Second Order Digital Filters" does: the poles are mapped exactly
(z = e^(sT), not the bilinear transform, which cramps the response towards Nyquist), and the numerator is fitted to
the analog magnitude at DC, the band's frequency and Nyquist. The biquad is then written in the state-variable form
eq.c runs (Simper's trapezoidal SVF: g, k and the mix m0 v0 + m1 v1 + m2 v2), which realises any biquad.

The table is generated once and committed, so the Mac and the Blackfin read the same numbers. ctest runs
`gen_coefs.py --check` to catch hand edits; `--report` prints the response error against the analog curves.

usage: gen_coefs.py [--check | --report]
"""
from __future__ import annotations

import cmath
import math
import sys
from pathlib import Path

OUT = Path(__file__).resolve().parent / "coefs.c"
FS = 44100.0
Q_SHELF = 1 / math.sqrt(2)
Q_BELL = 1.0
STEPS = 25  # -12 .. +12 dB

# The correction terms each band's loop computes (eq.c's run_band): the others are zeroed in the table. The low shelf's
# m0 - 1 is 0 anyway; the 250 Hz bell's m0 - 1 and m2 are at most 0.0004 (0.01 dB without them), so it pays for m1
# only. The 700 Hz bell's are 0.003, but dropping them costs 0.11 dB at -12 dB (a deep cut leaves little else), so it
# keeps all three, as do the bands above, where the response is matched near Nyquist.
TERMS = ["v1 v2", "v1", "v0 v1 v2", "v0 v1 v2", "v0 v1 v2", "v0 v1 v2"]

BANDS = [  # (kind, frequency, Q), the order of eq.c's bands
    ("low", 100.0, Q_SHELF),
    ("bell", 250.0, Q_BELL),
    ("bell", 700.0, Q_BELL),
    ("bell", 2000.0, Q_BELL),
    ("bell", 5000.0, Q_BELL),
    ("high", 10000.0, Q_SHELF),
]


def analog(kind: str, f0: float, q: float, db: float):
    """The analog prototype's numerator and denominator in s (highest power first), w0 = 2 pi f0 (RBJ)."""
    a = 10 ** (db / 40)
    w = 2 * math.pi * f0
    if kind == "bell":
        return [1, a / q * w, w * w], [1, 1 / (a * q) * w, w * w]
    sa = math.sqrt(a)
    if kind == "low":  # A (s^2 + sqrt(A)/Q s + A) / (A s^2 + sqrt(A)/Q s + 1), s normalised to w
        return [a, a * sa / q * w, a * a * w * w], [a, sa / q * w, w * w]
    # high: A (A s^2 + sqrt(A)/Q s + 1) / (s^2 + sqrt(A)/Q s + A)
    return [a * a, a * sa / q * w, a * w * w], [1, sa / q * w, a * w * w]


def analog_response(num, den, f: float) -> complex:
    s = 2j * math.pi * f
    return (num[0] * s * s + num[1] * s + num[2]) / (den[0] * s * s + den[1] * s + den[2])


def matched(kind: str, f0: float, q: float, db: float):
    """The digital biquad (b0, b1, b2, a1, a2), denominator 1 + a1 z^-1 + a2 z^-2."""
    num, den = analog(kind, f0, q, db)
    # Poles mapped exactly: z = e^(s T).
    disc = cmath.sqrt(den[1] ** 2 - 4 * den[0] * den[2])
    p1, p2 = (-den[1] + disc) / (2 * den[0]), (-den[1] - disc) / (2 * den[0])
    z1, z2 = cmath.exp(p1 / FS), cmath.exp(p2 / FS)
    a1, a2 = (-(z1 + z2)).real, (z1 * z2).real

    # Vicanek: |N(e^jw)|^2 = B0 phi0 + B1 phi1 + B2 phi2, phi1 = sin^2(w/2), phi0 = 1 - phi1, phi2 = 4 phi0 phi1;
    # likewise the denominator with A0 = (1 + a1 + a2)^2, A1 = (1 - a1 + a2)^2, A2 = -4 a2.
    def phis(f):
        p1_ = math.sin(math.pi * f / FS) ** 2
        return 1 - p1_, p1_, 4 * (1 - p1_) * p1_

    big_a = ((1 + a1 + a2) ** 2, (1 - a1 + a2) ** 2, -4 * a2)

    def den_power(f):
        ph = phis(f)
        return sum(x * y for x, y in zip(big_a, ph))

    def target(f):
        return abs(analog_response(num, den, f)) ** 2 * den_power(f)

    # The numerator's power is linear in (B0, B1, B2): fit it by weighted least squares over the audio band, each
    # point weighted by 1 / target^2 so the error is relative (in dB), not absolute. Points are log-spaced from 10 Hz
    # to Nyquist; Vicanek's three-point match (DC, f0, Nyquist) is the special case of three points.
    rows_ = []
    for i in range(600):
        f = 10 * ((FS / 2 * 0.9999 / 10) ** (i / 599))
        ph = phis(f)
        t = target(f)
        rows_.append((ph, t, 1 / t))
    m = [[0.0] * 3 for _ in range(3)]
    v = [0.0] * 3
    for ph, t, wt in rows_:
        for r in range(3):
            v[r] += wt * wt * ph[r] * t
            for c in range(3):
                m[r][c] += wt * wt * ph[r] * ph[c]
    b0_sq, b1_sq, big_b2 = solve3(m, v)
    b0_sq, b1_sq = max(b0_sq, 0.0), max(b1_sq, 0.0)
    r0, r1 = math.sqrt(b0_sq), math.sqrt(b1_sq)
    w = (r0 + r1) / 2
    b0 = (w + math.sqrt(max(w * w + big_b2, 0.0))) / 2
    b1 = (r0 - r1) / 2
    b2 = -big_b2 / (4 * b0)
    return b0, b1, b2, a1, a2


def solve3(m, v):
    """Gaussian elimination with partial pivoting, 3x3."""
    a = [row[:] + [v[i]] for i, row in enumerate(m)]
    for col in range(3):
        pivot = max(range(col, 3), key=lambda r: abs(a[r][col]))
        a[col], a[pivot] = a[pivot], a[col]
        for r in range(col + 1, 3):
            f = a[r][col] / a[col][col]
            for c in range(col, 4):
                a[r][c] -= f * a[col][c]
    x = [0.0] * 3
    for r in (2, 1, 0):
        x[r] = (a[r][3] - sum(a[r][c] * x[c] for c in range(r + 1, 3))) / a[r][r]
    return x


def to_svf(b0, b1, b2, a1, a2):
    """The biquad as Simper's SVF: g, k and m0, m1, m2, through the bilinear correspondence that the SVF's own
    discretisation is: z = (1 + g s) / (1 - g s) for its normalised s."""
    g = math.sqrt((1 + a1 + a2) / (1 - a1 + a2))
    c0 = 1 + a1 + a2
    # d(s) = (1 + g s)^2 + a1 (1 - g^2 s^2) + a2 (1 - g s)^2 = c2 s^2 + c1 s + c0
    c2 = g * g * (1 - a1 + a2)
    c1 = 2 * g * (1 - a2)
    n2 = g * g * (b0 - b1 + b2)
    n1 = 2 * g * (b0 - b2)
    n0 = b0 + b1 + b2
    # d(s) = c0 (s^2 + k s + 1) with c2 = c0 by the choice of g.
    k = c1 / c0
    m0 = n2 / c0
    m1 = n1 / c0 - m0 * k
    m2 = n0 / c0 - m0
    assert abs(c2 - c0) < 1e-9 * c0
    return g, k, m0, m1, m2


def svf_coefs(g, k):
    a1 = 1 / (1 + g * (g + k))
    return a1, g * a1


def svf_response(g, k, m0, m1, m2, f: float) -> complex:
    """The SVF's transfer: m0 + m1 s/(s^2+ks+1) + m2/(s^2+ks+1), s = (z-1)/(g (z+1))."""
    z = cmath.exp(2j * math.pi * f / FS)
    s = (z - 1) / (g * (z + 1))
    d = s * s + k * s + 1
    return m0 + m1 * s / d + m2 / d


def bilinear_svf(kind, f0, q, db):
    """eq.c's previous design (E96): Simper's gain-dependent SVF with the prewarped g = tan(pi f0 / fs)."""
    a = 10 ** (db / 40)
    g = math.tan(math.pi * f0 / FS)
    if kind == "bell":
        k = 1 / (q * a)
        return g, k, 1, k * (a * a - 1), 0
    k = 1 / q
    if kind == "low":
        return g / math.sqrt(a), k, 1, k * (a - 1), a * a - 1
    return g * math.sqrt(a), k, a * a, k * (1 - a) * a, 1 - a * a


Q31 = 2 ** 31
Q28 = 2 ** 28


def quantise(x: float, scale: int) -> int:
    v = round(x * scale)
    assert -2 ** 31 <= v < 2 ** 31, (x, scale)
    return v


def table():
    """Per band, per step: (a1, a2, g/2) in Q31 and (m0 - 1, m1, m2) in Q28."""
    out = []
    for kind, f0, q in BANDS:
        rows_ = []
        for step in range(STEPS):
            db = step - 12
            g, k, m0, m1, m2 = to_svf(*matched(kind, f0, q, db))
            if db == 0:  # exactly flat: eq.c relies on these being exact zeros (a flat band is bit-exact)
                m0, m1, m2 = 1.0, 0.0, 0.0
            terms = TERMS[len(out)]
            m0 = m0 if "v0" in terms else 1.0
            m2 = m2 if "v2" in terms else 0.0
            a1, a2 = svf_coefs(g, k)
            rows_.append((quantise(a1, Q31), quantise(a2, Q31), quantise(g / 2, Q31),
                          quantise(m0 - 1, Q28), quantise(m1, Q28), quantise(m2, Q28)))
        out.append(rows_)
    return out


COLUMNS = 64           # the display's frequency axis: log-spaced from 20 Hz to 20 kHz
F_LOW, F_HIGH = 20.0, 20000.0
SPECTRUM_BITS = 10     # the analyser's FFT: 1024 points (43 Hz bins)
RESPONSE_BITS = 11     # the response curve's FFT: 2048 points (21.5 Hz bins)


def column_edge(c: float) -> float:
    return F_LOW * (F_HIGH / F_LOW) ** (c / COLUMNS)


def column_tables():
    """Per column: the analyser's bin range (first, last) and the response FFT's bin at the column's centre (Q8)."""
    df_s = FS / (1 << SPECTRUM_BITS)
    df_r = FS / (1 << RESPONSE_BITS)
    first, last, centre = [], [], []
    for c in range(COLUMNS):
        lo = max(1, round(column_edge(c) / df_s))
        hi = max(lo, round(column_edge(c + 1) / df_s) - 1)
        first.append(lo)
        last.append(min(hi, (1 << (SPECTRUM_BITS - 1)) - 1))
        centre.append(round(column_edge(c + 0.5) / df_r * 256))
    return first, last, centre


def band_columns():
    """Each band's frequency as a column position, Q8."""
    return [round(COLUMNS * math.log(f0 / F_LOW) / math.log(F_HIGH / F_LOW) * 256) for _, f0, _ in BANDS]


def render() -> str:
    lines = ["/* Generated by modules/eq/gen_coefs.py. Do not edit; run the tool instead. */",
             '#include "coefs.h"', "",
             "/* Per band, per whole dB from -12 to +12: a1, a2, g/2 (Q31); m0 - 1, m1, m2 (Q28). */",
             "const eq_coefs eq_coef_table[EQ_BANDS][EQ_STEPS] = {"]
    for (kind, f0, q), rows_ in zip(BANDS, table()):
        lines.append(f"    {{ /* {kind} {f0:g} Hz, Q {q:.3g} */")
        for step, r in enumerate(rows_):
            lines.append("        { " + ", ".join(f"{v}" for v in r) + f" }}, /* {step - 12:+d} dB */")
        lines.append("    },")
    lines.append("};")
    first, last, centre = column_tables()
    lines += ["",
              f"/* The display's {COLUMNS} columns, log-spaced {F_LOW:g} Hz to {F_HIGH:g} Hz: the analyser's bins (of "
              f"{1 << SPECTRUM_BITS}) each covers, first and last, */",
              "const uint16_t eq_column_first[EQ_COLUMNS] = { " + ", ".join(map(str, first)) + " };",
              "const uint16_t eq_column_last[EQ_COLUMNS] = { " + ", ".join(map(str, last)) + " };",
              f"/* and its centre as a bin of the response's {1 << RESPONSE_BITS}-point FFT, Q8. */",
              "const uint32_t eq_column_centre[EQ_COLUMNS] = { " + ", ".join(map(str, centre)) + " };",
              "/* Each band's frequency as a column, Q8. */",
              "const uint16_t eq_band_column[EQ_BANDS] = { " + ", ".join(map(str, band_columns())) + " };"]
    return "\n".join(lines) + "\n"


def report() -> None:
    """The worst error against the analog curve, 20 Hz to 20 kHz, for the tabled (quantised) design and E96's."""
    freqs = [20 * (1000 ** (i / 400)) for i in range(401)]
    print("band              dB   matched: worst dB (at Hz)   E96 bilinear: worst dB (at Hz)")
    tab = table()
    for b, (kind, f0, q) in enumerate(BANDS):
        for db in (-12, -6, 6, 12):
            num, den = analog(kind, f0, q, db)
            r = tab[b][db + 12]
            a1, a2, gh = r[0] / Q31, r[1] / Q31, r[2] / Q31
            g = 2 * gh
            k = (1 / a1 - 1) / g - g
            m0, m1, m2 = 1 + r[3] / Q28, r[4] / Q28, r[5] / Q28
            worst = (0.0, 0.0)
            worst_old = (0.0, 0.0)
            old = bilinear_svf(kind, f0, q, db)
            for f in freqs:
                want = 20 * math.log10(abs(analog_response(num, den, f)))
                got = 20 * math.log10(abs(svf_response(g, k, m0, m1, m2, f)))
                was = 20 * math.log10(abs(svf_response(*old, f)))
                if abs(got - want) > abs(worst[0]):
                    worst = (got - want, f)
                if abs(was - want) > abs(worst_old[0]):
                    worst_old = (was - want, f)
            print(f"{kind:4s} {f0:7g} Hz  {db:+3d}   {worst[0]:+6.2f} ({worst[1]:7.0f})"
                  f"            {worst_old[0]:+6.2f} ({worst_old[1]:7.0f})")


def main(argv: list[str]) -> int:
    if argv[1:] == ["--report"]:
        report()
        return 0
    text = render()
    if argv[1:] == ["--check"]:
        if not OUT.exists() or OUT.read_text() != text:
            print(f"{OUT.name} is stale or hand-edited; run modules/eq/gen_coefs.py")
            return 1
        print("eq coefficients: ok")
        return 0
    OUT.write_text(text)
    print(f"wrote {OUT}")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
