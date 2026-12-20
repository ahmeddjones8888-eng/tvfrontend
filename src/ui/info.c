/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "info.h"
#include "i18n.h"

#include "keys.h"
#include "log.h"
#include "skin.h"
#include "ui.h"

#include <stdio.h>
#include <string.h>
#include <time.h>

/* The skin draws it (layout "info"). Values: ch.num, ch.name, ch.logo, clock; of the programme shown next (1: it is
 * the next one), times, left, has (progress is meant), progress, title, sub, meta, text, image; foot (the other
 * programme), hint, and the reception (rxview.h). The id "text" is the box the long text is scrolled in. */
static skin_view *vi;
static info_data D;
static int showing_next, open_;

void info_init(void) {
    vi = skin_view_new("info", lv_screen_active(), NULL, NULL);
    rxview_set(vi, NULL, NULL, 1);
}

static void fmt_range(const info_event *e, char *out, size_t n) {
    char a[16], b[16];
    ui_fmt_hm(e->start, a, sizeof(a));
    ui_fmt_hm(e->stop, b, sizeof(b));
    snprintf(out, n, "%s - %s", a, b);
}

static void update_time(void) {
    if (!open_) return;
    time_t now = time(NULL);
    char hm[16];
    ui_fmt_hm((long) now, hm, sizeof(hm));
    skin_str(vi, "clock", hm);
    const info_event *e = showing_next ? &D.next : &D.now;
    int has = !showing_next && e->stop > e->start;
    skin_int(vi, "has", has);
    if (has) {
        long d = e->stop - e->start, p = (long) now - e->start;
        if (p < 0) p = 0;
        if (p > d) p = d;
        skin_int(vi, "progress", (int) (p * 1000 / d));
        long r = (e->stop - (long) now + 59) / 60;
        skin_fmt(vi, "left", _("%ld min left"), r > 0 ? r : 0);
    } else {
        long r = (e->start - (long) now + 59) / 60;
        if (r >= 60) skin_fmt(vi, "left", _("in %ld h %ld min"), r / 60, r % 60);
        else if (r > 0) skin_fmt(vi, "left", _("in %ld min"), r);
        else skin_str(vi, "left", "");
    }
}

static void show_event(int next) {
    showing_next = next && D.have_next;
    const info_event *e = showing_next ? &D.next : &D.now;
    char t[64];
    fmt_range(e, t, sizeof(t));
    skin_int(vi, "next", showing_next);
    skin_str(vi, "times", t);
    skin_str(vi, "title", e->title[0] ? e->title : _("No programme information"));
    skin_str(vi, "sub", e->subtitle);
    skin_str(vi, "meta", e->meta);
    skin_str(vi, "text", e->text);
    lv_obj_t *box = skin_obj(vi, "text");
    if (box) lv_obj_scroll_to_y(box, 0, LV_ANIM_OFF);
    /* footer: the respective other programme */
    const info_event *o = showing_next ? &D.now : &D.next;
    int have_o = showing_next ? D.have_now : D.have_next;
    if (have_o) {
        char a[16];
        ui_fmt_hm(o->start, a, sizeof(a));
        skin_fmt(vi, "foot", showing_next ? _("Now: %s  %s") : _("Next: %s  %s"), a, o->title);
    } else {
        /* next one shown because no programme is known for the current time */
        skin_str(vi, "foot", showing_next ? _("Now: no programme information") : "");
    }
    /* only characters that Lato has (no arrows) */
    skin_str(vi, "hint", have_o ? (showing_next ? _("Left now  \xC2\xB7  Up/down text  \xC2\xB7  Back close")
                                                : _("Right next  \xC2\xB7  Up/down text  \xC2\xB7  Back close"))
                                : _("Up/down text  \xC2\xB7  Back close"));
    skin_str(vi, "image", e->image);
    update_time();
}

void info_open(const info_data *d) {
    D = *d;
    open_ = 1;
    /* (a service without a channel, a channel without a number: none) */
    if (D.number > 0) skin_int(vi, "ch.num", D.number);
    else skin_str(vi, "ch.num", "");
    skin_str(vi, "ch.name", D.channel);
    skin_str(vi, "ch.logo", D.logo);
    show_event(!D.have_now && D.have_next);
    skin_show(vi, 1);
    skin_front(vi);
    const info_event *e = showing_next ? &D.next : &D.now;
    mt_log("[info] %s: %s (%zu chars of text%s)", D.channel, e->title, strlen(e->text), e->image[0] ? ", image" : "");
}

void info_set_rx(const osd_rx *rx, const char *ids) { rxview_set(vi, rx, ids, 1); }

void info_close(void) {
    if (!open_) return;
    open_ = 0;
    skin_str(vi, "image", ""); /* (large: it may go from the cache) */
    skin_show(vi, 0);
}

int info_visible(void) { return open_; }

uint32_t info_event_id(void) { return open_ ? (showing_next ? D.next.id : D.now.id) : 0; }

static void scroll(int dir) {
    lv_obj_t *box = skin_obj(vi, "text");
    if (!box) return;
    lv_obj_t *t = lv_obj_get_child_count(box) ? lv_obj_get_child(box, 0) : box;
    int step = 3 * lv_font_get_line_height(lv_obj_get_style_text_font(t, LV_PART_MAIN));
    lv_obj_scroll_by_bounded(box, 0, dir > 0 ? step : -step, LV_ANIM_ON);
}

void info_wheel(int dir) {
    if (open_) scroll(dir);
}

int info_key(int key) {
    if (!open_) return 0;
    switch (key) {
    case KEY_BACK:
    case KEY_OK:
    case KEY_YELLOW:
    case KEY_EXIT:
    case KEY_INFO:
        info_close();
        return 1;
    case KEY_RIGHT:
        if (!showing_next && D.have_next) show_event(1);
        return 1;
    case KEY_LEFT:
        if (showing_next && D.have_now) show_event(0);
        return 1;
    case KEY_UP: scroll(1); return 1;
    case KEY_DOWN: scroll(-1); return 1;
    case KEY_CH_UP:
    case KEY_CH_DOWN:
        info_close(); /* channel change is up to TVF */
        return 0;
    default: return 1; /* open: swallow everything else */
    }
}

int info_pointer(int ev, int x, int y) {
    (void) x;
    (void) y;
    if (!open_) return 0;
    if (ev == PTR_UP) info_close();
    return 1;
}

void info_tick(void) {
    static uint32_t last;
    if (!open_) return;
    uint32_t now = lv_tick_get();
    if (now - last < 1000) return;
    last = now;
    update_time();
}
