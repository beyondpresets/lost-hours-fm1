/* SPDX-License-Identifier: GPL-3.0-only WITH GPL-3.0-linking-exception
 * FALA 240 - the Beyond Presets screen style for the M-VAVE FM-1.
 *
 * Smooth outline text and icons, rounded fields and liquid levels on the
 * 240 x 240 RGB565 screen, without a frame buffer. The including file gives
 *   FA_MARKING              true while the caller only collects changed areas
 *   FA_MARK(x, y, w, h)     reports one changed area
 * and, before drawing pixels, sets fa_target to the strip being composed.
 * Glyphs are quadratic outlines (fala_font.h, made by tools/fala/gen_font.py),
 * so one small table serves every text size. No libm, no heap. */
#ifndef FALA_H
#define FALA_H
#include <stdint.h>
#include <string.h>
#include "fala_font.h"

/* Colours keep their meaning in every app. */
#define FA_CORAL  0xfbcbU /* value, problem          #fc7a57 */
#define FA_LIME   0xefcbU /* now: selected, playing  #eefc57 */
#define FA_YELLOW 0xfeabU /* name bar, second liquid #fcd757 */
#define FA_ORANGE 0xdccbU /* second liquid on lime   #df9a57 */
#define FA_INK    0x3165U /* background, text, lines #2f2d28 */
#define FA_SLATE  0x5acaU /* not selected            #5e5b52 */
#define FA_CREAM  0xffddU /* empty field             #fffcf0 */
#define FA_GREY   0xd6b8U /* off, muted              #d9d5c6 */

#define FA_FN static __attribute__((noinline, unused))
static struct { uint16_t *px; int x0, y0, x1, y1; } fa_target;

static inline uint16_t fa_mix(uint16_t under, uint16_t over, unsigned a) /* a 0..32 */
{
    uint32_t u = (under | ((uint32_t)under << 16)) & 0x07e0f81fU, o = (over | ((uint32_t)over << 16)) & 0x07e0f81fU;
    u = (u + (((o - u) * a) >> 5)) & 0x07e0f81fU;
    return (uint16_t)(u | (u >> 16));
}
static inline uint16_t *fa_row(int y) { return fa_target.px + (y - fa_target.y0) * (fa_target.x1 - fa_target.x0) - fa_target.x0; }
static int fa_min(int a, int b) { return a < b ? a : b; }
static int fa_max(int a, int b) { return a > b ? a : b; }

/* Nothing to compose here: outside the strip, or only marking. */
FA_FN int fa_skip(int x, int y, int w, int h)
{
    if (w <= 0 || h <= 0) return 1;
    if (FA_MARKING) {
        int l = fa_max(x, 0), t = fa_max(y, 0), r = fa_min(x + w, 240), b = fa_min(y + h, 240);
        if (l < r && t < b) FA_MARK((unsigned)l, (unsigned)t, (unsigned)(r - l), (unsigned)(b - t));
        return 1;
    }
    return x >= fa_target.x1 || x + w <= fa_target.x0 || y >= fa_target.y1 || y + h <= fa_target.y0;
}
/* Left inset of a rounded corner on row j, in 1/32 pixel. */
static unsigned fa_inset(int j, int h, int r)
{
    int k = j < h - 1 - j ? j : h - 1 - j;
    if (k >= r) return 0;
    int d = 2 * (r - k) - 1; /* twice the distance to the circle centre */
    unsigned n = (unsigned)(4 * r * r - d * d) * 256U, s = 0; /* (2*sqrt)*16 */
    for (unsigned bit = 1U << 13; bit; bit >>= 1) if ((s | bit) * (s | bit) <= n) s |= bit;
    return (unsigned)r * 32U - fa_min((int)s, r * 32);
}
FA_FN void fa_box(int x, int y, int w, int h, int r, uint16_t color)
{
    if (fa_skip(x, y, w, h)) return;
    for (int row = fa_max(y, fa_target.y0); row < fa_min(y + h, fa_target.y1); ++row) {
        unsigned inset = fa_inset(row - y, h, r), a = 32U - (inset & 31U);
        int l = x + (int)(inset >> 5), e = x + w - 1 - (int)(inset >> 5);
        uint16_t *p = fa_row(row);
        for (int c = fa_max(l, fa_target.x0); c <= fa_min(e, fa_target.x1 - 1); ++c)
            p[c] = c == l || c == e ? fa_mix(p[c], color, a) : color;
    }
}
/* A field with liquid in it. level is the height of the wave line; the line
 * and the second liquid stop at the cut boxes (x, y, w, h), where text sits. */
