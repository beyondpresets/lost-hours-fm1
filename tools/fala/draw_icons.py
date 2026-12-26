"""FALA 240: draw bold one-colour icons with simple shapes and trace them to outlines.
Each icon is a list of steps on a 100 x 100 field, y down:
  e x0 y0 x1 y1 ellipse, r x0 y0 x1 y1 [radius] box, g x y ... polygon, l width x y ... line,
  a width x0 y0 x1 y1 from to arc; a leading '-' cuts instead of filling."""
from PIL import Image, ImageDraw
import cv2, numpy as np
Z = 8
def steam(x, top): return ['l 7 %d %d %d %d %d %d %d %d' % (x, top + 24, x - 6, top + 17, x + 5, top + 8, x, top)]
STEAM = steam(32, 6) + steam(52, 2) + steam(72, 6)
DISHES = {
 'A': ['e 20 26 80 96', 'g 20 62 28 30 50 6 72 30 80 62', 'e 30 6 70 60', '-e 34 32 46 54'],                         # eggs
 'B': ['g 4 52 96 52 84 82 68 94 32 94 16 82', 'a 7 14 26 42 78 180 360', 'a 7 34 20 64 84 180 360', 'a 7 56 28 86 80 180 360', 'l 7 90 4 76 40', 'l 5 97 8 84 40'],  # pasta
 'C': ['g 4 56 96 56 84 84 68 95 32 95 16 84', 'e 18 34 82 74', '-r 0 50 100 55'] + steam(38, 4) + steam(62, 4),     # rice
 'D': ['e 6 26 70 88', 'e 34 18 94 76', '-e 30 44 38 52', '-e 58 34 66 42', '-e 48 62 56 70', '-e 72 52 80 60'],      # potato
 'E': STEAM + ['r 14 36 86 45 4', 'r 18 51 82 94 10', 'r 4 56 24 65 4', 'r 76 56 96 65 4'],                          # soup
 'F': ['e 36 4 96 60', 'g 40 34 66 60 34 78 22 66', 'l 11 34 66 16 84', 'e 4 74 22 92', 'e 10 80 28 98', '-a 6 54 14 84 44 290 20'],  # meat
 'G': ['g 4 50 22 30 48 22 70 34 78 50 70 66 48 78 22 70', 'g 68 50 96 24 90 50 96 76', '-e 20 40 30 50', '-a 5 18 26 44 74 290 70'],  # fish
 'H': ['g 6 24 94 24 50 98', 'r 2 6 98 19 6', '-e 30 32 46 48', '-e 54 36 68 50', '-e 42 58 56 72'],                 # pizza
 'I': ['r 8 48 92 94 6', 'l 7 50 48 50 26', 'e 43 6 57 26', '-l 6 8 68 22 74 36 66 50 74 64 66 78 74 92 68'],        # cake
 'J': ['e 4 16 56 60', 'e 44 16 96 60', 'r 14 36 86 92 8', '-l 6 34 46 34 80', '-l 6 50 46 50 80', '-l 6 66 46 66 80'],  # bread
 'K': ['g 60 26 76 42 14 96 6 88', 'l 8 66 34 60 6', 'l 8 68 32 78 6', 'l 8 70 34 94 24', '-l 5 46 46 56 56', '-l 5 32 60 42 70'],  # veg
 'L': steam(32, 4) + steam(54, 4) + ['r 10 38 74 82 14', 'a 9 60 44 94 74 270 90', 'r 4 88 82 96 4'],                 # tea
}
def drawing(steps):
    im = Image.new('L', (104 * Z, 104 * Z), 0); d = ImageDraw.Draw(im)
    for s in steps:
        f = 255
        if s[0] == '-': f, s = 0, s[1:]
        k, *v = s.split(); v = [float(x) for x in v]; m = lambda q: [(x + 2) * Z for x in q]
        if k == 'e': d.ellipse(m(v), fill=f)
        elif k == 'r': d.rounded_rectangle(m(v[:4]), (v[4] if len(v) > 4 else 0) * Z, fill=f)
        elif k == 'g': d.polygon(m(v), fill=f)
        elif k == 'l':
            w = v[0]; p = m(v[1:]); q = list(zip(p[::2], p[1::2])); d.line(q, fill=f, width=int(w * Z), joint='curve')
            for x, y in (q[0], q[-1]): d.ellipse([x - w * Z / 2, y - w * Z / 2, x + w * Z / 2, y + w * Z / 2], fill=f)
        elif k == 'a': d.arc(m(v[1:5]), v[5], v[6], fill=f, width=int(v[0] * Z))
    a = cv2.GaussianBlur(np.array(im), (0, 0), 1.1 * Z)
    found, _ = cv2.findContours((a > 127).astype(np.uint8), cv2.RETR_CCOMP, cv2.CHAIN_APPROX_NONE)
    out = []
    for c in found:
        if cv2.contourArea(c) < 6 * Z * Z: continue
        c = cv2.approxPolyDP(c, .75 * Z, True)[:, 0, :] / Z - 2
        if len(c) > 2: out.append([(round(float(x) / 100, 3), round(1 - float(y) / 100, 3), 1) for x, y in c])
    return {'contours': out}
