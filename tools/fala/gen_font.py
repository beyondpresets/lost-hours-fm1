#!/usr/bin/env python3
"""FALA 240: make fala_font.h, the outline tables of the letters and icons one app uses.
Letters: Asimovian (names and numbers) and Hanken Grotesk 700 (labels), both SIL OFL 1.1,
with the open 4 of the Fala 240 style. Needs fontTools and brotli
(and OpenCV for icons drawn as pixel rows).
  gen_font.py OUT.h --asimovian CHARS --hanken CHARS [--icons icons.json]"""
import argparse, json, os
from fontTools.ttLib import TTFont
from fontTools.pens.recordingPen import DecomposingRecordingPen
HERE = os.path.dirname(os.path.abspath(__file__))
U = 200

def rect(a, b, c, d): return [(a, b, 1), (a, d, 1), (c, d, 1), (c, b, 1)]
def open_four():
    w = .105
    return .60, [rect(.045, .1625, .045 + w, .7), rect(.045, .1625, .555, .1625 + w), rect(.3575, 0, .3575 + w, .5)]

def contours(font, ch):
    gs, cmap, em = font.getGlyphSet(), font.getBestCmap(), font['head'].unitsPerEm
    if ord(ch) not in cmap: raise SystemExit('no glyph for %r' % ch)
    pen = DecomposingRecordingPen(gs); gs[cmap[ord(ch)]].draw(pen)
    out, cur = [], []
    for op, a in pen.value:
        if op == 'moveTo': cur = [(a[0][0], a[0][1], 1)]
        elif op == 'lineTo': cur.append((a[0][0], a[0][1], 1))
        elif op == 'qCurveTo':
            if a[-1] is None: a = a[:-1]; cur = [(p[0], p[1], 0) for p in a]; continue
            cur += [(p[0], p[1], 0) for p in a[:-1]] + [(a[-1][0], a[-1][1], 1)]
        elif op in ('closePath', 'endPath'):
            if len(cur) > 1 and cur[0][:2] == cur[-1][:2]: cur.pop()
            out.append(cur)
    return font['hmtx'][cmap[ord(ch)]][0] / em, [[(x / em, y / em, o) for x, y, o in c] for c in out]

def tidy(c):
    """Quantise, start on the curve, drop repeated, collinear and implied points."""
    if not any(p[2] for p in c):
        a, b = c[-1], c[0]; c = [((a[0] + b[0]) / 2, (a[1] + b[1]) / 2, 1)] + c
    while not c[0][2]: c = c[1:] + c[:1]
    q = []
    for x, y, o in c:
        p = (min(255, max(0, round(x * U) + 10)), min(255, max(0, round(y * U) + 50)), o)
        if q and q[-1][:2] == p[:2]: q[-1] = (p[0], p[1], 1); continue
        q.append(p)
    changed = True
    while changed and len(q) > 3:
        changed = False
        for i in range(1, len(q)):
            a, b, d = q[i - 1], q[i], q[(i + 1) % len(q)]
            if not b[2]: continue
            if a[2] and d[2] and abs((b[0] - a[0]) * (d[1] - a[1]) - (b[1] - a[1]) * (d[0] - a[0])) <= max(abs(d[0] - a[0]), abs(d[1] - a[1])) * .5:
                q.pop(i); changed = True; break
            if not a[2] and not d[2] and abs(a[0] + d[0] - 2 * b[0]) <= 2 and abs(a[1] + d[1] - 2 * b[1]) <= 2:
                q.pop(i); changed = True; break
    return q

def pack(adv, cs):
    cs = [q for q in (tidy(c) for c in cs) if len(q) > 2]
    d = [min(255, round(adv * U)), len(cs)]
    for q in cs:
        assert len(q) < 256, len(q)
        d.append(len(q)); bits = [0] * ((len(q) + 7) // 8)
        for i, p in enumerate(q): bits[i >> 3] |= p[2] << (i & 7)
        d += bits
        for p in q: d += [p[0], p[1]]
    return d

def bitmap(rows, width, soft=.62):
    """Trace a small one-colour drawing into smooth outlines that fill a 0..1 square."""
    import cv2
    import numpy as np
    h, z, pad = len(rows), 16, 2
    a = np.zeros((h + 2 * pad, width + 2 * pad), np.float32)
    for y, r in enumerate(rows):
        for x in range(width): a[y + pad, x + pad] = (r >> (width - 1 - x)) & 1
    a = cv2.GaussianBlur(cv2.resize(a, None, fx=z, fy=z, interpolation=cv2.INTER_NEAREST), (0, 0), soft * z)
    found, _ = cv2.findContours((a > .46).astype(np.uint8), cv2.RETR_CCOMP, cv2.CHAIN_APPROX_NONE)
    out, s = [], max(width, h)
    for c in found:
        c = cv2.approxPolyDP(c, .17 * z, True)[:, 0, :] / z - pad
        if len(c) > 2: out.append([(float(x) / s, 1 - float(y) / s, 1) for x, y in c])
    return 1.0, out

def table(name, glyphs):
    chars, starts, data = '', [], []
    for ch, g in glyphs:
        chars += {'"': '\\"', '\\': '\\\\'}.get(ch, ch); starts.append(len(data)); data += g
    lines = ['static const uint8_t %s_data[%d] = {' % (name, len(data))]
    lines += ['    ' + ', '.join(map(str, data[i:i + 28])) + ',' for i in range(0, len(data), 28)] + ['};']
    lines.append('static const uint16_t %s_start[%d] = {%s};' % (name, len(starts), ', '.join(map(str, starts))))
    lines.append('static const fa_font %s = {"%s", %s_start, %s_data};' % (name, chars, name, name))
    return '\n'.join(lines), len(data) + 2 * len(starts) + len(glyphs) + 13

ap = argparse.ArgumentParser(); ap.add_argument('out'); ap.add_argument('--asimovian', default=''); ap.add_argument('--hanken', default=''); ap.add_argument('--icons')
a = ap.parse_args()
A, H = TTFont(HERE + '/asimovian.woff2'), TTFont(HERE + '/hanken700.woff2')
parts, total = [], 0
for name, font, chars in (('fa_name', A, a.asimovian), ('fa_label', H, a.hanken)):
    glyphs = []
    for ch in sorted(set(chars) - {' '}):
        adv, cs = open_four() if font is A and ch == '4' else contours(font, ch)
        glyphs.append((ch, pack(adv, cs)))
    t, n = table(name, glyphs); parts.append(t); total += n; print(name, len(glyphs), 'glyphs', n, 'bytes')
icons = []
if a.icons:
    for ch, spec in json.load(open(a.icons)).items():
        adv, cs = bitmap(spec['rows'], spec['width']) if 'rows' in spec else (1.0, [[tuple(p) for p in c] for c in spec['contours']])
        icons.append((ch, pack(adv, cs)))
t, n = table('fa_icons', icons or [('.', [1, 0])]); parts.append(t); total += n; print('fa_icons', len(icons), n, 'bytes; total', total)
open(a.out, 'w').write('''/* Generated by tools/fala/gen_font.py: do not edit.
 * Letters from Asimovian (Copyright 2024 The Asimovian Project Authors) and Hanken Grotesk
 * (Copyright 2021 The Hanken Grotesk Project Authors), SIL Open Font License 1.1. */
#pragma once
#include <stdint.h>
typedef struct { const char *chars; const uint16_t *start; const uint8_t *data; } fa_font;
''' + '\n'.join(parts) + '\n')
