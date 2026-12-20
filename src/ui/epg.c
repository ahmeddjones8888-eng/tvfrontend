/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * Channel list/EPG - behaviour as epg in TvhWebOsClient/js/app.js:
 * a page of rows (10 unless the skin says otherwise), Up/Down selects (at the page edge the page jumps),
 * Left/Right pages, CH+/- jumps to the next/previous group,
 * Red/Green shift the time window by 2 h, Yellow switches the view,
 * Blue opens the group selection, OK switches channel. OK long on a channel
 * with regional variants shows a row for each below it (one channel at a time),
 * with the programmes dimmed that all of them have.
 *
 * How it looks and where things are is the skin's (layout "guide"); this file
 * gives it the rows of the page and what they show.
 */
#include "epg.h"
#include "i18n.h"

#include "keys.h"
#include "log.h"
#include "skin.h"
#include "ui.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define SHIFT 7200
#define MARK 1800 /* a mark of the ruler each half hour */
#define PLOT_MAX 400

/* ---------------- Data ---------------- */

typedef struct {
    char id[64];
    char label[128];
    int start, start0; /* row it starts at, and without the rows of the regions */
} grp;

static epg_actions act;
static cJSON *g_msg;
static const cJSON **g_ch; /* row -> channel object {id,name,icon,broadcasts} */
static int g_nch;
static cJSON *g_reg; /* the regions shown: [{id, region, chosen, broadcasts}] */
static grp *g_grp;
static int g_ngrp;
static int g_cur_ch;

/* ---------------- State ---------------- */

static int vis, sel, scroll, view_grid, keep_sel, popup, popup_idx;
static long win_start, win_dur = 10800; /* the time the grid shows */
static int exp_id, exp_row = -1; /* channel whose regions are shown (0 = none), its row */
static char exp_grp[64];         /* ... in this group */
static char last_group[64];
static uint32_t last_tick;

/* ---------------- The view ---------------- */

/* The skin draws it (layout "guide", docs/SKINS.md). Its values:
 *   group (name of the group of the selection), grid (1 = time grid, 0 = now/next), loading,
 *   hint.view, hint.long, now.on, now.x (the now line, px into the programme area), popup
 *   list "marks" (the time ruler): text, x, w
 *   list "rows" (kind "row"): sel, group (a group starts here: its name), logo, num, name, on (the channel
 *     playing), region (1: a regional variant of the channel above), regions (text, "" none), regions.open,
 *     now.time, now.progress, now.has, now.none, now.dim, next.time, next.none, next.dim and for now.* /
 *     next.* the parts of the description: reg, rec (marks), title, sep1, sub, sep2, plot;
 *     ids "prog" (the programme part, for the pointer), "regions"
 *   list "cells" in each row (time grid): x, w (px), time, active, dim and the parts of the
 *     description as above without a prefix
 *   list "groups" (the group selection): label, sel, cur
 *   sel.* (the selected row, for a detail panel): num, name, logo, has (a programme is known), time, progress
 *     and the parts of its description (the programme now, or the first of the window), clock, date
 * and its params: rows (of a page), prog_w (width the cells and the ruler are laid out by). */
#define MAX_ROWS 16
#define MAX_CELLS 64

static skin_view *vg;
static int g_rows = 10, g_prog_w = 1500;
static double row_now_id[MAX_ROWS], row_next_id[MAX_ROWS]; /* programmes of the Now/Next lines (pointer) */
static double cell_id[MAX_ROWS][MAX_CELLS];                /* ... and of the cells of the grid */
static int cell_n[MAX_ROWS];

/* ---------------- JSON ---------------- */

static const cJSON *jget(const cJSON *o, const char *k) { return cJSON_GetObjectItemCaseSensitive(o, k); }

static double jnum(const cJSON *o, const char *k) {
    const cJSON *i = jget(o, k);
    return cJSON_IsNumber(i) ? i->valuedouble : 0;
}

static const char *jstr(const cJSON *o, const char *k) {
    const cJSON *i = jget(o, k);
    return cJSON_IsString(i) && i->valuestring ? i->valuestring : "";
}

/* group IDs are numbers (tvh) or text ("other") */
static void jid(const cJSON *o, const char *k, char *out, size_t n) {
    const cJSON *i = jget(o, k);
    if (cJSON_IsString(i) && i->valuestring) snprintf(out, n, "%s", i->valuestring);
    else if (cJSON_IsNumber(i)) snprintf(out, n, "%.0f", i->valuedouble);
    else out[0] = 0;
}

