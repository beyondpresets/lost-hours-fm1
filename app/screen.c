/* SPDX-License-Identifier: GPL-3.0-only WITH GPL-3.0-linking-exception */
#include "instrument.h"
#include "fm_patch.h"
#include "version.h"
#include "fm1_engine_control.h"
#include <string.h>
/* FALA 240 colours; pages without their own Fala layout use them too. */
enum {
    BACK = 0x3165,   /* ink    #2f2d28 */
    PANEL = 0x5aca,  /* slate  #5e5b52 */
    TEXT = 0xffdd,   /* cream  #fffcf0 */
    ACCENT = 0xefcb, /* lime   #eefc57 */
    DIM = 0xd6b8,    /* grey   #d9d5c6 */
    GREEN = 0xefcb,
    AMBER = 0xfeab   /* yellow #fcd757 */
};
/* Compose the final pixels before touching the LCD. Sixteen rows cost 7,680
 * bytes; unchanged bands and unchanged horizontal margins are not transferred.
 * A page change never exposes the temporary background clear on the panel. */
enum { PAINT_ROWS = 16, PAINT_BANDS = FM1_SCREEN_HEIGHT / PAINT_ROWS };
_Static_assert(FM1_SCREEN_WIDTH * PAINT_ROWS <= FM1_SCREEN_DMA_PIXELS, "LCD band capacity");
static uint16_t paint_pixels[FM1_SCREEN_WIDTH * PAINT_ROWS];
static uint8_t paint_left[PAINT_BANDS], paint_right[PAINT_BANDS];
static unsigned paint_rendering, paint_top, paint_next, paint_x, paint_end;
static uint32_t paint_priority;
static struct fm1_ble_status frame_ble;
static struct fm1_bluetooth_status frame_radio;
static unsigned frame_radio_flags, frame_radio_role;
static void paint_mark(unsigned x, unsigned y, unsigned w, unsigned h)
{
    for (unsigned b = y / PAINT_ROWS; b <= (y + h - 1) / PAINT_ROWS; ++b) {
        paint_priority |= 1U << b;
        if (x < paint_left[b]) paint_left[b] = (uint8_t)x;
        if (x + w > paint_right[b]) paint_right[b] = (uint8_t)(x + w);
    }
}
/* Many LCD pages share this bounded fill; keep a single native copy. */
static __attribute__((noinline)) void paint_fill(unsigned x, unsigned y, unsigned w, unsigned h, uint16_t color)
{
    if (!w || !h || x >= FM1_SCREEN_WIDTH || y >= FM1_SCREEN_HEIGHT) return;
    if (w > FM1_SCREEN_WIDTH - x) w = FM1_SCREEN_WIDTH - x;
    if (h > FM1_SCREEN_HEIGHT - y) h = FM1_SCREEN_HEIGHT - y;
    if (!paint_rendering) { paint_mark(x, y, w, h); return; }
    if (x >= paint_end || x + w <= paint_x) return;
    unsigned right = x + w < paint_end ? x + w : paint_end;
    if (x < paint_x) x = paint_x;
    unsigned first = y < paint_top ? paint_top : y;
    unsigned end = y + h < paint_top + PAINT_ROWS ? y + h : paint_top + PAINT_ROWS;
    for (unsigned row = first; row < end; ++row)
        for (unsigned col = x; col < right; ++col)
            paint_pixels[(row - paint_top) * (paint_end - paint_x) + col - paint_x] = color;
}
#define FA_MARKING (!paint_rendering)
#define FA_MARK paint_mark
#include "fala/fala_ui.h"
/* Eight tracks stay visible on HOME. SEQ maps the sixteen white keys to one
 * quarter of the 64-step pattern. All drawing and edits run on app_control. */
enum { OVERVIEW, STEPS, FM_EDIT, FM_ENV, FM_LFO, TONE_EDIT, MIX, BLE, PROJECT, NAME, EFFECTS, SOURCE, ACTIONS, STEP_EDIT, RHYTHM, FM_QUICK, PRESET_BROWSER, ARP_EDIT, STARTUP, HLV, FILES };
enum { OCT_DOWN, OCT_UP, FX, SCL, ENV, LFO, EDIT, GLO, HOME, SAVE, ARP, SEQ, PLAY, REC };
#define BUTTON(b) (1U << (b))
/* HYPNOTIC MIKE ARRANGE page (hlv.inc). */
struct groove_view;
static void hlv_init(void);
static unsigned hlv_box_active(void);
static void hlv_draw(const struct groove_view v[8]);
static const uint16_t colors[8] = {FA_CORAL, FA_YELLOW, FA_ORANGE, FA_CREAM, FA_CORAL, FA_YELLOW, FA_ORANGE, FA_CREAM};
static const uint8_t white_keys[16] = {0, 2, 4, 6, 7, 9, 11, 12, 14, 16, 18, 19, 21, 23, 24, 26};
/* FM1 EDIT key IDs 15,17,19,22,24,27,29,31,34,36 minus 14. */
static const uint8_t edit_keys[10] = {1, 3, 5, 8, 10, 13, 15, 17, 20, 22};
static const struct fm_page {
    const char *title, *label[4];
    uint8_t parameter[4], per_operator;
} fm_pages[] = {
    /* Preserve the FM edit page and knob order. */
    {"TUNING", {"DETUNE", "COARSE", "FINE", "LEVEL"}, {20, 18, 19, 16}, 1},
    {"OP RATES", {"RATE 1", "RATE 2", "RATE 3", "RATE 4"}, {0, 1, 2, 3}, 1},
    {"OP LEVELS", {"LEVEL 1", "LEVEL 2", "LEVEL 3", "LEVEL 4"}, {4, 5, 6, 7}, 1},
    {"SENS/OSC", {"AM SENS", "VELOC", "MODE", ""}, {14, 15, 17, 255}, 1},
    {"SCALING", {"L DEPTH", "R DEPTH", "BREAKPT", ""}, {9, 10, 8, 255}, 1},
    {"CURVES", {"L CURVE", "R CURVE", "RATE SC", ""}, {11, 12, 13, 255}, 1},
    {"PITCH RATES", {"RATE 1", "RATE 2", "RATE 3", "RATE 4"}, {126, 127, 128, 129}, 0},
    {"PITCH LEVELS", {"LEVEL 1", "LEVEL 2", "LEVEL 3", "LEVEL 4"}, {130, 131, 132, 133}, 0},
    {"COMMON", {"ALG", "FEEDB", "OSC", "TRANS"}, {134, 135, 136, 144}, 0},
    {"LFO wave", {"WAVE", "SPEED", "P mod", "A mod"}, {142, 137, 139, 140}, 0},
    {"LFO mod", {"DELAY", "P SENS", "SYNC", "OSC"}, {138, 143, 141, 136}, 0}};
static const char *const source_names[] = {"DX7 FM", "BASS 303", "DRUM 808", "PSG", "PLUCK", "SAMPLER"};
static const char *const actions[] = {"STEP DETAILS", "RHYTHM / RECORD", "COPY STEP", "COPY PAGE", "COPY TRACK",
    "PASTE STEP", "PASTE PAGE", "PASTE TRACK", "CLEAR STEP", "CLEAR PAGE", "CLEAR TRACK",
    "REPEAT TO 32", "REPEAT TO 48", "REPEAT TO 64", "UNDO / REDO", "COPY TIMBRE", "PASTE TIMBRE",
    "DX7 PATCH NAME", "STOP ALL / REWIND"};
enum { ACTION_COUNT = sizeof actions / sizeof actions[0] };
static unsigned source_preview, action, action_confirm, tone_clip_ready;
static struct groove_preset tone_clip;
static uint32_t midi_seen[8], midi_until[8];
static uint8_t midi_active[8];
static unsigned track, cursor, selected_note = 60, drum, writing, page, fm_group, op;
static unsigned music_page, subpage_return, project_return, rec_before_press, effects_page;
static unsigned seq_page, arp_page;
static unsigned boot_active, boot_phase;
static uint32_t boot_started;
static unsigned rec_down, rec_used;
static uint32_t rec_ms;
static int octave;
/* The editor cursor and the visible playback page are independent. Manual
 * paging/editing pins the view; SEQ resumes follow without moving the cursor. */
static unsigned step_follow = 1, transport_seen;
static const char *notice;
static uint32_t notice_until;
static char master_notice[24];
static unsigned step_first(const struct groove_view *v)
{
    return ((step_follow && v->playing ? v->play_step : cursor) % v->sequence_length) & ~15U;
}
static uint8_t operator_page[GROOVE_TRACKS][8], operator_selected[GROOVE_TRACKS],
    lfo_page[GROOVE_TRACKS];
static uint8_t tone_pages[GROOVE_TRACKS][GROOVE_PADS + 1], drum_parts[GROOVE_TRACKS];
static uint32_t operator_time[6], operator_held, operator_long;
static uint8_t key_note[27], key_track[27], retry_reset;
static uint32_t previous_buttons, previous_keys, blocked_keys, frame_ms, glo_ms;
static uint32_t project_keys; /* Held Play pitches across a project remapping. */
static uint32_t encoder_time[7];
static int8_t encoder_direction[7];
static uint8_t encoder_speed[7];
static unsigned glo_down, glo_used, ble_device, ble_was_linked, ble_view, ble_action;
static int ble_result, source_result;
static unsigned ble_forget, ble_stage, ble_seconds;
static uint32_t ble_stage_since;
static uint32_t health_output;
static uint32_t health_at, health_underruns, health_dropped, health_adapted, health_dma;
static int project_result;
static unsigned project_reload, project_operation;
static unsigned project_slot, project_factory, name_cursor;
static unsigned preset_slot, preset_bank, preset_loaded;
static unsigned preset_current_slot, preset_current_bank;
static uint32_t preset_project_revision;
static unsigned advanced_edit, edit_down, edit_long;
static uint32_t edit_ms;
static unsigned seq_down;
static uint32_t seq_ms;
static unsigned arp_down, arp_long;
static uint32_t arp_ms;
static char project_stored[13];
static int project_stored_result;
static uint32_t project_drawn_revision;
/* The four names of the list on screen. */
static char preset_names[4][13];
static void project_refresh(void)
{
    if (project_factory) {
        const char *name = groove_factory_name(project_slot);
        memset(project_stored, ' ', 12);
        if (name) memcpy(project_stored, name, strlen(name));
        project_stored[12] = 0;
        project_stored_result = name ? 0 : GROOVE_PROJECT_INVALID;
    } else project_stored_result = groove_project_info(project_slot, project_stored);
    project_drawn_revision = groove_project_revision();
}
static void preset_refresh(void)
{
    for (unsigned i = 0; i < 4; ++i) {
        project_slot = (preset_slot & ~3U) + i; project_factory = preset_bank;
        project_refresh();
        memcpy(preset_names[i], project_stored_result ? "-           " : project_stored, 13);
    }
    project_slot = preset_slot;
    project_factory = preset_bank;
    project_refresh();
}
static char edit_character(char old, int delta)
{
    static const char alphabet[] = " ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-";
    unsigned at = 0;
    if (old >= 'a' && old <= 'z')
        old = (char)(old - 'a' + 'A');
    for (unsigned i = 0; i < sizeof alphabet - 1; ++i)
        if (alphabet[i] == old)
            at = i;
    int n = (int)sizeof alphabet - 1;
    return alphabet[((int)at + delta % n + n) % n];
}
struct draw_cache {
    unsigned shown_page;
    uint32_t header_cache, title_cache, middle_cache, hint_cache, hold_cache, seq_cache;
    uint32_t foot_cache[4], row_cache[8], middle_shape, cell_cache[8][16], tile_cache[16];
    unsigned meter_cache[8];
    uint32_t hlv[16]; /* HYPNOTIC MIKE ARRANGE page, see hlv.inc */
};
static struct draw_cache saved_cache, band_cache, *cache = &saved_cache;
static uint32_t led_cache;
static uint16_t button_led_cache;
static struct groove_view frame_views[GROOVE_TRACKS];
static uint8_t frame_step_notes[16], frame_effects[4];
static uint8_t frame_patch[156];
static struct groove_fm_controls frame_controls;
static struct fm1_ble_device frame_devices[FM1_BLE_MAX_DEVICES];
static uint32_t frame_time;

/* Share frequently used control helpers instead of repeating their bodies
 * in every editor. These run at panel rate, outside the audio/scan paths. */
