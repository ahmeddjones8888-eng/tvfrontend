/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * All services - layout as the channel list (epg.c): 10 rows per page, a
 * group label above the first row of a group, Up/Down selects, Left/Right
 * pages, CH+/- jumps to the next/previous group, OK plays.
 * Blue chooses the orbital position (or network), Yellow the grouping, Red
 * the kind, Green opens the options (make a channel, encryption, language).
 * The view (position, grouping, filters) is kept in the prefs ("svc.view").
 */
#include "svclist.h"
#include "choice.h"
#include "i18n.h"

#include "keys.h"
#include "log.h"
#include "prefs.h"
#include "radio.h"
#include "ui.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define SCR_W 1920
#define ROWS 10
#define HDR_H 50
#define FOOT_H 50
#define ROW_H 96
#define ROW_PITCH 97
#define NAME_W 900
#define RIGHT_X 1000
#define RIGHT_W (SCR_W - RIGHT_X - 24)

#define OPA(f) ((lv_opa_t) ((f) * 255 + 0.5))

enum { G_PROVIDER, G_BOUQUET, G_AZ, G_MUX, G_PTY, G_N };
enum { K_ALL, K_TV, K_RADIO, K_HBBTV, K_N };
enum { E_ALL, E_FREE, E_ENC, E_N };

/* ---------------- Data ---------------- */

typedef struct {
    const cJSON *svc;
    int lcn; /* bouquet grouping: its number (0 none) */
} row;

typedef struct {
    char label[128];
    int start;
} grp;

/* a group as the filter (Blue) offers it: its label, how many rows */
typedef struct {
    char label[128];
    int n;
} fgrp;

static svclist_actions act;
static cJSON *g_src;          /* {"sources": [...]} */
static cJSON *g_svc;          /* {"services": [...]} of the source shown */
static cJSON *g_bq;           /* {"bouquets": [...]} of the source shown */
typedef struct {
    const char *id;
    const cJSON *svc;
    int pos; /* in the array of the reply */
} by_id;
static by_id *g_byid; /* the services sorted by serviceId */
static int g_nsvc;
static row *g_rows;
static int g_nrows;
static grp *g_grp;
static int g_ngrp;
static fgrp *g_fgrp; /* all groups before the group filter */
static int g_nfgrp, g_nall;
static char g_err[160];       /* why there is nothing to show */
static char g_note[200];      /* a note in the header until the next key */
static int loading_src, loading_svc, loading_bq;

/* view */
static char v_source[128];
static int v_group = G_PROVIDER, v_kind = K_ALL, v_enc = E_ALL;
static char v_lang[4];
static char v_filter[128]; /* only this group (Blue), "" all */

/* ---------------- State ---------------- */

enum { POP_SOURCES, POP_GROUPS };
static int vis, sel, scroll, popup, popup_mode, popup_idx;
static char want_id[40]; /* to select when the rows are there */

/* ---------------- Objects ---------------- */

typedef struct {
    lv_obj_t *obj, *glabel, *name, *line2, *langs, *ca, *tag;
} row_ui;

static lv_obj_t *root, *hdr_left, *hdr_right, *body, *body_msg;
static lv_obj_t *pop, *pop_title, *pop_list;
static row_ui rows[ROWS];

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

/* the provider of a service ("" none; tvh gives "-" for none too) */
static const char *svc_provider(const cJSON *s) {
    const char *p = jstr(s, "provider");
    return strcmp(p, "-") ? p : "";
}

/* the name of a service; one without (no SDT): "SID n" */
static const char *svc_name(const cJSON *s) {
    static char buf[32];
    const char *n = jstr(s, "name");
    if (*n) return n;
    snprintf(buf, sizeof(buf), "SID %d", (int) jnum(s, "sid"));
    return buf;
}

static int has_str(const cJSON *arr, const char *s) {
    const cJSON *i;
    cJSON_ArrayForEach(i, arr)
    if (cJSON_IsString(i) && !strcmp(i->valuestring, s)) return 1;
    return 0;
}

/* "Deutsch (ger)"; a code without a name as it is */
static const char *lang_label(const char *code, char *out, size_t n) {
    const char *name = i18n_audio_lang(code);
    if (name) snprintf(out, n, "%s (%s)", name, code);
    else snprintf(out, n, "%s", code);
    return out;
}

/* ---------------- Settings ---------------- */

static const char *group_name(int g) {
    switch (g) {
    case G_PROVIDER: return _("By provider");
    case G_BOUQUET: return _("By bouquet");
    case G_AZ: return _("A-Z");
    case G_PTY: return _("By programme type");
    default: return _("By transponder");
    }
}

static const char *kind_name(int k) {
    switch (k) {
    case K_TV: return _("TV");
    case K_RADIO: return _("Radio");
    case K_HBBTV: return "HbbTV";
    default: return _("All kinds");
    }
}

static const char *enc_name(int e) {
    switch (e) {
    case E_FREE: return _("Free");
    case E_ENC: return _("Encrypted");
    default: return _("Free and encrypted");
    }
}

static void view_load(void) {
    const cJSON *v = prefs_get("svc.view");
    if (!cJSON_IsObject(v)) return;
    snprintf(v_source, sizeof(v_source), "%s", jstr(v, "source"));
    v_group = (int) jnum(v, "group") % G_N;
    v_kind = (int) jnum(v, "kind") % K_N;
    v_enc = (int) jnum(v, "enc") % E_N;
    snprintf(v_lang, sizeof(v_lang), "%s", jstr(v, "lang"));
    snprintf(v_filter, sizeof(v_filter), "%s", jstr(v, "filter"));
}

static void view_save(void) {
    cJSON *v = cJSON_CreateObject();
    cJSON_AddStringToObject(v, "source", v_source);
    cJSON_AddNumberToObject(v, "group", v_group);
    cJSON_AddNumberToObject(v, "kind", v_kind);
    cJSON_AddNumberToObject(v, "enc", v_enc);
    cJSON_AddStringToObject(v, "lang", v_lang);
    cJSON_AddStringToObject(v, "filter", v_filter);
    prefs_set("svc.view", v);
}

/* ---------------- Building the rows ---------------- */

/* kind of a service as the filter has it */
static int kind_class(const char *k) {
    if (!strcmp(k, "HbbTV")) return K_HBBTV;
    if (strstr(k, "Radio")) return K_RADIO;
    if (strstr(k, "TV")) return K_TV;
    return K_ALL; /* other, unknown: only without a kind filter */
}

