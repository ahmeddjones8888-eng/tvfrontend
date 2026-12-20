/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "recbrowser.h"
#include "i18n.h"

#include "choice.h"
#include "keys.h"
#include "log.h"
#include "skin.h"
#include "ui.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/* The skin draws the list (layout "recordings", param "rows": rows of a page). Values: folder (the one that is open),
 * pos, num, count, empty (what stands there instead of a list), loading; detail, icon, title, sub, meta, meta2, tech,
 * status, desc, progress (of 1000, "" = none) of the selected row; list "rows" of the kind "row": sel, title, sub,
 * icon, badge (how many are in it), timers (the folder of what is scheduled), live, watched, progress. */
#define MAX_PAGE 16

enum { R_REC, R_FOLDER, R_TIMERS, R_TIMER };

typedef struct {
    int type;
    const cJSON *item;  /* R_REC: recording, R_TIMER: timer */
    char title[256];    /* folder */
    const cJSON **items; /* folder: recordings, newest first */
    int nitems;
} row_t;

static recbrowser_actions act;
static cJSON *recs, *timers;
static int have_recs;
static row_t *rows;
static int nrows, sel, scroll, vis;
static char folder[256]; /* "" = top level */
static int in_folder, in_timers;
static char root_key[300], focus[64];

static skin_view *vb;
static int page = 9;

/* options of the open selection */
static const char *opt_action[4];
static int n_opt;
static cJSON *opt_item; /* a copy of the recording or timer: the lists can come anew while the menu is open */

/* ---------------- Helpers ---------------- */

static const char *jstr(const cJSON *o, const char *k) {
    const cJSON *i = cJSON_GetObjectItemCaseSensitive(o, k);
    return cJSON_IsString(i) && i->valuestring ? i->valuestring : "";
}

static double jnum(const cJSON *o, const char *k) {
    const cJSON *i = cJSON_GetObjectItemCaseSensitive(o, k);
    return cJSON_IsNumber(i) ? i->valuedouble : 0;
}

static int jtrue(const cJSON *o, const char *k) { return cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(o, k)); }

static int has(const cJSON *o, const char *k) {
    const cJSON *i = cJSON_GetObjectItemCaseSensitive(o, k);
    return i && !cJSON_IsNull(i) && !cJSON_IsFalse(i) && !(cJSON_IsString(i) && !*i->valuestring);
}

void rec_fmt_date(long t, char *out, size_t n) {
    time_t tt = (time_t) t, now = time(NULL);
    struct tm tm, tn;
    localtime_r(&tt, &tm);
    localtime_r(&now, &tn);
    if (tm.tm_year != tn.tm_year)
        snprintf(out, n, _("%s %02d/%02d/%04d %02d:%02d"), ui_weekday(tm.tm_wday), tm.tm_mday, tm.tm_mon + 1,
                 tm.tm_year + 1900, tm.tm_hour, tm.tm_min);
    else
        snprintf(out, n, _("%s %02d/%02d %02d:%02d"), ui_weekday(tm.tm_wday), tm.tm_mday, tm.tm_mon + 1, tm.tm_hour,
                 tm.tm_min);
}

void rec_fmt_duration(double s, char *out, size_t n) {
    long x = s > 0 ? (long) s : 0;
    long h = x / 3600, m = (x % 3600) / 60, sec = x % 60;
    if (h) snprintf(out, n, "%ld:%02ld:%02ld", h, m, sec);
    else snprintf(out, n, "%ld:%02ld", m, sec);
}

static void fmt_len(double s, char *out, size_t n) {
    if (s < 60) snprintf(out, n, "%d s", (int) s);
    else snprintf(out, n, "%d min", (int) (s / 60 + 0.5));
}

static const char *rec_title(const cJSON *r) {
    const char *t = jstr(r, "title");
    return *t ? t : (*jstr(r, "channelName") ? jstr(r, "channelName") : "?");
}

static void row_key(const row_t *r, char *out, size_t n) {
    if (!r) {
        out[0] = 0;
        return;
    }
    switch (r->type) {
    case R_FOLDER: snprintf(out, n, "f:%s", r->title); break;
    case R_TIMERS: snprintf(out, n, "f:\001timers"); break;
    case R_TIMER: snprintf(out, n, "t:%.0f", jnum(r->item, "timerId")); break;
    default: snprintf(out, n, "r:%s", jstr(r->item, "id")); break;
    }
}

