/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "radio.h"

#include "skin.h"
#include "ui.h"
#include "i18n.h"
#include "imgtrim.h"
#include "src/misc/cache/instance/lv_image_cache.h"

#include <stdlib.h>

#include <stdio.h>
#include <string.h>
#include <time.h>

/* The skin draws the screen (layout "radio"). Values: num, name, logo, tp, ta (an announcement is on), pty (the programme
 * type) with alarm/test, play (the song, RT+), text (the RadioText), now.time, now.title, now.timed, now.progress,
 * next, clock; picture "slide" with the value slide. The box with the id "card" is moved about. Params: "margin" (of the
 * places of the card), "banner_top" (a card just tuned to stays above it). */
#define RADIO_MOVE_MS 60000 /* the card moves this often */

static skin_view *vr;
static int vis;
static char pty_text[160];
static char play_text[520];
static char sig[2048];
static epg_entry cur_now;
static uint32_t moved_at, ticked_at, seed;
static int centered; /* at its place after tuning, not moved yet */
static int32_t card_x, card_y; /* else: where it is */
static char cur_station[160]; /* number and name: another station moves the card back */
/* the slide of the station's slideshow that is on: in the place of the logo */
static lv_image_dsc_t slide_dsc;
static uint8_t *slide_px;
static unsigned slide_serial;

/* the place of the card, which is as high as what it shows */
static void place(lv_obj_t *bg, lv_obj_t *card) {
    int margin = skin_param(vr, "margin", 60), top = skin_param(vr, "banner_top", 668);
    int32_t h = lv_obj_get_height(card), end = lv_obj_get_height(bg) - margin;
    if (centered) {
        /* after tuning to a station: at the top, clear of the banner at the
         * bottom (it begins at banner_top); a card too high for that goes up
         * as far as it can */
        int32_t y = margin;
        if (y + h > top - 10) y = top - 10 - h;
        if (y < 16) y = 16;
        lv_obj_align(card, LV_ALIGN_TOP_MID, 0, y);
        return;
    }
    int32_t w = lv_obj_get_width(card), right = lv_obj_get_width(bg) - margin;
    if (card_y + h > end) card_y = end - h; /* grew: stay on the screen */
    if (card_x + w > right) card_x = right - w;
    lv_obj_align(card, LV_ALIGN_TOP_LEFT, card_x, card_y); /* not set_pos: that keeps the centring */
}

static void layout(void) {
    lv_obj_t *bg = skin_root(vr), *card = skin_obj(vr, "card");
    if (!bg || !card) return;
    lv_obj_update_layout(bg);
    place(bg, card);
}

/* (the logo comes when it has been fetched) */
static void on_size(lv_event_t *e) {
    if (vr) place(skin_root(vr), lv_event_get_target_obj(e));
}

static void built(skin_view *v, void *user) {
    (void) user;
    lv_obj_t *card = skin_obj(v, "card");
    if (card) lv_obj_add_event_cb(card, on_size, LV_EVENT_SIZE_CHANGED, NULL);
    if (vr) layout();
}

static void radio_text(const char *key, const char *text) {
    char t[520]; /* (a whole dynamic label of DAB has 400) */
    ui_oneline(t, sizeof(t), text ? text : "", sizeof(t) - 1);
    skin_str(vr, key, t);
}

void radio_init(void) {
    centered = 1;
    vr = skin_view_new("radio", lv_screen_active(), built, NULL);
    seed = lv_tick_get() | 1;
}

void radio_set_slide(unsigned serial, const uint8_t *data, size_t len) {
    if (serial == slide_serial) return;
    slide_serial = serial;
    uint8_t *px = NULL;
    int w = 0, h = 0;
    if (serial && data && !img_decode(data, len, 960, 540, &px, &w, &h)) px = NULL;
    skin_picture(vr, "slide", NULL);
    /* LVGL may have the old pixels in its cache under this descriptor */
    if (slide_px) lv_image_cache_drop(&slide_dsc);
    free(slide_px);
    slide_px = px;
    if (px) {
        memset(&slide_dsc, 0, sizeof(slide_dsc));
        slide_dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
        slide_dsc.header.cf = LV_COLOR_FORMAT_ARGB8888;
        slide_dsc.header.w = (uint32_t) w;
        slide_dsc.header.h = (uint32_t) h;
        slide_dsc.header.stride = (uint32_t) w * 4;
        slide_dsc.data = px;
        slide_dsc.data_size = (uint32_t) w * (uint32_t) h * 4;
        skin_picture(vr, "slide", &slide_dsc);
    }
    skin_int(vr, "slide", px != NULL); /* none any more: the logo again */
    layout();
}

static void fmt_range(const epg_entry *e, char *out, size_t n) {
    char a[8], b[8];
    if (!e || !e->start) {
        out[0] = 0;
        return;
    }
    ui_fmt_hm(e->start, a, sizeof(a));
    ui_fmt_hm(e->stop, b, sizeof(b));
    snprintf(out, n, "%s - %s", a, b);
}

static void update_time(void) {
    long now = (long) time(NULL);
    char hm[8];
    ui_fmt_hm(now, hm, sizeof(hm));
    skin_str(vr, "clock", hm);
    int timed = cur_now.start && cur_now.stop > cur_now.start;
    skin_int(vr, "now.timed", timed);
    if (!timed) return;
    long total = cur_now.stop - cur_now.start, done = now - cur_now.start;
    if (done < 0) done = 0;
    if (done > total) done = total;
    skin_int(vr, "now.progress", (int) (done * 1000 / total));
}

