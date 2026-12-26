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

def refit(c, tol):
    """The same outline with as few quadratic curves as the tolerance (in em) allows."""
    import numpy as np
    n = len(c)
    k = next((i for i in range(n) if c[i][2]), None)
    if k is None: return c
    c = c[k:] + c[:k] + [c[k]]
    pts, i = [c[0][:2]], 1                       # dense polyline; hard[i]: a corner or a line end
    segs, at = [], c[0][:2]
    while i < len(c):
        if c[i][2]: segs.append((at, None, c[i][:2])); at = c[i][:2]; i += 1; continue
        q, e = c[i][:2], c[i + 1]
        if e[2]: end = e[:2]; i += 2
        else: end = ((q[0] + e[0]) / 2, (q[1] + e[1]) / 2); i += 1
        segs.append((at, q, end)); at = end
    segs = [g for g in segs if abs(g[0][0] - g[2][0]) + abs(g[0][1] - g[2][1]) > 1e-6]
    def ang(a, b): return np.arctan2(b[1] - a[1], b[0] - a[0])
    ins = [ang(g[1] or g[0], g[2]) for g in segs]; outs = [ang(g[0], g[1] or g[2]) for g in segs]
    m = len(segs)
    corner = [abs((outs[i] - ins[i - 1] + np.pi) % (2 * np.pi) - np.pi) > CORNER or (segs[i][1] is None) != (segs[i - 1][1] is None) for i in range(m)]
    if not any(corner): corner[0] = True
    first = corner.index(True)
    segs, corner = segs[first:] + segs[:first], corner[first:] + corner[:first]
    out, i = [], 0
    while i < m:
        j = i + 1
        while j < m and not corner[j]: j += 1
        run = segs[i:j]; i = j
        if run[0][1] is None and len(run) == 1: out.append((*run[0][0], 1)); continue
        p = [run[0][0]]
        for a, q, b in run:
            for t in np.linspace(0, 1, 13)[1:]:
                p.append(tuple((1 - t) * a[d] + t * b[d] if q is None else (1 - t) ** 2 * a[d] + 2 * t * (1 - t) * q[d] + t * t * b[d] for d in (0, 1)))
        p = np.array(p); lo = 0
        while lo < len(p) - 1:
            best = None
            for hi in range(len(p) - 1, lo, -1):
                w = p[lo:hi + 1]
                L = np.r_[0, np.cumsum(np.hypot(*np.diff(w, axis=0).T))]; t = L / L[-1]
                if len(w) < 3: best = (hi, None); break
                for _ in range(3):
                    b = 2 * t * (1 - t); base = np.outer((1 - t) ** 2, w[0]) + np.outer(t ** 2, w[-1])
                    q = (b[:, None] * (w - base)).sum(0) / (b ** 2).sum()
                    dense = np.linspace(0, 1, 60); cur = np.outer((1 - dense) ** 2, w[0]) + np.outer(2 * dense * (1 - dense), q) + np.outer(dense ** 2, w[-1])
                    d2 = ((w[:, None] - cur[None]) ** 2).sum(2); t = dense[d2.argmin(1)]; t[0], t[-1] = 0, 1
                if d2.min(1).max() ** .5 <= tol: best = (hi, q); break
            hi, q = best
            out.append((*p[lo], 1))
            if q is not None: out.append((*q, 0))
            lo = hi
    return out if len(out) < n else c[:-1]

FIT = 0
CORNER = .35
LOOSE = 2  # units of 1/200 em an outline may move to save a point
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
            if LOOSE > 2 and b[2] and a[2] and abs(a[0] - b[0]) + abs(a[1] - b[1]) <= LOOSE - 1:
                q.pop(i); changed = True; break
            if not b[2]: continue
            if a[2] and d[2] and abs((b[0] - a[0]) * (d[1] - a[1]) - (b[1] - a[1]) * (d[0] - a[0])) <= max(abs(d[0] - a[0]), abs(d[1] - a[1])) * .5:
                q.pop(i); changed = True; break
            if not a[2] and not d[2] and abs(a[0] + d[0] - 2 * b[0]) <= LOOSE * 2 - 2 and abs(a[1] + d[1] - 2 * b[1]) <= LOOSE * 2 - 2:
                q.pop(i); changed = True; break
    return q

def pack(adv, cs):
    cs = [q for q in (tidy(refit(c, FIT) if FIT else c) for c in cs) if len(q) > 2]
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

ap = argparse.ArgumentParser(); ap.add_argument('out'); ap.add_argument('--asimovian', default=''); ap.add_argument('--hanken', default=''); ap.add_argument('--icons'); ap.add_argument('--loose', type=int, default=2); ap.add_argument('--fit', type=float, default=0); ap.add_argument('--fit-icons', type=float)
a = ap.parse_args(); LOOSE = a.loose; FIT = a.fit
A, H = TTFont(HERE + '/asimovian.woff2'), TTFont(HERE + '/hanken700.woff2')
parts, total = [], 0
for name, font, chars in (('fa_name', A, a.asimovian), ('fa_label', H, a.hanken)):
    glyphs = []
    for ch in sorted(set(chars) - {' '}):
        adv, cs = open_four() if font is A and ch == '4' else contours(font, ch)
        glyphs.append((ch, pack(adv, cs)))
    t, n = table(name, glyphs); parts.append(t); total += n; print(name, len(glyphs), 'glyphs', n, 'bytes')
icons = []
if a.fit_icons is not None: FIT, CORNER = a.fit_icons, .75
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