/* ---------------- Building the rows ---------------- */

static void free_rows(void) {
    for (int i = 0; i < nrows; i++) free(rows[i].items);
    free(rows);
    rows = NULL;
    nrows = 0;
}

static row_t *add_row(int *cap) {
    if (nrows == *cap) {
        *cap = *cap ? *cap * 2 : 64;
        row_t *n = realloc(rows, (size_t) *cap * sizeof(row_t));
        if (!n) return NULL;
        rows = n;
    }
    row_t *r = &rows[nrows++];
    memset(r, 0, sizeof(*r));
    return r;
}

static void ensure_visible(void) {
    if (sel < scroll) scroll = sel;
    if (sel >= scroll + page) scroll = sel - page + 1;
    int max = nrows - page > 0 ? nrows - page : 0;
    if (scroll > max) scroll = max;
    if (scroll < 0) scroll = 0;
}

/* a recording while the list is grouped */
typedef struct {
    const char *title;
    const cJSON *item;
    int pos; /* in the list of tvrec */
} titled;

static int cmp_titled(const void *a, const void *b) {
    const titled *x = a, *y = b;
    int c = strcmp(x->title, y->title);
    return c ? c : x->pos - y->pos;
}

static void rebuild(void) {
    char prev[300];
    row_key(sel < nrows ? &rows[sel] : NULL, prev, sizeof(prev));
    free_rows();
    int cap = 0;
    int nrec = cJSON_GetArraySize(recs), nt = cJSON_GetArraySize(timers);

    if (in_timers) {
        for (int i = 0; i < nt; i++) {
            row_t *r = add_row(&cap);
            if (!r) break;
            r->type = R_TIMER;
            r->item = cJSON_GetArrayItem(timers, i);
        }
    } else {
        /* groups by title, in the order of the first (= newest) recording */
        int in_folder_found = 0;
        if (!in_folder && nt) {
            row_t *r = add_row(&cap);
            if (r) {
                r->type = R_TIMERS;
                r->nitems = nt;
            }
        }
        /* sorted by title, one title is a run; it is listed where its first recording is */
        titled *by = calloc((size_t) nrec + 1, sizeof(*by));
        int *run = calloc((size_t) nrec + 1, sizeof(*run)); /* of the first recording of a title: its run + 1 */
        int n = 0;
        const cJSON *rec;
        cJSON_ArrayForEach(rec, recs) {
            if (!by || n >= nrec) break;
            by[n] = (titled){rec_title(rec), rec, n};
            n++;
        }
        if (n > 1) qsort(by, (size_t) n, sizeof(*by), cmp_titled);
        for (int i = 0; run && i < n; i++)
            if (!i || strcmp(by[i].title, by[i - 1].title) != 0) run[by[i].pos] = i + 1;
        for (int i = 0; run && i < n; i++) {
            if (!run[i]) continue;
            const titled *g = &by[run[i] - 1];
            int m = 1;
            while (g + m < by + n && !strcmp(g[m].title, g->title)) m++;
            if (in_folder) {
                if (strcmp(g->title, folder) != 0) continue;
                in_folder_found = 1;
                for (int k = 0; k < m; k++) {
                    row_t *r = add_row(&cap);
                    if (!r) break;
                    r->type = R_REC;
                    r->item = g[k].item;
                }
                continue;
            }
            const cJSON **items = m > 1 ? calloc((size_t) m, sizeof(*items)) : NULL;
            row_t *r = add_row(&cap);
            if (!r) {
                free(items);
                break;
            }
            r->type = R_REC;
            r->item = g->item;
            if (items) {
                for (int k = 0; k < m; k++) items[k] = g[k].item;
                r->type = R_FOLDER;
                r->item = NULL;
                snprintf(r->title, sizeof(r->title), "%s", g->title);
                r->items = items;
                r->nitems = m;
            }
        }
        free(by);
        free(run);
        if (in_folder && !in_folder_found) { /* folder has become empty */
            in_folder = 0;
            folder[0] = 0;
            rebuild();
            return;
        }
    }

    /* find the selection again: focus recording (also inside its folder), otherwise the previous row */
    int idx = -1;
    for (int i = 0; i < nrows && idx < 0; i++) {
        row_t *r = &rows[i];
        if (focus[0]) {
            if (r->type == R_REC && !strcmp(jstr(r->item, "id"), focus)) idx = i;
            for (int k = 0; r->type == R_FOLDER && k < r->nitems; k++)
                if (!strcmp(jstr(r->items[k], "id"), focus)) idx = i;
        } else {
            char key[300];
            row_key(r, key, sizeof(key));
            if (!strcmp(key, prev)) idx = i;
        }
    }
    focus[0] = 0;
    if (idx >= 0) sel = idx;
    if (sel > nrows - 1) sel = nrows - 1;
    if (sel < 0) sel = 0;
    ensure_visible();
}