static int ch_id(int row) { return (int) jnum(g_ch[row], "id"); }

/* name of the region if the row is one, otherwise "" */
static const char *row_region(int row) { return jstr(g_ch[row], "region"); }

static int has_regions(int row) { return jnum(g_ch[row], "regions") > 0; }

/* ---------------- Groups and rows ---------------- */

static int group_at(int row) {
    int g = 0;
    for (int i = 1; i < g_ngrp; i++)
        if (g_grp[i].start <= row) g = i;
    return g;
}

static int group_starting_at(int row) {
    for (int i = 0; i < g_ngrp; i++)
        if (g_grp[i].start == row) return i;
    return -1;
}

/* row of a channel, preferably in the group group ("" = any) */
static int find_row(int id, const char *group) {
    int first = -1;
    for (int i = 0; i < g_nch; i++) {
        if (ch_id(i) != id) continue;
        if (first < 0) first = i;
        if (!group || !*group || (g_ngrp && !strcmp(g_grp[group_at(i)].id, group))) return i;
    }
    return first;
}

/* the rows: the channels of g_msg, below the one unfolded its regions */
static void build_rows(void) {
    const cJSON *chs = jget(g_msg, "channels"), *c;
    int n = cJSON_GetArraySize(chs), want = -1, i = 0;
    for (int g = 0; g < g_ngrp; g++) g_grp[g].start = g_grp[g].start0;
    cJSON_Delete(g_reg);
    g_reg = NULL;
    exp_row = -1;
    free(g_ch);
    g_ch = NULL;
    g_nch = 0;
    if (exp_id) {
        int end = n;
        for (int g = 0; g < g_ngrp; g++) {
            if (strcmp(g_grp[g].id, exp_grp) != 0) continue;
            i = g_grp[g].start0;
            if (g + 1 < g_ngrp) end = g_grp[g + 1].start0;
        }
        c = cJSON_GetArrayItem(chs, i);
        for (; c && i < end && want < 0; i++, c = c->next)
            if ((int) jnum(c, "id") == exp_id && jnum(c, "regions") > 0) want = i;
        if (want >= 0 && act.regions) g_reg = act.regions(exp_id, (long) jnum(g_msg, "start"), win_dur);
        if (!g_reg) exp_id = 0;
    }
    int nreg = cJSON_GetArraySize(g_reg);
    g_ch = n ? calloc((size_t) (n + nreg), sizeof(*g_ch)) : NULL;
    if (!g_ch) return;
    i = 0;
    cJSON_ArrayForEach(c, chs) {
        g_ch[g_nch++] = c;
        if (!g_reg || i++ != want) continue;
        exp_row = g_nch - 1;
        const cJSON *r;
        cJSON_ArrayForEach(r, g_reg) g_ch[g_nch++] = r;
        for (int g = 0; g < g_ngrp; g++)
            if (g_grp[g].start0 > want) g_grp[g].start += nreg;
    }
}

/* the selection in the list, and the page where it is (a page may have fewer rows than before) */
static void clamp_scroll(void) {
    int max = g_nch - g_rows;
    if (max < 0) max = 0;
    if (scroll > max) scroll = max;
    if (sel > g_nch - 1) sel = g_nch - 1;
    if (sel < 0) sel = 0;
    if (sel >= scroll + g_rows) scroll = sel - g_rows + 1;
    if (sel < scroll) scroll = sel;
    if (scroll < 0) scroll = 0;
}

static void free_data(void) {
    cJSON_Delete(g_msg);
    g_msg = NULL;
    cJSON_Delete(g_reg);
    g_reg = NULL;
    exp_row = -1;
    free(g_ch);
    g_ch = NULL;
    g_nch = 0;
    free(g_grp);
    g_grp = NULL;
    g_ngrp = 0;
}

static const char *group_label(const char *l) {
    /* tvsrc names the catch-all groups in English */
    if (!strcmp(l, "Other channels")) return _("Other channels");
    if (!strcmp(l, "All channels")) return _("All channels");
    return l;
}

/* ---------------- Drawing ---------------- */