static __attribute__((noinline)) int clamp(int value, int low, int high)
{
    return value < low ? low : value > high ? high : value;
}
static void move_step(const struct groove_view *view, int delta, int pages)
{
    if (step_follow && view->playing) cursor = view->play_step;
    if (pages) cursor = (unsigned)clamp((int)(cursor / 16) + pages, 0,
        (int)view->sequence_length / 16 - 1) * 16 + (cursor & 15U);
    cursor = (unsigned)clamp((int)cursor + delta, 0, (int)view->sequence_length - 1);
    step_follow = 0;
}
static unsigned navigation_mode(void)
{
    return page == FILES || page == PROJECT || page == PRESET_BROWSER || page == MIX || page == NAME ||
        (page >= SOURCE && page <= RHYTHM) || (page == STEPS && !writing) || glo_down;
}
static unsigned encoder_active(const int16_t values[7])
{
    for (unsigned i = 0; i < 7; ++i)
        if (values[i])
            return 1;
    return 0;
}
static void read_encoders(const struct fm1_controls *controls, uint32_t now, unsigned boundary)
{
    /* Apply the first detent immediately. A continuing fast turn accelerates
     * only continuous parameters; page/option selectors retain raw detents.
     * Reversal, a pause or a new control context returns to fine adjustment. */
    if (boundary) memset(encoder_direction, 0, sizeof encoder_direction);
    for (unsigned i = 0; i < 7; ++i) {
        int direction = (controls->encoders[i] > 0) - (controls->encoders[i] < 0);
        if (!direction) continue;
        encoder_speed[i] = direction == encoder_direction[i] && now - encoder_time[i] <= 40U
            ? (uint8_t)clamp(encoder_speed[i] + 1, 1, 4) : 1;
        encoder_direction[i] = (int8_t)direction;
        encoder_time[i] = now;
    }
}
#ifdef FM1_HOST_TEST
static unsigned web_fine;
void groove_screen_web_fine(unsigned fine) { web_fine = fine; }
#endif
static int fm_encoder_delta(unsigned encoder, int16_t value)
{
#ifdef FM1_HOST_TEST
    if (web_fine) return value;
#endif
    int amount = value < 0 ? -(int)value : value;
    int gain = amount < 2 ? 1 : amount < 4 ? 2 : amount == 4 ? 3 : 4;
    if (gain < encoder_speed[encoder]) gain = encoder_speed[encoder];
    return value * gain;
}
static unsigned parameter_page(unsigned value)
{
    return value == FM_ENV || value == FM_LFO || value == EFFECTS;
}
static void open_subpage(unsigned target)
{
    if (page == target) page = subpage_return;
    else {
        if (!parameter_page(page)) subpage_return = page;
        page = target;
    }
}
static int post(uint8_t command, uint8_t a, uint8_t b, unsigned bytes)
{
    const uint8_t message[3] = {command, a, b};
    if (!groove_midi_local(message, bytes))
        return 1;
    retry_reset = 1;
    return 0;
}
/* Reuse the formatter across panel fields instead of duplicating it at every call. */
static __attribute__((noinline)) void decimal(char out[12], int value, unsigned digits)
{
    unsigned n = value < 0 ? (unsigned)-value : (unsigned)value, length;
    /* All displayed values are within -24..300; minimum width is optional. */
    length = 1;
    for (unsigned v = n; v >= 10; v /= 10)
        ++length;
    if (length < digits)
        length = digits;
    unsigned start = value < 0;
    if (start)
        out[0] = '-';
    out[start + length] = 0;
    while (length) {
        out[start + --length] = (char)('0' + n % 10);
        n /= 10;
    }
}
static void note_name(unsigned note, char out[12])
{
    static const char names[] = "CCDDEFFGGAAB";
    static const uint16_t sharps = (1U << 1) | (1U << 3) | (1U << 6) | (1U << 8) | (1U << 10);
    unsigned pitch = note % 12, n = 1;
    out[0] = names[pitch];
    if (sharps & (1U << pitch))
        out[n++] = '#';
    char oct[12];
    decimal(oct, (int)(note / 12) - 1, 1);
    strcpy(out + n, oct);
}
static uint32_t signature(uint32_t seed, const void *bytes, unsigned n)
{
    const uint8_t *p = bytes;
    for (unsigned i = 0; i < n; ++i)
        seed = seed * 33U + p[i];
    return seed;
}
#ifdef FM1_HOST_TEST
static char web_knobs[4][2][16];
#endif
static void knob_note(unsigned col, const char *label, const char *value)
{
    (void)col; (void)label; (void)value;
#ifdef FM1_HOST_TEST
    if (col < 4) {
        memset(web_knobs[col], 0, sizeof web_knobs[col]);
        unsigned n = (unsigned)strlen(label); if (n > 15) n = 15;
        memcpy(web_knobs[col][0], label, n);
        n = (unsigned)strlen(value); if (n > 15) n = 15;
        memcpy(web_knobs[col][1], value, n);
    }
#endif
}
static __attribute__((noinline)) void knob(unsigned col, const char *label, const char *value, uint16_t color)
{
    (void)color;
    knob_note(col, label, value);
    unsigned y = 174 + (col >> 1) * 33;
    if (paint_rendering && (y >= paint_top + PAINT_ROWS || y + 29 <= paint_top)) return;
    uint32_t sig = signature(signature(col, label, (unsigned)strlen(label)), value, (unsigned)strlen(value));
    if (cache->foot_cache[col] == sig) return;
    cache->foot_cache[col] = sig;
    fa_chip(col, label, value, label[0] ? FA_CREAM : FA_SLATE);
}
static void step_knob(unsigned col, unsigned bank)
{
    static const char *const labels[] = {"VELO", "GATE", "PROB", "CHORD", "TIE", "LOCK", "VALUE", "NOTE"};
    unsigned setting = bank * 4 + col, v = groove_step_setting(track, cursor, setting);
    char value[12];
    if (setting == 1) { decimal(value, v ? v == 15 ? 100 : (v * 100 + 8) / 16 : 50, 1); strcat(value, "%"); }
    else if (setting == 2) { decimal(value, v ? (v * 100 + 4) / 8 : 100, 1); strcat(value, "%"); }
    else if (setting == 3) strcpy(value, groove_sequence_chord_name(v));
    else if (setting == 4) strcpy(value, v ? "ON" : "OFF");
    else if (setting == 5 && !v) strcpy(value, "OFF");
    else if (setting < 7) decimal(value, v, 1);
    else note_name(frame_views[track].step.note, value);
    if (groove_pad_count(track) && (setting == 1 || setting == 3 || setting == 4 || setting == 7)) strcpy(value, "--");
    knob(col, labels[setting], value, colors[col]);
}
static void step_adjust(unsigned bank, const int16_t *encoders, uint32_t now)
{
    for (unsigned i = 0; i < 4; ++i) if (encoders[2 + i]) {
        unsigned setting = bank * 4 + i;
        if (setting < 7) {
            if (groove_step_setting_edit(track, cursor, setting, encoders[2 + i])) {
                notice = "TABLE FULL"; notice_until = now + 2000U;
            }
        } else if (!groove_pad_count(track)) {
            struct groove_view v = {0}; groove_get_view(track, cursor, &v);
            groove_sequence_edit(track, cursor, (unsigned)clamp((int)v.step.note + encoders[2 + i], 0, 127), v.step.velocity);
        }
    }
}
static void sequence_length_adjust(int delta)
{
    if (!delta) return;
    struct groove_view v = {0}; groove_get_view(track, cursor, &v);
    unsigned length = (unsigned)clamp((int)(v.next_length / 16) + delta, 1, 4) * 16U;
    groove_sequence_length_set(track, length);
    cursor %= groove_sequence_length(track);
}
static unsigned fm_parameter(unsigned col)
{
    const struct fm_page *p = &fm_pages[fm_group];
    if (p->parameter[col] == 255)
        return 255;
    return p->parameter[col] + (p->per_operator ? (5 - op) * 21 : 0);
}
static unsigned tone_part(void) { return groove_pad_count(track) != 0 ? drum_parts[track] : 0; }
static unsigned tone_slot(void)
{
    return groove_pad_count(track) != 0 ? 1U + drum_parts[track] : 0;
}
/* ENV exposes each engine's actual time/shape controls, without changing
 * its synthesis model. A missing knob is blank rather than a dummy ADSR. */
static unsigned tone_parameter(unsigned col)
{
    unsigned type = groove_source_type(track);
    if (page != FM_ENV) return tone_pages[track][tone_slot()] * 4U + col;
    static const uint8_t bass[] = {BASS303_ENVMOD, BASS303_DECAY, BASS303_ACCDEC, BASS303_CUTOFF};
    static const uint8_t pluck[] = {0, 3, 1, 255};
    static const uint8_t sample[] = {2, 3, 255, 255};
    if (type == GROOVE_303) return bass[col];
    if (type == GROOVE_PSG) return col ? 255 : 3;
    if (type == GROOVE_PLUCK) return pluck[col];
    if (type == GROOVE_SAMPLE) return sample[col];
    const char *name = col == 0 ? "Decay" : col == 1 ? "Attack" : col == 2 ? "Tone" : "Tune";
    for (unsigned i = 0; i < groove_tone_count(track, tone_part()); ++i) {
        const fm1_param_t *p = groove_tone_parameter(track, tone_part(), i);
        if (p && !strcmp(p->name, name)) return i;
    }
    return 255;
}
static void tone_label(unsigned parameter, unsigned value, const fm1_param_t *p, char out[12])
{
    unsigned type = groove_source_type(track);
    if (p->names)
        strcpy(out, p->names[value]);
    else
        decimal(out,
                (int)value - (((type == GROOVE_PSG || type == GROOVE_PLUCK) && parameter == 2) ||
                                      (type == GROOVE_SAMPLE && parameter == 1)
                                  ? 24
                                  : 0),
                1);
}
static const uint8_t algorithms[32][12] = {
    {0x20, 0x00, 0x21, 0x00, 0x30, 0x00, 0x31, 0x00, 0x32, 0x00, 0x33, 0x01}, /* 1 */
    {0x20, 0x00, 0x21, 0x01, 0x30, 0x00, 0x31, 0x00, 0x32, 0x00, 0x33, 0x00}, /* 2 */
    {0x20, 0x00, 0x21, 0x00, 0x22, 0x00, 0x30, 0x00, 0x31, 0x00, 0x32, 0x01}, /* 3 */
    {0x20, 0x00, 0x21, 0x00, 0x22, 0x00, 0x30, 0x00, 0x31, 0x00, 0x32, 0x03}, /* 4 */
    {0x10, 0x00, 0x11, 0x00, 0x20, 0x00, 0x21, 0x00, 0x30, 0x00, 0x31, 0x01}, /* 5 */
    {0x10, 0x00, 0x11, 0x00, 0x20, 0x00, 0x21, 0x00, 0x30, 0x00, 0x31, 0x02}, /* 6 */
    {0x20, 0x00, 0x21, 0x00, 0x30, 0x00, 0x31, 0x00, 0x41, 0x10, 0x42, 0x01}, /* 7 */
    {0x20, 0x00, 0x21, 0x00, 0x30, 0x00, 0x31, 0x01, 0x41, 0x10, 0x42, 0x00}, /* 8 */
    {0x20, 0x00, 0x21, 0x01, 0x30, 0x00, 0x31, 0x00, 0x41, 0x10, 0x42, 0x00}, /* 9 */
    {0x20, 0x00, 0x21, 0x00, 0x22, 0x01, 0x30, 0x00, 0x31, 0x00, 0x41, 0x10}, /* 10 */
    {0x20, 0x00, 0x21, 0x00, 0x22, 0x00, 0x30, 0x00, 0x31, 0x00, 0x41, 0x11}, /* 11 */
    {0x10, 0x00, 0x11, 0x01, 0x30, 0x00, 0x21, 0x20, 0x31, 0x00, 0x41, 0x10}, /* 12 */
    {0x10, 0x00, 0x11, 0x00, 0x30, 0x00, 0x21, 0x20, 0x31, 0x00, 0x41, 0x11}, /* 13 */
    {0x20, 0x00, 0x21, 0x00, 0x30, 0x00, 0x31, 0x00, 0x32, 0x00, 0x42, 0x11}, /* 14 */
    {0x20, 0x00, 0x21, 0x01, 0x30, 0x00, 0x31, 0x00, 0x32, 0x00, 0x42, 0x10}, /* 15 */
    {0x20, 0x00, 0x11, 0x20, 0x21, 0x00, 0x22, 0x00, 0x31, 0x10, 0x32, 0x01}, /* 16 */
    {0x20, 0x00, 0x11, 0x21, 0x21, 0x00, 0x22, 0x00, 0x31, 0x10, 0x32, 0x00}, /* 17 */
    {0x20, 0x00, 0x11, 0x20, 0x21, 0x01, 0x31, 0x10, 0x32, 0x00, 0x33, 0x00}, /* 18 */
    {0x10, 0x00, 0x11, 0x00, 0x12, 0x00, 0x20, 0x00, 0x30, 0x00, 0x21, 0x31}, /* 19 */
    {0x10, 0x00, 0x20, 0x00, 0x11, 0x31, 0x30, 0x00, 0x31, 0x00, 0x41, 0x10}, /* 20 */
    {0x10, 0x00, 0x20, 0x00, 0x11, 0x31, 0x30, 0x00, 0x40, 0x00, 0x31, 0x30}, /* 21 */
    {0x10, 0x00, 0x11, 0x00, 0x20, 0x00, 0x30, 0x00, 0x40, 0x00, 0x21, 0x41}, /* 22 */
    {0x10, 0x00, 0x20, 0x00, 0x21, 0x00, 0x30, 0x00, 0x40, 0x00, 0x31, 0x31}, /* 23 */
    {0x10, 0x00, 0x20, 0x00, 0x30, 0x00, 0x40, 0x00, 0x50, 0x00, 0x31, 0x41}, /* 24 */
    {0x10, 0x00, 0x20, 0x00, 0x30, 0x00, 0x40, 0x00, 0x50, 0x00, 0x41, 0x31}, /* 25 */
    {0x10, 0x00, 0x20, 0x00, 0x21, 0x00, 0x30, 0x00, 0x31, 0x00, 0x41, 0x11}, /* 26 */
    {0x10, 0x00, 0x20, 0x00, 0x21, 0x01, 0x30, 0x00, 0x31, 0x00, 0x41, 0x10}, /* 27 */
    {0x20, 0x00, 0x21, 0x00, 0x30, 0x00, 0x31, 0x00, 0x32, 0x01, 0x40, 0x10}, /* 28 */
    {0x10, 0x00, 0x20, 0x00, 0x30, 0x00, 0x31, 0x00, 0x40, 0x00, 0x41, 0x01}, /* 29 */
    {0x10, 0x00, 0x20, 0x00, 0x30, 0x00, 0x31, 0x00, 0x32, 0x01, 0x40, 0x00}, /* 30 */
    {0x10, 0x00, 0x20, 0x00, 0x30, 0x00, 0x40, 0x00, 0x50, 0x00, 0x51, 0x01}, /* 31 */
    {0x00, 0x00, 0x10, 0x00, 0x20, 0x00, 0x30, 0x00, 0x40, 0x00, 0x50, 0x01}, /* 32 */
};
#include "fala/fala_pages.inc"
/* The mixer: one liquid column per track. Muted is grey with a cross, solo is lime. */
static __attribute__((noinline)) void mix_draw(const struct groove_view v[8])
{
    static const fa_look normal = {FA_CORAL, FA_YELLOW, FA_CREAM, 9, 3, 4, 5}, solo = {FA_LIME, FA_ORANGE, FA_CREAM, 9, 3, 4, 5},
                         mute = {FA_GREY, FA_GREY, FA_GREY, 9, 3, 4, 5};
    enum { COUNT = 8, STEP = COUNT > 4 ? 29 : 59, WIDE = STEP - 4, LEFT = COUNT > 4 ? 6 : 4 };
    if (paint_rendering) paint_fill(0, 0, 240, 240, BACK);
    if (cache->title_cache != track) {
        cache->title_cache = track;
        char value[12];
        value[0] = (char)('1' + track); value[1] = 0;
        fa_bar(232, "MIXER", value);
    }
    for (unsigned t = 0; t < COUNT; ++t) {
        uint32_t sig = v[t].muted | ((uint32_t)v[t].solo << 1) | ((uint32_t)v[t].volume << 2) | ((uint32_t)(t == track) << 10);
        if (sig == cache->tile_cache[t]) continue;
        cache->tile_cache[t] = sig;
        int x = LEFT + (int)t * STEP;
        paint_fill((unsigned)x, 52, WIDE, 188, BACK);
        fa_rect cut = {x, 206, WIDE, 24};
        fa_tank(x, 52, WIDE, 180, 228 - (int)(v[t].volume * 160U / 127U), v[t].muted ? &mute : v[t].solo ? &solo : &normal, &cut, 1);
        if (v[t].muted) fa_icon('x', x + WIDE / 2 - 9, 66, 18, FA_INK);
        fa_text(&fa_label, 18, x + WIDE / 2, 224, (char[2]){(char)('1' + t), 0}, FA_INK, 1);
        if (t == track) fa_box(x + 3, 235, WIDE - 6, 4, 2, FA_LIME);
    }
}
static __attribute__((noinline)) void preset_draw(void)
{
    unsigned first = preset_slot & ~3U;
    char right[8];
    decimal(right, (int)preset_slot + 1, 1); strcat(right, "/16");
    uint32_t sig = signature(preset_slot | (preset_bank << 8), preset_names, sizeof preset_names);
    sig = signature(sig, &project_result, sizeof project_result);
    if (cache->middle_cache == sig) return;
    cache->middle_cache = sig;
    paint_fill(0, 0, 240, 240, BACK);
    fa_bar(232, project_result == GROOVE_PROJECT_EMPTY ? "EMPTY SLOT" : project_result ? "LOAD FAILED" : preset_bank ? "TEMPLATES" : "LOAD", right);
    for (unsigned i = 0; i < 4; ++i) {
        char line[20];
        decimal(line, (int)(first + i) + 1, 1); strcat(line, "  "); strcat(line, preset_names[i]);
        fa_list(i, line, first + i == preset_slot, 0);
    }
    fa_scroll(first, 16);
}
static int hlv_leds(const struct groove_view *v); /* hlv.inc: the LED show */
static void hlv_menu_draw(void); /* hlv.inc: the SAVE menu */
static void leds(const struct groove_view *v, unsigned visible)
{
    if (visible == HLV && v->playing && !writing && hlv_leds(frame_views)) return;
    uint32_t bits = 0;
    unsigned first = step_first(v), blink = (frame_time / 250U) & 1U;
    if (visible == STEPS && !writing) {
        uint64_t lane =
            groove_pad_count(track) != 0 ? groove_drum_steps(track, drum) : v->active_steps;
        for (unsigned i = 0; i < 16; ++i)
            if ((lane >> (first + i)) & 1U)
                bits |= 1U << white_keys[i];
        if (v->playing && (v->play_step & ~15U) == first)
            bits ^= 1U << white_keys[v->play_step & 15U];
    } else if (visible == PRESET_BROWSER) {
        bits = 1U << white_keys[preset_slot];
    } else if (visible == MIX) {
        for (unsigned t = 0; t < 8; ++t) {
            if (frame_views[t].muted)
                bits |= 1U << white_keys[t];
            if (frame_views[t].solo)
                bits |= 1U << white_keys[t + 8];
        }
    } else
        for (unsigned key = 0; key < 27; ++key)
            if (key_note[key] != 0xff)
                bits |= 1U << key;
    if (visible == FM_EDIT) {
        for (unsigned i = 0; i < 10; ++i) bits &= ~(1U << edit_keys[i]);
        for (unsigned i = 0; i < 6; ++i)
            if (!(frame_controls.operators & (1U << i))) bits |= 1U << edit_keys[i];
        if (op < 8) {
            bits &= ~(1U << edit_keys[op]);
            if (!blink) bits |= 1U << edit_keys[op];
        }
        bits |= 1U << edit_keys[frame_controls.mono ? 8 : 9];
    } else if (visible == TONE_EDIT && v->type == GROOVE_303) {
        bits &= ~((1U << edit_keys[8]) | (1U << edit_keys[9]));
        bits |= 1U << edit_keys[v->mono ? 8 : 9];
    }
    uint32_t changed = bits ^ led_cache;
    for (unsigned key = 0; key < 27; ++key)
        if (changed & (1U << key))
            fm1_led_set(key + 14, (bits >> key) & 1U);
    led_cache = bits;
    unsigned step_pages = visible == STEPS || visible == ACTIONS;
    bits = ((step_pages ? first > 0 : octave < 0) << OCT_DOWN)
        | ((step_pages ? first + 16 < v->sequence_length : octave > 0) << OCT_UP)
        | ((0) << HOME) | ((visible == EFFECTS) << FX)
        | ((groove_arp_enabled(track) != 0) << ARP)
        | ((visible == FM_EDIT && (fm_group == 4 || fm_group == 5)) << SCL)
        | ((visible == STEPS || visible == ACTIONS || visible == STEP_EDIT || visible == RHYTHM || visible == HLV) << SEQ)
        | ((writing != 0) << REC)
        | ((v->playing != 0) << PLAY) | ((visible == MIX) << GLO)
        | ((visible == FM_EDIT || visible == TONE_EDIT || visible == FM_QUICK || visible == STEP_EDIT) << EDIT)
        | ((visible == FM_ENV) << ENV) | ((visible == FM_LFO) << LFO)
        | ((visible == PROJECT || visible == FILES || visible == SOURCE || (visible == ACTIONS && action_confirm)) << SAVE);
    changed = bits ^ button_led_cache;
    for (unsigned key = 0; key < 14; ++key)
        if (changed & (1U << key)) fm1_led_set(key, (bits >> key) & 1U);
    button_led_cache = (uint16_t)bits;
}
#ifndef FM1_HOST_TEST
/* HYPNOTIC MIKE has no Bluetooth page, but the SDK build check requires the runtime
 * entry points to stay linked: keep them referenced. */