/* ---------------- Drawing ---------------- */

static void row_text(int i, const char *title, const char *sub) {
    char one[512];
    ui_oneline(one, sizeof(one), title, sizeof(one) - 1);
    skin_item_str(vb, "rows", i, "title", one);
    skin_item_str(vb, "rows", i, "sub", sub);
}

/* how far a recording was watched, of 1000 ("" = not begun, or not to be shown) */
static const char *progress(const cJSON *it, char *out, size_t n) {
    double pos = jnum(it, "position"), dur = jnum(it, "duration");
    out[0] = 0;
    if (pos > 0 && dur > 0 && !jtrue(it, "watched") && strcmp(jstr(it, "state"), "recording") != 0)
        snprintf(out, n, "%d", pos >= dur ? 1000 : (int) (pos / dur * 1000));
    return out;
}

static void fill_row(int i) {
    int r_i = scroll + i;
    if (i < 0 || r_i >= nrows) return;
    const row_t *r = &rows[r_i];
    const cJSON *it = r->item;
    char a[96], c[64], line[512], prog[16];
    skin_item_int(vb, "rows", i, "sel", r_i == sel);
    skin_item_int(vb, "rows", i, "timers", r->type == R_TIMERS);
    skin_item_str(vb, "rows", i, "icon", it ? jstr(it, "icon") : "");
    skin_item_int(vb, "rows", i, "live", it && !strcmp(jstr(it, "state"), "recording"));
    skin_item_int(vb, "rows", i, "watched", r->type == R_REC && jtrue(it, "watched"));
    skin_item_str(vb, "rows", i, "progress", r->type == R_REC ? progress(it, prog, sizeof(prog)) : "");
    if (r->type == R_TIMERS || r->type == R_FOLDER) skin_item_int(vb, "rows", i, "badge", r->nitems);
    else skin_item_str(vb, "rows", i, "badge", "");

    if (r->type == R_TIMERS) {
        const cJSON *t = cJSON_GetArrayItem(timers, 0);
        rec_fmt_date((long) jnum(t, "start"), a, sizeof(a));
        snprintf(line, sizeof(line), _("next: %s \xC2\xB7 %s"), jstr(t, "title"), a);
        row_text(i, _("Scheduled"), line);
        return;
    }
    if (r->type == R_FOLDER) {
        int unseen = 0;
        for (int k = 0; k < r->nitems; k++)
            if (!jtrue(r->items[k], "watched")) unseen++;
        rec_fmt_date((long) jnum(r->items[0], "start"), a, sizeof(a));
        if (unseen < r->nitems)
            snprintf(line, sizeof(line), _("%d recordings \xC2\xB7 %d unwatched \xC2\xB7 latest %s"), r->nitems, unseen, a);
        else snprintf(line, sizeof(line), _("%d recordings \xC2\xB7 latest %s"), r->nitems, a);
        row_text(i, r->title, line);
        return;
    }
    rec_fmt_date((long) jnum(it, "start"), a, sizeof(a));
    fmt_len(r->type == R_TIMER ? jnum(it, "stop") - jnum(it, "start") : jnum(it, "duration"), c, sizeof(c));
    snprintf(line, sizeof(line), "%s \xC2\xB7 %s \xC2\xB7 %s", a, jstr(it, "channelName"), c);
    if (r->type == R_TIMER) {
        char t[512];
        snprintf(t, sizeof(t), "%s%s%s", jstr(it, "title"), *jstr(it, "subtitle") ? " \xE2\x80\x94 " : "",
                 jstr(it, "subtitle"));
        row_text(i, t, line);
        return;
    }
    /* recording: inside a folder the subtitle as title */
    row_text(i, in_folder && *jstr(it, "subtitle") ? jstr(it, "subtitle") : rec_title(it), line);
}

