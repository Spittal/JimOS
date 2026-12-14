#!/usr/bin/env python3
"""Generate core/ui/src/logo.c: the JimOS logo, a 1-bit bitmap drawn in one colour.

The logo is the owner's face (white pixel line art: middle-parted hair, glasses, a nose with a bump, a smile) and
"JimOS" in letters after GT Cinetype (Grilli Type): monoline strokes and curves built from straight facets, as the
cinema subtitling laser it comes from could only cut straight lines. This file is the logo's source: edit the art
here and rerun the tool. `--check` (jimos check) catches hand edits; `--png out.png [scale]` draws it to look at;
`--rows [face]` prints the bitmap ('#' lit, '.' not), the whole logo or the face alone (the website's SVGs, web/).

usage: gen_logo.py [--check | --png out.png [scale] | --rows [face]]
"""
from __future__ import annotations

import struct
import sys
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
OUT = ROOT / "core" / "ui" / "src" / "logo.c"

# The face's left half, the centre column last; the right half is its mirror. '#' is lit.
FACE_LEFT = """
............#####
.........########
.......##########
......###########
.....############
....#############
....############.
...############..
...##########....
...########......
...#####.........
..###............
..#..............
..#..............
..#..#########...
.##.#############
#.#.##.......##..
#.#.##..##...##..
#.#.##..##...##..
#.#.###.....###..
.##..#########...
..#..............
..#..............
..#..............
..#..............
..#..............
..#..............
...#.............
...#..#..........
...#...#.........
....#...##.......
....#.....#######
.....#...........
......#..........
.......##........
.........########
"""

# The nose isn't mirrored: the owner's (his sketch, 2026-12-02). From under the glasses' bridge, out and down with a
# bump high on the bridge, straight down to the tip, and a straight base back.
NOSE = [(16, 18), (16, 19), (16, 20), (17, 21), (18, 22), (18, 23), (19, 24), (19, 25), (19, 26), (18, 27),
        (17, 27), (16, 27), (15, 27), (14, 27), (13, 27)]


def face() -> list[list[int]]:
    rows = [[1 if c == "#" else 0 for c in line + line[-2::-1]] for line in FACE_LEFT.strip().split("\n")]
    for x, y in NOSE:
        rows[y][x] = 1
    return rows


# The letters: polylines (centre lines) drawn with a square pen.
CAP = 27          # rows a letter is drawn in
PEN = 3
T, X, B = 1, 9, CAP - 2  # cap top, x-height top, baseline (centre lines)