static void (*const ble_keep[])(void) = {
    (void (*)(void))fm1_ble_set_role, (void (*)(void))fm1_ble_scan, (void (*)(void))fm1_ble_connect,
    (void (*)(void))fm1_ble_disconnect, (void (*)(void))fm1_ble_get_status, (void (*)(void))fm1_ble_get_device,
    (void (*)(void))fm1_bluetooth_configure, (void (*)(void))fm1_bluetooth_get_status};
static void (*const *volatile ble_keep_ref)(void);
#endif
/* The start screen stays for about 3 s. Any key skips. */
#define BOOT_MS 2920U
/* Mesh vertex: a 40 px grid, every other row shifted, jittered by a hash. */
static __attribute__((noinline, cold, minsize)) void boot_draw(void)
{
    /* The Fala start screen: octopus, app name, community, version. */
    if (cache->title_cache == 0) return;
    cache->title_cache = 0;
    paint_fill(0, 0, 240, 240, FA_LIME);
    fa_icon('o', 53, 8, 134, FA_INK);
    fa_text(&fa_name, 34, 120, 172, "Lost Hours", FA_INK, 1);
    fa_text(&fa_label, 20, 120, 200, "Beyond Presets", FA_INK, 1);
    fa_text(&fa_label, 18, 120, 226, LH_VERSION, FA_INK, 1);
}
static void draw_page_body(const struct fm1_ble_status *ble)
{
    (void)ble; /* HYPNOTIC MIKE has no Bluetooth page */
    unsigned visible = boot_active ? STARTUP : glo_down && glo_used ? MIX : page;
    if (visible != cache->shown_page) {
        cache->shown_page = visible;
        paint_fill(0, 0, 240, 240, BACK);
                cache->header_cache = cache->title_cache = cache->middle_cache = cache->hint_cache = cache->hold_cache = cache->seq_cache = ~0U;
        memset(cache->foot_cache, 0xff, sizeof cache->foot_cache);
        memset(cache->row_cache, 0xff, sizeof cache->row_cache);
        memset(cache->cell_cache, 0xff, sizeof cache->cell_cache);
        memset(cache->tile_cache, 0xff, sizeof cache->tile_cache);
        memset(cache->meter_cache, 0xff, sizeof cache->meter_cache);
        memset(cache->hlv, 0xff, sizeof cache->hlv);
    }
    if (visible == STARTUP) { boot_draw(); return; }
    const struct groove_view *views = frame_views, *v = &views[track];
    if (!paint_rendering) leds(v, visible);
    if (visible == MIX) {
        for (unsigned i = 0; i < 4; ++i) {
            unsigned t = (track & ~3U) + i;
            char label[8] = "TRACK 1", value[12];
            label[6] = (char)('1' + t); decimal(value, views[t].volume, 1);
            knob_note(i, label, value);
        }
        mix_draw(views);
        return;
    }
    if (visible == HLV) {
        hlv_draw(views);
        return;
    }
    if (visible == PRESET_BROWSER) {
        preset_draw();
        return;
    }
    if (visible == FILES) {
        hlv_menu_draw();
        return;
    }
    if (visible == PROJECT) { project_draw(); return; }
    if (visible == NAME) { name_draw(); return; }
    if (visible == SOURCE || visible == ACTIONS) { pg_menu(visible == SOURCE); return; }
    if (visible == ARP_EDIT) { pg_arp(v); return; }
    if (visible == EFFECTS) { effects_draw(v); return; }
    if (visible == FM_LFO && v->type != GROOVE_DX7) { track_lfo_draw(v); return; }
    const uint8_t *patch = frame_patch;
    const struct groove_fm_controls controls = frame_controls;
    if (visible == TONE_EDIT || (visible == FM_ENV && v->type != GROOVE_DX7)) pg_tone(patch, v);
    else if (visible == STEPS) { pg_bar(pg_title(visible), v); pg_steps(v); }
    else if (visible == FM_QUICK) {
        char title[16];
        memcpy(title, patch + 145, 10); title[10] = 0;
        pg_bar(title, v);
        uint32_t sig = patch[134] | ((uint32_t)controls.operators << 5) | (1U << 25);
        if (pg_dirty(&cache->middle_cache, sig, PG_TOP, PG_H)) { paint_fill(0, PG_TOP, 240, PG_H, BACK); pg_algorithm(patch[134], controls.operators); }
        static const char *const labels[] = {"ALGO", "FEEDB", "TRANS", "LEVEL"};
        int values[] = {patch[134] + 1, patch[135], (int)patch[144] - 24, v->volume};
        for (unsigned i = 0; i < 4; ++i) { char value[12]; decimal(value, values[i], 1); knob(i, labels[i], value, 0); }
        return;
    } else { pg_bar(pg_title(visible), v); pg_fm(patch, &controls); }
    /* Lower controls cannot intersect an upper LCD band. Avoid formatting
     * their labels and querying the engine once for every unrelated band. */
    if (paint_rendering && paint_top + PAINT_ROWS <= 184) return;
    for (unsigned col = 0; col < 4; ++col) {
        char value[12];
        const char *label;
        uint16_t color = colors[col];
        if (visible == STEPS && (seq_page == 1 || seq_page == 3)) {
            step_knob(col, seq_page == 3); continue;
        } else if (visible == STEPS && seq_page == 2) {
            static const char *const labels[] = {"SWING", "CLICK", "COUNT", "LENGTH"};
            static const char *const clicks[] = {"OFF", "REC", "ON"};
            label = labels[col];
            if (!col) { decimal(value, groove_sequence_setting(0), 1); strcat(value, "%"); }
            else if (col == 1) strcpy(value, clicks[groove_sequence_setting(1)]);
            else if (col == 2) strcpy(value, groove_sequence_setting(2) ? "1 BAR" : "OFF");
            else decimal(value, v->next_length, 1);
        } else if (visible == STEPS && seq_page == 4) {
            static const char *const labels[] = {"CLOCK", "BPM", "LENGTH", "FROM"};
            label = labels[col];
            if (!col) strcpy(value, v->clock_mode ? "MIDI" : "INT");
            else if (col == 1) {
                if (v->clock_mode) {
                    label = "BPM";
                    if (v->tempo) decimal(value, v->tempo, 1);
                    else strcpy(value, v->clock_state == GROOVE_CLOCK_LOST ? "LOST" : "WAIT");
                }
                else decimal(value, v->tempo, 1);
            } else if (col == 2) decimal(value, v->next_length, 1);
            else { static const char *const sources[] = {"AUTO", "USB", "BLE", "DIN"}; strcpy(value, sources[groove_midi_setting(track,6)]); }
        } else if (visible == STEPS && seq_page == 7) {
            static const char *const roles[] = {"Normal", "Play", "Off"};
            label = col == 0 ? "ROLE" : col == 1 ? "IN CH" : "";
            if (!col) strcpy(value,roles[groove_track_role(track)]);
            else if (col == 1) decimal(value,groove_midi_input_channel(track)+1,1);
            else value[0] = 0;
        } else if (visible == STEPS && seq_page >= 5) {
            static const uint8_t parameters[2][4] = {{0,1,2,4},{3,5,7,8}};
            static const char *const labels[2][4] = {{"PLAY", "OUT CH", "OUT", "KEYS"}, {"LOCAL", "CLOCK", "THRU", "TO"}};
            static const char *const modes[] = {"Local", "Both", "MIDI"};
            static const char *const ports[] = {"OFF", "DIN", "USB", "DIN+USB", "BLE", "DIN+BLE", "USB+BLE", "ALL"};
            static const char *const sources[] = {"DIN", "USB", "BLE"};
            unsigned parameter = parameters[seq_page - 5][col], setting = groove_midi_setting(track,parameter);
            label = labels[seq_page - 5][col];
            if (!parameter) strcpy(value,modes[setting]);
            else if (parameter == 1) decimal(value,setting + 1,1);
            else if (parameter == 2 || parameter == 8) strcpy(value,ports[setting]);
            else if (parameter == 7) strcpy(value,sources[setting]);
            else strcpy(value,setting ? "ON" : "OFF");
        } else if (visible == MIX) {
            unsigned t = (track & ~3U) + col;
            static const char *const labels[8] = {"TRACK 1", "TRACK 2", "TRACK 3", "TRACK 4",
                                                  "TRACK 5", "TRACK 6", "TRACK 7", "TRACK 8"};
            label = labels[t];
            color = colors[t];
            decimal(value, views[t].volume, 1);
        } else if (visible == TONE_EDIT || (visible == FM_ENV && v->type != GROOVE_DX7)) {
            unsigned parameter = tone_parameter(col);
            const fm1_param_t *p = groove_tone_parameter(track, tone_part(), parameter);
            label = p ? p->name : "";
            if (!p)
                value[0] = 0;
            else
                tone_label(parameter, patch[parameter], p, value);
        } else if (visible == FM_ENV) {
            static const char *const labels[] = {"ATTACK", "DECAY", "SUSTAIN", "RELEASE"};
            label = labels[col];
            decimal(value, controls.envelope[col], 1);
        } else if (visible == FM_EDIT || visible == FM_LFO) {
            unsigned parameter = fm_parameter(col);
            label = fm_pages[fm_group].label[col];
            if (parameter == 255)
                value[0] = 0;
            else if (parameter < 126 && parameter % 21 == 17)
                strcpy(value, patch[parameter] ? "FIXED" : "RATIO");
            else if (parameter == 136 || parameter == 141)
                strcpy(value, patch[parameter] ? "ON" : "OFF");
            else if (parameter < 126 && parameter % 21 == 20)
                decimal(value, (int)patch[parameter] - 7, 1);
            else if (parameter < 126 && parameter % 21 == 8)
                note_name(patch[parameter] + 9, value);
            else if (parameter < 126 && (parameter % 21 == 11 || parameter % 21 == 12)) {
                static const char *const curves[] = {"-LN", "-EX", "+EX", "+LN"};
                strcpy(value, curves[patch[parameter] & 3]);
            } else if (parameter == 142) {
                static const char *const waves[] = {"TRI", "SAWDN", "SAWUP", "SQR", "SINE", "S/H"};
                strcpy(value, waves[patch[parameter] % 6]);
            } else
                decimal(value,
                        patch[parameter] + (parameter == 134   ? 1
                                            : parameter == 144 ? -24
                                                               : 0),
                        1);
        } else {
            static const char *const labels[4] = {"LEVEL", "STEP", "NOTE", "BPM"};
            label = labels[col];
            if (col == 0)
                decimal(value, v->volume, 1);
            else if (col == 1 && 0) {
                label = "SOURCE";
                strcpy(value, source_names[v->type]);
            } else if (col == (0 ? 2U : 1U)) {
                label = 1 && step_follow && v->playing ? "PLAY" : "STEP";
                decimal(value, step_follow && v->playing ? v->play_step + 1U : cursor + 1U, 2);
            } else if (col == 2 && groove_pad_count(track) != 0) {
                label = v->type == GROOVE_SAMPLE ? "SLOT" : "DRUM";
                decimal(value, drum + 1, 2);
            } else if (col == 2)
                note_name(selected_note, value);
            else if (v->clock_mode) {
                label = "MIDI";
                if (!v->tempo)
                    strcpy(value, v->clock_state == GROOVE_CLOCK_LOST ? "LOST" : "WAIT");
                else
                    decimal(value, v->tempo, 1);
            } else
                decimal(value, v->tempo, 1);
        }
        knob(col, label, value, color);
    }
}
static void draw_page(const struct fm1_ble_status *ble)
{
    draw_page_body(ble);
    if (boot_active || (paint_rendering && paint_top >= 52)) return;
    uint32_t since = 0;
    unsigned active = 1;
    if (glo_down && !glo_used) since = glo_ms;
    else if (edit_down && !edit_long) since = edit_ms;
    else if (arp_down && !arp_long) since = arp_ms;
    else if (seq_down) since = seq_ms;
    else active = 0;
    unsigned width = active ? (unsigned)clamp((int)(frame_time - since), 0, 600) * 224U / 600U : 0;
    if (cache->hold_cache == width) return;
    cache->hold_cache = width;
    if (!paint_rendering) paint_mark(8, 49, 224, 2);
    if (width) paint_fill(8, 49, width, 2, ACCENT);
}
static void draw(const struct fm1_ble_status *ble)
{
    unsigned visible = glo_down && glo_used ? MIX : page;
    frame_time = fm1_millis();
    if (boot_active) {
        boot_phase = (frame_time - boot_started) / 120U;
        if (boot_phase > 8) boot_phase = 8;
    }
    if (notice && (int32_t)(frame_time - notice_until) >= 0) notice = NULL;
    for (unsigned t = 0; t < 8; ++t) {
        unsigned n = groove_midi_activity(t);
        if (n != midi_seen[t]) { midi_seen[t] = n; midi_until[t] = frame_time + 120U; }
        midi_active[t] = (int32_t)(midi_until[t] - frame_time) > 0;
    }
    frame_ble = *ble;
    if (0) {
        fm1_bluetooth_get_status(&frame_radio);
        frame_radio_flags = groove_settings_radio_flags();
        frame_radio_role = groove_settings_role_value();
        memset(frame_devices, 0, sizeof frame_devices);
        for (unsigned i = 0; i < ble->count && i < FM1_BLE_MAX_DEVICES; ++i)
            fm1_ble_get_device(i, &frame_devices[i]);
    }
    for (unsigned t = 0; t < GROOVE_TRACKS; ++t)
        groove_get_view(t, cursor, &frame_views[t]);
    if (visible == STEPS) {
        unsigned first = step_first(&frame_views[track]);
        for (unsigned i = 0; i < 16; ++i) {
            struct groove_view cell = {0};
            groove_get_view(track, first + i, &cell);
            frame_step_notes[i] = cell.step.note;
        }
    }
    if (visible == EFFECTS) {
        groove_effects_get(frame_effects);
        if (!effects_page) {
            uint8_t sends[2]; groove_sends_get(track, sends);
            frame_effects[0] = (uint8_t)((sends[0] * 100U + 7U) / 15U);
            frame_effects[1] = (uint8_t)((sends[1] * 100U + 7U) / 15U);
            frame_effects[2] = frame_views[track].volume;
        }
    }
    memset(frame_patch, 0, sizeof frame_patch);
    memset(&frame_controls, 0, sizeof frame_controls);
    if (visible == TONE_EDIT || (visible == FM_ENV && groove_source_type(track) != GROOVE_DX7))
        groove_tone_copy(track, tone_part(), frame_patch);
    else if (visible == FM_LFO && groove_source_type(track) != GROOVE_DX7)
        groove_lfo_copy(track, frame_patch);
    else if ((visible >= FM_EDIT && visible <= FM_LFO) || visible == NAME || visible == FM_QUICK)
        groove_fm_copy(track, frame_patch, &frame_controls);
    /* Merge new damage with unfinished bands. Input can replace a pending
     * frame; no stale queue of old encoder positions needs to be displayed. */
    paint_priority = 0;
    cache = &saved_cache;
    draw_page(&frame_ble);
}
static void paint_flush(void)
{
    uint32_t started = fm1_millis();
    paint_rendering = 1;
    cache = &band_cache;
    for (unsigned visited = 0; visited < PAINT_BANDS; ++visited) {
        int pending = fm1_screen_pending();
        if (pending) {
            if (pending < 0) saved_cache.shown_page = ~0U;
            break;
        }
        unsigned band = paint_next;
        /* Fresh knob/key feedback goes ahead of the rest of a page repaint.
         * Rotate within that set so continuous motion cannot starve its text. */
        if (paint_priority)
            for (unsigned i = 0; i < PAINT_BANDS; ++i) {
                unsigned candidate = (paint_next + i) % PAINT_BANDS;
                if (paint_priority & (1U << candidate)) { band = candidate; break; }
            }
        paint_next = (band + 1U) % PAINT_BANDS;
        unsigned left = paint_left[band], width = paint_right[band] - left;
        if (left >= paint_right[band]) continue;
        paint_top = band * PAINT_ROWS;
        paint_x = left;
        paint_end = left + width;
        fa_target.px = paint_pixels;
        fa_target.x0 = (int)paint_x; fa_target.x1 = (int)paint_end;
        fa_target.y0 = (int)paint_top; fa_target.y1 = (int)(paint_top + PAINT_ROWS);
        memset(cache, 0xff, sizeof *cache);
        draw_page(&frame_ble);
        /* Rasterize directly into the tightly packed DMA rectangle. */
        if (fm1_screen_submit(left, paint_top, width, PAINT_ROWS,
                            paint_pixels, width * PAINT_ROWS)) {
            saved_cache.shown_page = ~0U; /* Retry the whole page after a transport error. */
            break;
        }
        paint_left[band] = FM1_SCREEN_WIDTH;
        paint_right[band] = 0;
        paint_priority &= ~(1U << band);
        /* The DMA borrows paint_pixels. The next iteration/poll must observe
         * completion before composing another band into that same buffer. */
        if (fm1_millis() - started >= 4U) break;
    }
    paint_rendering = 0;
    cache = &saved_cache;
}
static int release_keys_except(uint32_t keep)
{
    for (unsigned key = 0; key < 27; ++key)
        if (key_note[key] != 0xff && !(keep & (1U << key))) {
            if (!post((uint8_t)(0x80 + groove_midi_input_channel(key_track[key])), key_note[key], 0, 3))
                return 0;
            key_note[key] = 0xff;
            project_keys &= ~(1U << key);
        }
    return 1;
}
static int release_keys(void) { return release_keys_except(0); }
/* HOME and the list load immediately, including over unsaved edits.
 * Selecting a preset replaces the workspace without writing a project slot. */