static void fill_detail(void) {
    row_t *r = sel < nrows ? &rows[sel] : NULL;
    char a[96], b[96], c[64], line[1024];
    skin_int(vb, "detail", r != NULL);
    if (!r) return;
    int rec = r->type == R_REC || r->type == R_TIMER;
    skin_str(vb, "icon", rec ? jstr(r->item, "icon") : "");
    skin_str(vb, "sub", rec ? jstr(r->item, "subtitle") : "");
    skin_str(vb, "desc", rec ? jstr(r->item, "description") : "");
    skin_str(vb, "meta2", "");
    skin_str(vb, "tech", "");
    skin_str(vb, "progress", r->type == R_REC ? progress(r->item, c, sizeof(c)) : "");
    if (r->type == R_TIMERS) {
        skin_str(vb, "title", _("Scheduled recordings"));
        snprintf(line, sizeof(line), _("%d timers"), r->nitems);
        skin_str(vb, "meta", line);
        skin_str(vb, "status", _("OK: open"));
        return;
    }
    if (r->type == R_FOLDER) {
        skin_str(vb, "title", r->title);
        /* channels of the recordings */
        line[0] = 0;
        size_t o = 0;
        for (int k = 0; k < r->nitems; k++) {
            const char *cn = jstr(r->items[k], "channelName");
            if (!*cn || strstr(line, cn)) continue;
            o += (size_t) snprintf(line + o, sizeof(line) - o, "%s%s", o ? ", " : "", cn);
            if (o >= sizeof(line)) break;
        }
        char m[1200];
        snprintf(m, sizeof(m), _("%d recordings \xC2\xB7 %s"), r->nitems, line);
        skin_str(vb, "meta", m);
        rec_fmt_date((long) jnum(r->items[r->nitems - 1], "start"), a, sizeof(a));
        rec_fmt_date((long) jnum(r->items[0], "start"), b, sizeof(b));
        snprintf(line, sizeof(line), "%s \xE2\x80\x93 %s", a, b);
        skin_str(vb, "meta2", line);
        skin_str(vb, "status", _("OK: open"));
        return;
    }
    const cJSON *it = r->item;
    skin_str(vb, "title", jstr(it, "title"));
    rec_fmt_date((long) jnum(it, "start"), a, sizeof(a));
    if (r->type == R_TIMER) {
        fmt_len(jnum(it, "stop") - jnum(it, "start"), c, sizeof(c));
        snprintf(line, sizeof(line), "%s \xC2\xB7 %s \xC2\xB7 %s", a, jstr(it, "channelName"), c);
        skin_str(vb, "meta", line);
        int o = snprintf(line, sizeof(line), "%s",
                         !strcmp(jstr(it, "state"), "recording") ? _("Recording") : _("Scheduled"));
        if (has(it, "autorecId")) {
            if (*jstr(it, "seriesTitle"))
                snprintf(line + o, sizeof(line) - (size_t) o, _(" \xC2\xB7 series \xE2\x80\x9E%s\xE2\x80\x9C"),
                         jstr(it, "seriesTitle"));
            else snprintf(line + o, sizeof(line) - (size_t) o, "%s", _(" \xC2\xB7 series"));
        }
        skin_str(vb, "status", line);
        return;
    }
    fmt_len(jnum(it, "duration"), c, sizeof(c));
    snprintf(line, sizeof(line), "%s \xC2\xB7 %s \xC2\xB7 %s", a, jstr(it, "channelName"), c);
    skin_str(vb, "meta", line);
    int o = 0;
    if (*jstr(it, "video")) o += snprintf(line + o, sizeof(line) - (size_t) o, "%s \xC2\xB7 ", jstr(it, "video"));
    if (*jstr(it, "audio")) o += snprintf(line + o, sizeof(line) - (size_t) o, "%s \xC2\xB7 ", jstr(it, "audio"));
    snprintf(line + o, sizeof(line) - (size_t) o, "%.1f GB", jnum(it, "size") / 1e9);
    skin_str(vb, "tech", line);
    line[0] = 0;
    if (!strcmp(jstr(it, "state"), "recording")) snprintf(line, sizeof(line), "%s", _("Recording"));
    else if (jtrue(it, "watched")) snprintf(line, sizeof(line), "%s", _("Watched"));
    else if (jnum(it, "position") > 0) {
        rec_fmt_duration(jnum(it, "position"), b, sizeof(b));
        snprintf(line, sizeof(line), _("Resume at %s"), b);
    }
    if (*jstr(it, "error")) {
        size_t l = strlen(line);
        snprintf(line + l, sizeof(line) - l, "%s%s", l ? " \xC2\xB7 " : "", jstr(it, "error"));
    }
    skin_str(vb, "status", line);
}

