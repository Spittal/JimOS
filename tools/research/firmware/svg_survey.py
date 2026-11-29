#!/usr/bin/env python3 -I
"""Regex-only survey of SVG files (no XML parser, no entity expansion).
usage: python3 -I svg_survey.py <display_dir>"""
import sys, os, re, collections
d = sys.argv[1]
tags = collections.Counter(); attrs = collections.Counter(); colors = collections.Counter()
gens = collections.Counter(); sw = collections.Counter(); dims = collections.Counter()
pathcmds = collections.Counter(); perfile = []
for fn in sorted(os.listdir(d)):
    if not fn.endswith('.svg'): continue
    s = open(os.path.join(d, fn), 'r', encoding='utf-8', errors='replace').read()
    m = re.search(r'<svg[^>]*>', s, re.S); head = m.group(0) if m else ''
    w = re.search(r'\swidth="([^"]+)"', head); h = re.search(r'\sheight="([^"]+)"', head); vb = re.search(r'viewBox="([^"]+)"', head)
    g = re.search(r'Generator: ([^,]+)', s); gens[g.group(1) if g else 'none'] += 1
    t = re.findall(r'<([A-Za-z][\w:]*)', s); tags.update(t)
    a = re.findall(r'\s([\w:-]+)="', s); attrs.update(a)
    colors.update(c.upper() for c in re.findall(r'(?:fill|stroke)="(#[0-9A-Fa-f]{3,6})"', s))
    sw.update(re.findall(r'stroke-width="([^"]+)"', s))
    ids = re.findall(r'\sid="([^"]+)"', s)
    for p in re.findall(r'\sd="([^"]+)"', s): pathcmds.update(re.findall(r'[A-Za-z]', p))
    dims[(w.group(1) if w else None, h.group(1) if h else None, vb.group(1) if vb else None)] += 1
    perfile.append((fn, len(s), w and w.group(1), h and h.group(1), vb and vb.group(1), len(t), len(ids)))
print("== per file: name bytes width height viewBox n_elements n_ids")
for r in perfile: print(*r, sep=' | ')
print("== generators", dict(gens))
print("== dims", dims.most_common())
print("== tags", tags.most_common())
print("== attrs", attrs.most_common())
print("== colors", colors.most_common())
print("== stroke widths (top 25)", sw.most_common(25))
print("== path commands", pathcmds.most_common())