void radio_set(int number, const char *nm, const char *icon_url, const char *text, int traffic,
               const epg_entry *now, const epg_entry *next) {
    char s[sizeof(sig)];
    snprintf(s, sizeof(s), "%d|%s|%s|%s|%d|%ld|%s|%ld|%s", number, nm ? nm : "", icon_url ? icon_url : "",
             text ? text : "", traffic, now ? now->start : 0, now ? now->title : "", next ? next->start : 0,
             next ? next->title : "");
    if (!strcmp(s, sig)) return;
    snprintf(sig, sizeof(sig), "%s", s);

    /* (a service without a channel: no number, as in the banner) */
    if (number > 0) skin_int(vr, "num", number);
    else skin_str(vr, "num", "");
    skin_str(vr, "name", nm ? nm : "");
    skin_int(vr, "tp", (traffic & 3) != 0);
    skin_int(vr, "ta", traffic & 1);
    skin_str(vr, "logo", icon_url ? icon_url : "");
    char st[sizeof(cur_station)];
    snprintf(st, sizeof(st), "%d|%s", number, nm ? nm : "");
    if (strcmp(st, cur_station) != 0) {
        /* another station (services all have number 0): the card back to the top (the
         * banner shows now), and it stays a while */
        snprintf(cur_station, sizeof(cur_station), "%s", st);
        centered = 1;
        moved_at = lv_tick_get();
    }
    radio_text("text", text);
    memset(&cur_now, 0, sizeof(cur_now));
    if (now) cur_now = *now;
    char r[32], t[256], l[320];
    fmt_range(now, r, sizeof(r));
    skin_str(vr, "now.time", r);
    radio_text("now.title", now ? now->title : "");
    /* the next one: its start and title */
    ui_oneline(t, sizeof(t), next ? next->title : "", sizeof(t) - 1);
    if (next && next->start && t[0]) {
        ui_fmt_hm(next->start, r, sizeof(r));
        snprintf(l, sizeof(l), "%s  %s", r, t);
    } else {
        snprintf(l, sizeof(l), "%s", t);
    }
    skin_str(vr, "next", l);
    update_time();
    layout();
}

void radio_set_playing(const char *text) {
    if (!strcmp(play_text, text ? text : "")) return;
    snprintf(play_text, sizeof(play_text), "%s", text ? text : "");
    radio_text("play", play_text);
    layout();
}

const char *radio_pty_name(int pty) {
    static const char *const names[32] = {
        "",
        N_("News"),
        N_("Current affairs"),
        N_("Information"),
        N_("Sport"),
        N_("Education"),
        N_("Drama"),
        N_("Culture"),
        N_("Science"),
        N_("Varied"),
        N_("Pop music"),
        N_("Rock music"),
        N_("Easy listening"),
        N_("Light classical"),
        N_("Serious classical"),
        N_("Other music"),
        N_("Weather"),
        N_("Finance"),
        N_("Children's programmes"),
        N_("Social affairs"),
        N_("Religion"),
        N_("Phone-in"),
        N_("Travel"),
        N_("Leisure"),
        N_("Jazz music"),
        N_("Country music"),
        N_("National music"),
        N_("Oldies music"),
        N_("Folk music"),
        N_("Documentary"),
        N_("Alarm test"),
        N_("Alarm"),
    };
    return pty > 0 && pty < 32 ? _(names[pty]) : "";
}

void radio_set_pty(int pty, const char *ptyn) {
    char t[sizeof(pty_text)];
    const char *n = radio_pty_name(pty);
    if (ptyn && ptyn[0]) snprintf(t, sizeof(t), n[0] ? "%s: %s" : "%s%s", n, ptyn);
    else snprintf(t, sizeof(t), "%s", n);
    if (!strcmp(t, pty_text)) return;
    snprintf(pty_text, sizeof(pty_text), "%s", t);
    skin_int(vr, "alarm", pty == 31);
    skin_int(vr, "test", pty == 30);
    skin_str(vr, "pty", t);
    layout();
}

/* another place for the card, within the margins of the screen */
static void move_card(void) {
    lv_obj_t *bg = skin_root(vr), *card = skin_obj(vr, "card");
    if (!bg || !card) return;
    int margin = skin_param(vr, "margin", 60);
    seed = seed * 1103515245u + 12345u;
    int32_t w = lv_obj_get_width(bg) - lv_obj_get_width(card) - 2 * margin;
    int32_t h = lv_obj_get_height(bg) - lv_obj_get_height(card) - 2 * margin;
    card_x = margin + (w > 0 ? (int32_t) ((seed >> 8) % (uint32_t) w) : 0);
    seed = seed * 1103515245u + 12345u;
    card_y = margin + (h > 0 ? (int32_t) ((seed >> 8) % (uint32_t) h) : 0);
    centered = 0;
    layout();
}

void radio_show(int on) {
    if (on == vis) return;
    vis = on;
    if (on) {
        centered = 1; /* a new radio session starts at the top */
        moved_at = ticked_at = lv_tick_get();
        update_time();
    }
    skin_show(vr, on);
    if (on) layout();
}

int radio_visible(void) { return vis; }

void radio_tick(void) {
    if (!radio_visible()) return;
    uint32_t t = lv_tick_get();
    if (t - ticked_at >= 1000) {
        ticked_at = t;
        update_time();
    }
    if (t - moved_at >= RADIO_MOVE_MS) {
        moved_at = t;
        move_card();
    }
}