static int preset_load(unsigned start, uint32_t now)
{
    project_result = preset_bank ? groove_factory_load(preset_slot) : groove_project_load_slot(preset_slot);
    if (project_result) { page = PRESET_BROWSER; return project_result; }
    unsigned channels = 0; uint32_t keep = 0;
    for (unsigned t = 0; t < GROOVE_TRACKS; ++t)
        if (groove_track_role(t) == GROOVE_TRACK_PLAY) channels |= 1U << groove_midi_input_channel(t);
    for (unsigned key = 0; key < 27; ++key)
        if (key_note[key] != 0xff && (channels & (1U << groove_midi_input_channel(key_track[key]))))
            keep |= 1U << key;
    /* A physical key can feed Normal and Play together. The project has
     * retired Normal voices; retain its original pitch until key release. */
    if (!release_keys_except(keep)) return -1;
    project_keys = keep;
    blocked_keys |= previous_keys & ~keep;
    preset_loaded = 1;
    preset_project_revision = groove_project_revision();
    preset_current_slot = preset_slot; preset_current_bank = preset_bank;
    writing = cursor = drum = advanced_edit = 0; step_follow = 1;
    memset(operator_page, 0, sizeof operator_page);
    memset(operator_selected, 0, sizeof operator_selected);
    memset(lfo_page, 0, sizeof lfo_page);
    memset(tone_pages, 0, sizeof tone_pages);
    memset(drum_parts, 0, sizeof drum_parts);
    selected_note = groove_pad_count(track) ? groove_pad_note(track, 0) : 60;
    page = music_page = HLV;
    notice = start ? "PRESET LOADED" : "PRESET LOADED";
    notice_until = now + 2000U;
    if (start) {
        struct groove_view view = {0}; groove_get_view(track, cursor, &view);
        /* A live Play session keeps its transport during project replacement.
         * Sending Start again would rewind that clock and restart its ARP. */
        if (!view.playing && !post(0xfa, 0, 0, 1)) return -1;
    }
    return 0;
}
static void toggle_step(unsigned step)
{
    struct groove_view v = {0};
    groove_get_view(track, step, &v);
    unsigned enabled =
        groove_pad_count(track) != 0 ? (v.step.drums & (1U << drum)) != 0 : v.step.velocity != 0;
    if (!groove_pad_count(track) && enabled) selected_note = v.step.note;
    groove_sequence_edit(track, step, selected_note, enabled ? 0 : 100);
    cursor = step;
    step_follow = 0;
    if (page != TONE_EDIT && groove_pad_count(track)) drum_parts[track] = (uint8_t)drum;
}
void groove_screen_init(void)
{
    track = cursor = drum = writing = fm_group = op = 0;
    hlv_init();
#ifndef FM1_HOST_TEST
    ble_keep_ref = ble_keep;
#endif
    page = music_page = HLV; /* HYPNOTIC MIKE opens on ARRANGE. */
    subpage_return = project_return = HLV; rec_before_press = OVERVIEW;
    rec_down = rec_used = 0;
    selected_note = 60;
    step_follow = 1;
    transport_seen = 0;
    notice = NULL;
    octave = 0;
    source_preview = action = action_confirm = tone_clip_ready = 0;
    seq_page = arp_page = 0;
    memset(midi_seen, 0, sizeof midi_seen);
    memset(midi_until, 0, sizeof midi_until);
    previous_buttons = previous_keys = blocked_keys = retry_reset = 0;
    glo_down = glo_used = ble_device = ble_was_linked = ble_view = ble_action = 0;
    ble_result = source_result = 0;
    ble_forget = ble_stage = ble_seconds = 0;
    ble_stage_since = fm1_millis();
    struct fm1_engine_stats health;
    fm1_engine_stats_read(&health);
    health_output = groove_midi_dropped();
    health_at = fm1_millis(); health_underruns = health.underruns; health_dropped = health.midi_dropped;
    struct fm1_audio_stats dma;
    fm1_audio_stats_read(&dma);
    health_dma = dma.overruns; health_adapted = 0;
    project_result = 0;
    project_reload = project_operation = 0;
    project_slot = project_factory = name_cursor = 0;
    preset_slot = preset_loaded = 0;
    preset_bank = 1;
    preset_current_slot = 0; preset_current_bank = 1;
    advanced_edit = edit_down = edit_long = 0;
    seq_down = 0;
    arp_down = arp_long = 0;
    memset(project_stored, 0, sizeof project_stored);
    cache->shown_page = ~0U;
    led_cache = button_led_cache = 0;
    memset(key_note, 0xff, sizeof key_note); project_keys = 0;
    memset(operator_page, 0, sizeof operator_page);
    memset(operator_selected, 0, sizeof operator_selected);
    memset(lfo_page, 0, sizeof lfo_page);
    memset(tone_pages, 0, sizeof tone_pages);
    memset(drum_parts, 0, sizeof drum_parts);
    operator_held = operator_long = 0;
    memset(paint_left, FM1_SCREEN_WIDTH, sizeof paint_left);
    memset(paint_right, 0, sizeof paint_right);
    paint_next = paint_rendering = paint_priority = 0;
    memset(encoder_direction, 0, sizeof encoder_direction);
    memset(encoder_speed, 0, sizeof encoder_speed);
    fm1_controls_init();
    for (unsigned key = 0; key < 41; ++key) fm1_led_set(key, 0);
    fm1_screen_init();
    boot_started = fm1_millis();
    boot_active = 1;
    struct fm1_ble_status ble = {0};
    fm1_ble_get_status(&ble);
    draw(&ble);
    paint_flush();
    frame_ms = fm1_millis();
}
static void select_track(int delta)
{
    unsigned before = track;
    track = (unsigned)clamp((int)track + delta, 0, 7);
    if (page == FM_QUICK && groove_source_type(track) != GROOVE_DX7) page = TONE_EDIT;
    if (page == TONE_EDIT && !advanced_edit && groove_source_type(track) == GROOVE_DX7) page = FM_QUICK;
    if ((groove_source_type(track) != GROOVE_DX7 && page == FM_EDIT) ||
        (groove_source_type(track) == GROOVE_DX7 && page == TONE_EDIT)) page = HLV;
    if (before != track) {
        cursor %= groove_sequence_length(track);
        cache->middle_cache = ~0U; source_result = 0;
        drum = drum_parts[track] < groove_pad_count(track) ? drum_parts[track] : 0;
        if (!groove_pad_count(track) && groove_pad_count(before)) selected_note = 60;
    }
    if (groove_pad_count(track)) {
        drum %= groove_pad_count(track);
        selected_note = groove_pad_note(track, drum);
    }
}
void groove_screen_tap(uint32_t now)
{
    int bpm = groove_tempo_tap(now);
    notice = bpm < 0 ? "TAP: EXT CLOCK" : bpm ? "TAP TEMPO APPLIED" : "TAP / HOME+SEQ";
    notice_until = now + 1500U;
}
#include "hlv.inc"
static int apply_controls(const struct fm1_controls *controls, uint32_t now,
                          const struct fm1_ble_status *ble)
{
    uint32_t pressed = controls->buttons & ~previous_buttons;
    uint32_t old_keys = previous_keys, key_down = controls->keys & ~old_keys;
    unsigned play_handled = 0;
    previous_buttons = controls->buttons;
    previous_keys = controls->keys;
    blocked_keys &= controls->keys;
    if (pressed || encoder_active(controls->encoders)) notice = NULL;
    if (retry_reset) {
        blocked_keys = controls->keys;
        if (!post(0xff, 0, 0, 1))
            return 0;
        retry_reset = 0;
        memset(key_note, 0xff, sizeof key_note); project_keys = 0;
    }
    unsigned old_page = page, old_mode = navigation_mode();
    unsigned arp_tap = arp_down && !(controls->buttons & BUTTON(ARP)) && !arp_long;
    if (!(controls->buttons & BUTTON(ARP))) arp_down = arp_long = 0;
    if (pressed & BUTTON(ARP)) {
        arp_down = 1; arp_long = 0; arp_ms = now;
    }
    if (!(controls->buttons & BUTTON(EDIT))) edit_down = edit_long = 0;
    if (!(controls->buttons & BUTTON(SEQ))) seq_down = 0;
    if (pressed & BUTTON(SEQ)) {
        seq_down = 1; seq_ms = now;
    }
    if (0 || page == STEPS || page == HLV) music_page = page;
    if (pressed & BUTTON(REC)) rec_before_press = writing;
    /* HOME defers REC until release so REC+SELECT never starts a take.
     * A held gesture preserves the previous recording state. */
    if ((pressed & BUTTON(REC)) && 0 && !glo_down &&
        !(controls->buttons & ~BUTTON(REC))) {
        rec_down = 1; rec_used = 0; rec_ms = now;
    }
    if (rec_down) {
        if (1 || (pressed & ~BUTTON(REC))) rec_down = 0;
        else if (!(controls->buttons & BUTTON(REC))) {
            if (!rec_used && now - rec_ms < 600U) writing ^= 1U;
            rec_down = 0;
        } else {
            pressed &= ~BUTTON(REC);
            if (controls->encoders[0]) {
                rec_used = 1;
                if (now - rec_ms >= 600U) {
                    cursor = (unsigned)clamp((int)cursor + controls->encoders[0], 0,
                        (int)groove_sequence_length(track) - 1);
                    groove_edit_seek(track, cursor);
                    step_follow = 0;
                }
                goto controls_done;
            }
        }
    }
    /* Emergency stop has the same meaning in every modal page. */
    if ((controls->buttons & (BUTTON(HOME) | BUTTON(PLAY))) ==
            (BUTTON(HOME) | BUTTON(PLAY)) && (pressed & (BUTTON(HOME) | BUTTON(PLAY)))) {
        blocked_keys |= controls->keys;
        if (!post(0xff, 0, 0, 1)) return 0;
        memset(key_note, 0xff, sizeof key_note); project_keys = 0;
        page = music_page = HLV;
        hlv_home_used = 1; /* the HOME release must not open the projects */
        writing = glo_down = glo_used = project_reload = edit_down = edit_long = 0;
        arp_down = arp_long = seq_down = rec_down = 0;
        groove_edit_record(0, track, cursor);
        return 1;
    }
    /* A project received over MIDI can replace the current instrument while
     * its editor is open. Leave editors that cannot apply to the new source. */
    if (page == NAME && groove_source_type(track) != GROOVE_DX7)
        page = HLV;
    /* HYPNOTIC MIKE: HOME+K1 changes the ARRANGE mode; a HOME tap opens the projects. */
    if (hlv_home_gesture(controls, pressed, now)) goto controls_done;
    /* HYPNOTIC MIKE: EDIT hold remaps USER knobs, EDIT+PLAY cancels. */
    if (hlv_edit_gesture(controls, pressed, now, &play_handled)) {
        /* EDIT + PRESETS on ARRANGE: change the track's engine (was on the old overview). */
        if (page == HLV && hlv_edit_down && controls->encoders[6]) {
            hlv_edit_used = 1;
            blocked_keys |= controls->keys;
            if (!release_keys()) return 0;
            source_preview = (unsigned)(((int)groove_source_type(track) + controls->encoders[6] % GROOVE_SOURCES +
                                         GROOVE_SOURCES) % GROOVE_SOURCES);
            source_result = 0;
            page = SOURCE;
            cache->shown_page = ~0U;
            operator_held = operator_long = 0;
        }
        goto controls_done;
    }
    if ((controls->buttons & (BUTTON(HOME) | BUTTON(SAVE))) == (BUTTON(HOME) | BUTTON(SAVE)) &&
        (pressed & (BUTTON(HOME) | BUTTON(SAVE)))) {
        int r = groove_edit_undo();
        notice = r ? "NO UNDO" : "UNDO / REDO";
        notice_until = now + 2000U;
        page = music_page;
        goto controls_done;
    }
    if ((pressed & BUTTON(SEQ)) && ((controls->buttons & BUTTON(HOME)) ||
        (page == EFFECTS && effects_page == 2 && controls->buttons == BUTTON(SEQ)))) {
        groove_screen_tap(now);
        seq_down = edit_down = 0;
        if (controls->buttons & BUTTON(HOME)) page = music_page;
        goto controls_done;
    }
    /* Keep the original HOME+PRESETS shortcut, including after HOME opens
     * the browser. A source replacement still requires an explicit SAVE. */
    if ((controls->buttons & BUTTON(HOME)) && controls->encoders[6] &&
        !(controls->buttons & BUTTON(PLAY))) {
        source_preview = (unsigned)((int)groove_source_type(track) +
            controls->encoders[6] % GROOVE_SOURCES + GROOVE_SOURCES) % GROOVE_SOURCES;
        page = SOURCE; source_result = 0;
        goto controls_done;
    }
    if ((controls->buttons & (BUTTON(SEQ) | BUTTON(EDIT))) == (BUTTON(SEQ) | BUTTON(EDIT)) &&
        (pressed & (BUTTON(SEQ) | BUTTON(EDIT)))) {
        if (!release_keys()) return 0;
        blocked_keys |= controls->keys;
        page = ACTIONS; action_confirm = 0; edit_down = seq_down = 0;
        goto controls_done;
    }
    if (seq_down && page == STEPS && now - seq_ms >= 600U) {
        page = ACTIONS; action_confirm = 0; seq_down = edit_down = 0;
        goto controls_done;
    }
    if (arp_down && !arp_long && now - arp_ms >= 600U) {
        arp_long = 1; if (page != ARP_EDIT) arp_page = 0; page = ARP_EDIT;
        goto controls_done;
    }
    /* Panel shortcuts precede modal editors. A menu must not swallow a
     * navigation key, transport control or the release of a held gesture. */
    if (glo_down && !(controls->buttons & BUTTON(GLO))) {
        unsigned tapped = !glo_used && now - glo_ms < 600U;
        glo_down = 0;
        blocked_keys |= controls->keys;
        if (tapped) page = page == MIX ? music_page : MIX;
    }
    if ((controls->buttons & (BUTTON(EDIT) | BUTTON(REC))) == (BUTTON(EDIT) | BUTTON(REC)) &&
        (pressed & (BUTTON(EDIT) | BUTTON(REC))) && groove_source_type(track) == GROOVE_DX7) {
        writing = rec_before_press;
        edit_down = glo_down = 0;
        page = NAME; name_cursor = 0;
        goto controls_done;
    }
    if (pressed & (BUTTON(HOME) | BUTTON(SEQ) | BUTTON(FX) | BUTTON(SCL) |
                   BUTTON(EDIT) | BUTTON(ENV) | BUTTON(LFO))) {
        glo_down = glo_used = 0;
        if (pressed & BUTTON(HOME)) {
            if (page == ACTIONS && action_confirm) action_confirm = 0;
            else if (0 && ble_forget == 1) ble_forget = 0;
            else page = HLV; /* HYPNOTIC MIKE: ARRANGE replaces the old overview; HOME+K1 is the mode slider */
        } else if (pressed & BUTTON(SEQ)) {
            /* SEQ alternates ARRANGE (HYPNOTIC MIKE) and the step editor. */
            if (page == HLV) { page = STEPS; seq_page = 0; step_follow = 1; cache->shown_page = ~0U; }
            else page = HLV;
        } else if (pressed & BUTTON(FX)) {
            if (page != EFFECTS) effects_page = 0;
            open_subpage(EFFECTS);
        } else if (pressed & BUTTON(SCL)) {
            if (groove_source_type(track) == GROOVE_DX7) {
                op = operator_selected[track] < 6 ? operator_selected[track] : 0;
                operator_selected[track] = (uint8_t)op;
                operator_page[track][op] = (uint8_t)(page == FM_EDIT && fm_group == 4 ? 5 : 4);
                fm_group = operator_page[track][op]; page = FM_EDIT;
            } else {
                advanced_edit = 1; page = TONE_EDIT;
                tone_pages[track][tone_slot()] = groove_source_type(track) == GROOVE_303 ? 1 : 0;
            }
        } else if (pressed & BUTTON(EDIT)) {
            unsigned edit = groove_source_type(track) == GROOVE_DX7 ? FM_QUICK : TONE_EDIT;
            edit_down = 1; edit_long = 0; edit_ms = now;
            page = page == FM_QUICK || page == FM_EDIT || page == edit ? music_page : edit;
            advanced_edit = 0;
            if (page == TONE_EDIT) tone_pages[track][tone_slot()] = 0;
            if (page == TONE_EDIT && groove_pad_count(track)) drum_parts[track] = (uint8_t)drum;
        } else if (pressed & BUTTON(ENV)) {
            if (groove_pad_count(track)) drum_parts[track] = (uint8_t)drum;
            open_subpage(FM_ENV);
        } else open_subpage(FM_LFO);
        goto controls_done;
    }
    if (edit_down && !edit_long && now - edit_ms >= 600U &&
        !(controls->buttons & (BUTTON(SEQ) | BUTTON(REC) | BUTTON(HOME)))) {
        edit_long = advanced_edit = 1;
        page = groove_source_type(track) == GROOVE_DX7 ? FM_EDIT : TONE_EDIT;
        goto controls_done;
    }
    if (arp_tap) {
        if (!release_keys()) return 0;
        blocked_keys |= controls->keys;
        groove_arp_set(track, !groove_arp_enabled(track));
        notice = groove_arp_enabled(track) ? "ARP ON" : "ARP OFF / LIVE KEYS";
        notice_until = now + 2000U;
    }
    if (pressed & BUTTON(REC)) {
        writing ^= 1U;
        glo_down = 0;
        if (writing && (0 || page == PROJECT || page == PRESET_BROWSER ||
                       page == MIX || page == NAME || (page >= SOURCE && page <= RHYTHM) ||
                       (page == STEPS && (seq_page == 1 || seq_page == 3)))) {
            page = STEPS; seq_page = 0; step_follow = 1;
        }
        goto controls_done;
    }
    if (page != STEPS && page != ACTIONS && page != HLV)
        octave = clamp(octave + !!(pressed & BUTTON(OCT_UP)) - !!(pressed & BUTTON(OCT_DOWN)), -2, 2);
    /* HYPNOTIC MIKE: SAVE opens the project menu (save, load project, load preset, new). */
    if ((pressed & BUTTON(SAVE)) && page != PROJECT && page != FILES &&
        page != SOURCE && page != ACTIONS) {
        hlv_menu_item = hlv_menu_confirm = 0; page = FILES;
        glo_down = 0;
        goto controls_done;
    }
    if (page == FILES) {
        hlv_menu_controls(pressed, key_down, now, controls->encoders[0] + controls->encoders[2] + controls->encoders[6]);
        goto controls_done;
    }
    if (pressed & BUTTON(GLO)) {
        glo_down = 1; glo_used = 0; glo_ms = now; blocked_keys |= old_keys;
    }
    if (glo_down || page == MIX) {
        if (glo_down && (now - glo_ms >= 600U || key_down || encoder_active(controls->encoders)))
            glo_used = 1;
        select_track(controls->encoders[0]);
        for (unsigned i = 0; i < 4; ++i)
            if (controls->encoders[2 + i])
                groove_control_edit((track & ~3U) + i, 0, controls->encoders[2 + i], 0);
        for (unsigned i = 0; i < 16; ++i)
            if ((key_down & ~blocked_keys) & (1U << white_keys[i]))
                groove_mix_toggle(i & 7U, i >= 8);
        goto controls_done;
    }
    if (page == HLV) {
        hlv_mute(pressed, controls->buttons, now);
        hlv_controls(controls, key_down & ~blocked_keys, now);
        goto controls_done;
    }
    if (0 && !glo_down && controls->encoders[6]) {
        int current = preset_loaded ? (int)preset_current_slot : controls->encoders[6] > 0 ? -1 : GROOVE_PROJECT_SLOTS;
        unsigned slot = (unsigned)clamp(current + controls->encoders[6],
                                        0, GROOVE_PROJECT_SLOTS - 1);
        if (!preset_loaded || slot != preset_current_slot) {
            struct groove_view view = {0}; groove_get_view(track, cursor, &view);
            preset_slot = slot; preset_bank = preset_current_bank; preset_refresh();
            preset_load(view.playing, now);
        }
        goto controls_done;
    }
    if (page == PRESET_BROWSER) {
        play_handled = 1;
        int delta = controls->encoders[0] + controls->encoders[6];
        unsigned bank = preset_bank; /* fixed: chosen in the SAVE menu */
        unsigned slot = (unsigned)clamp((int)preset_slot + delta, 0, GROOVE_PROJECT_SLOTS - 1);
        unsigned load = 0, start = 0;
        for (unsigned i = 0; i < 16; ++i)
            if ((key_down & ~blocked_keys) & (1U << white_keys[i])) {
                struct groove_view view = {0}; groove_get_view(track, cursor, &view);
                slot = i; load = 1; start = view.playing;
            }
        if (bank != preset_bank || slot != preset_slot) {
            preset_bank = bank; preset_slot = slot; project_result = 0;
            preset_refresh();
            struct groove_view view = {0}; groove_get_view(track, cursor, &view);
            load = 1; start = view.playing;
        }
        if (pressed & BUTTON(PLAY)) { load = 1; start = 1; }
        if (load) {
            preset_load(start, now);
            if (!(pressed & BUTTON(PLAY)) && !key_down) page = PRESET_BROWSER;
        }
        goto controls_done;
    }
    if (page == SOURCE) {
        int delta = controls->encoders[0] + controls->encoders[1] + controls->encoders[3] + controls->encoders[6];
        source_preview = (unsigned)((int)source_preview + delta % GROOVE_SOURCES + GROOVE_SOURCES) % GROOVE_SOURCES;
        if (pressed & BUTTON(SAVE)) {
            source_result = groove_source_set(track, source_preview);
            if (!source_result) {
                memset(tone_pages[track], 0, sizeof tone_pages[track]);
                drum_parts[track] = drum = 0;
                selected_note = groove_pad_count(track) ? groove_pad_note(track, 0) : 60;
                page = music_page;
            }
        }
        goto controls_done;
    }
    if (page == ACTIONS) {
        int move = controls->encoders[6] + controls->encoders[3];
        int paging = !!(pressed & BUTTON(OCT_UP)) - !!(pressed & BUTTON(OCT_DOWN));
        if (move || paging) {
            cursor = (unsigned)clamp((int)cursor + move + paging * 16, 0,
                                     (int)groove_sequence_length(track) - 1);
            step_follow = action_confirm = 0;
        }
        for (unsigned i = 0; i < 16; ++i)
            if ((key_down & ~blocked_keys) & (1U << white_keys[i])) {
                cursor = (cursor & ~15U) + i;
                step_follow = action_confirm = 0;
            }
        if (controls->encoders[0]) {
            action = (unsigned)clamp((int)action + controls->encoders[0], 0, ACTION_COUNT - 1);
            action_confirm = 0;
        }
        if (pressed & BUTTON(SAVE)) {
            int r = 0;
            unsigned operation = action;
            unsigned destructive = (action >= 7 && action <= 13) || action == 16;
            if (destructive && !action_confirm) { action_confirm = 1; goto controls_done; }
            action_confirm = 0;
            if (action <= 1) { page = STEPS; seq_page = action + 1; step_follow = 0; cache->shown_page = ~0U; }
            else if (action <= 4) {
                r = groove_edit_copy(track, cursor, action - 2);
                if (!r) action += 3; /* Select the matching paste command. */
            }
            else if (action <= 7) {
                unsigned wanted = action == 5 ? 1U : action == 6 ? 16U : 64U;
                r = groove_edit_clipboard_count() == wanted ? groove_edit_paste(track, cursor, action - 5) : -3;
            }
            else if (action <= 10) r = groove_edit_clear(track, cursor, action - 8);
            else if (action <= 13) r = groove_edit_repeat(track, (action - 9) * 16);
            else if (action == 14) r = groove_edit_undo();
            else if (action == 15) { r = groove_timbre_export(track, (uint8_t *)&tone_clip, sizeof tone_clip); tone_clip_ready = !r; }
            else if (action == 16) r = tone_clip_ready ? groove_timbre_import(track, (uint8_t *)&tone_clip, sizeof tone_clip) : -1;
            else if (action == 17) {
                if (groove_source_type(track) == GROOVE_DX7) { page = NAME; name_cursor = 0; }
                else r = -1;
            } else {
                if (!post(0xff, 0, 0, 1)) return 0;
                memset(key_note, 0xff, sizeof key_note); project_keys = 0; writing = 0; page = HLV;
            }
            notice = r == -3 ? "COPY FIRST"
                : r == -2 ? "CHORD LIMIT" : r ? "UNAVAILABLE"
                : operation == 2 ? "STEP COPIED"
                : operation == 3 ? "PAGE COPIED"
                : operation == 4 ? "TRACK COPIED"
                : operation == 5 ? "STEP PASTED"
                : operation == 6 ? "PAGE PASTED" : "DONE";
            notice_until = now + 2000U;
            cache->middle_cache = ~0U;
        }
        goto controls_done;
    }
    if (page == NAME) {
        name_cursor = (unsigned)clamp((int)name_cursor + controls->encoders[0], 0, 9);
        if (controls->encoders[2]) {
            uint8_t patch[156];
            if (!groove_fm_copy(track, patch, NULL))
                groove_fm_name_edit(track, name_cursor,
                    edit_character((char)patch[145 + name_cursor], controls->encoders[2]));
        }
    } else if (0) {
        if (encoder_active(controls->encoders)) ble_forget = 0;
        ble_action = (unsigned)clamp((int)ble_action + controls->encoders[6], 0, ble_view ? 3 : 1);
        if (!ble_view) {
            unsigned flags = groove_settings_radio_flags(), role = groove_settings_role_value();
            for (unsigned i = 0; i < 2; ++i) {
                int delta = controls->encoders[2 + i];
                if (delta > 0) flags |= 1U << i;
                else if (delta < 0) flags &= ~(1U << i);
            }
            if (controls->encoders[4]) {
                role = (unsigned)clamp((int)role + controls->encoders[4],
                                       FM1_BLE_PERIPHERAL, FM1_BLE_CENTRAL);
            }
            if (flags != groove_settings_radio_flags() || role != groove_settings_role_value())
                ble_result = groove_settings_radio(flags, role);
            if (controls->encoders[5])
                groove_settings_clock(controls->encoders[5] > 0 ? GROOVE_CLOCK_MIDI : GROOVE_CLOCK_INTERNAL);
            if (pressed & BUTTON(SAVE)) {
                if (ble_action) {
                    if (ble_forget != 1) ble_forget = 1;
                    else { ble_result = fm1_ble_forget_bonds(); ble_forget = ble_result ? 0 : 2; }
                } else if ((flags & (GROOVE_RADIO_ON | GROOVE_RADIO_MIDI)) ==
                    (GROOVE_RADIO_ON | GROOVE_RADIO_MIDI) && role == FM1_BLE_CENTRAL) {
                    ble_view = 1; ble_action = ble->count ? 0 : 1; ble_forget = 0;
                    if (ble->state == FM1_BLE_IDLE) ble_result = fm1_ble_scan();
                } else ble_result = -1;
            }
        } else {
            unsigned count = ble->count > FM1_BLE_MAX_DEVICES ? FM1_BLE_MAX_DEVICES : ble->count;
            ble_device = (unsigned)clamp((int)ble_device + controls->encoders[0], 0,
                                         count ? (int)count - 1 : 0);
            if (pressed & BUTTON(SAVE)) {
                if (!ble_action) ble_result = fm1_ble_connect(ble_device);
                else if (ble_action == 1) {
                    ble_result = fm1_ble_scan();
                    if (!ble_result) ble_device = 0;
                } else if (ble_action == 2) ble_result = fm1_ble_disconnect();
                else { ble_view = ble_action = ble_forget = 0; ble_result = 0; }
            }
        }
    } else {
        if (1) {
            unsigned tracks = 0 || page == STEPS || page == FM_QUICK || page == ARP_EDIT ||
                page == EFFECTS || page == FM_ENV || (page == FM_LFO && groove_source_type(track) != GROOVE_DX7) ||
                (page == TONE_EDIT && !advanced_edit);
            select_track(tracks ? controls->encoders[0] : 0);
            {
                if (0 && (controls->encoders[1] || controls->encoders[3])) {
                    /* Type and timbre are separate controls. Finish old note-offs
                     * before replacing the instance; held keys wait for release. */
                    blocked_keys |= controls->keys;
                    if (!release_keys())
                        return 0;
                    int type = (int)groove_source_type(track);
                    type = (type + (controls->encoders[1] + controls->encoders[3]) % GROOVE_SOURCES + GROOVE_SOURCES) %
                           GROOVE_SOURCES;
                    source_preview = (unsigned)type;
                    source_result = 0;
                    page = SOURCE;
                    cache->shown_page = ~0U;
                    operator_held = operator_long = 0;
                    goto controls_done;
                }
                int oct_delta = (int)((pressed >> OCT_UP) & 1U) - (int)((pressed >> OCT_DOWN) & 1U);
                if (page == STEPS) {
                    unsigned next = (unsigned)clamp((int)seq_page + controls->encoders[1], 0, 7);
                    struct groove_view v = {0}; groove_get_view(track, cursor, &v);
                    int move = controls->encoders[6] + (!next ? controls->encoders[3] : 0);
                    if (next != seq_page || move || oct_delta) {
                        move_step(&v, move, oct_delta);
                        if (move) writing = 0;
                    }
                    if (next != seq_page) { seq_page = next; cache->shown_page = ~0U; }
                    if (seq_page == 1 || seq_page == 3) step_adjust(seq_page == 3, controls->encoders, now);
                    else if (seq_page == 2) {
                        for (unsigned i = 0; i < 3; ++i) groove_sequence_setting_edit(i, controls->encoders[2 + i]);
                        sequence_length_adjust(controls->encoders[5]);
                    } else if (seq_page == 4) {
                        if (controls->encoders[2]) groove_settings_clock(controls->encoders[2] > 0
                            ? GROOVE_CLOCK_MIDI : GROOVE_CLOCK_INTERNAL);
                        groove_tempo_edit(controls->encoders[3]);
                        sequence_length_adjust(controls->encoders[4]);
                        groove_settings_midi(track,6,controls->encoders[5]);
                        if (controls->encoders[3] && groove_clock_mode()) {
                            notice = "EXT CLOCK"; notice_until = now + 2000U;
                        }
                    } else if (seq_page == 7) {
                        if (controls->encoders[2] || controls->encoders[3]) { blocked_keys |= controls->keys; if (!release_keys()) return 0; }
                        for (unsigned i=0;i<2;++i) if (controls->encoders[2+i]) {
                            int r=groove_settings_track(track,i,controls->encoders[2+i]);
                            notice=r ? "SETTING FAILED" : "NOTES RELEASED";
                            notice_until=now+1500U;
                        }
                    } else if (seq_page >= 5) {
                        static const uint8_t parameters[2][4] = {{0,1,2,4},{3,5,7,8}};
                        for (unsigned i = 0; i < 4; ++i) if (controls->encoders[2+i]) {
                            groove_settings_midi(track,parameters[seq_page-5][i],controls->encoders[2+i]);
                            notice = "NOTES RELEASED"; notice_until = now + 1500U;
                        }
                    }
                }
                if (page == ARP_EDIT) {
                    arp_page = (unsigned)clamp((int)arp_page + controls->encoders[1], 0, 1);
                    for (unsigned i = 0; i < 4; ++i) if (controls->encoders[2 + i]) {
                        if (arp_page) { if (i < 2) groove_arp_edit(track, i + 4, controls->encoders[2 + i]); }
                        else if (groove_pad_count(track) && i >= 2) {
                            notice = "MELODIC ONLY"; notice_until = now + 2000U;
                        } else groove_arp_edit(track, i, controls->encoders[2 + i]);
                    }
                } else if (page == NAME) {
                    name_cursor = (unsigned)clamp((int)name_cursor + controls->encoders[0], 0, 9);
                    if (controls->encoders[2]) {
                        uint8_t name_patch[156];
                        if (!groove_fm_copy(track, name_patch, NULL))
                            groove_fm_name_edit(track, name_cursor,
                                edit_character((char)name_patch[145 + name_cursor], controls->encoders[2]));
                    }
                } else if (page == FM_QUICK) {
                    static const uint8_t parameters[] = {134, 135, 144};
                    for (unsigned i = 0; i < 3; ++i) groove_fm_edit(track, parameters[i], controls->encoders[2 + i]);
                    groove_control_edit(track, 0, controls->encoders[5], 0);
                } else if (page == EFFECTS) {
                    unsigned next = (unsigned)clamp((int)effects_page + controls->encoders[6], 0, 2);
                    if (next != effects_page) { effects_page = next; cache->shown_page = ~0U; }
                    if (effects_page == 2) {
                        groove_effects_edit(4, controls->encoders[2]);
                        groove_effects_edit(1, controls->encoders[3]);
                        groove_tempo_edit(controls->encoders[4]);
                        groove_effects_edit(2, controls->encoders[5]);
                    } else if (effects_page) {
                        for (unsigned i = 0; i < 4; ++i)
                            groove_effects_edit(i, controls->encoders[2 + i]);
                    } else {
                        for (unsigned i = 0; i < 2; ++i)
                            groove_sends_edit(track, i, controls->encoders[2 + i]);
                        groove_control_edit(track, 0, controls->encoders[4], 0);
                        groove_effects_edit(3, controls->encoders[5]);
                    }
                } else if (page == FM_LFO && groove_source_type(track) != GROOVE_DX7) {
                    for (unsigned i = 0; i < 4; ++i)
                        groove_lfo_edit(track, i, i < 2 ? fm_encoder_delta(2 + i, controls->encoders[2 + i]) : controls->encoders[2 + i]);
                } else if (page == TONE_EDIT || (page == FM_ENV && groove_source_type(track) != GROOVE_DX7)) {
                    if (page == TONE_EDIT && groove_source_type(track) == GROOVE_303)
                        for (unsigned i = 8; i < 10; ++i)
                            if ((key_down & ~blocked_keys) & (1U << edit_keys[i]))
                                groove_mono_set(track, i == 8);
                    if (groove_pad_count(track) != 0) {
                        drum_parts[track] = (uint8_t)clamp(
                            (int)drum_parts[track] + controls->encoders[6], 0,
                            groove_source_type(track) == GROOVE_808 ? GROOVE_DRUMS - (page == FM_ENV)
                                                                    : groove_pad_count(track) - 1);
                        for (unsigned key = 0; key < 27; ++key)
                            if ((key_down & ~blocked_keys) & (1U << key)) {
                                int pad =
                                    groove_pad_index(track, groove_key_note(track, key, octave));
                                if (pad >= 0)
                                    drum_parts[track] = (uint8_t)pad;
                            }
                        if (drum_parts[track] < groove_pad_count(track)) {
                            drum = drum_parts[track];
                            selected_note = groove_pad_note(track, drum);
                        }
                    }
                    unsigned slot = tone_slot(), count = groove_tone_count(track, tone_part());
                    int direction = page == TONE_EDIT && advanced_edit ? (controls->encoders[0] > 0) - (controls->encoders[0] < 0) : 0;
                    if (!advanced_edit) tone_pages[track][slot] = 0;
                    tone_pages[track][slot] = (uint8_t)clamp(
                        (int)tone_pages[track][slot] + direction, 0, (int)((count - 1) / 4));
                    for (unsigned col = 0; col < 4; ++col)
                        if (controls->encoders[2 + col]) {
                            unsigned parameter = tone_parameter(col);
                            const fm1_param_t *p =
                                groove_tone_parameter(track, tone_part(), parameter);
                            if (p)
                                groove_tone_edit(
                                    track, tone_part(), parameter,
                                    p->names ? controls->encoders[2 + col]
                                             : fm_encoder_delta(2 + col, controls->encoders[2 + col]));
                        }
                } else if (page >= FM_EDIT && page <= FM_LFO) {
                    if (page == FM_EDIT) {
                        for (unsigned i = 0; i < 10; ++i) {
                            uint32_t bit = 1U << edit_keys[i];
                            if ((key_down & ~blocked_keys) & bit) {
                                if (i < 8)
                                    operator_selected[track] = (uint8_t)i;
                                else
                                    groove_mono_set(track, i == 8);
                                if (i < 6) {
                                    operator_time[i] = now;
                                    operator_held |= 1U << i;
                                    operator_long &= ~(1U << i);
                                }
                            }
                            if (i < 6) {
                                if (!(controls->keys & bit) || (blocked_keys & bit))
                                    operator_held &= ~(1U << i);
                                if ((operator_held & ~operator_long & (1U << i)) &&
                                    now - operator_time[i] >= 500U) {
                                    groove_operator_toggle(track, i);
                                    operator_long |= 1U << i;
                                }
                            }
                        }
                        op = operator_selected[track];
                        unsigned limit = op < 6 ? 5 : op == 6 ? 1 : 0;
                        int direction = (controls->encoders[0] > 0) - (controls->encoders[0] < 0);
                        operator_page[track][op] = (uint8_t)clamp(
                            (int)operator_page[track][op] + direction, 0, (int)limit);
                        fm_group = op < 6    ? operator_page[track][op]
                                   : op == 6 ? 6 + operator_page[track][op]
                                             : 8;
                    } else if (page == FM_LFO) {
                        lfo_page[track] =
                            (uint8_t)clamp((int)lfo_page[track] + controls->encoders[0], 0, 1);
                        fm_group = 9 + lfo_page[track];
                    }
                    for (unsigned col = 0; col < 4; ++col)
                        if (controls->encoders[2 + col]) {
                            if (page == FM_ENV)
                                groove_adsr_edit(track, col,
                                                 fm_encoder_delta(2 + col, controls->encoders[2 + col]));
                            else
                                groove_fm_edit(track, fm_parameter(col),
                                               fm_encoder_delta(2 + col, controls->encoders[2 + col]));
                        }
                } else if (page != STEPS || !seq_page) {
                    if (0) {
                        if (controls->encoders[4]) {
                            struct groove_view view = {0};
                            groove_get_view(track, cursor, &view);
                            move_step(&view, controls->encoders[4], 0);
                            if (writing) groove_edit_seek(track, cursor);
                        }
                    } else if (groove_pad_count(track) != 0) {
                        drum = (unsigned)clamp((int)drum + controls->encoders[4], 0,
                                               (int)groove_pad_count(track) - 1);
                        selected_note = groove_pad_note(track, drum);
                    } else if (page == STEPS) {
                        struct groove_view selected = {0};
                        groove_get_view(track, cursor, &selected);
                        if (controls->encoders[4] && step_follow && selected.playing) {
                            cursor = selected.play_step;
                            groove_get_view(track, cursor, &selected);
                        }
                        /* STEP selects the existing cell; NOTE edits its pitch
                         * without replacing velocity, chord, gate or locks.
                         * On an empty cell it sets the next inserted note. */
                        if (selected.step.velocity) selected_note = selected.step.note;
                        if (controls->encoders[4]) {
                            step_follow = 0;
                            selected_note = (unsigned)clamp((int)selected_note + controls->encoders[4], 0, 127);
                            if (selected.step.velocity) {
                                groove_sequence_edit(track, cursor, selected_note, selected.step.velocity);
                                groove_get_view(track, cursor, &selected);
                                selected_note = selected.step.note; /* Respect chord pitch limits. */
                            }
                        }
                    }
                    if (controls->encoders[2])
                        groove_control_edit(track, 0, controls->encoders[2], 0);
                    if (controls->encoders[5]) {
                        groove_tempo_edit(controls->encoders[5]);
                        if (groove_clock_mode() == GROOVE_CLOCK_MIDI) {
                            notice = "EXT CLOCK";
                            notice_until = now + 2000U;
                        }
                    }
                }
                if (page == FM_ENV && groove_source_type(track) == GROOVE_DX7 && controls->encoders[6])
                    groove_adsr_enable(track, controls->encoders[6] > 0);
                if (controls->encoders[6] && page != ARP_EDIT && page != STEPS && page != FM_ENV && page != FM_LFO && page != EFFECTS && page != NAME && !(page == TONE_EDIT && groove_pad_count(track) != 0))
                    groove_control_edit(track, controls->encoders[6], 0, 0);
                if (controls->encoders[1] && page != STEPS && page != ARP_EDIT) {
                    if (groove_source_type(track) == GROOVE_DX7)
                        groove_fm_edit(track, 134, fm_encoder_delta(1, controls->encoders[1]));
                    else
                        groove_control_edit(track, 0, 0, controls->encoders[1]);
                }
            }
        }
    }
controls_done:
    if (page != old_page) {
        glo_down = glo_used = action_confirm = ble_forget = project_reload = 0;
        if (!(pressed & BUTTON(EDIT))) edit_down = 0;
        if (page != STEPS) seq_down = 0;
    }
    if (1) rec_down = 0;
    if (page != old_page && page != ARP_EDIT) arp_down = arp_long = 0;
    /* Manual selection must not be overwritten by the recording cursor on
     * the next poll. Entering sequence editing finishes the recording take. */
    if (page == ACTIONS || page == STEP_EDIT || (page == STEPS && (seq_page == 1 || seq_page == 3))) writing = 0;
    groove_edit_record(writing, track, cursor);
    /* TRIBAL MIKE: REC from a stopped sequencer counts four metronome beats in
     * and then starts from the top. */
    if ((pressed & BUTTON(REC)) && writing && !transport_seen) {
        groove_sequence_setting_edit(2, 1); /* COUNT IN on */
        if (!post(0xfa, 0, 0, 1)) return 0;
    }
    if ((pressed & BUTTON(PLAY)) && !play_handled) {
        struct groove_view view = {0};
        groove_get_view(track, cursor, &view);
        uint8_t command = view.playing ? 0xfc : (writing && groove_sequence_setting(2) && groove_sequence_rewound() ? 0xfa : 0xfb);
        if (!post(command, 0, 0, 1)) return 0;
    }
    unsigned mode = navigation_mode();
    if (page != FM_EDIT || glo_down)
        operator_held = operator_long = 0;
    if (mode != old_mode || page != old_page) {
        blocked_keys |= old_keys;
        if (!release_keys())
            return 0;
    }
    if (retry_reset) {
        blocked_keys |= controls->keys;
        if (!post(0xff, 0, 0, 1))
            return 0;
        retry_reset = 0;
        memset(key_note, 0xff, sizeof key_note); project_keys = 0;
    }
    uint32_t keys = controls->keys & ~blocked_keys;
    /* EDIT's labelled black keys select OP1..6 / Pitch / Global / Mono / Poly;
     * they must never also generate keyboard MIDI, including on page changes. */
    if (page == FM_EDIT)
        for (unsigned i = 0; i < 10; ++i)
            keys &= ~(1U << edit_keys[i]);
    if (page == TONE_EDIT && groove_source_type(track) == GROOVE_303)
        keys &= ~((1U << edit_keys[8]) | (1U << edit_keys[9]));
    if (page == STEPS && !writing && !glo_down) {
        struct groove_view view = {0};
        groove_get_view(track, cursor, &view);
        unsigned first = step_first(&view);
        for (unsigned i = 0; i < 16; ++i)
            if ((key_down & keys) & (1U << white_keys[i])) {
                if (seq_page == 1 || seq_page == 3) { cursor = first + i; step_follow = 0; }
                else toggle_step(first + i);
            }
    }
    for (unsigned key = 0; key < 27; ++key) {
        unsigned note = groove_key_note(track, key, octave);
        if (key_note[key] != 0xff &&
            (mode || !(keys & (1U << key)) ||
             (key_note[key] != note && !(project_keys & (1U << key))) || key_track[key] != track)) {
            if (!post((uint8_t)(0x80 + groove_midi_input_channel(key_track[key])), key_note[key], 0, 3))
                return 0;
            key_note[key] = 0xff;
            project_keys &= ~(1U << key);
        }
        if (!mode && note < 128 && (keys & (1U << key)) && key_note[key] == 0xff) {
            if (!post((uint8_t)(0x90 + groove_midi_input_channel(track)), (uint8_t)note, 100, 3))
                return 0;
            key_note[key] = (uint8_t)note;
            key_track[key] = (uint8_t)track;
            selected_note = note;
            if (groove_pad_count(track) != 0)
                drum = (unsigned)groove_pad_index(track, note);

        }
    }
    if (page != TONE_EDIT && groove_pad_count(track)) drum_parts[track] = (uint8_t)drum;
    return 1;
}

