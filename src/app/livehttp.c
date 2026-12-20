/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "livehttp.h"

#include "cJSON.h"
#include "htsp.h"
#include "http.h"
#include "i18n.h"
#include "log.h"
#include "prefs.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TRIES 2 /* this many starts without a picture: back to HTSP */

static struct {
    char host[64], login[400]; /* login: "user:pass@" for the URL */
    int port;
    int num;              /* channel (number, for the preference) */
    unsigned long id;     /* its id in tvheadend, 0 = cannot play over HTTP */
    int on, pid;          /* plays over HTTP, with this audio track (0 = by preference) */
    int played;           /* ... and had a picture, since the channel started */
    int given_up;         /* not again for this start of the channel */
    cJSON *pending;       /* the choice, remembered once it plays */
} L = {.port = 9981};

static int g_merged;

static void pref_key(char *out, size_t n) { snprintf(out, n, "audio.%d", L.num); }

static const char *str(const cJSON *o, const char *k) {
    const cJSON *i = cJSON_GetObjectItemCaseSensitive(o, k);
    return cJSON_IsString(i) && i->valuestring ? i->valuestring : "";
}

void livehttp_init(const char *host, int http_port, const char *user, const char *pass) {
    snprintf(L.host, sizeof(L.host), "%s", host ? host : "");
    http_url_userinfo(user, pass, L.login, sizeof(L.login));
    if (http_port > 0) L.port = http_port;
}

/* the channel id of htsp://host:port/<id>; 0 for anything else: a service, a channel with a stream
 * profile or a regional variant (its HTTP stream would be that of the default) */
static unsigned long channel_id(const char *url) {
    if (strncmp(url, "htsp://", 7)) return 0;
    const char *p = strchr(url + 7, '/');
    char *end;
    if (!p || p[1] < '0' || p[1] > '9') return 0;
    unsigned long id = strtoul(p + 1, &end, 10);
    return *end ? 0 : id;
}

void livehttp_channel(int num, const char *live_url) {
    char key[32], ver[64];
    L.num = num;
    L.id = L.host[0] ? channel_id(live_url) : 0;
    L.on = L.pid = L.played = L.given_up = 0;
    cJSON_Delete(L.pending);
    L.pending = NULL;
    if (!L.id) return;
    pref_key(key, sizeof(key));
    const char *made_with = str(prefs_get(key), "http");
    htsp_server_version(ver, sizeof(ver));
    L.on = made_with[0] && !strcmp(made_with, ver);
    if (L.on) mt_log("[livehttp] channel %d: audio track remembered over HTTP", num);
    else if (made_with[0])
        mt_log("[livehttp] channel %d: tvheadend %s instead of %s - HTSP first", num, ver, made_with);
}

int livehttp_on(void) { return L.on; }

int livehttp_url(char *url, size_t n, int *pid) {
    if (!L.on) return 0;
    snprintf(url, n, "http://%s%s:%d/stream/channelid/%lu?profile=pass", L.login, L.host, L.port, L.id);
    *pid = L.pid;
    return 1;
}

int livehttp_choose(const player_track *t) {
    char key[32], ver[64];
    /* in the HTTP stream itself all tracks are plain ones: AC-4 stays there, with any other the
     * channel goes back to HTSP */
    int was = L.on, on = L.id && (t->http || (was && !strcmp(t->codec, "ac4")));
    cJSON *p = cJSON_CreateObject();
    cJSON_AddStringToObject(p, "lang", t->lang);
    cJSON_AddNumberToObject(p, "type", t->type);
    cJSON_AddStringToObject(p, "codec", t->codec);
    if (!was || (on && t->pid != L.pid)) L.played = L.given_up = 0; /* a new try */
    L.on = on;
    L.pid = on ? t->pid : 0;
    cJSON_Delete(L.pending);
    L.pending = NULL;
    if (on) {
        htsp_server_version(ver, sizeof(ver));
        cJSON_AddStringToObject(p, "http", ver);
        L.pending = p;
    } else {
        pref_key(key, sizeof(key));
        prefs_set(key, p);
    }
    if (on != was) mt_log("[livehttp] channel %d: %s", L.num, on ? "over HTTP from here on" : "back to HTSP");
    return on || was;
}

void livehttp_playing(void) {
    L.played |= L.on;
    if (!L.pending) return;
    char key[32];
    pref_key(key, sizeof(key));
    prefs_set(key, L.pending);
    L.pending = NULL;
}

int livehttp_failed(int times) {
    if (!L.on || L.played || times < TRIES) return 0;
    mt_log("[livehttp] channel %d: no picture over HTTP - back to HTSP", L.num);
    L.on = L.pid = 0;
    L.given_up = 1;
    cJSON_Delete(L.pending);
    L.pending = NULL;
    return 1;
}

void livehttp_pmt_merged(void) { __atomic_store_n(&g_merged, 1, __ATOMIC_RELEASE); }
int livehttp_merged(void) { return __atomic_exchange_n(&g_merged, 0, __ATOMIC_ACQ_REL); }

int livehttp_wanted(const player_track *t, int n, int cur) {
    if (L.on || L.given_up || !L.id) return -1;
    char key[32];
    pref_key(key, sizeof(key));
    const cJSON *p = prefs_get(key), *type = cJSON_GetObjectItemCaseSensitive(p, "type");
    const char *codec = str(p, "codec"), *lang = str(p, "lang");
    if (!codec[0] || (cur >= 0 && cur < n && !strcmp(t[cur].codec, codec))) return -1;
    for (int i = 0; i < n; i++)
        if (t[i].http && !strcmp(t[i].codec, codec) && !strcmp(t[i].lang, lang) &&
            t[i].type == (cJSON_IsNumber(type) ? type->valueint : 0))
            return i;
    return -1;
}

const char *livehttp_or(const char *text) {
    return L.on ? _("Not with this audio track: it comes over HTTP") : text;
}
