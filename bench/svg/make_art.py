#!/usr/bin/env python3 -I
"""JimOS-made test art for the SVG prototype (docs/plans/svg.md, E158): a gear, circles, and a portrait about as
busy as the stock screens' busiest (hundreds of cubics). Deterministic. Writes bench/svg/art/*.svg and
bench/svg/art_svg.h (the files as C strings, for the parser's benchmark).

usage: python3 -I bench/svg/make_art.py"""
import math
import os

HERE = os.path.dirname(os.path.abspath(__file__))
BLUE, GREEN, WHITE, ORANGE, GREY, PINK = '#5B8DFF', '#1FE39A', '#EEEEEE', '#FFA600', '#2C2C2C', '#FF6E8A'


class Rand:  # a fixed LCG: the same art on every machine
    def __init__(self, seed):
        self.s = seed

    def __call__(self, lo=0.0, hi=1.0):
        self.s = (self.s * 1103515245 + 12345) & 0x7FFFFFFF
        return lo + (hi - lo) * self.s / 0x7FFFFFFF


def f(v):
    return f'{v:.2f}'.rstrip('0').rstrip('.')


def svg(body):
    return ('<?xml version="1.0" encoding="utf-8"?>\n<!-- JimOS test art (bench/svg/make_art.py), MIT -->\n'
            '<svg version="1.1" xmlns="http://www.w3.org/2000/svg" width="320px" height="160px" '
            'viewBox="0 0 320 160">\n' + body + '</svg>\n')


def smooth_closed(points):
    """A closed Catmull-Rom curve through points, as cubics: an outline that Illustrator would export as C."""
    n = len(points)
    d = f'M{f(points[0][0])},{f(points[0][1])}'
    for i in range(n):
        p0, p1, p2, p3 = points[i - 1], points[i], points[(i + 1) % n], points[(i + 2) % n]
        c1 = (p1[0] + (p2[0] - p0[0]) / 6, p1[1] + (p2[1] - p0[1]) / 6)
        c2 = (p2[0] - (p3[0] - p1[0]) / 6, p2[1] - (p3[1] - p1[1]) / 6)
        d += f'C{f(c1[0])},{f(c1[1])} {f(c2[0])},{f(c2[1])} {f(p2[0])},{f(p2[1])}'
    return d + 'z'


def smooth_open(points):
    d = f'M{f(points[0][0])},{f(points[0][1])}'
    n = len(points)
    for i in range(n - 1):
        p0, p1, p2 = points[max(i - 1, 0)], points[i], points[i + 1]
        p3 = points[min(i + 2, n - 1)]
        c1 = (p1[0] + (p2[0] - p0[0]) / 6, p1[1] + (p2[1] - p0[1]) / 6)
        c2 = (p2[0] - (p3[0] - p1[0]) / 6, p2[1] - (p3[1] - p1[1]) / 6)
        d += f'C{f(c1[0])},{f(c1[1])} {f(c2[0])},{f(c2[1])} {f(p2[0])},{f(p2[1])}'
    return d


def gear():
    """A 14-tooth gear like Gears' driver: its outline filled black and rimmed, a hub, six spokes, the axle."""
    cx, cy, r, depth, teeth = 160, 80, 46, 9, 14
    pts = []
    for k in range(teeth * 4):
        a = 2 * math.pi * k / (teeth * 4)
        rr = r + (depth if k % 4 in (1, 2) else 0)
        pts.append((cx + rr * math.cos(a), cy + rr * math.sin(a)))
    d = 'M' + ' L'.join(f'{f(x)},{f(y)}' for x, y in pts) + 'z'
    body = (f'<g id="gear">\n<path fill="#000000" stroke="{BLUE}" stroke-width="1.4" stroke-linejoin="round" d="{d}"/>\n'
            f'<circle fill="none" stroke="{BLUE}" stroke-width="1" cx="{cx}" cy="{cy}" r="27"/>\n')
    for s in range(6):
        a = 2 * math.pi * s / 6
        body += (f'<line fill="none" stroke="{BLUE}" stroke-width="0.9" stroke-linecap="round" '
                 f'x1="{f(cx + 7 * math.cos(a))}" y1="{f(cy + 7 * math.sin(a))}" '
                 f'x2="{f(cx + 27 * math.cos(a))}" y2="{f(cy + 27 * math.sin(a))}"/>\n')
    body += f'<circle fill="none" stroke="{BLUE}" stroke-width="1.1" cx="{cx}" cy="{cy}" r="7"/>\n</g>\n'
    return svg(body)