static int passes(const cJSON *s) {
    /* HbbTV: every service that signals HbbTV applications, not only those
     * that are nothing else */
    if (v_kind == K_HBBTV ? !jnum(s, "hbbtv") && kind_class(jstr(s, "kind")) != K_HBBTV
                          : v_kind != K_ALL && kind_class(jstr(s, "kind")) != v_kind)
        return 0;
    int enc = jnum(s, "encrypted") != 0;
    if ((v_enc == E_FREE && enc) || (v_enc == E_ENC && !enc)) return 0;
    if (v_lang[0]) {
        /* sound of no or an unknown language never filtered out */
        const cJSON *a = jget(s, "audio");
        if (cJSON_GetArraySize(a) && !has_str(a, v_lang) && !has_str(a, "und")) return 0;
    }
    return 1;
}

/* by name; services without one after those with one, by SID */
static int cmp_name(const void *a, const void *b) {
    const row *x = a, *y = b;
    const char *nx = jstr(x->svc, "name"), *ny = jstr(y->svc, "name");
    if (!*nx != !*ny) return *nx ? -1 : 1;
    int c = *nx ? strcasecmp(nx, ny) : (int) (jnum(x->svc, "sid") - jnum(y->svc, "sid"));
    return c ? c : strcmp(jstr(x->svc, "serviceId"), jstr(y->svc, "serviceId"));
}

/* provider (those without one at the end), then name */
static int cmp_provider(const void *a, const void *b) {
    const row *x = a, *y = b;
    const char *px = svc_provider(x->svc), *py = svc_provider(y->svc);
    if (!*px != !*py) return *px ? -1 : 1;
    int c = strcasecmp(px, py);
    return c ? c : cmp_name(a, b);
}

/* transponder by frequency, then name */
static int cmp_mux(const void *a, const void *b) {
    const row *x = a, *y = b;
    double fx = atof(jstr(x->svc, "mux")), fy = atof(jstr(y->svc, "mux"));
    if (fx != fy) return fx < fy ? -1 : 1;
    int c = strcmp(jstr(x->svc, "mux"), jstr(y->svc, "mux"));
    return c ? c : cmp_name(a, b);
}

/* programme type of RDS (tvheadend-ng: the one the RDS of the service told
 * last) in the order of its table, those without one at the end, then name */
static int cmp_pty(const void *a, const void *b) {
    const row *x = a, *y = b;
    int px = (int) jnum(x->svc, "rdsPty"), py = (int) jnum(y->svc, "rdsPty");
    if (px != py) {
        if (!px || !py) return px ? -1 : 1;
        return px < py ? -1 : 1;
    }
    return cmp_name(a, b);
}

/* bouquet order: number (none at the end), then name */
static int cmp_lcn(const void *a, const void *b) {
    const row *x = a, *y = b;
    if (x->lcn != y->lcn) {
        if (!x->lcn || !y->lcn) return x->lcn ? -1 : 1;
        return x->lcn < y->lcn ? -1 : 1;
    }
    return cmp_name(a, b);
}

static int cmp_byid(const void *a, const void *b) { return strcmp(((const by_id *) a)->id, ((const by_id *) b)->id); }

static const by_id *svc_by_id(const char *id) {
    if (!g_byid) return NULL;
    by_id key = {id, NULL, 0};
    return bsearch(&key, g_byid, (size_t) g_nsvc, sizeof(*g_byid), cmp_byid);
}

/* label of the group of a row (A-Z: the first letter, digits together) */
static void az_label(const char *name, char *out, size_t n) {
    unsigned char c = (unsigned char) name[0];
    if (!c) snprintf(out, n, "#");
    else if (isdigit(c)) snprintf(out, n, "0-9");
    else if (c < 0x80) snprintf(out, n, "%c", toupper(c));
    else {
        size_t l = 1; /* the whole UTF-8 character */
        while (l < 4 && ((unsigned char) name[l] & 0xC0) == 0x80) l++;
        snprintf(out, n, "%.*s", (int) l, name);
    }
}

static void mux_label(const cJSON *s, char *out, size_t n) {
    const char *m = jstr(s, "mux"), *in = strstr(m, " in ");
    if (in) snprintf(out, n, "%.*s", (int) (in - m), m);
    else snprintf(out, n, "%s", *m ? m : "-");
}

static void add_group(const char *label, int start) {
    grp *g = realloc(g_grp, sizeof(*g_grp) * (size_t) (g_ngrp + 1));
    if (!g) return;
    g_grp = g;
    snprintf(g_grp[g_ngrp].label, sizeof(g_grp[g_ngrp].label), "%s", label);
    g_grp[g_ngrp].start = start;
    g_ngrp++;
}

static void group_rows(void) {
    char cur[128] = "\x01", lab[128];
    for (int i = 0; i < g_nrows; i++) {
        const cJSON *s = g_rows[i].svc;
        if (v_group == G_PROVIDER) snprintf(lab, sizeof(lab), "%s", *svc_provider(s) ? svc_provider(s) : _("No provider"));
        else if (v_group == G_AZ) az_label(*jstr(s, "name") ? jstr(s, "name") : "", lab, sizeof(lab));
        else if (v_group == G_PTY) {
            const char *p = radio_pty_name((int) jnum(s, "rdsPty"));
            snprintf(lab, sizeof(lab), "%s", *p ? p : _("No programme type"));
        }
        else mux_label(s, lab, sizeof(lab));
        if (strcmp(lab, cur)) {
            add_group(lab, i);
            snprintf(cur, sizeof(cur), "%s", lab);
        }
    }
}

