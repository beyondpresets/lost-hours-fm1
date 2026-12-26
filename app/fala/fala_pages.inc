/* SPDX-License-Identifier: GPL-3.0-only WITH GPL-3.0-linking-exception
 * FALA 240 - the FM1 Open editor pages in the Beyond Presets style. Included by
 * screen.c. Every page is built the same way: name bar (y 4..48), one picture
 * (y 52..169) and the four knobs as name and value (y 174..236). */
enum { PG_TOP = 52, PG_H = 116 };

/* Only repaint a part when its signature changed or a strip is composed. */
static int pg_dirty(uint32_t *slot, uint32_t sig, unsigned y, unsigned h)
{
    if (paint_rendering && (y >= paint_top + PAINT_ROWS || y + h <= paint_top)) return 0;
    if (*slot == sig) return 0;
    *slot = sig;
    return 1;
}
static void pg_bar(const char *name, const struct groove_view *v)
{
    char right[8];
    unsigned count = (groove_sequence_count_in() + 3U) / 4U;
    if (writing) { strcpy(right, count ? "in 4" : "REC"); if (count) right[3] = (char)('0' + (count > 4U ? 4U : count)); }
    else { strcpy(right, "T1"); right[1] = (char)('1' + track); }
    uint32_t sig = signature(signature(writing | (v->playing << 1), name, (unsigned)strlen(name)), right, 4);
    if (notice) sig = signature(sig, notice, (unsigned)strlen(notice));
    if (!pg_dirty(&cache->header_cache, sig, 0, 50)) return;
    if (notice) fa_notice(notice);
    else fa_bar(232, name, right);
}
/* Sixteen steps, two rows of eight. Height is the velocity, lime plays now. */
static void pg_steps(const struct groove_view *v)
{
    static const fa_look beat = {FA_CORAL, FA_YELLOW, FA_CREAM, 8, 3, 4, 4}, off = {FA_YELLOW, FA_ORANGE, FA_CREAM, 8, 3, 4, 4},
                         now = {FA_LIME, FA_ORANGE, FA_CREAM, 8, 3, 4, 4};
    unsigned first = step_first(v);
    uint64_t lane = groove_pad_count(track) != 0 ? groove_drum_steps(track, drum) : v->active_steps;
    struct groove_step cells[16];
    groove_sequence_read(track, first, cells, 16);
    for (unsigned i = 0; i < 16; ++i) {
        unsigned step = first + i, x = 6 + (i & 7U) * 29, y = PG_TOP + (i >> 3) * 60;
        unsigned on = (unsigned)((lane >> step) & 1U), head = v->playing && v->play_step == step;
        uint32_t sig = step | (on << 6) | (head << 7) | ((uint32_t)(step == cursor) << 8) | ((uint32_t)cells[i].velocity << 9) |
                       ((uint32_t)(step < v->sequence_length) << 17);
        if (!pg_dirty(&cache->tile_cache[i], sig, y, 56)) continue;
        paint_fill(x, y, 25, 56, BACK);
        if (step >= v->sequence_length) continue;
        if (on) fa_tank((int)x, (int)y, 25, 56, (int)y + 51 - (int)(cells[i].velocity * 40U / 127U), head ? &now : i & 3U ? &off : &beat, 0, 0);
        else fa_box((int)x, (int)y, 25, 56, 8, head ? FA_GREY : FA_SLATE);
        if (step == cursor) fa_box((int)x + 7, (int)y + 40, 11, 11, 5, on ? FA_INK : FA_LIME);
    }
}
/* Four liquid columns, one per knob; percent below zero is a plain field. */
static void pg_columns(const int percent[4])
{
    static const fa_look look = {FA_CORAL, FA_YELLOW, FA_CREAM, 14, 4, 5, 6};
    for (unsigned i = 0; i < 4; ++i) {
        if (!pg_dirty(&cache->tile_cache[i], (uint32_t)(percent[i] + 2) | (1U << 20), PG_TOP, PG_H)) continue;
        int x = 4 + (int)i * 59;
        paint_fill((unsigned)x, PG_TOP, 55, PG_H, BACK);
        if (percent[i] < 0) fa_box(x, PG_TOP, 55, PG_H, 14, FA_SLATE);
        else fa_tank(x, PG_TOP, 55, PG_H, PG_TOP + 108 - percent[i], &look, 0, 0);
    }
}
/* A word that says it all, on one field. */
static void pg_word(const char *word, const char *line, uint16_t color)
{
    uint32_t sig = signature(signature(color, word, (unsigned)strlen(word)), line, (unsigned)strlen(line));
    if (!pg_dirty(&cache->middle_cache, sig, PG_TOP, PG_H)) return;
    char nice[24];
    paint_fill(0, PG_TOP, 240, PG_H, BACK);
    fa_box(4, PG_TOP, 232, PG_H, 18, color);
    fa_nice(nice, word, sizeof nice);
    fa_text(fa_face(nice), 36, 120, PG_TOP + (line[0] ? 58 : 70), nice, FA_INK, 1);
    fa_nice(nice, line, sizeof nice);
    fa_text(&fa_label, 20, 120, PG_TOP + 92, nice, FA_INK, 1);
}
/* A filled curve through points; x and height above the base line. */
static void pg_curve(const uint8_t *px, const uint8_t *ph, unsigned n, unsigned y, unsigned h, uint16_t color)
{
    if (fa_skip(4, (int)y, 232, (int)h)) return;
    int base = (int)(y + h) - 8;
    for (unsigned k = 0; k + 1U < n; ++k)
        for (int x = px[k]; x < px[k + 1U]; ++x) {
            int top = base * 16 - (ph[k] * 16 + (ph[k + 1U] - ph[k]) * 16 * (x - px[k]) / (px[k + 1U] - px[k]));
            if (x < fa_target.x0 || x >= fa_target.x1) continue;
            for (int row = fa_max((top >> 4) - 1, fa_target.y0); row < fa_min(base, fa_target.y1); ++row) {
                uint16_t *p = fa_row(row) + x;
                *p = fa_mix(*p, color, (unsigned)fa_cover(row * 16 + 8 - top));
            }
        }
    fa_box(12, base, 216, 3, 0, FA_CREAM);
    for (unsigned k = 1; k + 1U < n; ++k) {
        fa_box(px[k] - 8, base - ph[k] - 8, 16, 16, 8, BACK);
        fa_box(px[k] - 5, base - ph[k] - 5, 10, 10, 5, FA_CREAM);
    }
}
static void pg_algorithm(unsigned algorithm, unsigned muted);
/* DX7: the algorithm, an envelope or the LFO. */
static void pg_fm(const uint8_t patch[156], const struct groove_fm_controls *controls)
{
    static const char *const waves[6] = {"TRIANGLE", "SAW DOWN", "SAW UP", "SQUARE", "SINE", "S / HOLD"};
    if (page == FM_LFO) { pg_word(waves[patch[142] % 6], patch[141] ? "KEY SYNC ON" : "KEY SYNC OFF", FA_YELLOW); return; }
    unsigned stages = page == FM_EDIT && (fm_group == 1 || fm_group == 2 || fm_group == 6 || fm_group == 7);
    uint32_t sig = op | (fm_group << 3) | (page << 7) | ((uint32_t)controls->operators << 12) | ((uint32_t)patch[134] << 18) | (1U << 24);
    unsigned offset = op == 6 ? 126 : (5 - op) * 21;
    if (page == FM_ENV) sig = signature(signature(sig, controls->envelope, 4), &controls->enabled, 1);
    else if (stages) sig = signature(sig, patch + offset, 8);
    if (!pg_dirty(&cache->middle_cache, sig, PG_TOP, PG_H)) return;
    paint_fill(0, PG_TOP, 240, PG_H, BACK);
    uint8_t x[7], h[7];
    if (page == FM_ENV) {
        /* adsr_config_set's times; sustain is drawn as 400 ms. */
        unsigned a = 8U * controls->envelope[0], d = 100U + 8U * controls->envelope[1], r = 100U + 19U * controls->envelope[3];
        unsigned total = a + d + 400U + r;
        x[0] = 14; x[1] = (uint8_t)(16 + a * 196U / total); x[2] = (uint8_t)(17 + (a + d) * 196U / total);
        x[3] = (uint8_t)(18 + (a + d + 400U) * 196U / total); x[4] = 226;
        h[0] = h[4] = 0; h[1] = 92; h[2] = h[3] = (uint8_t)((100U + 7U * controls->envelope[2]) * 92U / 1000U);
        pg_curve(x, h, 5, PG_TOP, PG_H, controls->enabled ? FA_CORAL : FA_SLATE);
    } else if (stages) {
        /* Four rates and levels; a higher rate is a steeper line. */
        x[0] = 14; h[0] = (uint8_t)(patch[offset + 7] * 92U / 99U);
        for (unsigned i = 0, n = 1; i < 4; ++i) {
            if (i == 3) { x[n] = (uint8_t)(x[n - 1] + 30); h[n] = h[n - 1]; ++n; }
            x[n] = (uint8_t)(x[n - 1] + 10 + (99 - patch[offset + i] % 100U) * 34U / 99U);
            h[n] = (uint8_t)(patch[offset + 4 + i] * 92U / 99U); ++n;
        }
        pg_curve(x, h, 6, PG_TOP, PG_H, op == 6 ? FA_YELLOW : FA_CORAL);
    } else pg_algorithm(patch[134], controls->operators);
}
/* Six operators, carriers at the foot; lime is the one being edited. */
static void pg_algorithm(unsigned algorithm, unsigned muted)
{
    const uint8_t *layout = algorithms[algorithm & 31U];
    enum { DX = 39, DY = 29, LEFT = 22, FOOT = PG_TOP + PG_H - 6, WIRE = 3 };
    int l = 239, r = 0;
    for (unsigned i = 0; i < 6; ++i) {
        int x = LEFT + (layout[i * 2] >> 4) * DX, row = layout[i * 2] & 15, y = FOOT - 24 - row * DY;
        unsigned branch = layout[i * 2 + 1] >> 4, feedback = layout[i * 2 + 1] & 15;
        int down = row ? y + DY : FOOT, turn = y + 26;
        if (!row) { l = fa_min(l, x); r = fa_max(r, x); }
        fa_box(x - 1, y + 20, WIRE, (branch ? turn : down) - y - 20, 0, FA_GREY);
        if (branch) {
            int first = branch == 1 ? x - DX : branch == 2 ? x + DX : x, last = branch == 4 ? x + 2 * DX : branch >= 2 ? x + DX : first;
            fa_box(fa_min(first, x) - 1, turn, fa_max(last, x) - fa_min(first, x) + WIRE, WIRE, 0, FA_GREY);
            for (int to = first; to <= last; to += DX) fa_box(to - 1, turn, WIRE, down - turn, 0, FA_GREY);
        }
        if (feedback) {
            int end = y + (int)(feedback - 1) * DY + 22;
            fa_box(x, end, 19, WIRE, 0, FA_YELLOW); fa_box(x + 16, y - 5, WIRE, end - y + 5, 0, FA_YELLOW);
            fa_box(x, y - 5, 19, WIRE, 0, FA_YELLOW); fa_box(x - 1, y - 5, WIRE, 6, 0, FA_YELLOW);
        }
    }
    fa_box(l - 1, FOOT, r - l + WIRE, WIRE, 0, FA_GREY);
    for (unsigned i = 0; i < 6; ++i) {
        int x = LEFT + (layout[i * 2] >> 4) * DX, y = FOOT - 24 - (layout[i * 2] & 15) * DY;
        char n[2] = {(char)('1' + i), 0};
        unsigned out = (muted >> i) & 1U;
        fa_box(x - 13, y, 26, 21, 7, out ? FA_SLATE : i == op ? FA_LIME : FA_CREAM);
        fa_text(&fa_label, 18, x, y + 17, n, out ? FA_GREY : FA_INK, 1);
    }
}
/* The parts of a drum kit or sampler, four in a row, the selected one lime. */
static void pg_parts(unsigned part, unsigned count)
{
    unsigned rows = (count + 3U) / 4U, step = rows > 3U ? 29U : 39U;
    for (unsigned i = 0; i < count; ++i) {
        unsigned x = 4 + (i & 3U) * 59, y = PG_TOP + (i >> 2) * step;
        if (!pg_dirty(&cache->tile_cache[i], (i == part) | (track << 1) | (1U << 21), y, step)) continue;
        char line[8];
        if (strlen(groove_pad_label(track, i)) < 3U) strcpy(line, groove_pad_label(track, i)); else fa_nice(line, groove_pad_label(track, i), sizeof line);
        paint_fill(x, y, 55, step, BACK);
        fa_box((int)x, (int)y, 55, (int)step - 4, 9, i == part ? FA_LIME : FA_SLATE);
        fa_text(&fa_label, strlen(line) > 4U ? 16 : 18, (int)x + 27, (int)(y + step / 2U) + 4, line, i == part ? FA_INK : FA_CREAM, 1);
    }
}
/* A line of letters to edit, with the cursor under one of them. */
static void pg_letters(const char *name, unsigned count, unsigned at, int y)
{
    int x = 18;
    fa_box(12, y, 216, 46, 12, FA_YELLOW);
    for (unsigned i = 0; i < count; ++i) {
        char c[2] = {name[i], 0};
        int w = name[i] == ' ' ? 13 : fa_width(&fa_label, 24, c);
        fa_text(&fa_label, 24, x, y + 32, c, FA_INK, 0);
        if (i == at) fa_box(x, y + 37, w, 4, 0, FA_INK);
        x += w + 1;
    }
}
static __attribute__((noinline)) void name_draw(void)
{
    char name[11];
    for (unsigned i = 0; i < 10; ++i) name[i] = frame_patch[145 + i] >= 32 && frame_patch[145 + i] <= 126 ? (char)frame_patch[145 + i] : '?';
    name[10] = 0;
    if (!pg_dirty(&cache->middle_cache, signature(name_cursor, name, 10), 0, 240)) return;
    paint_fill(0, 0, 240, 240, BACK);
    fa_bar(232, "SOUND NAME", 0);
    fa_box(4, 52, 232, 184, 18, FA_CREAM);
    pg_letters(name, 10, name_cursor, 76);
    fa_text(&fa_label, 18, 18, 158, "SELECT moves the line.", FA_INK, 0);
    fa_text(&fa_label, 18, 18, 184, "Saved in the project.", FA_INK, 0);
    fa_text(&fa_label, 18, 18, 210, "Also as .syx on the web.", FA_INK, 0);
}
static __attribute__((noinline)) void project_draw(void)
{
    if (project_drawn_revision != groove_project_revision()) project_refresh();
    char name[13], line[24], right[8];
    groove_project_name(name);
    uint32_t sig = signature(project_slot | (project_reload << 5) | (name_cursor << 6) | (project_operation << 10), project_stored, 12);
    sig = signature(signature(sig, &project_stored_result, sizeof project_stored_result), &project_result, sizeof project_result);
    sig = signature(sig, name, 12);
    if (cache->title_cache == sig) return;
    cache->title_cache = sig;
    if (project_reload) {
        fa_ask("Overwrite?", project_stored, "Save again to confirm.", "Save", "Keep it");
        return;
    }
    paint_fill(0, 0, 240, 240, BACK);
    decimal(right, (int)project_slot + 1, 1); strcat(right, "/16");
    fa_bar(232, "SAVE", right);
    fa_box(4, 52, 232, 184, 18, FA_CREAM);
    fa_nice(line, project_stored_result < 0 ? "Empty slot" : project_stored, sizeof line);
    fa_text(&fa_label, 20, 18, 82, line, FA_INK, 0);
    pg_letters(name, 12, name_cursor, 98);
    fa_text(&fa_label, 18, 18, 172, "K1 place  K2 letter", FA_INK, 0);
    fa_box(12, 188, 216, 38, 12, project_result ? FA_CORAL : project_operation ? FA_LIME : FA_INK);
    fa_text(&fa_label, 20, 120, 214, project_result == GROOVE_PROJECT_EMPTY ? "No valid save"
            : project_result == GROOVE_PROJECT_TUNING_SPACE ? "Reduce sample bank" : project_result == GROOVE_PROJECT_MEMORY ? "Not enough memory"
            : project_result == GROOVE_PROJECT_INVALID ? "Invalid project" : project_result == FM1_FLASH_BUSY ? "Busy, try again"
            : project_result == FM1_FLASH_UNAVAILABLE ? "Not ready" : project_result ? "Failed, try again"
            : project_operation == 1 ? "Saved" : project_operation == 3 ? "Saving" : "Press SAVE", project_result || project_operation ? FA_INK : FA_CREAM, 1);
}
/* Pattern actions and sound sources: a list, four rows at a time. */
static __attribute__((noinline)) void pg_menu(unsigned source)
{
    unsigned at = source ? source_preview : action, count = source ? 6U : ACTION_COUNT, first = at & ~3U;
    const char *title = notice ? notice : source ? source_result ? "MEMORY FULL" : "CLEARS STEPS" : action_confirm ? "REPLACE?" : "ACTIONS";
    char right[4];
    decimal(right, (int)cursor + 1, 1);
    uint32_t sig = signature(at | (source << 8) | (action_confirm << 9) | (cursor << 10), title, (unsigned)strlen(title));
    if (!pg_dirty(&cache->middle_cache, sig, 0, 240)) return;
    paint_fill(0, 0, 240, 240, BACK);
    if (notice) fa_notice(notice); else fa_bar(232, title, source ? 0 : right);
    for (unsigned i = 0; i < 4 && first + i < count; ++i) fa_list(i, source ? source_names[first + i] : actions[first + i], first + i == at, 0);
    fa_scroll(first, count);
}
static __attribute__((noinline)) void pg_arp(const struct groove_view *v)
{
    static const char *const rates[] = {"1/4", "1/8", "1/16", "1/32"};
    static const char *const modes[] = {"UP", "DOWN", "UP-DN", "RND"};
    char range[12], gate[12];
    unsigned on = groove_arp_enabled(track), drums = groove_pad_count(track) != 0;
    pg_bar(drums ? "ROLL" : "ARPEGGIO", v);
    pg_word(!on ? "OFF" : groove_arp_setting(track, 5) ? "HOLD" : "ON", arp_page ? "PAGE 2/2" : "PAGE 1/2", on ? FA_LIME : FA_GREY);
    if (!arp_page) {
        decimal(range, groove_arp_setting(track, 2) + 1, 1); 
        decimal(gate, (groove_arp_setting(track, 3) + 1) * 25, 1); strcat(gate, "%");
        knob(0, "RATE", rates[groove_arp_setting(track, 0)], 0);
        knob(1, "MODE", modes[groove_arp_setting(track, 1)], 0);
        knob(2, "OCTAVES", drums ? "--" : range, 0);
        knob(3, "GATE", drums ? "--" : gate, 0);
    } else {
        decimal(gate, groove_arp_setting(track, 4), 1); strcat(gate, "%");
        knob(0, "SWING", gate, 0);
        knob(1, "HOLD", groove_arp_setting(track, 5) ? "ON" : "OFF", 0);
        knob(2, "", "", 0); knob(3, "", "", 0);
    }
}
static __attribute__((noinline)) void effects_draw(const struct groove_view *v)
{
    static const char *const labels[3][4] = {{"REVERB", "DELAY", "LEVEL", "RETURN"}, {"REVERB", "DELAY", "FEEDB", "RETURN"}, {"SYNC", "TIME", "BPM", "FEEDB"}};
    static const char *const titles[3] = {"Track FX", "Shared FX", "DELAY"};
    static const char *const division[] = {"1/32T", "1/32", "1/16T", "1/16", "1/8T", "1/16D", "1/8", "1/8D", "1/4"};
    const uint8_t *values = frame_effects;
    unsigned pg = effects_page > 2U ? 2U : effects_page, synced = groove_delay_synced(values[1]);
    int percent[4];
    pg_bar(titles[pg], v);
    for (unsigned i = 0; i < 4; ++i) {
        unsigned value = pg == 2 && !i ? values[1] : values[i];
        const char *label = labels[pg][i];
        char display[12];
        percent[i] = (int)(value > 100U ? 100U : value);
        if (pg == 2 && !i) { strcpy(display, synced ? "ON" : "OFF"); percent[i] = synced ? 100 : 0; }
        else if (pg && i == 1 && synced) { label = "NOTE"; strcpy(display, division[values[1] - GROOVE_DELAY_SYNC]); percent[i] = 50; }
        else if (pg == 2 && i == 2 && v->clock_mode) { strcpy(display, "MIDI"); percent[i] = -1; }
        else {
            if (pg && i == 1) value = (groove_delay_ticks() * 80U + 220U) / 441U;
            else if (pg == 2) value = i == 2 ? v->tempo : values[2];
            if (pg == 2) percent[i] = (int)(value > 100U ? 100U : value);
            decimal(display, (int)value, 1);
            if (pg && i == 1) strcat(display, " ms");
        }
        knob(i, label, display, 0);
    }
    pg_columns(percent);
}
static __attribute__((noinline)) void track_lfo_draw(const struct groove_view *v)
{
    static const char *const labels[] = {"RATE", "DEPTH", "TO", "WAVE"};
    static const char *const waves[] = {"TRI", "SQR", "SAW UP", "SAW DN"};
    const uint8_t *l = frame_patch;
    pg_bar("Track LFO", v);
    pg_word(l[1] ? l[2] ? "PAN" : "TREMOLO" : "OFF", "", l[1] ? FA_LIME : FA_GREY);
    for (unsigned i = 0; i < 4; ++i) {
        char value[12];
        if (!i) {
            unsigned rate = groove_lfo_rate(l[0]);
            char fraction[12]; decimal(value, (int)(rate / 100), 1); decimal(fraction, (int)(rate % 100), 2);
            strcat(value, "."); strcat(value, fraction);
        } else if (i == 1) { decimal(value, l[i], 1); strcat(value, "%"); }
        else strcpy(value, i == 2 ? (l[i] ? "PAN" : "VOL") : waves[l[i] & 3U]);
        knob(i, labels[i], value, 0);
    }
}
static __attribute__((noinline)) void pg_tone(const uint8_t *values, const struct groove_view *v)
{
    unsigned part = tone_part(), type = v->type;
    char title[16];
    strcpy(title, groove_pad_count(track) ? type == GROOVE_808 && part == GROOVE_DRUMS ? "KIT" : groove_pad_name(track, part) : source_names[type]);
    pg_bar(title, v);
    if (cache->middle_shape != (type | (track << 4))) { /* another kind of picture: start clean */
        cache->middle_shape = type | (track << 4);
        memset(cache->tile_cache, 0xff, sizeof cache->tile_cache);
        paint_fill(0, PG_TOP, 240, PG_H + 2, BACK);
    }
    if (groove_pad_count(track)) {
        pg_parts(part, type == GROOVE_SAMPLE ? groove_pad_count(track) : GROOVE_DRUMS + (page != FM_ENV));
        return;
    }
    int percent[4];
    for (unsigned i = 0; i < 4; ++i) {
        unsigned parameter = tone_parameter(i);
        const fm1_param_t *p = parameter == 255U ? 0 : groove_tone_parameter(track, 0, parameter);
        percent[i] = p && p->max ? (int)(values[parameter] * 100U / (unsigned)p->max) : -1;
    }
    pg_columns(percent);
}
/* What stands in the name bar of the step and FM pages. */
static const char *pg_title(unsigned visible)
{
    static const char *const seq[] = {"", "THIS STEP", "RHYTHM", "LOCK", "SYNC", "MIDI track", "MIDI ports", "TRACK ROLE"};
    if (visible == FM_ENV) return frame_controls.enabled ? "ENVELOPE" : "ENV IS OFF";
    if (visible != STEPS) return fm_pages[fm_group].title;
    if (seq_page == 3 && groove_step_setting(track, cursor, 5)) return groove_lock_parameter_name(track, groove_step_setting(track, cursor, 5) - 1);
    if (seq_page) return seq[seq_page & 7U];
    return groove_pad_count(track) ? groove_pad_name(track, drum) : source_names[groove_source_type(track)];
}