void groove_screen_control(void)
{
    struct fm1_controls controls;
    fm1_controls_read(&controls);
    uint32_t now = fm1_millis(), key_down = controls.keys & ~previous_keys;
    unsigned master_changed = groove_master_update(controls.knob);
    if (master_changed && (!notice || notice == master_notice || (int32_t)(now - notice_until) >= 0)) {
        unsigned level = fm1_engine_output_level();
        if (level) {
            memcpy(master_notice, "MASTER ", 7);
            decimal(master_notice + 7, (int)((level * 100U + 63U) / 127U), 1);
            memcpy(master_notice + strlen(master_notice), " / 100", sizeof " / 100");
        }
        else memcpy(master_notice, "MASTER MUTED", sizeof "MASTER MUTED");
        notice = master_notice;
        notice_until = now + 1200U;
    }
    if (now - health_at >= 500U) {
        struct fm1_engine_stats health;
        fm1_engine_stats_read(&health);
        struct fm1_render_stats audio;
        groove_audio_stats(&audio);
        struct fm1_audio_stats dma;
        fm1_audio_stats_read(&dma);
        unsigned adapted = audio.adapted;
        if (health.underruns != health_underruns || dma.overruns != health_dma) {
            notice = "AUDIO OVERLOAD"; notice_until = now + 2500U;
        } else if (health.midi_dropped != health_dropped) {
            notice = "MIDI FULL"; notice_until = now + 2500U;
        } else if (groove_midi_dropped() != health_output) {
            notice = "MIDI FULL"; notice_until = now + 2500U;
        } else if (adapted > health_adapted) {
            notice = "CPU GUARD"; notice_until = now + 2500U;
        }
        health_output = groove_midi_dropped();
        health_adapted = adapted;
        health_dma = dma.overruns;
        health_at = now; health_underruns = health.underruns; health_dropped = health.midi_dropped;
    }
    unsigned input_changed = master_changed || controls.buttons != previous_buttons || controls.keys != previous_keys ||
                             encoder_active(controls.encoders);
    /* The logo never blocks control/audio or consumes the first gesture.
     * Ignore the initial MASTER ADC pickup when deciding whether to skip. */
    if (boot_active && (now - boot_started >= BOOT_MS || controls.buttons || controls.keys ||
        encoder_active(controls.encoders) || (master_changed && now - boot_started >= 150U))) {
        boot_active = 0;
        input_changed = 1;
    }
    struct fm1_ble_status ble = {0};
    fm1_ble_get_status(&ble);
    unsigned stage = ble.state | (ble.pending << 8);
    if (stage != ble_stage) { ble_stage = stage; ble_stage_since = now; }
    ble_seconds = (now - ble_stage_since) / 1000U;
    if (ble_seconds > 999) ble_seconds = 999;
    unsigned linked = ble.state == FM1_BLE_CONNECTED || ble.state == FM1_BLE_READY ||
                      ble.state == FM1_BLE_DISCOVERING;
    if (ble_was_linked && !linked)
        retry_reset = 1;
    ble_was_linked = linked;
    writing = groove_edit_recording();
    if (writing) cursor = groove_edit_cursor();
    unsigned error = groove_edit_error();
    if (error && !notice) { notice = error == 1 ? "REC STOP: MIDI FULL" : "CHORD LIMIT"; notice_until = now + 2000U; }
    struct groove_view transport = {0};
    groove_get_view(track, cursor, &transport);
    cursor %= transport.sequence_length;
    if (transport.playing && !transport_seen && !(page == STEPS && seq_page) && page != STEP_EDIT && page != ACTIONS) step_follow = 1;
    if (!transport.playing && transport_seen && step_follow && !writing)
        cursor = transport.play_step;
    transport_seen = transport.playing;
    unsigned old_page = page;
    unsigned boundary =
        controls.buttons != previous_buttons || controls.encoders[0] || controls.encoders[6];
    if (page == FM_EDIT && !glo_down) {
        for (unsigned i = 0; i < 10; ++i)
            boundary |= (key_down & (1U << edit_keys[i])) != 0;
    } else if (page == TONE_EDIT && groove_source_type(track) == GROOVE_303 && !glo_down) {
        boundary |= (key_down & ((1U << edit_keys[8]) | (1U << edit_keys[9]))) != 0;
    } else if (0 || page == STEPS || glo_down ||
               ((page == TONE_EDIT || page == FM_ENV) && groove_pad_count(track) != 0))
        boundary |= key_down != 0;
    if (boundary) {
        if ((glo_down && !(controls.buttons & BUTTON(GLO))) ||
            (rec_down && !(controls.buttons & BUTTON(REC)))) {
            /* The encoder count includes motion before this release. Route
             * that motion through the held layer before closing it. */
            struct fm1_controls prior = controls;
            prior.keys = previous_keys;
            prior.buttons = previous_buttons;
            for (unsigned i = 0; i < 7; ++i) {
                controls.encoders[i] = 0;
            }
            if (encoder_active(prior.encoders) && !apply_controls(&prior, now, &ble))
                return;
        }
    }
    read_encoders(&controls, now, boundary);
    if (!apply_controls(&controls, now, &ble))
        return;
    hlv_poll(now);
    /* Input changes do not wait for the animation timer. LCD work is bounded
     * separately and continues on later polls, even between animation frames. */
    if (now - frame_ms >= 33U || page != old_page || input_changed || saved_cache.shown_page == ~0U) {
        frame_ms = now;
        draw(&ble);
    }
    paint_flush();
}