static void build_all_rows(void) {
    free(g_rows);
    g_rows = NULL;
    free(g_grp);
    g_grp = NULL;
    g_nrows = g_ngrp = 0;
    if (!g_svc) return;
    const cJSON *svcs = jget(g_svc, "services"), *s;
    int n = cJSON_GetArraySize(svcs);
    if (v_group != G_BOUQUET) {
        g_rows = n ? calloc((size_t) n, sizeof(*g_rows)) : NULL;
        cJSON_ArrayForEach(s, svcs) {
            if (g_rows && passes(s)) g_rows[g_nrows++].svc = s;
        }
        if (g_nrows)
            qsort(g_rows, (size_t) g_nrows, sizeof(*g_rows),
                  v_group == G_PROVIDER ? cmp_provider
                  : v_group == G_AZ     ? cmp_name
                  : v_group == G_PTY    ? cmp_pty
                                        : cmp_mux);
        group_rows();
        return;
    }
    /* by bouquet: each bouquet in the order of its numbers, then the services in none */
    if (!g_bq) return;
    char *seen = n ? calloc((size_t) n, 1) : NULL;
    const cJSON *b;
    cJSON_ArrayForEach(b, jget(g_bq, "bouquets")) {
        const cJSON *list = jget(b, "services"), *e;
        int start = g_nrows, m = cJSON_GetArraySize(list);
        row *r = realloc(g_rows, sizeof(*g_rows) * (size_t) (g_nrows + m + 1));
        if (!r) break;
        g_rows = r;
        cJSON_ArrayForEach(e, list) {
            const by_id *f = svc_by_id(jstr(e, "serviceId"));
            if (!f || !passes(f->svc)) continue;
            g_rows[g_nrows].svc = f->svc;
            g_rows[g_nrows].lcn = (int) jnum(e, "lcn");
            g_nrows++;
            if (seen && f->pos < n) seen[f->pos] = 1; /* in a bouquet */
        }
        if (g_nrows == start) continue;
        qsort(g_rows + start, (size_t) (g_nrows - start), sizeof(*g_rows), cmp_lcn);
        add_group(jstr(b, "name"), start);
    }
    int start = g_nrows, idx = 0;
    row *r = realloc(g_rows, sizeof(*g_rows) * (size_t) (g_nrows + n + 1));
    if (r) {
        g_rows = r;
        cJSON_ArrayForEach(s, svcs) {
            if (!(seen && seen[idx]) && passes(s)) {
                g_rows[g_nrows].svc = s;
                g_rows[g_nrows].lcn = 0;
                g_nrows++;
            }
            idx++;
        }
        if (g_nrows > start) {
            qsort(g_rows + start, (size_t) (g_nrows - start), sizeof(*g_rows), cmp_name);
            add_group(_("In no bouquet"), start);
        }
    }
    free(seen);
}

/* the groups for the filter, then only the rows of the group filtered for
 * (none where it has none now: other filters) */
static void filter_group(void) {
    free(g_fgrp);
    g_fgrp = g_ngrp ? calloc((size_t) g_ngrp, sizeof(*g_fgrp)) : NULL;
    g_nfgrp = g_fgrp ? g_ngrp : 0;
    g_nall = g_nrows;
    for (int i = 0; i < g_nfgrp; i++) {
        snprintf(g_fgrp[i].label, sizeof(g_fgrp[i].label), "%s", g_grp[i].label);
        g_fgrp[i].n = (i + 1 < g_ngrp ? g_grp[i + 1].start : g_nrows) - g_grp[i].start;
    }
    if (!v_filter[0]) return;
    int g;
    for (g = 0; g < g_ngrp && strcmp(g_grp[g].label, v_filter); g++);
    if (g == g_ngrp) {
        g_nrows = g_ngrp = 0;
        return;
    }
    int start = g_grp[g].start, end = g + 1 < g_ngrp ? g_grp[g + 1].start : g_nrows;
    memmove(g_rows, g_rows + start, sizeof(*g_rows) * (size_t) (end - start));
    g_nrows = end - start;
    g_grp[0] = g_grp[g];
    g_grp[0].start = 0;
    g_ngrp = 1;
}

static void build_rows(void) {
    build_all_rows();
    filter_group();
}

static int group_at(int r) {
    int g = 0;
    for (int i = 1; i < g_ngrp; i++)
        if (g_grp[i].start <= r) g = i;
    return g;
}

static int group_starting_at(int r) {
    for (int i = 0; i < g_ngrp; i++)
        if (g_grp[i].start == r) return i;
    return -1;
}

static int find_row(const char *id) {
    if (!id || !*id) return -1;
    for (int i = 0; i < g_nrows; i++)
        if (!strcmp(jstr(g_rows[i].svc, "serviceId"), id)) return i;
    return -1;
}

static void clamp_scroll(void) {
    int smax = g_nrows - ROWS > 0 ? g_nrows - ROWS : 0;
    if (scroll > smax) scroll = smax;
    if (scroll < 0) scroll = 0;
    if (sel >= g_nrows) sel = g_nrows ? g_nrows - 1 : 0;
    if (sel < scroll) scroll = sel;
    if (sel >= scroll + ROWS) scroll = sel - ROWS + 1;
}

/* ---------------- Objects ---------------- */

static lv_obj_t *line_box(lv_obj_t *parent, int x, int y, int w, int h, uint32_t color, lv_opa_t opa) {
    lv_obj_t *o = ui_box(parent, color, opa, 0);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_size(o, w, h);
    return o;
}

static int line_h(int px) { return lv_font_get_line_height(ui_font(px, 0)); }