/* the parts of a description (marks, title - subtitle - synopsis) as fields <prefix>reg ... <prefix>plot */
static void desc_fields(const char *list, int idx, const char *prefix, const cJSON *b, const char *empty) {
    static char sub[512], plot[PLOT_MAX + 8], title[512];
    static const char *const part[] = {"reg", "rec", "title", "sep1", "sub", "sep2", "plot"};
    const char *val[7] = {"", "", empty, "", "", "", ""};
    if (b) {
        const char *rec = jstr(b, "rec");
        int series = cJSON_IsTrue(jget(b, "series"));
        /* the regional variants of the channel differ here */
        val[0] = cJSON_IsTrue(jget(b, "regional")) ? LV_SYMBOL_GPS " " : "";
        val[1] = *rec ? (series ? LV_SYMBOL_BULLET LV_SYMBOL_BULLET " " : LV_SYMBOL_BULLET " ") : "";
        ui_oneline(title, sizeof(title), jstr(b, "title"), sizeof(title) - 1);
        ui_oneline(sub, sizeof(sub), jstr(b, "subtitle"), sizeof(sub) - 1);
        ui_oneline(plot, sizeof(plot), jstr(b, "plot"), PLOT_MAX);
        /* leave out repetitions (subtitle = title, synopsis = subtitle) */
        if (!strcmp(sub, title)) sub[0] = 0;
        if (!strcmp(plot, title) || (*sub && !strcmp(plot, sub))) plot[0] = 0;
        val[2] = title;
        val[3] = *sub ? " \xE2\x80\x94 " : "";
        val[4] = sub;
        val[5] = *plot ? " \xE2\x80\x94 " : "";
        val[6] = plot;
    }
    for (int i = 0; i < 7; i++) {
        char f[32];
        snprintf(f, sizeof(f), "%s%s", prefix, part[i]);
        skin_item_str(vg, list, idx, f, val[i]);
    }
}

static void fmt_range(long a, long b, char *out, size_t n) {
    char x[8], y[8];
    ui_fmt_hm(a, x, sizeof(x));
    ui_fmt_hm(b, y, sizeof(y));
    snprintf(out, n, "%s - %s", x, y);
}

/* row of a region: what all regions have is dimmed */
static int dimmed(const cJSON *ch, const cJSON *b) { return *jstr(ch, "region") && b && !cJSON_IsTrue(jget(b, "regional")); }

static void fill_nownext(int i, const cJSON *ch, long now) {
    const cJSON *nowb = NULL, *nextb = NULL, *b;
    cJSON_ArrayForEach(b, jget(ch, "broadcasts")) {
        long s = (long) jnum(b, "start"), e = (long) jnum(b, "stop");
        if (now >= s && now < e) nowb = b;
        else if (s > now && !nextb) nextb = b;
    }
    char r[32] = "";
    row_now_id[i] = nowb ? jnum(nowb, "id") : 0;
    row_next_id[i] = nextb ? jnum(nextb, "id") : 0;
    long s = nowb ? (long) jnum(nowb, "start") : 0, e = nowb ? (long) jnum(nowb, "stop") : 0;
    if (nowb) fmt_range(s, e, r, sizeof(r));
    skin_item_str(vg, "rows", i, "now.time", r);
    skin_item_int(vg, "rows", i, "now.progress", e > s ? (int) ((now - s) * 1000 / (e - s)) : 0);
    skin_item_int(vg, "rows", i, "now.has", nowb != NULL);
    skin_item_int(vg, "rows", i, "now.none", !nowb);
    skin_item_int(vg, "rows", i, "now.dim", dimmed(ch, nowb));
    desc_fields("rows", i, "now.", nowb, _("No data"));
    r[0] = 0;
    if (nextb) fmt_range((long) jnum(nextb, "start"), (long) jnum(nextb, "stop"), r, sizeof(r));
    skin_item_str(vg, "rows", i, "next.time", r);
    skin_item_int(vg, "rows", i, "next.none", !nextb);
    skin_item_int(vg, "rows", i, "next.dim", dimmed(ch, nextb));
    desc_fields("rows", i, "next.", nextb, _("No data"));
}