typedef struct { int x, y, w, h; } fa_rect;
typedef struct { uint16_t fill, second, empty; uint8_t radius, wave, line, band; } fa_look;
FA_FN int fa_cover(int v) { return v <= -8 ? 0 : v >= 8 ? 32 : (v + 8) * 2; } /* 1/16 px to 0..32 */
FA_FN void fa_tank(int x, int y, int w, int h, int level, const fa_look *k, const fa_rect *cut, unsigned cuts)
{
    if (fa_skip(x, y, w, h)) return;
    int half = k->line * 8;
    for (int c = fa_max(x, fa_target.x0); c < fa_min(x + w, fa_target.x1); ++c) {
        int u = (2 * (c - x) + 1) * 256 / w, v = u & 255; /* one wave: two arches */
        int arch = v * (256 - v) * k->wave >> 10;          /* 1/16 px */
        int s = level * 16 + (u < 256 ? -arch : arch);
        int s2 = s - k->band * 16 + (u < 256 ? -arch / 3 : arch / 2);
        for (int row = fa_max(y, fa_target.y0); row < fa_min(y + h, fa_target.y1); ++row) {
            unsigned inset = fa_inset(row - y, h, k->radius);
            int edge = c - x < x + w - 1 - c ? c - x : x + w - 1 - c;
            if (edge < (int)(inset >> 5)) continue;
            int at = row * 16 + 8;
            uint16_t color = k->empty;
            if (at >= s - half - 8) color = at > s ? k->fill : k->second;
            else if (at > s2 - 8) color = fa_mix(color, k->second, (unsigned)fa_cover(at - s2));
            int ink = fa_min(fa_cover(at - s + half), fa_cover(s + half - at));
            for (unsigned i = 0; ink && i < cuts; ++i)
                if (c >= cut[i].x && c < cut[i].x + cut[i].w && row >= cut[i].y && row < cut[i].y + cut[i].h) ink = 0;
            if (ink) color = fa_mix(color, FA_INK, (unsigned)ink);
            uint16_t *p = fa_row(row) + c;
            *p = edge == (int)(inset >> 5) ? fa_mix(*p, color, 32U - (inset & 31U)) : color;
        }
    }
}

/* ---- Outlines ------------------------------------------------------------ */
/* Glyph: advance, contours; per contour: points, on-curve bits, x y bytes.
 * One unit is 1/200 em; x starts at 10, y at 50 (the baseline). */
enum { FA_POOL = 16 * 80 };
static int16_t fa_acc[FA_POOL];
static int fa_acc_w, fa_acc_h;