void groove_screen_mmc(unsigned command)
{
    unsigned transport = command == 1 || command == 9 ? 0xfc :
                         command == 2 || command == 3 || command == 6 ? 0xfb : 0;
    if (!transport && command != 7) return;
    writing = command == 6;
    rec_down = 0;
    groove_edit_record(writing, track, cursor);
    if (transport) (void)post((uint8_t)transport, 0, 0, 1);
}
#ifdef FM1_HOST_TEST
int groove_screen_preset(unsigned slot)
{
    if (slot >= GROOVE_PROJECT_SLOTS) return GROOVE_PROJECT_INVALID;
    struct groove_view view = {0}; groove_get_view(track, cursor, &view);
    preset_slot = slot; preset_bank = 1; preset_refresh();
    return preset_load(view.playing, fm1_millis());
}
unsigned groove_screen_preset_position(void)
{
    unsigned current = preset_loaded && preset_project_revision == groove_project_revision();
    return preset_current_slot | (preset_current_bank << 8) | (current << 9);
}
/* Web shortcuts enter the same editor and use the same parameter handlers. */
int groove_screen_open(unsigned target)
{
    if (target > ARP_EDIT || target == PROJECT) return -1;
    boot_active = 0;
    unsigned quick = target == FM_QUICK;
    if (quick && groove_source_type(track) != GROOVE_DX7) target = TONE_EDIT;
    if ((target == FM_EDIT || target == NAME) &&
        groove_source_type(track) != GROOVE_DX7) {
        if (target == FM_EDIT) target = TONE_EDIT;
        else return -1;
    }
    if (!release_keys()) return -1;
    blocked_keys |= previous_keys;
    glo_down = glo_used = edit_down = seq_down = arp_down = arp_long = rec_down = 0;
    if (parameter_page(target)) {
        if (!parameter_page(page)) subpage_return = page;
    } else advanced_edit = !quick && (target == FM_EDIT || target == TONE_EDIT);
    page = target;
    if (target == STEP_EDIT || target == RHYTHM) { page = STEPS; seq_page = target == STEP_EDIT ? 1 : 2; step_follow = 0; }
    else if (page == STEPS) seq_page = 0;
    if (page == ARP_EDIT) arp_page = 0;
    if (page == ACTIONS || (page == STEPS && seq_page == 1)) {
        writing = 0;
        groove_edit_record(0, track, cursor);
    }
    if (quick && page == TONE_EDIT) tone_pages[track][tone_slot()] = 0;
    if (page == FM_ENV && groove_pad_count(track)) drum_parts[track] = (uint8_t)drum;
    action_confirm = name_cursor = 0;
    if (0 || page == STEPS) music_page = page;
    if (page == SOURCE) { source_preview = groove_source_type(track); source_result = 0; }
    if (page == PRESET_BROWSER) { project_result = 0; preset_refresh(); }
    if (0) { ble_view = ble_forget = ble_action = 0; ble_result = 0; }
    cache->shown_page = ~0U;
    return 0;
}
/* Browser hit targets use the same cursor, record and step-edit handlers. */
/* Browser-only targets describe the real display, not an independent copy of
 * the synthesizer. Stale messages are rejected after a control-context change. */