def stroke(grid: list[list[int]], points: list[tuple[int, int]]) -> None:
    for (x0, y0), (x1, y1) in zip(points, points[1:] or points):
        n = max(abs(x1 - x0), abs(y1 - y0)) or 1
        for i in range(n + 1):
            x = x0 + ((x1 - x0) * i * 2 + n) // (2 * n) if x1 >= x0 else x0 - ((x0 - x1) * i * 2 + n) // (2 * n)
            y = y0 + ((y1 - y0) * i * 2 + n) // (2 * n) if y1 >= y0 else y0 - ((y0 - y1) * i * 2 + n) // (2 * n)
            for dy in range(PEN):
                for dx in range(PEN):
                    grid[y + dy - PEN // 2][x + dx - PEN // 2] = 1


def glyph(width: int, *paths: list[tuple[int, int]]) -> list[list[int]]:
    grid = [[0] * width for _ in range(CAP)]
    for path in paths:
        stroke(grid, path)
    return grid


LETTERS = [
    glyph(15, [(13, T), (13, B - 6), (12, B - 3), (9, B), (5, B), (2, B - 2), (1, B - 4)]),  # J
    glyph(3, [(1, X), (1, B)], [(1, T + 1)]),  # i
    glyph(21, [(1, B), (1, X)], [(1, X + 3), (3, X + 1), (6, X), (8, X + 1), (10, X + 4), (10, B)],
          [(10, X + 4), (12, X + 1), (15, X), (17, X + 1), (19, X + 4), (19, B)]),  # m
    glyph(21, [(7, T), (13, T), (17, T + 2), (19, T + 6), (19, B - 6), (17, B - 2), (13, B), (7, B), (3, B - 2),
               (1, B - 6), (1, T + 6), (3, T + 2), (7, T)]),  # O
    glyph(19, [(17, T + 3), (13, T), (6, T), (3, T + 1), (1, T + 4), (1, T + 7), (3, T + 10), (6, T + 11),
               (13, T + 13), (16, T + 15), (17, T + 18), (17, B - 4), (15, B - 1), (11, B), (6, B), (3, B - 1),
               (1, B - 3)]),  # S
]
LETTER_GAP = 4
FACE_GAP = 9


def logo() -> list[list[int]]:
    head = face()
    text = [[] for _ in range(CAP)]
    for i, letter in enumerate(LETTERS):
        for y in range(CAP):
            text[y] += letter[y] + ([0] * LETTER_GAP if i < len(LETTERS) - 1 else [])
    height = len(head)
    width = len(head[0]) + FACE_GAP + len(text[0])
    out = [[0] * width for _ in range(height)]
    for y, row in enumerate(head):
        out[y][: len(row)] = row
    top = (height - CAP) // 2 + 1
    for y, row in enumerate(text):
        out[top + y][len(head[0]) + FACE_GAP:] = row
    return out


def pieces(bits: list[list[int]]) -> list[tuple[int, int, int, int]]:
    """The face and each letter: the box around its lit pixels (x0, y0, x1, y1; ends exclusive), left to right."""
    width = len(bits[0])
    lit = [any(row[x] for row in bits) for x in range(width)]
    out, start = [], None
    for x, v in enumerate(lit + [False]):
        if v and start is None:
            start = x
        elif not v and start is not None:
            ys = [y for y, row in enumerate(bits) if any(row[start:x])]
            out.append((start, ys[0], x, ys[-1] + 1))
            start = None
    return out


def render() -> str:
    bits = logo()
    boxes = pieces(bits)
    assert len(boxes) == 1 + len(LETTERS), "the face, then one box a letter"
    piece_lines = "\n".join(f"    {{ {a}, {b}, {c}, {d} }}," for a, b, c, d in boxes)
    height, width = len(bits), len(bits[0])
    stride = (width + 7) // 8
    lines = []
    for row in bits:
        packed = [0] * stride
        for x, v in enumerate(row):
            if v:
                packed[x >> 3] |= 0x80 >> (x & 7)
        lines.append("    { " + ", ".join(f"0x{b:02X}" for b in packed) + " },")
    body = "\n".join(lines)
    return f"""\
/* Generated by tools/gen_logo.py. Do not edit; run the tool instead. */
#include "jim/ui.h"

_Static_assert(JIM_UI_LOGO_W == {width} && JIM_UI_LOGO_H == {height}, "jim/ui.h's logo size is the generated one");
_Static_assert(JIM_UI_LOGO_PIECES == {len(boxes)}, "jim/ui.h's piece count is the generated one");

/* The JimOS logo: {width} x {height}, a row every {stride} bytes, the leftmost pixel in a byte's top bit. */
static const uint8_t logo_bits[JIM_UI_LOGO_H][{stride}] = {{
{body}
}};

/* The face, then each letter of "JimOS": the box around its pixels, in the logo's own coordinates. */
const jim_rect jim_ui_logo_pieces[JIM_UI_LOGO_PIECES] = {{
{piece_lines}
}};

void jim_ui_logo_part(const jim_canvas *c, int x, int y, jim_rect part, jim_rgb565 colour)
{{
    part.x0 = part.x0 < 0 ? 0 : part.x0;
    part.y0 = part.y0 < 0 ? 0 : part.y0;
    part.x1 = part.x1 > JIM_UI_LOGO_W ? JIM_UI_LOGO_W : part.x1;
    part.y1 = part.y1 > JIM_UI_LOGO_H ? JIM_UI_LOGO_H : part.y1;
    if (x + part.x0 >= c->x0 + c->width || x + part.x1 <= c->x0 || y + part.y0 >= c->y0 + c->height ||
        y + part.y1 <= c->y0) {{
        return; /* E87: most tiles miss it */
    }}
    for (int row = part.y0; row < part.y1; row++) {{
        int run = -1; /* where the lit run on this row began */
        for (int col = part.x0; col <= part.x1; col++) {{
            const int lit = col < part.x1 && (logo_bits[row][col >> 3] & (0x80u >> (col & 7)));
            if (lit && run < 0) {{
                run = col;
            }} else if (!lit && run >= 0) {{
                jim_fill(c, x + run, y + row, x + col, y + row + 1, colour);
                run = -1;
            }}
        }}
    }}
}}

void jim_ui_logo(const jim_canvas *c, int x, int y, jim_rgb565 colour)
{{
    jim_ui_logo_part(c, x, y, (jim_rect){{ 0, 0, JIM_UI_LOGO_W, JIM_UI_LOGO_H }}, colour);
}}
""", width, height


def write_png(path: Path, scale: int) -> None:
    bits = logo()
    raw = b"".join((b"\x00" + b"".join((b"\xff" if v else b"\x00") * scale for v in row)) * scale for row in bits)

    def chunk(kind: bytes, data: bytes) -> bytes:
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data) & 0xFFFFFFFF)

    header = struct.pack(">IIBBBBB", len(bits[0]) * scale, len(bits) * scale, 8, 0, 0, 0, 0)
    path.write_bytes(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", header) + chunk(b"IDAT", zlib.compress(raw))
                     + chunk(b"IEND", b""))


def main(argv: list[str]) -> int:
    text, width, height = render()
    if argv[1:2] == ["--png"]:
        write_png(Path(argv[2]), int(argv[3]) if len(argv) > 3 else 4)
        return 0
    if argv[1:2] == ["--rows"]:
        bits = face() if argv[2:3] == ["face"] else logo()
        print("\n".join("".join("#" if b else "." for b in row) for row in bits))
        return 0
    if argv[1:] == ["--check"]:
        if not OUT.exists() or OUT.read_text() != text:
            print(f"{OUT.relative_to(ROOT)} is stale or hand-edited; run tools/gen_logo.py")
            return 1
        print("logo: ok")
        return 0
    OUT.write_text(text)
    print(f"wrote {OUT.relative_to(ROOT)} ({width} x {height})")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