static void fa_edge(float ax, float ay, float bx, float by)
{
    float dir = 256.0f;
    /* Whole 1/256 rows: every contour then sums to exactly zero, no streaks. */
    ay = (float)((int)(ay * 256.0f + 262144.5f) - 262144) * (1.0f / 256.0f);
    by = (float)((int)(by * 256.0f + 262144.5f) - 262144) * (1.0f / 256.0f);
    if (ay == by) return;
    if (ay > by) { float t = ax; ax = bx; bx = t; t = ay; ay = by; by = t; dir = -256.0f; }
    if (by <= 0.0f || ay >= (float)fa_acc_h) return;
    float slope = (bx - ax) / (by - ay), x = ax;
    if (ay < 0.0f) { x -= ay * slope; ay = 0.0f; }
    for (int row = (int)ay; row < fa_acc_h && (float)row < by; ++row) {
        float top = (float)row > ay ? (float)row : ay, end = (float)(row + 1) < by ? (float)(row + 1) : by;
        float next = x + slope * (end - top), d = (end - top) * dir;
        float l = x < next ? x : next, r = x < next ? next : x;
        if (l < 0.0f) l = 0.0f;
        if (r < l) r = l;
        int i = (int)l, n = (int)r;
        int16_t *acc = fa_acc + row * fa_acc_w;
        x = next;
        if (n > fa_acc_w - 2) continue;
        if (n == i) {
            float m = d * ((l + r) * 0.5f - (float)i);
            int a = (int)(d - m), b = (int)d - a;
            acc[i] = (int16_t)(acc[i] + a); acc[i + 1] = (int16_t)(acc[i + 1] + b);
        } else {
            float s = 1.0f / (r - l), before = 0.0f, cell = 1.0f - (l - (float)i);
            float sum = 0.5f * s * cell * cell; /* covered area up to each cell's right edge */
            int used = (int)(d * sum);
            acc[i] = (int16_t)(acc[i] + used);
            before = sum;
            for (int c = i + 1; c <= n; ++c) {
                float far = r - (float)c;
                float all = far >= 1.0f ? s * ((float)c + 0.5f - l) : 1.0f - 0.5f * s * far * far;
                int part = (int)(d * all) - (int)(d * before);
                acc[c] = (int16_t)(acc[c] + part);
                before = all;
            }
            acc[n + 1] = (int16_t)(acc[n + 1] + (int)d - (int)(d * before));
        }
    }
}
static const uint8_t *fa_find(const fa_font *f, char ch)
{
    for (unsigned i = 0; f->chars[i]; ++i) if (f->chars[i] == ch) return f->data + f->start[i];
#ifdef FALA_CHECK
    if (ch != ' ') { extern void fala_missing(char); fala_missing(ch); }
#endif
    return 0;
}
static __attribute__((noinline)) void fa_shape(const uint8_t *g, float x, float base, float unit, uint16_t color)
{
    /* Bounds from the points, then the strip in as many passes as the pool needs. */
    int left = (int)(x - 2.0f), width = (int)(((float)g[0] + 16.0f) * unit) + 5;
    if (width > 240) width = 240;
    int rows = FA_POOL / width;
    for (int top = fa_target.y0; top < fa_target.y1; top += rows) {
        fa_acc_w = width; fa_acc_h = fa_min(rows, fa_target.y1 - top);
        memset(fa_acc, 0, (size_t)(fa_acc_w * fa_acc_h) * sizeof *fa_acc);
        const uint8_t *p = g + 2;
        for (unsigned contour = g[1]; contour; --contour) {
            unsigned n = *p++;
            const uint8_t *on = p, *xy = p + (n + 7U) / 8U;
            p = xy + n * 2U;
            float ox = x - (float)left - 10.0f * unit, oy = base + 50.0f * unit - (float)top;
#define FA_X(i) (ox + unit * (float)xy[(i) * 2U])
#define FA_Y(i) (oy - unit * (float)xy[(i) * 2U + 1U])
#define FA_ON(i) ((on[(i) >> 3] >> ((i) & 7U)) & 1U)
            /* The table always starts a contour on the curve. */
            float px = FA_X(0), py = FA_Y(0);
            for (unsigned i = 1; i <= n; ++i) {
                unsigned a = i % n;
                float qx = FA_X(a), qy = FA_Y(a);
                if (FA_ON(a)) { fa_edge(px, py, qx, qy); px = qx; py = qy; continue; }
                unsigned b = (a + 1U) % n;
                float ex = FA_X(b), ey = FA_Y(b);
                if (FA_ON(b)) ++i; else { ex = (qx + ex) * 0.5f; ey = (qy + ey) * 0.5f; }
                unsigned steps = unit > 0.2f ? 5U : 3U;
                float lx = px, ly = py;
                for (unsigned s = 1; s <= steps; ++s) {
                    float t = (float)s / (float)steps, m = 1.0f - t;
                    float nx = m * m * px + 2.0f * m * t * qx + t * t * ex, ny = m * m * py + 2.0f * m * t * qy + t * t * ey;
                    fa_edge(lx, ly, nx, ny);
                    lx = nx; ly = ny;
                }
                px = ex; py = ey;
            }
        }
        for (int r = 0; r < fa_acc_h; ++r) {
            uint16_t *out = fa_row(top + r);
            int sum = 0;
            for (int c = 0; c < fa_acc_w; ++c) {
                sum += fa_acc[r * fa_acc_w + c];
                int a = ((sum < 0 ? -sum : sum) + 4) >> 3, at = left + c;
                if (a && at >= fa_target.x0 && at < fa_target.x1) out[at] = fa_mix(out[at], color, (unsigned)fa_min(a, 32));
            }
        }
    }
}
static int fa_width(const fa_font *f, int size, const char *s)
{
    int units = 0;
    for (; *s; ++s) { const uint8_t *g = fa_find(f, *s); units += g ? g[0] : 48; }
    return (units * size + 100) / 200;
}
/* align 0 left, 1 centre, 2 right. y is the baseline. */
FA_FN void fa_text(const fa_font *f, int size, int x, int y, const char *s, uint16_t color, int align)
{
    int w = fa_width(f, size, s);
    if (align) x -= align == 1 ? w / 2 : w;
    if (fa_skip(x - 1, y - size * 4 / 5, w + 3, size * 21 / 20)) return;
    float unit = (float)size / 200.0f, at = (float)x;
    for (; *s; ++s) {
        const uint8_t *g = fa_find(f, *s);
        if (g && at < (float)fa_target.x1 && at + (float)(g[0] + 16) * unit >= (float)fa_target.x0) fa_shape(g, at, (float)y, unit, color);
        at += (g ? (float)g[0] : 48.0f) * unit;
    }
}
/* An icon fills a size x size square whose top left corner is x, y. */
FA_FN void fa_icon(char icon, int x, int y, int size, uint16_t color)
{
    if (fa_skip(x, y, size, size)) return;
    const uint8_t *g = fa_find(&fa_icons, icon);
    if (g) fa_shape(g, (float)x, (float)(y + size), (float)size / 200.0f, color);
}
/* "DARK MATTER" to "Dark matter". Kept as they are: text that already has small
 * letters, words without a vowel (BPM, CH), letters beside a digit (K1) and a
 * letter on its own (PRELUDE IN C). */
FA_FN void fa_nice(char *out, const char *in, unsigned size)
{
    unsigned n = 0, start = 0, first = 1, vowel = 0, small = 0;
    for (; in[n] && n + 1U < size; ++n) small |= in[n] >= 'a' && in[n] <= 'z';
    for (n = 0;; ++n) {
        char c = n + 1U < size ? in[n] : 0;
        if (c >= 'A' && c <= 'Z') { vowel |= c == 'A' || c == 'E' || c == 'I' || c == 'O' || c == 'U' || c == 'Y'; continue; }
        /* The word is start..n. */
        unsigned keep = small || !vowel || (c >= '0' && c <= '9');
        for (unsigned i = start; i < n; ++i) out[i] = keep || (first && i == start) ? in[i] : (char)(in[i] + 32);
        if (n > start) first = 0;
        if (!c) break;
        out[n] = c;
        if (c == ' ' && n && in[n - 1] == ' ') first = 1; /* a new part of the line */
        start = n + 1U; vowel = 0;
    }
    while (n && out[n - 1] == ' ') --n;
    out[n] = 0;
}
#endif