GAME = {  # order of IC_* in echo_game.h, from IC_NOTE
 'A': ['r 34 8 88 24', 'r 34 8 44 78', 'r 78 8 88 70', 'e 10 64 44 94', 'e 54 56 88 86'],                             # note
 'B': ['g 6 34 26 34 50 12 50 88 26 66 6 66', 'a 8 38 28 74 72 300 60', 'a 8 26 12 94 88 305 55'],                   # ear: sound waves
 'C': ['r 4 14 96 86 8', '-r 25 14 30 86', '-r 47.5 14 52.5 86', '-r 70 14 75 86', '-r 19 14 36 54', '-r 41 14 59 54', '-r 64 14 81 54'],  # keys
 'D': ['l 16 14 52 40 76 86 24'],                                                                                   # check
 'E': ['l 16 18 18 82 82', 'l 16 82 18 18 82'],                                                                     # cross
 'F': ['g 50 2 64 36 98 38 72 60 81 96 50 76 19 96 28 60 2 38 36 36'],                                              # star
 'G': ['e 4 12 54 60', 'e 46 12 96 60', 'g 7 46 50 94 93 46 50 34'],                                                # heart
 'H': ['r 14 42 86 94 8', 'a 11 26 6 74 70 180 360', 'r 26 36 37 48', 'r 63 36 74 48', '-e 41 54 59 72', '-r 46 66 54 82'],  # lock
 'I': ['e 18 18 82 82', 'l 18 50 10 50 90', 'l 18 10 50 90 50', 'l 18 22 22 78 78', 'l 18 78 22 22 78', '-e 34 34 66 66'],  # gear
 'J': ['a 14 24 4 76 56 180 90', 'l 14 50 50 50 64', 'e 41 78 59 96'],                                              # help
 'K': ['e 4 4 96 96', '-e 32 32 68 68', 'e 43 43 57 57', '-a 4 16 16 84 84 200 250', '-a 4 16 16 84 84 20 70'],     # disc
 'L': ['r 6 44 94 92 6', 'l 8 22 14 22 44', 'l 8 38 14 38 44', 'l 8 54 14 54 44', 'l 8 78 44 68 14', '-r 16 58 84 64', '-r 16 74 84 80'],  # crate of records
 'M': ['g 50 4 92 48 66 48 66 96 34 96 34 48 8 48'],                                                                # up
 'N': ['g 50 96 92 52 66 52 66 4 34 4 34 52 8 52'],                                                                 # down
 'O': ['g 22 6 22 94 92 50'],                                                                                       # play
 'P': ['g 60 2 18 56 46 56 38 98 82 40 54 40'],                                                                     # bolt
}
LAYERS = {  # Lost Hours: one per layer
 'A': ['a 13 4 22 52 78 180 360', 'a 13 48 22 96 78 0 180'],                                    # dark matter: a wave
 'B': ['r 18 4 82 96 12', '-e 40 14 60 34', '-e 28 42 72 86', 'e 42 56 58 72'],                 # sub engine: speaker
 'C': ['l 8 12 6 44 36', 'l 8 88 6 56 36', 'e 8 32 92 62', 'g 8 47 92 47 84 90 16 90'],         # tribal perc: drum, sticks
 'D': ['g 60 2 18 56 46 56 38 98 82 40 54 40'],                                                 # glitch noise: bolt
 'E': ['e 4 4 96 96', '-e 28 26 41 48', '-e 59 26 72 48', '-a 8 24 24 76 80 25 155'],           # acid machine: smiley
 'F': ['a 11 6 6 94 94 60 360', 'a 11 27 27 73 73 -20 270', 'e 43 43 57 57', 'l 11 88 50 74 66'],  # deep drone: spiral
 'G': ['e 24 2 76 56', 'r 43 50 57 98 6', '-e 40 14 50 24'],                                    # shaker dust: maraca
 'H': ['r 6 8 20 78 5', 'r 28 18 42 78 5', 'r 50 28 64 78 5', 'r 72 38 86 78 5', 'r 2 82 94 94 5'],  # wood spirit: bars
}