static void fill_grid(int i, const cJSON *ch, long now) {
    char key[40];
    snprintf(key, sizeof(key), "rows.%d.cells", i);
    skin_list_begin(vg, key);
    cell_n[i] = 0;
    const cJSON *b;
    cJSON_ArrayForEach(b, jget(ch, "broadcasts")) {
        long s = (long) jnum(b, "start"), e = (long) jnum(b, "stop");
        long bs = s > win_start ? s : win_start, be = e < win_start + win_dur ? e : win_start + win_dur;
        int x = (int) ((bs - win_start) * g_prog_w / win_dur);
        int w = (int) ((be - win_start) * g_prog_w / win_dur) - x;
        if (w * 1000 < g_prog_w * 3 || cell_n[i] >= MAX_CELLS) continue; /* < 0.3 % */
        int c = skin_list_add(vg, key, "cell");
        if (c < 0) break;
        cell_id[i][cell_n[i]++] = jnum(b, "id"); /* programme for the pointer */
        char hm[8];
        ui_fmt_hm(s, hm, sizeof(hm));
        skin_item_int(vg, key, c, "x", x);
        skin_item_int(vg, key, c, "w", w);
        skin_item_int(vg, key, c, "active", now >= s && now < e);
        skin_item_int(vg, key, c, "dim", dimmed(ch, b));
        skin_item_str(vg, key, c, "time", hm);
        desc_fields(key, c, "", b, "");
    }
    skin_list_end(vg, key);
}

/* a group starts in item i: its name - but not in the first one below the header, which has that name already */
static void fill_group(int i) {
    int g = group_starting_at(scroll + i);
    if (!i && g == group_at(sel)) g = -1;
    skin_item_str(vg, "rows", i, "group", g >= 0 ? group_label(g_grp[g].label) : "");
}

/* the fields of item i of "rows" (row scroll + i) */
static void fill_row(int i) {
    int r = scroll + i;
    if (i >= MAX_ROWS || r >= g_nch) return;
    const cJSON *ch = g_ch[r];
    long now = (long) time(NULL);

    fill_group(i);
    skin_item_int(vg, "rows", i, "sel", r == sel);
    skin_item_str(vg, "rows", i, "logo", jstr(ch, "icon"));
    int id = (int) jnum(ch, "id");
    const char *region = row_region(r);
    int on = id == g_cur_ch;
    skin_item_int(vg, "rows", i, "region", *region != 0);
    if (*region) { /* below its channel; the one chosen is marked */
        int chosen = cJSON_IsTrue(jget(ch, "chosen"));
        skin_item_str(vg, "rows", i, "num", chosen ? LV_SYMBOL_OK : "");
        skin_item_str(vg, "rows", i, "name", region);
        on = on && chosen;
    } else {
        skin_item_int(vg, "rows", i, "num", id);
        const char *variant = jstr(ch, "variant"); /* region chosen for the channel */
        skin_item_fmt(vg, "rows", i, "name", "%s%s%s", jstr(ch, "name"), *variant ? " \xC2\xB7 " : "", variant);
    }
    skin_item_int(vg, "rows", i, "on", on);
    if (has_regions(r)) {
        char t[64];
        snprintf(t, sizeof(t), _("%d regions"), (int) jnum(ch, "regions"));
        skin_item_fmt(vg, "rows", i, "regions", "%s %s", r == exp_row ? LV_SYMBOL_DOWN : LV_SYMBOL_RIGHT, t);
    } else {
        skin_item_str(vg, "rows", i, "regions", "");
    }
    skin_item_int(vg, "rows", i, "regions.open", r == exp_row);

    if (view_grid) fill_grid(i, ch, now);
    else fill_nownext(i, ch, now);
}