def circles():
    rnd = Rand(7)
    body = ''
    for i in range(20):
        r = 4 + 36 * i / 19
        body += (f'<circle id="c{i}" fill="none" stroke="{GREEN}" stroke-width="1.5" '
                 f'cx="{f(40 + rnd() * 240)}" cy="{f(40 + rnd() * 80)}" r="{f(r)}"/>\n')
    return svg(body)


def portrait():
    """A face in line art: head, ears, hair strands, brows, eyes with lids, pupils, nose, mouth, cheeks, a collar,
    and a few sparkles. About 450 cubics."""
    rnd = Rand(11)
    cx, cy = 160, 78
    out = []
    # The head: a smooth closed outline of 16 points, filled dark, rimmed white.
    head = []
    for k in range(16):
        a = 2 * math.pi * k / 16
        rx, ry = 34 + 2 * math.sin(3 * a), 44 - 6 * max(0.0, math.sin(a))
        head.append((cx + rx * math.cos(a), cy + 4 + ry * math.sin(a) * (0.86 if math.sin(a) > 0 else 1)))
    out.append(f'<path id="head" fill="{GREY}" stroke="{WHITE}" stroke-width="1.5" d="{smooth_closed(head)}"/>')
    # Ears.
    for side in (-1, 1):
        ear = [(cx + side * 33, cy - 2), (cx + side * 42, cy - 6), (cx + side * 44, cy + 6), (cx + side * 34, cy + 14)]
        out.append(f'<path id="ear" fill="none" stroke="{WHITE}" stroke-width="1.5" stroke-linecap="round" '
                   f'd="{smooth_open(ear)}"/>')
    # Hair: strands from the crown, each a chain of points (cubics through them).
    out.append('<g id="hair">')
    for s in range(70):
        a = math.pi * (1.05 + 0.9 * s / 69)
        x0, y0 = cx + 30 * math.cos(a), cy - 8 + 36 * math.sin(a)
        dx, dy = math.cos(a) * 0.6 + (rnd() - 0.5) * 0.5, math.sin(a) * 0.4 - 0.3
        pts = [(x0, y0)]
        for k in range(5):
            dx += (rnd() - 0.5) * 0.8
            dy += (rnd() - 0.4) * 0.6
            x0 += dx * 7
            y0 += dy * 5
            pts.append((x0, y0))
        col = (BLUE, WHITE, BLUE, GREEN)[s % 4]
        out.append(f'<path fill="none" stroke="{col}" stroke-width="{f(0.8 + rnd() * 0.9)}" stroke-linecap="round" '
                   f'd="{smooth_open(pts)}"/>')
    out.append('</g>')
    # Brows, eyes, lids, pupils.
    for side, name in ((-1, 'l'), (1, 'r')):
        ex, ey = cx + side * 14, cy - 2
        brow = [(ex - 9 * side, ey - 9), (ex - 2 * side, ey - 12), (ex + 8 * side, ey - 10)]
        out.append(f'<path fill="none" stroke="{WHITE}" stroke-width="2" stroke-linecap="round" d="{smooth_open(brow)}"/>')
        eye = [(ex - 8, ey), (ex - 3, ey - 5), (ex + 4, ey - 5), (ex + 8, ey), (ex + 3, ey + 4), (ex - 4, ey + 4)]
        out.append(f'<path id="eye_{name}" fill="#000000" stroke="{WHITE}" stroke-width="1.5" d="{smooth_closed(eye)}"/>')
        out.append(f'<circle id="pupil_{name}" fill="{GREEN}" cx="{f(ex)}" cy="{f(ey)}" r="2.6"/>')
        out.append(f'<circle fill="#000000" cx="{f(ex)}" cy="{f(ey)}" r="1.1"/>')
        for k in range(4):  # lashes
            a = math.pi * (1.15 + 0.23 * k)
            out.append(f'<path fill="none" stroke="{WHITE}" stroke-width="0.8" stroke-linecap="round" '
                       f'd="M{f(ex + 8 * math.cos(a))},{f(ey + 5 * math.sin(a))}'
                       f'c{f(-1 * side)},-1.5 {f(-1.5 * side)},-2.5 {f(-2 * side)},-3.5"/>')
    # Nose, mouth, cheeks.
    out.append(f'<path id="nose" fill="none" stroke="{WHITE}" stroke-width="1.5" stroke-linecap="round" '
               f'd="M{cx},{cy + 2}c-2,5 -5,9 -3,11c1.5,1.5 4,1 5,0"/>')
    mouth = [(cx - 12, cy + 20), (cx - 5, cy + 24), (cx + 4, cy + 24), (cx + 12, cy + 19)]
    out.append(f'<path id="mouth" fill="none" stroke="{PINK}" stroke-width="1.8" stroke-linecap="round" '
               f'd="{smooth_open(mouth)}"/>')
    for side in (-1, 1):
        out.append(f'<ellipse fill="none" stroke="{PINK}" stroke-width="1" cx="{cx + side * 22}" cy="{cy + 12}" '
                   f'rx="5" ry="2.5"/>')
    # A collar, and a few sparkles.
    out.append(f'<path id="collar" fill="none" stroke="{ORANGE}" stroke-width="1.5" stroke-linejoin="round" '
               f'd="M{cx - 40},{cy + 70}C{cx - 30},{cy + 52} {cx - 14},{cy + 44} {cx},{cy + 50}'
               f'C{cx + 14},{cy + 44} {cx + 30},{cy + 52} {cx + 40},{cy + 70}"/>')
    out.append('<g id="sparkles">')
    for k in range(12):
        x, y = 40 + rnd() * 240, 10 + rnd() * 140
        if abs(x - cx) < 60:
            x += 90 if x > cx else -90
        s = 2 + rnd() * 3
        out.append(f'<path fill="{ORANGE}" d="M{f(x)},{f(y - s)}C{f(x + 0.4)},{f(y - 0.4)} {f(x + 0.4)},{f(y - 0.4)} '
                   f'{f(x + s)},{f(y)}C{f(x + 0.4)},{f(y + 0.4)} {f(x + 0.4)},{f(y + 0.4)} {f(x)},{f(y + s)}'
                   f'C{f(x - 0.4)},{f(y + 0.4)} {f(x - 0.4)},{f(y + 0.4)} {f(x - s)},{f(y)}'
                   f'C{f(x - 0.4)},{f(y - 0.4)} {f(x - 0.4)},{f(y - 0.4)} {f(x)},{f(y - s)}z"/>')
    out.append('</g>')
    return svg('\n'.join(out) + '\n')


def main():
    os.makedirs(os.path.join(HERE, 'art'), exist_ok=True)
    arts = {'gear': gear(), 'circles': circles(), 'portrait': portrait()}
    header = ['/* Generated by bench/svg/make_art.py: JimOS test art (MIT). Don\'t edit. */']
    for name, text in arts.items():
        with open(os.path.join(HERE, 'art', name + '.svg'), 'w') as fh:
            fh.write(text)
        lines = ''.join('    "' + line.replace('\\', '\\\\').replace('"', '\\"') + '\\n"\n'
                        for line in text.splitlines())
        header.append(f'static const char art_{name}[] =\n{lines};')
        print(f'{name}: {len(text)} bytes, {text.count("C") + text.count("c")} cubics (about)')
    with open(os.path.join(HERE, 'art_svg.h'), 'w') as fh:
        fh.write('\n'.join(header) + '\n')


if __name__ == '__main__':
    main()
