/* SPDX-License-Identifier: GPL-3.0-only WITH GPL-3.0-linking-exception
 * FALA 240 - ready-made screen parts, on top of fala.h. Texts arrive in the
 * instrument's capitals and are shown in sentence case. */
#ifndef FALA_UI_H
#define FALA_UI_H
#include "fala.h"

/* Names use Asimovian; one with a letter that this app did not pack uses Hanken. */
static __attribute__((unused)) const fa_font *fa_face(const char *s)
{
    for (; *s; ++s) if (*s != ' ' && !strchr(fa_name.chars, *s)) return &fa_label;
    return &fa_name;
}
/* The yellow name bar, x 4 to 4 + w, y 4 to 48. right may be 0. */
static __attribute__((noinline, unused)) void fa_bar(int w, const char *name, const char *right)
{
    char line[32];
    fa_box(0, 0, w + 8, 50, 0, FA_INK);
    fa_box(4, 4, w, 44, 14, FA_YELLOW);
    fa_nice(line, name, sizeof line);
    int room = w - 20 - (right ? fa_width(&fa_label, 20, right) + 8 : 0), size = 28;
    const fa_font *face = fa_face(line);
    if (face == &fa_label) size = 24;
    while (size > 18 && fa_width(face, size, line) > room) size -= 2;
    fa_text(face, size, 14, 36, line, FA_INK, 0);
    if (right) fa_text(&fa_label, 20, w - 6, 34, right, FA_INK, 2);
}
/* A message in the place of the name bar. */
static __attribute__((noinline, unused)) void fa_notice(const char *message)
{
    char line[40];
    fa_box(0, 0, 240, 50, 0, FA_INK);
    fa_box(4, 4, 232, 44, 14, FA_YELLOW);
    fa_nice(line, message, sizeof line);
    fa_text(&fa_label, fa_width(&fa_label, 20, line) > 216 ? 18 : 20, 120, 33, line, FA_INK, 1);
}
/* One of four knob fields, two by two at the foot: name left, value right. */
static __attribute__((noinline, unused)) void fa_chip(unsigned i, const char *label, const char *value, uint16_t color)
{
    int x = 4 + (int)(i & 1U) * 118, y = 174 + (int)(i >> 1) * 33;
    char line[16];
    fa_box(x, y, 114, 29, 0, FA_INK);
    fa_box(x, y, 114, 29, 10, color);
    fa_nice(line, label, sizeof line);
    if (!strcmp(value, "OFF")) value = "Off";
    int big = fa_width(&fa_label, 20, value) > 66 ? 18 : 20, room = 96 - fa_width(&fa_label, big, value);
    for (unsigned n = (unsigned)strlen(line); n && fa_width(&fa_label, 18, line) > room;) line[--n] = 0; /* cut the name, never the value */
    if (strlen(line) < 3U && strlen(label) > 2U) line[0] = 0;
    fa_text(&fa_label, 18, x + 9, y + 21, line, FA_INK, 0);
    fa_text(&fa_label, big, x + 106, y + 21, value, FA_INK, 2);
}
/* One of four list rows under the name bar. */
static __attribute__((noinline, unused)) void fa_list(unsigned i, const char *text, unsigned on, unsigned tick)
{
    int y = 52 + (int)i * 47;
    char line[24];
    fa_box(0, y, 224, 47, 0, FA_INK);
    if (on) fa_box(4, y, 218, 43, 14, FA_LIME);
    fa_nice(line, text, sizeof line);
    fa_text(&fa_label, 22, 16, y + 30, line, on ? FA_INK : FA_CREAM, 0);
    if (tick) fa_icon('v', 190, y + 11, 22, on ? FA_INK : FA_LIME);
}
static __attribute__((noinline, unused)) void fa_scroll(unsigned first, unsigned count)
{
    fa_box(226, 50, 14, 190, 0, FA_INK);
    if (count <= 4) return;
    fa_box(228, 52, 8, 184, 4, FA_SLATE);
    fa_box(228, 52 + (int)(first * 184U / count), 8, (int)(4U * 184U / count), 4, FA_CREAM);
}
/* A question that cannot be undone: key 1 does it, key 2 keeps things. */
static __attribute__((noinline, unused)) void fa_ask(const char *title, const char *what, const char *note, const char *yes, const char *no)
{
    char line[32];
    fa_box(0, 0, 240, 240, 0, FA_CORAL);
    fa_text(&fa_label, 30, 16, 46, title, FA_INK, 0);
    fa_nice(line, what, sizeof line);
    fa_text(&fa_label, 24, 16, 80, line, FA_INK, 0);
    fa_text(&fa_label, 18, 16, 112, note, FA_INK, 0);
    fa_box(8, 134, 224, 46, 16, FA_CREAM);
    fa_box(8, 186, 224, 46, 16, FA_INK);
    fa_text(&fa_label, 24, 24, 165, "1", FA_INK, 0);
    fa_text(&fa_label, 24, 120, 165, yes, FA_INK, 1);
    fa_text(&fa_label, 24, 24, 217, "2", FA_LIME, 0);
    fa_text(&fa_label, 24, 120, 217, no, FA_CREAM, 1);
}
#endif