static void fill_pos(void) {
    skin_int(vb, "num", sel + 1);
    skin_int(vb, "count", nrows);
    skin_fmt(vb, "pos", "%d / %d", sel + 1, nrows);
}

static void render(void) {
    int n = have_recs ? nrows - scroll : 0;
    if (n > page) n = page;
    skin_str(vb, "folder", in_timers ? _("Scheduled") : in_folder ? folder : "");
    skin_list_begin(vb, "rows");
    for (int i = 0; i < n; i++) skin_list_add(vb, "rows", "row");
    for (int i = 0; i < n; i++) fill_row(i);
    skin_list_end(vb, "rows");
    skin_str(vb, "empty", n > 0 ? "" : !have_recs ? _("Loading \xE2\x80\xA6") : in_timers ? _("Nothing scheduled") : _("No recordings"));
    skin_int(vb, "loading", !have_recs);
    if (n <= 0) {
        skin_int(vb, "detail", 0);
        skin_str(vb, "pos", "");
        return;
    }
    fill_pos();
    fill_detail();
}

/* built, or built anew with another skin: as many rows as it shows */
static void built(skin_view *v, void *user) {
    (void) user;
    page = skin_param(v, "rows", 9);
    if (page < 1 || page > MAX_PAGE) page = 9;
    if (!vb || !have_recs) return;
    ensure_visible();
    render();
}


/* ---------------- Interface ---------------- */

void recbrowser_init(const recbrowser_actions *a) {
    act = *a;
    vb = skin_view_new("recordings", lv_screen_active(), built, NULL);
}

void recbrowser_open(const char *focus_id) {
    snprintf(focus, sizeof(focus), "%s", focus_id ? focus_id : "");
    if (!vis) {
        vis = 1;
        skin_show(vb, 1);
        skin_front(vb);
    }
    if (have_recs) rebuild();
    render();
    if (act.request) act.request();
}

void recbrowser_close(void) {
    if (!vis) return;
    vis = 0;
    skin_show(vb, 0);
}

int recbrowser_visible(void) { return vis; }

/* The rows point into the lists, and rebuild() still reads the selected row of the old ones for
 * its key: the old list goes only after it. */
void recbrowser_on_recordings(cJSON *list) {
    cJSON *old = recs;
    recs = cJSON_IsArray(list) ? list : (cJSON_Delete(list), cJSON_CreateArray());
    have_recs = 1;
    rebuild();
    cJSON_Delete(old);
    if (vis) render();
}

void recbrowser_on_timers(cJSON *list) {
    cJSON *old = timers;
    timers = cJSON_IsArray(list) ? list : (cJSON_Delete(list), cJSON_CreateArray());
    if (have_recs) rebuild(); /* (no rows before the first list of recordings) */
    cJSON_Delete(old);
    if (have_recs && vis) render();
}

static void move(int d) {
    if (!nrows) return;
    int old_scroll = scroll, old = sel;
    sel += d;
    if (sel < 0) sel = 0;
    if (sel > nrows - 1) sel = nrows - 1;
    if (sel == old) return;
    ensure_visible();
    if (scroll != old_scroll) {
        render();
        return;
    }
    fill_row(old - scroll);
    fill_row(sel - scroll);
    fill_pos();
    fill_detail();
}