/* the selected row and its programme (now, or else at the start of the window), for skins with a detail panel */
static void update_detail(void) {
    static const char *const part[] = {"reg", "rec", "title", "sep1", "sub", "sep2", "plot"};
    long now = (long) time(NULL);
    char hm[8], r[32] = "", f[32];
    ui_fmt_hm(now, hm, sizeof(hm));
    skin_str(vg, "clock", hm);
    time_t tt = (time_t) now;
    struct tm tm;
    localtime_r(&tt, &tm);
    skin_fmt(vg, "date", _("%s %02d/%02d"), ui_weekday(tm.tm_wday), tm.tm_mday, tm.tm_mon + 1);
    const cJSON *ch = g_msg && sel < g_nch ? g_ch[sel] : NULL, *b, *at = NULL;
    long t = view_grid && (now < win_start || now >= win_start + win_dur) ? win_start : now;
    cJSON_ArrayForEach(b, jget(ch, "broadcasts"))
        if (t >= (long) jnum(b, "start") && t < (long) jnum(b, "stop")) at = b;
    const char *region = ch ? jstr(ch, "region") : "";
    /* the row of a region: number, name and logo of its channel */
    const cJSON *of = *region && exp_row >= 0 && exp_row < g_nch ? g_ch[exp_row] : ch;
    if (of) skin_int(vg, "sel.num", (int) jnum(of, "id"));
    else skin_str(vg, "sel.num", "");
    skin_fmt(vg, "sel.name", "%s%s%s", of ? jstr(of, "name") : "", *region ? " \xC2\xB7 " : "", region);
    skin_str(vg, "sel.logo", of ? jstr(of, "icon") : "");
    long s0 = at ? (long) jnum(at, "start") : 0, e0 = at ? (long) jnum(at, "stop") : 0;
    if (at) fmt_range(s0, e0, r, sizeof(r));
    skin_str(vg, "sel.time", r);
    skin_int(vg, "sel.progress", at && e0 > s0 && now >= s0 ? (int) ((now < e0 ? now - s0 : e0 - s0) * 1000 / (e0 - s0)) : 0);
    skin_int(vg, "sel.has", at != NULL);
    /* (the fields of the description as the rows have them) */
    static char title[512], sub[512], plot[PLOT_MAX + 8];
    ui_oneline(title, sizeof(title), at ? jstr(at, "title") : ch ? _("No data") : "", sizeof(title) - 1);
    ui_oneline(sub, sizeof(sub), at ? jstr(at, "subtitle") : "", sizeof(sub) - 1);
    ui_oneline(plot, sizeof(plot), at ? jstr(at, "plot") : "", PLOT_MAX);
    if (!strcmp(sub, title)) sub[0] = 0;
    if (!strcmp(plot, title) || (*sub && !strcmp(plot, sub))) plot[0] = 0;
    const char *rec = at ? jstr(at, "rec") : "";
    const char *val[7] = {at && cJSON_IsTrue(jget(at, "regional")) ? LV_SYMBOL_GPS " " : "",
                          !*rec ? "" : cJSON_IsTrue(jget(at, "series")) ? LV_SYMBOL_BULLET LV_SYMBOL_BULLET " " : LV_SYMBOL_BULLET " ",
                          title, *sub ? " \xE2\x80\x94 " : "", sub, *plot ? " \xE2\x80\x94 " : "", plot};
    for (int i = 0; i < 7; i++) {
        snprintf(f, sizeof(f), "sel.%s", part[i]);
        skin_str(vg, f, val[i]);
    }
}

static void update_header(void) {
    update_detail();
    const char *gl = "";
    if (g_ngrp) gl = group_label(g_grp[group_at(sel)].label);
    else if (g_msg) gl = group_label(jstr(g_msg, "groupLabel"));
    skin_str(vg, "group", gl);
    skin_str(vg, "hint.view", view_grid ? _("Grid") : _("Now/next"));
    int regions = g_msg && sel < g_nch && has_regions(sel);
    skin_str(vg, "hint.long", !regions ? _("OK long: record") : sel == exp_row ? _("OK long: hide regions")
                                                                               : _("OK long: show regions"));
}

static void update_now_line(void) {
    long now = (long) time(NULL);
    int on = view_grid && now >= win_start && now <= win_start + win_dur;
    if (on) skin_int(vg, "now.x", (int) ((now - win_start) * g_prog_w / win_dur));
    skin_int(vg, "now.on", on);
}

static void render(void) {
    skin_int(vg, "loading", !g_msg);
    skin_int(vg, "grid", view_grid);
    skin_list_begin(vg, "rows");
    for (int i = 0; g_msg && i < g_rows && scroll + i < g_nch; i++) {
        if (skin_list_add(vg, "rows", "row") < 0) break;
        fill_row(i);
    }
    skin_list_end(vg, "rows");
    skin_list_begin(vg, "marks");
    int marks = (int) (win_dur / MARK);
    for (int i = 0; view_grid && i < marks; i++) {
        char hm[8];
        ui_fmt_hm(win_start + (long) i * MARK, hm, sizeof(hm));
        int m = skin_list_add(vg, "marks", "mark");
        skin_item_str(vg, "marks", m, "text", hm);
        skin_item_int(vg, "marks", m, "x", i * g_prog_w / marks);
        skin_item_int(vg, "marks", m, "w", (i + 1) * g_prog_w / marks - i * g_prog_w / marks);
    }
    skin_list_end(vg, "marks");
    update_now_line();
    update_header();
}

/* only the selection changes: two rows */
static void update_selection(int old) {
    for (int i = 0; i < g_rows; i++) {
        int r = scroll + i;
        if ((r == old || r == sel) && r < g_nch) skin_item_int(vg, "rows", i, "sel", r == sel);
    }
    fill_group(0); /* (the header may name another group now) */
    update_header();
}

