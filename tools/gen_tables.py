#!/usr/bin/env python3
"""Generate core/dsp/src/tables.c and fft_tables.c: the lookup tables shared by host and device.

Tables are generated once and committed, so the Mac build and the Blackfin
build read exactly the same numbers (bit-exact output depends on it). CI runs
`gen_tables.py --check` to catch hand edits.

usage: gen_tables.py [--check]
"""
from __future__ import annotations

import math
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
OUT = ROOT / "core" / "dsp" / "src" / "tables.c"
# The FFT's tables in their own object: on the unit all read-only data is in L1 (op1.ld), and an image links them
# only if it uses the FFT.
FFT_OUT = ROOT / "core" / "dsp" / "src" / "fft_tables.c"
# The shared voice's tables (jim/dsp/voice.h, jim/dsp/pitch.h) likewise: linked only by an image whose synths use them.
VOICE_OUT = ROOT / "core" / "dsp" / "src" / "voice_tables.c"

SAMPLE_RATE = 44100
SINE_BITS = 9                      # 512 segments + 1 guard point
SINE_SIZE = (1 << SINE_BITS) + 1


def sine_table() -> list[int]:
    return [round(math.sin(2 * math.pi * i / (SINE_SIZE - 1)) * 32767) for i in range(SINE_SIZE)]


def sine_packed() -> list[int]:
    """Segment i of the sine table as one word: a[i] in the high half and
    a[i+1] - a[i] in the low half, so a kernel loads both with one read."""
    a = sine_table()
    return [((a[i] & 0xFFFF) << 16) | ((a[i + 1] - a[i]) & 0xFFFF) for i in range(SINE_SIZE - 1)]


SVF_POINTS = 129                   # MIDI notes 0..128; 128 is the interpolation guard


def svf_g() -> list[int]:
    """Prewarped SVF coefficient g = tan(pi * f / fs) in Q28 at each MIDI note."""
    out = []
    for note in range(SVF_POINTS):
        freq = 440.0 * 2.0 ** ((note - 69) / 12.0)
        out.append(round(math.tan(math.pi * freq / SAMPLE_RATE) * 2**28))
    return out


def note_increments() -> list[int]:
    """Phase increment per sample for MIDI notes 0..127, 32-bit phase."""
    out = []
    for note in range(128):
        freq = 440.0 * 2.0 ** ((note - 69) / 12.0)
        out.append(round(freq * 2**32 / SAMPLE_RATE))
    return out


FFT_TABLE_BITS = 11                # the largest real FFT: 2048 points (a 1024-point complex FFT inside)
FFT_QUARTER = (1 << FFT_TABLE_BITS) // 4


def fft_cos() -> list[int]:
    """cos(2*pi*i/2048) in Q31 for a quarter turn, i = 0..512; 1.0 saturates to 0x7fffffff."""
    return [min(round(math.cos(2 * math.pi * i / (1 << FFT_TABLE_BITS)) * 2**31), 2**31 - 1)
            for i in range(FFT_QUARTER + 1)]


LOG2_POINTS = 33                   # log2(1 + i/32), i = 0..32


def log2_fraction() -> list[int]:
    """log2(1 + i/32) in Q16: the fraction of a normalised number's log2, interpolated between points."""
    return [round(math.log2(1 + i / 32) * 2**16) for i in range(LOG2_POINTS)]


PITCH_STEPS = 16                   # a semitone's 256 steps as 16 coarse times 16 fine


def pitch_coarse() -> list[int]:
    """2^(j / 192) in unsigned Q15, j = 0..15: 1/16 semitone steps."""
    return [round(2.0 ** (j / 192) * 32768) for j in range(PITCH_STEPS)]


def pitch_fine() -> list[int]:
    """2^(j / 3072) in unsigned Q15, j = 0..15: 1/256 semitone steps."""
    return [round(2.0 ** (j / 3072) * 32768) for j in range(PITCH_STEPS)]