static void build_row(row_ui *u, int i) {
    u->obj = ui_box(body, UI_BLUE, LV_OPA_TRANSP, 0);
    lv_obj_set_pos(u->obj, 0, i * ROW_PITCH);
    lv_obj_set_size(u->obj, SCR_W, ROW_H);
    lv_obj_set_style_outline_color(u->obj, lv_color_hex(UI_BLUE), 0);
    lv_obj_set_style_outline_pad(u->obj, -2, 0);
    line_box(body, 0, i * ROW_PITCH + ROW_H, SCR_W, 1, 0xFFFFFF, OPA(0.04));

    u->glabel = ui_label(u->obj, 15, 1, UI_BLUE);
    lv_obj_set_style_text_letter_space(u->glabel, 1, 0);
    lv_obj_set_pos(u->glabel, 24, 4);

    u->name = ui_label(u->obj, 28, 0, UI_TEXT);
    lv_obj_set_width(u->name, NAME_W);
    ui_label_dots(u->name);
    lv_obj_set_pos(u->name, 24, 22 + (36 - line_h(28)) / 2);

    u->line2 = ui_label(u->obj, 22, 0, UI_DIM);
    lv_obj_set_width(u->line2, NAME_W);
    ui_label_dots(u->line2);
    lv_obj_set_pos(u->line2, 24, 60 + (30 - line_h(22)) / 2);

    u->tag = ui_label(u->obj, 18, 1, UI_BLUE);
    lv_obj_set_pos(u->tag, NAME_W + 36, 22 + (36 - line_h(18)) / 2);

    u->langs = ui_label(u->obj, 24, 0, UI_TEXT);
    lv_obj_set_width(u->langs, RIGHT_W);
    ui_label_dots(u->langs);
    lv_obj_set_style_text_align(u->langs, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_set_pos(u->langs, RIGHT_X, 22 + (36 - line_h(24)) / 2);

    u->ca = ui_label(u->obj, 22, 0, UI_DIM);
    lv_obj_set_width(u->ca, RIGHT_W);
    ui_label_dots(u->ca);
    lv_obj_set_style_text_align(u->ca, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_set_pos(u->ca, RIGHT_X, 60 + (30 - line_h(22)) / 2);
}

static lv_obj_t *hint(lv_obj_t *parent, const char *text, uint32_t color) {
    lv_obj_t *l = ui_label(parent, 16, 0, color);
    lv_label_set_text(l, text);
    return l;
}

static void hint_sym(lv_obj_t *parent, const char *sym, const char *text) {
    lv_obj_t *box = ui_box(parent, 0, LV_OPA_TRANSP, 0);
    lv_obj_set_size(box, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(box, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(box, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(box, 6, 0);
    lv_obj_t *s = lv_label_create(box);
    lv_obj_set_style_text_font(s, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(s, lv_color_hex(UI_TEXT), 0);
    lv_label_set_text(s, sym);
    hint(box, text, UI_TEXT);
}

void svclist_init(const svclist_actions *a) {
    act = *a;
    view_load();
    lv_obj_t *scr = lv_screen_active();
    root = ui_box(scr, 0x000000, OPA(0.95), 0);
    lv_obj_set_size(root, SCR_W, 1080);
    lv_obj_add_flag(root, LV_OBJ_FLAG_HIDDEN);

    line_box(root, 0, HDR_H - 1, SCR_W, 1, 0xFFFFFF, OPA(0.15));
    hdr_left = ui_label(root, 22, 1, UI_BLUE);
    lv_obj_set_width(hdr_left, 1100);
    ui_label_dots(hdr_left);
    lv_obj_set_pos(hdr_left, 24, (HDR_H - line_h(22)) / 2);
    hdr_right = ui_label(root, 22, 0, UI_DIM);
    lv_obj_set_width(hdr_right, 760);
    ui_label_dots(hdr_right);
    lv_obj_set_style_text_align(hdr_right, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_set_pos(hdr_right, SCR_W - 24 - 760, (HDR_H - line_h(22)) / 2);

    body = ui_box(root, 0, LV_OPA_TRANSP, 0);
    lv_obj_set_pos(body, 0, HDR_H);
    lv_obj_set_size(body, SCR_W, 1080 - HDR_H - FOOT_H);
    for (int i = 0; i < ROWS; i++) build_row(&rows[i], i);
    body_msg = ui_label(body, 30, 0, UI_DIM);
    lv_obj_set_width(body_msg, 1400);
    lv_label_set_long_mode(body_msg, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_align(body_msg, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_center(body_msg);

    lv_obj_t *foot = ui_box(root, 0, LV_OPA_TRANSP, 0);
    lv_obj_set_pos(foot, 0, 1080 - FOOT_H);
    lv_obj_set_size(foot, SCR_W, FOOT_H);
    lv_obj_set_style_border_side(foot, LV_BORDER_SIDE_TOP, 0);
    lv_obj_set_style_border_width(foot, 1, 0);
    lv_obj_set_style_border_color(foot, lv_color_hex(0xFFFFFF), 0);
    lv_obj_set_style_border_opa(foot, OPA(0.1), 0);
    lv_obj_set_flex_flow(foot, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(foot, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(foot, 32, 0);
    lv_obj_set_style_opa(foot, OPA(0.55), 0);
    hint(foot, _("Satellite"), UI_RED);
    hint(foot, _("Options"), UI_GREEN);
    hint(foot, _("Grouping"), UI_YELLOW);
    hint(foot, _("Filter"), UI_HINT_BLUE);
    hint(foot, _("Blue long: channels"), UI_HINT_BLUE);
    hint_sym(foot, LV_SYMBOL_UP LV_SYMBOL_DOWN, _("Select"));
    hint_sym(foot, LV_SYMBOL_LEFT LV_SYMBOL_RIGHT, _("Page"));
    hint(foot, _("CH+/- group"), UI_TEXT);
    hint(foot, _("OK play"), UI_TEXT);

    /* position selection (Red) and group filter (Blue), as the group
     * selection of the channel list */
    pop = ui_box(root, 0x141414, OPA(0.97), 8);
    lv_obj_set_width(pop, 900);
    lv_obj_set_height(pop, LV_SIZE_CONTENT);
    lv_obj_set_style_max_height(pop, 918, 0);
    lv_obj_set_style_border_width(pop, 1, 0);
    lv_obj_set_style_border_color(pop, lv_color_hex(0xFFFFFF), 0);
    lv_obj_set_style_border_opa(pop, OPA(0.15), 0);
    lv_obj_set_style_pad_ver(pop, 24, 0);
    lv_obj_set_flex_flow(pop, LV_FLEX_FLOW_COLUMN);
    lv_obj_add_flag(pop, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scrollbar_mode(pop, LV_SCROLLBAR_MODE_OFF);
    lv_obj_align(pop, LV_ALIGN_CENTER, 0, 0);
    pop_title = ui_label(pop, 24, 1, UI_TEXT);
    lv_obj_set_style_text_opa(pop_title, OPA(0.6), 0);
    lv_obj_set_style_pad_hor(pop_title, 32, 0);
    lv_obj_set_style_pad_bottom(pop_title, 16, 0);
    lv_obj_t *pl = ui_box(pop, 0xFFFFFF, OPA(0.1), 0);
    lv_obj_set_size(pl, lv_pct(100), 1);
    lv_obj_set_style_margin_bottom(pl, 8, 0);
    pop_list = ui_box(pop, 0, LV_OPA_TRANSP, 0);
    lv_obj_set_size(pop_list, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(pop_list, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_add_flag(pop, LV_OBJ_FLAG_HIDDEN);
}

/* ---------------- Drawing ---------------- */

static void fill_row(int i) {
    row_ui *u = &rows[i];
    int r = scroll + i;
    if (r >= g_nrows) {
        lv_obj_add_flag(u->obj, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    lv_obj_remove_flag(u->obj, LV_OBJ_FLAG_HIDDEN);
    const cJSON *s = g_rows[r].svc;
    int g = group_starting_at(r);
    if (g >= 0) {
        lv_label_set_text(u->glabel, g_grp[g].label);
        lv_obj_remove_flag(u->glabel, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(u->glabel, LV_OBJ_FLAG_HIDDEN);
    }
    char buf[256];
    if (g_rows[r].lcn) snprintf(buf, sizeof(buf), "%d  %s", g_rows[r].lcn, svc_name(s));
    else snprintf(buf, sizeof(buf), "%s", svc_name(s));
    lv_label_set_text(u->name, buf);

    /* provider - kind (+ HbbTV) - transponder - network (a position may have
     * several: fixed dish and positioner) */
    char mux[64];
    mux_label(s, mux, sizeof(mux));
    const char *prov = svc_provider(s), *kind = jstr(s, "kind");
    snprintf(buf, sizeof(buf), "%s%s%s%s  \xC2\xB7  %s  \xC2\xB7  %s", prov, *prov ? "  \xC2\xB7  " : "", kind,
             jnum(s, "hbbtv") && strcmp(kind, "HbbTV") ? " + HbbTV" : "", mux, jstr(s, "network"));
    lv_label_set_text(u->line2, buf);

    /* languages of the sound, subtitles */
    size_t l = 0;
    buf[0] = 0;
    const cJSON *x;
    int only_und = cJSON_GetArraySize(jget(s, "audio")) == 1;
    cJSON_ArrayForEach(x, jget(s, "audio")) {
        /* (a track of no language beside named ones: not worth showing) */
        if (!cJSON_IsString(x) || (!strcmp(x->valuestring, "und") && !only_und)) continue;
        l += (size_t) snprintf(buf + l, l < sizeof(buf) ? sizeof(buf) - l : 0, "%s%s", l ? " " : "", x->valuestring);
        if (l >= sizeof(buf)) break;
    }
    if (cJSON_GetArraySize(jget(s, "subtitles")) && l < sizeof(buf)) {
        l += (size_t) snprintf(buf + l, sizeof(buf) - l, "%s%s", l ? "  \xC2\xB7  " : "", _("Subtitles"));
        cJSON_ArrayForEach(x, jget(s, "subtitles")) {
            if (cJSON_IsString(x) && l < sizeof(buf)) l += (size_t) snprintf(buf + l, sizeof(buf) - l, " %s", x->valuestring);
        }
    }
    if (!jget(s, "audio") && !buf[0]) snprintf(buf, sizeof(buf), "%s", _("Language unknown"));
    lv_label_set_text(u->langs, buf);

    /* CA systems / free */
    l = 0;
    buf[0] = 0;
    const char *shown[16];
    int nshown = 0;
    cJSON_ArrayForEach(x, jget(s, "ca")) {
        const char *n = jstr(x, "name");
        /* (one CA system has several CAIDs: its name once) */
        int k;
        for (k = 0; k < nshown && strcmp(shown[k], n); k++);
        if (!*n || k < nshown || l >= sizeof(buf)) continue;
        if (nshown < (int) (sizeof(shown) / sizeof(shown[0]))) shown[nshown++] = n;
        l += (size_t) snprintf(buf + l, sizeof(buf) - l, "%s%s", l ? ", " : "", n);
    }
    if (!buf[0]) snprintf(buf, sizeof(buf), "%s", jnum(s, "encrypted") ? _("Encrypted") : _("Free"));
    lv_label_set_text(u->ca, buf);
    lv_obj_set_style_text_color(u->ca, lv_color_hex(jnum(s, "encrypted") ? UI_RED : UI_DIM), 0);

    lv_label_set_text(u->tag, jnum(s, "channelId") ? _("CHANNEL") : "");
    lv_obj_set_style_bg_opa(u->obj, r == sel ? OPA(0.25) : LV_OPA_TRANSP, 0);
    lv_obj_set_style_outline_width(u->obj, r == sel ? 2 : 0, 0);
}

static void update_header(void) {
    char buf[320], lang[80];
    snprintf(buf, sizeof(buf), "%s  \xC2\xB7  %s  \xC2\xB7  %s%s%s", _("All services"), v_source[0] ? v_source : "-",
             group_name(v_group), v_filter[0] ? ": " : "", v_filter);
    lv_label_set_text(hdr_left, buf);
    snprintf(buf, sizeof(buf), "%s  \xC2\xB7  %s  \xC2\xB7  %s  \xC2\xB7  %d %s", kind_name(v_kind), enc_name(v_enc),
             v_lang[0] ? lang_label(v_lang, lang, sizeof(lang)) : _("All languages"), g_nrows, _("services"));
    lv_label_set_text(hdr_right, g_note[0] ? g_note : buf);
    lv_obj_set_style_text_color(hdr_right, lv_color_hex(g_note[0] ? UI_YELLOW : UI_DIM), 0);
}

static void render(void) {
    update_header();
    const char *msg = NULL;
    if (g_err[0]) msg = g_err;
    else if (loading_src || loading_svc || (v_group == G_BOUQUET && loading_bq)) msg = _("Loading ...");
    else if (!g_nrows) msg = _("No services (other filters?)");
    if (msg) {
        lv_label_set_text(body_msg, msg);
        lv_obj_remove_flag(body_msg, LV_OBJ_FLAG_HIDDEN);
        for (int i = 0; i < ROWS; i++) lv_obj_add_flag(rows[i].obj, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    lv_obj_add_flag(body_msg, LV_OBJ_FLAG_HIDDEN);
    for (int i = 0; i < ROWS; i++) fill_row(i);
}

static void update_selection(int old) {
    for (int i = 0; i < ROWS; i++) {
        int r = scroll + i;
        if (r == old || r == sel) fill_row(i);
    }
}

/* the rows anew (filter, grouping, data), keeping the selected service */
static void rebuild(void) {
    char keep[40] = "";
    if (want_id[0]) snprintf(keep, sizeof(keep), "%s", want_id);
    else if (sel < g_nrows && g_rows) snprintf(keep, sizeof(keep), "%s", jstr(g_rows[sel].svc, "serviceId"));
    int top = sel - scroll;
    build_rows();
    int idx = find_row(keep);
    if (idx >= 0) {
        sel = idx;
        scroll = want_id[0] ? idx - ROWS / 2 : idx - top;
    } else if (sel >= g_nrows) {
        sel = 0;
        scroll = 0;
    }
    /* looked for once the rows are there; until then (the bouquets still
     * loading) the service stays the one to select */
    if (g_nrows) want_id[0] = 0;
    else if (keep[0]) snprintf(want_id, sizeof(want_id), "%s", keep);
    clamp_scroll();
    if (vis) render();
}

/* ---------------- Loading ---------------- */

static const cJSON *source_entry(const char *label) {
    const cJSON *s;
    cJSON_ArrayForEach(s, jget(g_src, "sources")) {
        if (!strcmp(jstr(s, "label"), label)) return s;
    }
    return NULL;
}

static void load_source(void) {
    const cJSON *s = source_entry(v_source);
    if (!s) return;
    cJSON_Delete(g_svc);
    cJSON_Delete(g_bq);
    g_svc = g_bq = NULL;
    free(g_byid);
    g_byid = NULL;
    g_nsvc = 0;
    build_rows();
    loading_svc = 1;
    loading_bq = 0;
    g_err[0] = 0;
    if (act.request_services) act.request_services(*jstr(s, "orbital") ? jstr(s, "orbital") : NULL,
                                                   *jstr(s, "network") ? jstr(s, "network") : NULL);
    if (v_group == G_BOUQUET) {
        loading_bq = 1;
        if (act.request_bouquets) act.request_bouquets(*jstr(s, "orbital") ? jstr(s, "orbital") : "");
    }
    if (vis) render();
}

static void error_text(const char *err) {
    if (!strcmp(err, "noaccess"))
        snprintf(g_err, sizeof(g_err), "%s", _("The TVH user may not play services (right \"Advanced streaming\")"));
    else if (!strcmp(err, "offline")) snprintf(g_err, sizeof(g_err), "%s", _("No connection to the TVH server"));
    else snprintf(g_err, sizeof(g_err), "%s (%s)", _("This TVH server does not list its services"), err);
}

void svclist_on_sources(cJSON *msg) {
    loading_src = 0;
    const char *err = jstr(msg, "error");
    if (*err) {
        error_text(err);
        cJSON_Delete(msg);
        if (vis) render();
        return;
    }
    cJSON_Delete(g_src);
    g_src = msg;
    /* the position chosen last, else the one with the most services */
    if (!source_entry(v_source)) {
        const cJSON *s, *best = NULL;
        cJSON_ArrayForEach(s, jget(g_src, "sources")) {
            if (!best || jnum(s, "services") > jnum(best, "services")) best = s;
        }
        snprintf(v_source, sizeof(v_source), "%s", best ? jstr(best, "label") : "");
    }
    if ((!g_svc || (v_group == G_BOUQUET && !g_bq)) && !loading_svc && !loading_bq) load_source();
    else if (vis) render();
}

void svclist_on_services(cJSON *msg) {
    loading_svc = 0;
    const char *err = jstr(msg, "error");
    if (*err) {
        error_text(err);
        cJSON_Delete(msg);
        if (vis) render();
        return;
    }
    /* a reply for another position than the one chosen by now: ignored */
    const cJSON *s = source_entry(v_source);
    if (s && strcmp(jstr(msg, "orbital"), jstr(s, "orbital")) == 0 && strcmp(jstr(msg, "network"), jstr(s, "network")) == 0) {
        cJSON_Delete(g_svc);
        g_svc = msg;
        free(g_byid);
        const cJSON *svcs = jget(g_svc, "services"), *x;
        g_nsvc = 0;
        g_byid = calloc((size_t) cJSON_GetArraySize(svcs) + 1, sizeof(*g_byid));
        cJSON_ArrayForEach(x, svcs) {
            if (!g_byid) break;
            g_byid[g_nsvc].id = jstr(x, "serviceId");
            g_byid[g_nsvc].svc = x;
            g_byid[g_nsvc].pos = g_nsvc;
            g_nsvc++;
        }
        if (g_byid) qsort(g_byid, (size_t) g_nsvc, sizeof(*g_byid), cmp_byid);
        g_err[0] = 0;
        mt_log("[svclist] %d services of %s", g_nsvc, v_source);
        rebuild();
    } else {
        cJSON_Delete(msg);
    }
}

void svclist_on_bouquets(cJSON *msg) {
    loading_bq = 0;
    const char *err = jstr(msg, "error");
    if (*err) {
        error_text(err);
        cJSON_Delete(msg);
        if (vis) render();
        return;
    }
    cJSON_Delete(g_bq);
    g_bq = msg;
    mt_log("[svclist] %d bouquets of %s", cJSON_GetArraySize(jget(g_bq, "bouquets")), v_source);
    if (v_group == G_BOUQUET) rebuild();
}

void svclist_channel_added(const char *service_id) {
    (void) service_id;
    if (g_src && source_entry(v_source)) {
        if (sel < g_nrows && g_rows) snprintf(want_id, sizeof(want_id), "%s", jstr(g_rows[sel].svc, "serviceId"));
        load_source();
    }
}

/* ---------------- Position selection (Red), group filter (Blue) ---------------- */

static int nsources(void) { return cJSON_GetArraySize(jget(g_src, "sources")); }

/* entries of the popup: the positions, or "All" and the groups */
static int pop_count(void) { return popup_mode == POP_SOURCES ? nsources() : g_nfgrp + 1; }

static const char *filter_title(void) {
    switch (v_group) {
    case G_PROVIDER: return _("Filter by provider");
    case G_BOUQUET: return _("Filter by bouquet");
    case G_AZ: return _("Filter by first letter");
    case G_PTY: return _("Filter by programme type");
    default: return _("Filter by transponder");
    }
}

/* label, number of services and whether it is the current one of entry i */
static const char *pop_entry(int i, int *n, int *cur) {
    if (popup_mode == POP_SOURCES) {
        const cJSON *s = cJSON_GetArrayItem(jget(g_src, "sources"), i);
        *n = (int) jnum(s, "services");
        *cur = !strcmp(jstr(s, "label"), v_source);
        return jstr(s, "label");
    }
    if (i == 0) {
        *n = g_nall;
        *cur = !v_filter[0];
        return _("All");
    }
    *n = g_fgrp[i - 1].n;
    *cur = v_filter[0] && !strcmp(g_fgrp[i - 1].label, v_filter);
    return g_fgrp[i - 1].label;
}

static void popup_render(void) {
    lv_obj_clean(pop_list);
    for (int i = 0, n = pop_count(); i < n; i++) {
        int cnt, cur;
        const char *label = pop_entry(i, &cnt, &cur);
        lv_obj_t *it = ui_box(pop_list, UI_BLUE, i == popup_idx ? OPA(0.25) : LV_OPA_TRANSP, 0);
        lv_obj_set_size(it, lv_pct(50), LV_SIZE_CONTENT);
        lv_obj_set_style_pad_hor(it, 32, 0);
        lv_obj_set_style_pad_ver(it, 12, 0);
        lv_obj_t *l = ui_label(it, 26, 0, cur ? UI_BLUE : UI_TEXT);
        lv_obj_set_width(l, lv_pct(100));
        ui_label_dots(l);
        lv_label_set_text_fmt(l, "%s  (%d)", label, cnt);
    }
    lv_obj_update_layout(pop);
    lv_obj_t *it = lv_obj_get_child(pop_list, popup_idx);
    if (it) lv_obj_scroll_to_view_recursive(it, LV_ANIM_OFF);
}

static void popup_move(int d) {
    int n = popup_idx + d;
    if (n < 0 || n >= pop_count()) return;
    lv_obj_t *o = lv_obj_get_child(pop_list, popup_idx);
    if (o) lv_obj_set_style_bg_opa(o, LV_OPA_TRANSP, 0);
    popup_idx = n;
    o = lv_obj_get_child(pop_list, popup_idx);
    if (o) {
        lv_obj_set_style_bg_opa(o, OPA(0.25), 0);
        lv_obj_scroll_to_view_recursive(o, LV_ANIM_OFF);
    }
}

static void popup_show(int mode) {
    popup_mode = mode;
    if (!pop_count()) return;
    popup = 1;
    popup_idx = 0;
    for (int i = 0, n = pop_count(); i < n; i++) {
        int cnt, cur;
        pop_entry(i, &cnt, &cur);
        if (cur) popup_idx = i;
    }
    lv_label_set_text(pop_title, mode == POP_SOURCES ? _("Satellites and networks") : filter_title());
    lv_obj_remove_flag(pop, LV_OBJ_FLAG_HIDDEN);
    popup_render();
}

static void popup_hide(void) {
    popup = 0;
    lv_obj_add_flag(pop, LV_OBJ_FLAG_HIDDEN);
}

static void choose_source(int i) {
    const cJSON *s = cJSON_GetArrayItem(jget(g_src, "sources"), i);
    if (!s) return;
    if (strcmp(jstr(s, "label"), v_source)) {
        snprintf(v_source, sizeof(v_source), "%s", jstr(s, "label"));
        v_filter[0] = 0; /* the groups of another position */
        view_save();
        sel = scroll = 0;
        load_source();
    }
}

static void choose_filter(int i) {
    const char *f = i > 0 && i <= g_nfgrp ? g_fgrp[i - 1].label : "";
    if (!strcmp(f, v_filter)) return;
    snprintf(v_filter, sizeof(v_filter), "%s", f);
    view_save();
    rebuild();
}

static void popup_choose(int i) {
    popup_hide();
    if (popup_mode == POP_SOURCES) choose_source(i);
    else choose_filter(i);
}

/* ---------------- Options (Green) ---------------- */

static char opt_langs[CHOICE_MAX][4];
static char opt_labels[CHOICE_MAX][80];
static int opt_nlangs;

static char opt_id[40], opt_name[128];

static void on_lang(void *user, int index) {
    (void) user;
    if (index < 0) return;
    if (index == 0) v_lang[0] = 0;
    else if (index - 1 < opt_nlangs) snprintf(v_lang, sizeof(v_lang), "%s", opt_langs[index - 1]);
    view_save();
    rebuild();
}

/* the languages of the sound in the services of the position, most used first */
static void lang_menu(void) {
    typedef struct {
        char code[4];
        int n;
    } lc;
    lc *v = NULL;
    int nv = 0;
    const cJSON *s, *a;
    cJSON_ArrayForEach(s, jget(g_svc, "services")) {
        cJSON_ArrayForEach(a, jget(s, "audio")) {
            if (!cJSON_IsString(a) || !strcmp(a->valuestring, "und") || strlen(a->valuestring) != 3) continue;
            int k;
            for (k = 0; k < nv && strcmp(v[k].code, a->valuestring); k++);
            if (k == nv) {
                lc *w = realloc(v, sizeof(*v) * (size_t) (nv + 1));
                if (!w) break;
                v = w;
                snprintf(v[nv].code, sizeof(v[nv].code), "%s", a->valuestring);
                v[nv++].n = 0;
            }
            v[k].n++;
        }
    }
    /* most used first (simple selection sort, few entries) */
    for (int i = 0; i < nv; i++)
        for (int j = i + 1; j < nv; j++)
            if (v[j].n > v[i].n) {
                lc t = v[i];
                v[i] = v[j];
                v[j] = t;
            }
    const char *labels[CHOICE_MAX];
    labels[0] = _("All languages");
    opt_nlangs = 0;
    int checked = 0;
    for (int i = 0; i < nv && opt_nlangs < CHOICE_MAX - 1; i++) {
        snprintf(opt_langs[opt_nlangs], sizeof(opt_langs[0]), "%s", v[i].code);
        if (!strcmp(v[i].code, v_lang)) checked = opt_nlangs + 1;
        labels[opt_nlangs + 1] = lang_label(v[i].code, opt_labels[opt_nlangs], sizeof(opt_labels[0]));
        opt_nlangs++;
    }
    free(v);
    choice_open(_("Language of the sound"), labels, opt_nlangs + 1, checked, checked, on_lang, NULL);
}

static void on_kind(void *user, int index) {
    (void) user;
    if (index < 0 || index >= K_N || index == v_kind) return;
    v_kind = index;
    view_save();
    rebuild();
}

static void on_enc(void *user, int index) {
    (void) user;
    if (index < 0 || index >= E_N || index == v_enc) return;
    v_enc = index;
    view_save();
    rebuild();
}

static void kind_menu(void) {
    const char *labels[K_N];
    for (int i = 0; i < K_N; i++) labels[i] = kind_name(i);
    choice_open(_("Kind"), labels, K_N, v_kind, v_kind, on_kind, NULL);
}

static void enc_menu(void) {
    const char *labels[E_N];
    for (int i = 0; i < E_N; i++) labels[i] = enc_name(i);
    choice_open(_("Encryption"), labels, E_N, v_enc, v_enc, on_enc, NULL);
}

/* Yellow: the grouping (another one: the filter of the old groups goes) */
static void on_group(void *user, int index) {
    (void) user;
    if (index < 0 || index >= G_N || index == v_group) return;
    v_group = index;
    v_filter[0] = 0;
    view_save();
    if (v_group == G_BOUQUET && !g_bq && !loading_bq && source_entry(v_source)) {
        loading_bq = 1;
        if (act.request_bouquets) act.request_bouquets(jstr(source_entry(v_source), "orbital"));
    }
    rebuild();
}

static void group_menu(void) {
    const char *labels[G_N];
    for (int i = 0; i < G_N; i++) labels[i] = group_name(i);
    choice_open(_("Grouping"), labels, G_N, v_group, v_group, on_group, NULL);
}

/* Green: a service without a channel can be made one; kind, encryption and
 * language each in a list of their own */
enum { O_CHANNEL, O_KIND, O_ENC, O_LANG };
static int opt_act[4];

static void on_option(void *user, int index) {
    (void) user;
    if (index < 0 || index >= 4) return;
    switch (opt_act[index]) {
    case O_CHANNEL:
        if (opt_id[0] && act.add_channel) act.add_channel(opt_id, opt_name);
        break;
    case O_KIND: kind_menu(); break;
    case O_ENC: enc_menu(); break;
    case O_LANG: lang_menu(); break;
    default: break;
    }
}

static void options(void) {
    static char l[4][200];
    char lang[80];
    const char *labels[4];
    int n = 0;
    const cJSON *s = sel < g_nrows && g_rows ? g_rows[sel].svc : NULL;
    opt_id[0] = opt_name[0] = 0;
    if (s && !jnum(s, "channelId")) {
        snprintf(opt_id, sizeof(opt_id), "%s", jstr(s, "serviceId"));
        snprintf(opt_name, sizeof(opt_name), "%s", svc_name(s));
        snprintf(l[n], sizeof(l[n]), "%s: %s", _("Make a channel of it"), opt_name);
        opt_act[n++] = O_CHANNEL;
    }
    snprintf(l[n], sizeof(l[n]), "%s: %s \xE2\x80\xA6", _("Kind"), kind_name(v_kind));
    opt_act[n++] = O_KIND;
    snprintf(l[n], sizeof(l[n]), "%s: %s \xE2\x80\xA6", _("Encryption"), enc_name(v_enc));
    opt_act[n++] = O_ENC;
    snprintf(l[n], sizeof(l[n]), "%s: %s \xE2\x80\xA6", _("Language of the sound"),
             v_lang[0] ? lang_label(v_lang, lang, sizeof(lang)) : _("All languages"));
    opt_act[n++] = O_LANG;
    for (int i = 0; i < n; i++) labels[i] = l[i];
    choice_open(_("Options"), labels, n, -1, 0, on_option, NULL);
}

/* ---------------- Navigation ---------------- */

static void to_group(int g) {
    if (g < 0 || g >= g_ngrp) return;
    sel = g_grp[g].start;
    scroll = sel;
    clamp_scroll();
    render();
}

static void move_up(void) {
    if (sel <= 0) return;
    int old = sel--;
    if (sel < scroll) {
        scroll = scroll - ROWS > 0 ? scroll - ROWS : 0;
        render();
    } else {
        update_selection(old);
    }
}

static void move_down(void) {
    if (sel >= g_nrows - 1) return;
    int old = sel++;
    if (sel >= scroll + ROWS) {
        int smax = g_nrows - ROWS > 0 ? g_nrows - ROWS : 0;
        scroll = scroll + ROWS < smax ? scroll + ROWS : smax;
        render();
    } else {
        update_selection(old);
    }
}

static void page_up(void) {
    sel = sel - ROWS > 0 ? sel - ROWS : 0;
    scroll = scroll - ROWS > 0 ? scroll - ROWS : 0;
    render();
}

static void page_down(void) {
    int max = g_nrows - 1;
    sel = sel + ROWS < max ? sel + ROWS : max;
    int smax = g_nrows - ROWS > 0 ? g_nrows - ROWS : 0;
    scroll = scroll + ROWS < smax ? scroll + ROWS : smax;
    if (sel < 0) sel = 0;
    render();
}

static void play_selected(void) {
    if (sel >= g_nrows || !g_rows) return;
    const cJSON *s = g_rows[sel].svc;
    char id[40], name[128];
    snprintf(id, sizeof(id), "%s", jstr(s, "serviceId"));
    snprintf(name, sizeof(name), "%s", svc_name(s));
    mt_log("[svclist] play %s \"%s\"", id, name);
    svclist_close();
    if (act.play) act.play(id, name);
}

/* ---------------- Interface ---------------- */

/* the positions (again, after a refusal), then the services of the one chosen */
static void load_sources(void) {
    g_err[0] = 0;
    cJSON_Delete(g_src);
    g_src = NULL;
    loading_src = 1;
    if (act.request_sources) act.request_sources();
}

void svclist_on_connected(void) {
    if (!vis || !g_err[0]) return;
    load_sources();
    render();
}

void svclist_open(const char *playing_id) {
    if (vis) return;
    vis = 1;
    popup_hide();
    snprintf(want_id, sizeof(want_id), "%s", playing_id ? playing_id : "");
    lv_obj_remove_flag(root, LV_OBJ_FLAG_HIDDEN);
    if (!g_src || g_err[0]) {
        load_sources(); /* (after a refusal: the right may have been given since) */
    } else if (!g_svc && !loading_svc) {
        load_source();
    } else if (want_id[0]) {
        rebuild();
    }
    render();
}

void svclist_close(void) {
    if (!vis) return;
    vis = 0;
    popup_hide();
    lv_obj_add_flag(root, LV_OBJ_FLAG_HIDDEN);
}

int svclist_visible(void) { return vis; }

void svclist_note(const char *text) {
    snprintf(g_note, sizeof(g_note), "%s", text ? text : "");
    if (vis) update_header();
}

int svclist_key(int key) {
    if (!vis) return 0;
    if (g_note[0]) {
        g_note[0] = 0;
        update_header();
    }
    if (popup) {
        switch (key) {
        case KEY_UP: popup_move(-2); break;
        case KEY_DOWN: popup_move(2); break;
        case KEY_LEFT: popup_move(-1); break;
        case KEY_RIGHT: popup_move(1); break;
        case KEY_OK: popup_choose(popup_idx); break;
        case KEY_BACK:
        case KEY_RED:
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
    case KEY_CH_UP:
        if (g_ngrp) to_group((group_at(sel) + 1) % g_ngrp);
        break;
    case KEY_CH_DOWN:
        if (g_ngrp) to_group((group_at(sel) - 1 + g_ngrp) % g_ngrp);
        break;
    case KEY_OK: play_selected(); break;
    case KEY_BACK: svclist_close(); break;
    case KEY_RED: popup_show(POP_SOURCES); break;
    case KEY_GREEN: options(); break;
    case KEY_YELLOW: group_menu(); break;
    case KEY_BLUE: popup_show(POP_GROUPS); break;
    default: break;
    }
    return 1;
}

int svclist_pointer(int ev, int x, int y) {
    if (!vis) return 0;
    if (popup) {
        int n = (int) lv_obj_get_child_count(pop_list);
        for (int i = 0; i < n; i++) {
            if (!ui_hit(lv_obj_get_child(pop_list, i), x, y)) continue;
            if (i != popup_idx) popup_move(i - popup_idx);
            if (ev == PTR_UP) popup_choose(i);
            break;
        }
        return 1;
    }
    for (int i = 0; i < ROWS; i++) {
        if (scroll + i >= g_nrows || !ui_hit(rows[i].obj, x, y)) continue;
        int r = scroll + i;
        if (r != sel) {
            int old = sel;
            sel = r;
            update_selection(old);
        }
        if (ev == PTR_UP) play_selected();
        break;
    }
    return 1;
}

void svclist_wheel(int dir) {
    if (!vis) return;
    if (popup) popup_move(dir > 0 ? -1 : 1);
    else if (dir > 0) move_up();
    else move_down();
}

int svclist_step(const char *cur_id, int dir, char *id, size_t idn, char *name, size_t namen) {
    if (!g_nrows) return 0;
    int i = find_row(cur_id);
    i = i < 0 ? 0 : (i + (dir > 0 ? 1 : -1) + g_nrows) % g_nrows;
    const cJSON *s = g_rows[i].svc;
    snprintf(id, idn, "%s", jstr(s, "serviceId"));
    snprintf(name, namen, "%s", svc_name(s));
    sel = i;
    clamp_scroll();
    return 1;
}