/* the skin was built (at the start, and when another one is chosen): its numbers, and all drawn by them */
static void on_built(skin_view *v, void *user) {
    (void) user;
    int rows = skin_param(v, "rows", 10);
    g_rows = rows < 1 ? 1 : rows > MAX_ROWS ? MAX_ROWS : rows;
    g_prog_w = skin_param(v, "prog_w", 1500);
    if (!vg) return;
    clamp_scroll();
    render();
}

void epg_init(const epg_actions *a) {
    act = *a;
    vg = skin_view_new("guide", lv_screen_active(), on_built, NULL);
}

/* ---------------- Group selection ---------------- */

static void popup_render(void) {
    int cur = group_at(sel);
    skin_list_begin(vg, "groups");
    for (int i = 0; i < g_ngrp; i++) {
        int k = skin_list_add(vg, "groups", "group");
        skin_item_str(vg, "groups", k, "label", group_label(g_grp[i].label));
        skin_item_int(vg, "groups", k, "sel", i == popup_idx);
        skin_item_int(vg, "groups", k, "cur", i == cur);
    }
    skin_list_end(vg, "groups");
    skin_item_show(vg, "groups", popup_idx);
}

static void popup_move(int d) {
    int n = popup_idx + d;
    if (n < 0 || n >= g_ngrp) return;
    skin_item_int(vg, "groups", popup_idx, "sel", 0);
    popup_idx = n;
    skin_item_int(vg, "groups", popup_idx, "sel", 1);
    skin_item_show(vg, "groups", popup_idx);
}

static void popup_show(void) {
    if (!g_ngrp) return;
    popup = 1;
    popup_idx = group_at(sel);
    skin_int(vg, "popup", 1);
    popup_render();
}

static void popup_hide(void) {
    popup = 0;
    skin_int(vg, "popup", 0);
}

/* ---------------- Navigation ---------------- */

static void to_group(int g) {
    if (!g_msg || g < 0 || g >= g_ngrp) return;
    sel = g_grp[g].start;
    scroll = sel;
    clamp_scroll();
    render();
}

/* at the page edge the page jumps; the selection moves only one row on
 * (the HTML5 app puts it at the page edge - with pages that do not start at
 * multiples of 10 it jumped back because of that) */
static void move_up(void) {
    if (sel <= 0) return;
    int old = sel--;
    if (sel < scroll) {
        scroll = scroll - g_rows > 0 ? scroll - g_rows : 0;
        render();
    } else {
        update_selection(old);
    }
}

static void move_down(void) {
    if (!g_msg || sel >= g_nch - 1) return;
    int old = sel++;
    if (sel >= scroll + g_rows) {
        int smax = g_nch - g_rows > 0 ? g_nch - g_rows : 0;
        scroll = scroll + g_rows < smax ? scroll + g_rows : smax;
        render();
    } else {
        update_selection(old);
    }
}

static void page_up(void) {
    sel = sel - g_rows > 0 ? sel - g_rows : 0;
    scroll = scroll - g_rows > 0 ? scroll - g_rows : 0;
    render();
}

static void page_down(void) {
    if (!g_nch) return;
    int max = g_nch - 1;
    sel = sel + g_rows < max ? sel + g_rows : max;
    int smax = g_nch - g_rows > 0 ? g_nch - g_rows : 0;
    scroll = scroll + g_rows < smax ? scroll + g_rows : smax;
    render();
}

/* show the regions of the channel selected below it, or hide them again */
static void toggle_regions(void) {
    int id = ch_id(sel), top = sel - scroll;
    char g[64];
    snprintf(g, sizeof(g), "%s", g_ngrp ? g_grp[group_at(sel)].id : "");
    if (exp_row >= 0 && sel >= exp_row && sel <= exp_row + cJSON_GetArraySize(g_reg)) {
        if (sel > exp_row) top = exp_row > scroll ? exp_row - scroll : 0;
        exp_id = 0;
    } else {
        exp_id = id;
        snprintf(exp_grp, sizeof(exp_grp), "%s", g);
    }
    build_rows();
    int r = find_row(id, g);
    sel = r >= 0 ? r : 0;
    scroll = sel - top;
    /* all of them on the page if they fit on it, otherwise from the channel on */
    int below = exp_row >= 0 ? cJSON_GetArraySize(g_reg) : 0;
    if (sel + below >= scroll + g_rows) scroll = below < g_rows ? sel + below - g_rows + 1 : sel;
    clamp_scroll();
    mt_log("[epg] regions of channel %d %s (%d)", id, exp_row >= 0 ? "shown" : "hidden", below);
    render();
}