# The voice's knobs (jim/dsp/voice.h): 129 points over the knob's travel (index = value >> 8, the last a guard),
# exponential in time. A control tick is 32 frames: 44100 / 32 = 1378.125 ticks a second.
VOICE_POINTS = 129
TICKS_PER_SECOND = SAMPLE_RATE / 32
ATTACK_MIN_S, ATTACK_RATIO = 0.001, 10000.0   # 1 ms .. 10 s
FALL_MIN_S, FALL_RATIO = 0.005, 2000.0        # decay, release: 5 ms .. 10 s to -60 dB
GLIDE_MIN_S, GLIDE_RATIO = 0.005, 400.0       # glide's time constant: 5 ms .. 2 s
BEND_MIN_S, BEND_RATIO = 0.001, 2000.0        # E352: the bend glide's time constant: 1 ms .. 2 s


def knob_time(i: int, minimum: float, ratio: float) -> float:
    return minimum * ratio ** (i / (VOICE_POINTS - 1))


def voice_attack() -> list[int]:
    """Attack: the level added a tick, Q31, to rise from 0 to full scale in the knob's time."""
    return [round((2**31 - 1) / (knob_time(i, ATTACK_MIN_S, ATTACK_RATIO) * TICKS_PER_SECOND))
            for i in range(VOICE_POINTS)]


def voice_fall() -> list[int]:
    """Decay and release: the factor a tick, Q31, that falls 60 dB in the knob's time."""
    return [min(round(math.exp(-math.log(1000.0) / (knob_time(i, FALL_MIN_S, FALL_RATIO) * TICKS_PER_SECOND))
                      * 2**31), 2**31 - 1) for i in range(VOICE_POINTS)]


def voice_glide() -> list[int]:
    """Glide: the share of the distance to the target covered a tick, Q31, for the knob's time constant."""
    return [round((1.0 - math.exp(-1.0 / (knob_time(i, GLIDE_MIN_S, GLIDE_RATIO) * TICKS_PER_SECOND))) * 2**31)
            for i in range(VOICE_POINTS)]


def voice_bend_glide() -> list[int]:
    """E352: the bend glide, as glide: the share of the distance covered a tick, Q31, for the knob's time constant."""
    return [round((1.0 - math.exp(-1.0 / (knob_time(i, BEND_MIN_S, BEND_RATIO) * TICKS_PER_SECOND))) * 2**31)
            for i in range(VOICE_POINTS)]


def voice_glide_rate() -> list[int]:
    """Glide at a constant rate: the step a tick (a semitone is 65536) that covers an octave in the knob's time."""
    return [round(12 * 65536 / (knob_time(i, GLIDE_MIN_S, GLIDE_RATIO) * TICKS_PER_SECOND))
            for i in range(VOICE_POINTS)]


def rows(values: list[int], per_row: int, fmt: str) -> str:
    lines = []
    for i in range(0, len(values), per_row):
        lines.append("    " + ", ".join(fmt.format(v) for v in values[i:i + per_row]) + ",")
    return "\n".join(lines)


def render() -> str:
    return f"""\
/* Generated by tools/gen_tables.py. Do not edit; run the tool instead. */
#include "tables.h"

/* sin(2*pi*i/{SINE_SIZE - 1}) in Q15, one guard point for interpolation. */
const q15 jim_sine_table[JIM_SINE_TABLE_SIZE] = {{
{rows(sine_table(), 8, "{:6d}")}
}};

/* The same segments packed for the Blackfin mix kernel: (a[i] << 16) | (a[i+1] - a[i]). */
const uint32_t jim_sine_packed[JIM_SINE_TABLE_SIZE - 1] = {{
{rows(sine_packed(), 6, "0x{:08x}u")}
}};

/* State-variable filter g = tan(pi * f / {SAMPLE_RATE}) in Q28 at MIDI notes 0..{SVF_POINTS - 1}. */
const q31 jim_svf_g_table[JIM_SVF_G_POINTS] = {{
{rows(svf_g(), 6, "{:10d}")}
}};

/* Phase increment per sample at {SAMPLE_RATE} Hz for MIDI notes 0..127 (A4 = 440 Hz). */
const uint32_t jim_note_increment[128] = {{
{rows(note_increments(), 4, "{:10d}u")}
}};
"""