struct web_target { int32_t x, y, w, h, action, index, owner, raw; char label[16], value[16]; };
static struct web_target web_targets[32];
static unsigned web_target_count;
unsigned groove_screen_web_context(void)
{
    unsigned context[] = {page, track, groove_source_type(track), op, fm_group,
        tone_part(), tone_pages[track][tone_slot()], effects_page,
        ble_view, advanced_edit, glo_down && glo_used,
        (page == STEP_EDIT || (page == STEPS && seq_page)) ? cursor : 0, seq_page, arp_page};
    return signature(2166136261U, context, sizeof context);
}
unsigned groove_screen_web_mask(void)
{
    unsigned mask = 0;
    if (glo_down && glo_used) return 0;
    if (0 || page == STEPS || page == MIX || page == FM_EDIT ||
        page == FM_ENV || page == FM_LFO || page == TONE_EDIT || page == EFFECTS ||
        page == STEP_EDIT || page == RHYTHM || page == FM_QUICK || page == ARP_EDIT) {
        for (unsigned i = 0; i < 4; ++i)
            if (web_knobs[i][0][0] && strcmp(web_knobs[i][0], "-") &&
                web_knobs[i][1][0] && strcmp(web_knobs[i][1], "--")) mask |= 1U << i;
    }
    if ((0 || (page == STEPS && !seq_page)) && groove_clock_mode()) mask &= ~8U;
    if (page == STEPS && seq_page == 4 && groove_clock_mode()) mask &= ~2U;
    if (page == EFFECTS && effects_page == 2 && groove_clock_mode()) mask &= ~4U;
    if (page == RHYTHM) mask &= 7U; /* Fixed 1/16 quantization is a readout. */
    return mask;
}
static void web_target(unsigned x, unsigned y, unsigned w, unsigned h, unsigned action,
                       unsigned index, unsigned owner, const char *label, int value, const char *display)
{
    if (web_target_count >= 32) return;
    struct web_target *t = &web_targets[web_target_count++];
    memset(t, 0, sizeof *t);
    t->x = x; t->y = y; t->w = w; t->h = h; t->action = action;
    t->index = index; t->owner = owner; t->raw = value;
    unsigned n = (unsigned)strlen(label); if (n > 15) n = 15;
    memcpy(t->label, label, n);
    if (display) { n = (unsigned)strlen(display); if (n > 15) n = 15; memcpy(t->value, display, n); }
    else decimal(t->value, value, 1);
}
static void web_alias(unsigned x, unsigned y, unsigned w, unsigned h, unsigned col)
{
    if (groove_screen_web_mask() & (1U << col))
        web_target(x, y, w, h, 0, col, track, web_knobs[col][0], 0, web_knobs[col][1]);
}
const void *groove_screen_web_targets(void)
{
    /* Browser navigation can change page before the next 33 ms paint tick.
     * Refresh the shared draw metadata before exposing its edit targets. */
    struct fm1_ble_status status = {0}; fm1_ble_get_status(&status); draw(&status);
    web_target_count = 0;
    if (glo_down && glo_used) return web_targets;
    struct groove_view v; groove_get_view(track, cursor, &v);
    unsigned type = groove_source_type(track);
    if (1 && page != PROJECT && page != PRESET_BROWSER && !v.clock_mode)
        web_target(6, 4, 65, 23, 1, 0, track, "BPM", v.tempo, NULL);
    if (0) {
        for (unsigned t = 0; t < 8; ++t) {
            struct groove_view row; groove_get_view(t, cursor, &row);
            char label[16] = "T1 LEVEL"; label[1] += t;
            web_target(210, 48 + t * 18, 27, 16, 2, 0, t, label, row.volume, NULL);
        }
    } else if (page == STEPS) {
        web_target(172, 31, 60, 17, 8, 0, track, "LOOP LENGTH", v.next_length, NULL);
        web_target(6, 181, 222, 12, 6, 1, track, "SEQ PAGE", seq_page + 1, pg_title(STEPS));
    } else if (page == ARP_EDIT) {
        web_target(6, 176, 222, 16, 6, 1, track, "ARP PAGE", arp_page + 1, arp_page ? "SWING / HOLD" : "NOTES");
    } else if (page == FM_EDIT || ((page == FM_ENV || page == FM_LFO) && type == GROOVE_DX7)) {
        uint8_t patch[156]; struct groove_fm_controls controls;
        groove_fm_copy(track, patch, &controls);
        web_target(6, 178, 47, 15, 3, 134, track, "ALGORITHM", patch[134] + 1, NULL);
        web_target(58, 178, 37, 15, 3, 135, track, "FEEDBACK", patch[135], NULL);
        web_target(101, 178, 56, 15, 4, 0, track, "VOICE MODE", controls.mono, controls.mono ? "MONO" : "POLY");
        if (page == FM_EDIT && op < 7)
            web_target(198, 31, 34, 17, 6, 0, track, "PARAMETER PAGE", operator_page[track][op] + 1, NULL);
        if (page == FM_ENV)
            web_target(6, 76, 65, 17, 5, 0, track, "ADSR", controls.enabled, controls.enabled ? "ON" : "OFF");
        if (page == FM_LFO) {
            static const char *const waves[] = {"TRI", "SAW DOWN", "SAW UP", "SQUARE", "SINE", "S/HOLD"};
            web_target(6, 106, 180, 22, 3, 142, track, "LFO WAVE", patch[142], waves[patch[142] % 6]);
            web_target(6, 142, 112, 17, 3, 141, track, "KEY SYNC", patch[141], patch[141] ? "ON" : "OFF");
            web_target(122, 142, 67, 17, 3, 143, track, "PM SENS", patch[143], NULL);
        }
    } else if (page == TONE_EDIT || (page == FM_ENV && type != GROOVE_DX7)) {
        if (!groove_pad_count(track))
            for (unsigned col = 0; col < 4; ++col) web_alias(6, 74 + col * 24, 228, 19, col);
        if (page == TONE_EDIT && advanced_edit && groove_tone_count(track, tone_part()) > 4)
            web_target(188, 33, 40, 17, 6, 0, track, "PARAMETER PAGE", tone_pages[track][tone_slot()] + 1, NULL);
    } else if (page == EFFECTS) {
        for (unsigned col = 0; col < 4; ++col) web_alias(6, 86 + col * 22, 204, 20, col);
        web_target(6, 59, 228, 18, 6, 6, track, "FX PAGE", effects_page, effects_page == 2 ? "DELAY" : effects_page ? "SHARED" : "TRACK");
    } else if (page == MIX) {
        for (unsigned i = 0; i < 16; ++i) {
            struct groove_view row; groove_get_view(i & 7U, cursor, &row);
            unsigned on = i < 8 ? row.muted : row.solo;
            char label[16] = "T1 MUTE"; label[1] += i & 7U;
            if (i >= 8) memcpy(label + 3, "SOLO", 4);
            web_target(8 + i % 4 * 57, 72 + i / 4 * 29, 53, 25, 7, i >= 8, i & 7U, label, on, on ? "ON" : "OFF");
        }
    }
    return web_targets;
}
unsigned groove_screen_web_target_count(void) { return web_target_count; }
int groove_screen_web_adjust(unsigned context, unsigned action, unsigned index, unsigned owner, int delta)
{
    if (context != groove_screen_web_context()) return 0;
    if (!delta || delta < -127 || delta > 127) return -1;
    unsigned valid = action == 0 && owner == track && index < 4 &&
        (groove_screen_web_mask() & (1U << index));
    groove_screen_web_targets();
    for (unsigned i = 0; i < web_target_count; ++i) {
        struct web_target *t = &web_targets[i];
        if (t->action == (int)action && t->index == (int)index && t->owner == (int)owner) valid = 1;
    }
    if (!valid) return -1;
    if (!action) return (int)index + 3; /* Encoder index + 1. */
    if (action == 6) return (int)index + 1;
    if (action == 1) groove_tempo_edit(delta);
    else if (action == 2) groove_control_edit(owner, 0, delta, 0);
    else if (action == 3) groove_fm_edit(owner, index, delta);
    else if (action == 4) groove_mono_set(owner, delta > 0);
    else if (action == 5) groove_adsr_enable(owner, delta > 0);
    else if (action == 7) {
        struct groove_view v; groove_get_view(owner, cursor, &v);
        if ((index ? v.solo : v.muted) != (unsigned)(delta > 0)) groove_mix_toggle(owner, index);
    }
    else if (action == 8) sequence_length_adjust(delta);
    return 0;
}
const char *groove_screen_web_knobs(void) { return &web_knobs[0][0][0]; }
unsigned groove_screen_web_first(void)
{
    struct groove_view v; groove_get_view(track, cursor, &v); return step_first(&v);
}
int groove_screen_web_step(unsigned step, unsigned toggle)
{
    struct groove_view v; groove_get_view(track, cursor, &v);
    if ((1 && page != STEPS) || step >= v.sequence_length || toggle > 1) return -1;
    if (!release_keys()) return -1;
    blocked_keys |= previous_keys;
    writing = 0; step_follow = 0; cursor = step;
    if (0) seq_page = 0;
    page = music_page = STEPS;
    groove_edit_record(0, track, cursor);
    if (toggle && seq_page != 1 && seq_page != 3) toggle_step(cursor);
    cache->shown_page = ~0U;
    return 0;
}
/* Read-only panel state for the browser simulator. */
void groove_screen_snapshot(uint8_t state[8])
{
    state[0] = (uint8_t)track;
    state[1] = (uint8_t)page;
    state[2] = (uint8_t)cursor;
    state[3] = (uint8_t)drum;
    state[4] = (uint8_t)writing;
    state[5] = (uint8_t)op;
    state[6] = (uint8_t)fm_group;
    state[7] = (uint8_t)(octave + 24);
}
#endif

/* FM1 algorithm layout drawn with bounded RGB565 primitives. */