static void select_channel(void) {
    if (!g_msg || sel >= g_nch) return;
    int id = ch_id(sel);
    char region[64]; /* (the row may be gone with the next grid) */
    snprintf(region, sizeof(region), "%s", row_region(sel));
    snprintf(last_group, sizeof(last_group), "%s", g_ngrp ? g_grp[group_at(sel)].id : "");
    mt_log("[epg] channel %d %s%s(group %s)", id, region, region[0] ? " " : "", last_group);
    epg_close();
    if (act.tune) act.tune(id, region[0] ? region : NULL);
}

static void shift_time(long d) {
    win_start += d;
    keep_sel = 1;
    if (act.request) act.request(win_start, win_dur);
}

/* ---------------- Interface ---------------- */

void epg_span(int hours) {
    if (hours < 1 || hours > 6 || win_dur == hours * 3600L) return;
    win_dur = hours * 3600L;
    if (!vis) return;
    keep_sel = 1;
    render(); /* (with what there is, until the programmes of the new window come) */
    if (act.request) act.request(win_start, win_dur);
}

void epg_view(int grid) {
    if (view_grid == (grid != 0)) return;
    view_grid = grid != 0;
    if (vis) render();
}

static int record_selected(void);

void epg_open(int current_channel) {
    if (vis) return;
    vis = 1;
    g_cur_ch = current_channel;
    view_grid = 0;
    win_start = (long) time(NULL) / 1800 * 1800;
    keep_sel = 0;
    popup_hide();
    exp_id = 0;
    /* old data until the response, already with the current channel selected */
    if (g_msg) {
        if (exp_row >= 0) build_rows();
        int idx = find_row(current_channel, last_group);
        if (idx >= 0) {
            sel = idx;
            scroll = idx - g_rows / 2;
            clamp_scroll();
        }
    }
    if (act.request) act.request(win_start, win_dur);
    skin_show(vg, 1);
    render();
}

void epg_close(void) {
    if (!vis) return;
    vis = 0;
    popup_hide();
    skin_show(vg, 0);
}

int epg_visible(void) { return vis; }

void epg_on_grid(cJSON *msg) {
    /* selection before reloading: channel and group */
    int keep = keep_sel && g_msg && sel < g_nch;
    int keep_ch = 0, keep_top = sel - scroll;
    char keep_grp[64] = "", keep_reg[64] = "";
    if (keep) {
        snprintf(keep_reg, sizeof(keep_reg), "%s", row_region(sel));
        keep_ch = ch_id(sel);
        if (g_ngrp) snprintf(keep_grp, sizeof(keep_grp), "%s", g_grp[group_at(sel)].id);
    }
    keep_sel = 0;
    free_data();
    g_msg = msg;

    const cJSON *c;
    const cJSON *gs = jget(msg, "groups");
    int ng = cJSON_GetArraySize(gs);
    g_grp = ng ? calloc((size_t) ng, sizeof(*g_grp)) : NULL;
    cJSON_ArrayForEach(c, gs) {
        if (!g_grp) break;
        grp *g = &g_grp[g_ngrp++];
        jid(c, "id", g->id, sizeof(g->id));
        snprintf(g->label, sizeof(g->label), "%s", jstr(c, "label"));
        g->start0 = (int) jnum(c, "start");
    }
    build_rows();
    if (jnum(msg, "currentChannel") > 0) g_cur_ch = (int) jnum(msg, "currentChannel");

    int idx = -1;
    if (keep) idx = find_row(keep_ch, keep_grp);
    else if (g_cur_ch) idx = find_row(g_cur_ch, last_group);
    for (int i = idx; keep_reg[0] && idx >= 0 && idx == exp_row && i < g_nch; i++)
        if (!strcmp(row_region(i), keep_reg)) {
            idx = i;
            break;
        }
    if (idx >= 0) {
        sel = idx;
        scroll = keep ? idx - keep_top : idx - g_rows / 2;
    }
    clamp_scroll();
    mt_log("[epg] %d rows, %d groups, window from %ld", g_nch, g_ngrp, (long) jnum(msg, "start"));
    if (vis) {
        if (popup && popup_idx >= g_ngrp) popup_idx = g_ngrp ? g_ngrp - 1 : 0;
        if (popup) popup_render();
        render();
    }
}

void epg_refresh(void) {
    if (!vis) return;
    keep_sel = 1;
    if (act.request) act.request(win_start, win_dur);
}