def render_fft() -> str:
    return f"""\
/* Generated by tools/gen_tables.py. Do not edit; run the tool instead. */
#include "tables.h"

/* cos(2*pi*i/{1 << FFT_TABLE_BITS}) in Q31 for i = 0..{FFT_QUARTER}: the FFT's twiddles (sines are the same table backwards). */
const q31 jim_fft_cos_table[JIM_FFT_COS_POINTS] = {{
{rows(fft_cos(), 6, "{:11d}")}
}};

/* log2(1 + i/32) in Q16 for i = 0..32. */
const int32_t jim_log2_fraction[JIM_LOG2_POINTS] = {{
{rows(log2_fraction(), 8, "{:6d}")}
}};
"""


def render_voice() -> str:
    return f"""\
/* Generated by tools/gen_tables.py. Do not edit; run the tool instead. */
#include "tables.h"

/* 2^(j/192) and 2^(j/3072) in unsigned Q15 for j = 0..15: jim_pitch_increment's 1/16 and 1/256 semitone steps. */
const uint16_t jim_pitch_coarse[16] = {{
{rows(pitch_coarse(), 8, "{:5d}u")}
}};
const uint16_t jim_pitch_fine[16] = {{
{rows(pitch_fine(), 8, "{:5d}u")}
}};

/* The knob tables are read only when a setting changes: on the unit they live in SDRAM (E99), not L1. */

/* A curve's line (jim/dsp/curve.h; an attack), {ATTACK_MIN_S * 1000:g} ms to {ATTACK_MIN_S * ATTACK_RATIO:g} s: Q31 added a 32-frame tick. */
JIM_SLOW_RODATA const int32_t jim_curve_line_table[JIM_VOICE_POINTS] = {{
{rows(voice_attack(), 6, "{:10d}")}
}};

/* A curve's fall (a decay, a release), {FALL_MIN_S * 1000:g} ms to {FALL_MIN_S * FALL_RATIO:g} s to -60 dB: the Q31 factor a tick. */
JIM_SLOW_RODATA const int32_t jim_curve_fall_table[JIM_VOICE_POINTS] = {{
{rows(voice_fall(), 6, "{:10d}")}
}};

/* Glide, time constant {GLIDE_MIN_S * 1000:g} ms to {GLIDE_MIN_S * GLIDE_RATIO:g} s: the Q31 share of the distance a tick. */
JIM_SLOW_RODATA const int32_t jim_voice_glide_table[JIM_VOICE_POINTS] = {{
{rows(voice_glide(), 6, "{:10d}")}
}};

/* Glide at a constant rate, an octave in {GLIDE_MIN_S * 1000:g} ms to {GLIDE_MIN_S * GLIDE_RATIO:g} s: the step a tick, a semitone 65536. */
JIM_SLOW_RODATA const int32_t jim_voice_glide_rate_table[JIM_VOICE_POINTS] = {{
{rows(voice_glide_rate(), 6, "{:10d}")}
}};

/* E352: the bend glide, time constant {BEND_MIN_S * 1000:g} ms to {BEND_MIN_S * BEND_RATIO:g} s: the Q31 share of a bend's distance a tick. */
JIM_SLOW_RODATA const int32_t jim_voice_bend_glide_table[JIM_VOICE_POINTS] = {{
{rows(voice_bend_glide(), 6, "{:10d}")}
}};
"""


def main(argv: list[str]) -> int:
    outputs = [(OUT, render()), (FFT_OUT, render_fft()), (VOICE_OUT, render_voice())]
    if argv[1:] == ["--check"]:
        for path, text in outputs:
            if not path.exists() or path.read_text() != text:
                print(f"{path.relative_to(ROOT)} is stale or hand-edited; run tools/gen_tables.py")
                return 1
        print("tables: ok")
        return 0
    for path, text in outputs:
        path.write_text(text)
        print(f"wrote {path.relative_to(ROOT)}")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
