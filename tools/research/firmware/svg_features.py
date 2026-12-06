#!/usr/bin/env python3 -I
"""The SVG features a set of files uses, as counts only (docs/plans/svg.md): what a JimOS subset would need to cover.
Regex only (no XML parser, no entity expansion); prints no art, no ids, no coordinates.
usage: python3 -I svg_features.py <dir_of_svg_files>"""
import collections
import os
import re
import statistics
import sys

ELEMENT = re.compile(r'<([A-Za-z][\w:]*)((?:\s+[\w:-]+="[^"]*")*)\s*/?>', re.S)
ATTR = re.compile(r'([\w:-]+)="([^"]*)"')
NUMBER = re.compile(r'-?(?:\d+\.?\d*|\.\d+)(?:[eE][-+]?\d+)?')


def main(d):
    c = collections.Counter()
    caps, joins, transforms, displays, fills, strokes = (collections.Counter() for _ in range(6))
    per_file = []
    for fn in sorted(os.listdir(d)):
        if not fn.endswith('.svg'):
            continue
        s = open(os.path.join(d, fn), encoding='utf-8', errors='replace').read()
        f = collections.Counter(bytes=len(s))
        for tag, attrs in ELEMENT.findall(s):
            a = dict(ATTR.findall(attrs))
            f['elements'] += 1
            f['ids'] += 'id' in a
            if tag in ('g', 'svg', 'defs', 'clipPath'):
                continue
            filled = a.get('fill', 'black') != 'none'  # SVG's default fill is black
            stroked = a.get('stroke', 'none') != 'none'
            f['shapes'] += 1
            f['filled'] += filled and not stroked
            f['stroked'] += stroked and not filled
            f['both'] += filled and stroked
            f['neither'] += not filled and not stroked
            caps[a.get('stroke-linecap', 'butt (default)') if stroked else '-'] += 1
            joins[a.get('stroke-linejoin', 'miter (default)') if stroked else '-'] += 1
            fills[a.get('fill', '(default black)')[:1] == '#' and 'colour' or a.get('fill', '(default black)')] += 1
            strokes[stroked and 'colour' or 'none'] += 1
            if 'transform' in a:
                transforms[a['transform'].split('(')[0]] += 1
            if 'display' in a:
                displays[a['display']] += 1
            if 'opacity' in a or 'fill-opacity' in a or 'stroke-opacity' in a:
                f['opacity'] += 1
            if 'stroke-dasharray' in a:
                f['dashed'] += 1
            if 'clip-path' in a:
                f['clipped'] += 1
            if tag == 'path':
                d_ = a.get('d', '')
                cmds = re.findall(r'[A-Za-z]', d_)
                f['curves'] += sum(1 for k in cmds if k in 'cCsSqQtT')
                f['arcs'] += sum(1 for k in cmds if k in 'aA')
                f['path_lines'] += sum(1 for k in cmds if k in 'lLhHvV')
                f['subpaths'] += sum(1 for k in cmds if k in 'mM')
                # numbers in a d with no command letter between them repeat the command (implicit repeats)
                f['numbers'] += len(NUMBER.findall(d_))
            elif tag in ('polyline', 'polygon'):
                f['poly_points'] += len(NUMBER.findall(a.get('points', ''))) // 2
            elif tag == 'line':
                f['lines'] += 1
            elif tag in ('circle', 'ellipse'):
                f['circles'] += 1
            elif tag == 'rect':
                f['rects'] += 1
                f['rounded_rects'] += 'rx' in a or 'ry' in a
        f['gradients'] = len(re.findall(r'<(?:linear|radial)Gradient', s))
        f['text'] = len(re.findall(r'<text\b', s))
        f['style_attr'] = len(re.findall(r'\sstyle="', s))
        f['css'] = len(re.findall(r'<style\b', s))
        f['images'] = len(re.findall(r'<image\b', s))
        f['comments'] = len(re.findall(r'<!--', s))
        f['entities'] = len(re.findall(r'<!ENTITY', s))
        per_file.append(f)
        c.update(f)

    n = len(per_file)
    print(f'files {n}')
    for k in ('bytes', 'elements', 'shapes', 'ids', 'curves', 'path_lines', 'subpaths', 'poly_points', 'lines',
              'circles', 'rects'):
        v = sorted(f[k] for f in per_file)
        print(f'{k:12} total {c[k]:7}  median {statistics.median(v):8.0f}  max {v[-1]:7}')
    for k in ('filled', 'stroked', 'both', 'neither', 'rounded_rects', 'arcs', 'opacity', 'dashed', 'clipped',
              'gradients', 'text', 'style_attr', 'css', 'images', 'comments', 'entities'):
        print(f'{k:12} total {c[k]:7}  in {sum(1 for f in per_file if f[k])} files')
    print('caps', dict(caps))
    print('joins', dict(joins))
    print('transforms', dict(transforms))
    print('display', dict(displays))
    print('fill kinds', dict(fills))
    # The biggest drawing: what a screen's worth of art costs to hold, as segments.
    big = max(per_file, key=lambda f: f['curves'] + f['path_lines'] + f['poly_points'] + f['lines'])
    print('busiest file: curves {curves} path_lines {path_lines} poly_points {poly_points} lines {lines} '
          'circles {circles} rects {rects} bytes {bytes}'.format_map(collections.defaultdict(int, big)))


if __name__ == '__main__':
    main(sys.argv[1])