int epg_key(int key) {
    if (!vis) return 0;
    if (popup) {
        switch (key) {
        case KEY_UP: popup_move(-2); break;
        case KEY_DOWN: popup_move(2); break;
        case KEY_LEFT: popup_move(-1); break;
        case KEY_RIGHT: popup_move(1); break;
        case KEY_OK:
            popup_hide();
            to_group(popup_idx);
            break;
        case KEY_BACK:
        case KEY_BLUE: popup_hide(); break;
        default: break;
        }
        return 1;
    }
    switch (key) {
    case KEY_UP: move_up(); break;
    case KEY_DOWN: move_down(); break;
    case KEY_LEFT: page_up(); break;
    case KEY_RIGHT: page_down(); break;
    /* CH+ = next group in tvh order, CH- = previous */
    case KEY_CH_UP:
        if (g_ngrp) to_group((group_at(sel) + 1) % g_ngrp);
        break;
    case KEY_CH_DOWN:
        if (g_ngrp) to_group((group_at(sel) - 1 + g_ngrp) % g_ngrp);
        break;
    case KEY_OK: select_channel(); break;
    case KEY_INFO:
    case KEY_RECORD: record_selected(); break;
    case KEY_BACK:
        if (g_msg && sel < g_nch && *row_region(sel)) toggle_regions(); /* back to the channel */
        else epg_close();
        break;
    case KEY_RED: shift_time(-SHIFT); break;
    case KEY_GREEN: shift_time(SHIFT); break;
    case KEY_YELLOW:
        view_grid = !view_grid;
        render();
        break;
    case KEY_BLUE: popup_show(); break;
    default: break;
    }
    return 1;
}

static const char *sel_region(void) { return *row_region(sel) ? row_region(sel) : NULL; }

static int record_selected(void) {
    if (!vis || popup || !g_msg || sel >= g_nch || !act.record) return 0;
    act.record(ch_id(sel), sel_region(), 0);
    return 1;
}

int epg_ok_long(void) {
    if (!vis || popup || !g_msg || sel >= g_nch || !has_regions(sel)) return record_selected();
    toggle_regions();
    return 1;
}

int epg_pointer(int ev, int x, int y) {
    if (!vis) return 0;
    if (popup) {
        int i = skin_item_at(vg, "groups", x, y);
        if (i >= 0) {
            if (i != popup_idx) popup_move(i - popup_idx);
            if (ev == PTR_UP) {
                popup_hide();
                to_group(i);
            }
        }
        return 1;
    }
    if (!g_msg) return 1;
    int ri = skin_item_at(vg, "rows", x, y);
    if (ri < 0 || ri >= MAX_ROWS || scroll + ri >= g_nch) return 1;
    int r = scroll + ri;
    if (r != sel) {
        int old = sel;
        sel = r;
        update_selection(old);
    }
    if (ev != PTR_UP) return 1;
    if (!ui_hit(skin_item_obj(vg, "rows", ri, "prog"), x, y)) {
        if (has_regions(sel) && ui_hit(skin_item_obj(vg, "rows", ri, "regions"), x, y)) toggle_regions();
        else select_channel();
        return 1;
    }
    /* programme under the pointer */
    double ev_id = 0;
    if (view_grid) {
        char key[40];
        snprintf(key, sizeof(key), "rows.%d.cells", ri);
        int c = skin_item_at(vg, key, x, y);
        if (c >= 0 && c < cell_n[ri]) ev_id = cell_id[ri][c];
    } else {
        lv_area_t a;
        lv_obj_get_coords(skin_item_obj(vg, "rows", ri, NULL), &a);
        ev_id = y < (a.y1 + a.y2 + 1) / 2 ? row_now_id[ri] : row_next_id[ri]; /* the upper line, the lower one */
    }
    if (ev_id > 0 && act.record) act.record(ch_id(sel), sel_region(), ev_id);
    else select_channel();
    return 1;
}

void epg_wheel(int dir) {
    if (!vis) return;
    if (popup) popup_move(dir > 0 ? -1 : 1); /* two columns: the wheel moves one at a time */
    else if (dir > 0) move_up();
    else move_down();
}

void epg_tick(void) {
    if (!vis) return;
    uint32_t t = lv_tick_get();
    if (t - last_tick < 30000) return;
    last_tick = t;
    /* progress, change of the current programme, now line */
    if (g_msg && !view_grid)
        for (int i = 0; i < g_rows; i++) fill_row(i);
    update_now_line();
    update_detail();
}