static void on_option(void *user, int i) {
    (void) user;
    if (i < 0 || i >= n_opt || !opt_item) return;
    if (!act.play) return;
    if (!strcmp(opt_action[i], "resume")) act.play(jstr(opt_item, "id"), 0);
    else if (!strcmp(opt_action[i], "start")) act.play(jstr(opt_item, "id"), 1);
    else if (act.timer_action) act.timer_action(opt_action[i], opt_item, (int) jnum(opt_item, "channelNumber"));
}

static void select_row(void) {
    if (sel >= nrows) return;
    row_t *r = &rows[sel];
    const char *labels[4];
    char l0[96];
    if (r->type == R_TIMER) {
        const cJSON *t = r->item;
        n_opt = 0;
        labels[n_opt] = !strcmp(jstr(t, "state"), "recording") ? _("Stop recording") : _("Cancel recording");
        opt_action[n_opt++] = "cancel";
        if (has(t, "autorecId")) {
            labels[n_opt] = _("Delete series recording");
            opt_action[n_opt++] = "cancelSeries";
        } else if (has(t, "eventId")) {
            labels[n_opt] = _("Record series");
            opt_action[n_opt++] = "recordSeries";
        }
        cJSON_Delete(opt_item);
        opt_item = cJSON_Duplicate(t, 1);
        choice_open(jstr(t, "title"), labels, n_opt, -1, 0, on_option, NULL);
        return;
    }
    if (r->type == R_FOLDER || r->type == R_TIMERS) {
        row_key(r, root_key, sizeof(root_key));
        if (r->type == R_TIMERS) in_timers = 1;
        else {
            in_folder = 1;
            snprintf(folder, sizeof(folder), "%s", r->title);
        }
        sel = 0;
        scroll = 0;
        rebuild();
        sel = 0;
        scroll = 0;
        render();
        return;
    }
    const cJSON *it = r->item;
    double pos = jnum(it, "position");
    if (pos > 30 && !jtrue(it, "watched")) {
        char d[32];
        rec_fmt_duration(pos, d, sizeof(d));
        snprintf(l0, sizeof(l0), _("Resume at %s"), d);
        labels[0] = l0;
        labels[1] = _("From the beginning");
        opt_action[0] = "resume";
        opt_action[1] = "start";
        n_opt = 2;
        cJSON_Delete(opt_item);
        opt_item = cJSON_Duplicate(it, 1);
        choice_open(*jstr(it, "subtitle") ? jstr(it, "subtitle") : jstr(it, "title"), labels, 2, -1, 0, on_option,
                    NULL);
    } else {
        if (act.play) act.play(jstr(it, "id"), 0);
    }
}

static void back(void) {
    if (in_folder || in_timers) {
        in_folder = in_timers = 0;
        folder[0] = 0;
        rebuild();
        for (int i = 0; i < nrows; i++) {
            char k[300];
            row_key(&rows[i], k, sizeof(k));
            if (!strcmp(k, root_key)) sel = i;
        }
        ensure_visible();
        render();
        return;
    }
    recbrowser_close();
    if (act.closed) act.closed();
}

int recbrowser_pointer(int ev, int x, int y) {
    if (!vis) return 0;
    int hit = skin_item_at(vb, "rows", x, y);
    if (hit >= 0) hit += scroll;
    if (hit >= nrows) hit = -1;
    if (hit >= 0 && hit != sel) move(hit - sel);
    if (ev == PTR_UP && hit >= 0) select_row();
    return 1;
}

int recbrowser_key(int key) {
    if (!vis) return 0;
    switch (key) {
    case KEY_UP: move(-1); break;
    case KEY_DOWN: move(1); break;
    case KEY_LEFT:
    case KEY_CH_UP: move(-page); break;
    case KEY_RIGHT:
    case KEY_CH_DOWN: move(page); break;
    case KEY_OK: select_row(); break;
    case KEY_BACK:
    case KEY_STOP: back(); break;
    default: break;
    }
    return 1;
}
