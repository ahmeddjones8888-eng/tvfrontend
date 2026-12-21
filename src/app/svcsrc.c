/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "svcsrc.h"

#include "htsp.h"
#include "i18n.h"
#include "log.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define PAGE 5000 /* services per getServices request (tvh's limit) */
#define OURS 32   /* seqs of our requests remembered: late replies are ours too */

static svcsrc_actions act;

static int seq_sources = -1, seq_services = -1, seq_bq_list = -1, seq_bq_one = -1, seq_add = -1;
static int ours[OURS], nours;

/* services: one orbital position or network, page by page */
static char svc_orbital[16], svc_network[128];
static int svc_offset;
static cJSON *svc_acc;

/* bouquets: the list, then the services of each one by one */
static char bq_orbital[16];
static cJSON *bq_todo, *bq_acc;
static int bq_idx;

static char add_id[40];

static const cJSON *jget(const cJSON *o, const char *k) { return cJSON_GetObjectItemCaseSensitive(o, k); }
static const char *jstr(const cJSON *o, const char *k) {
    const cJSON *i = jget(o, k);
    return cJSON_IsString(i) && i->valuestring ? i->valuestring : "";
}
static double jnum(const cJSON *o, const char *k) {
    const cJSON *i = jget(o, k);
    return cJSON_IsNumber(i) ? i->valuedouble : 0;
}

static int request(const char *method, cJSON *args) {
    int seq = htsp_request(method, args);
    cJSON_Delete(args);
    if (seq >= 0) ours[nours++ % OURS] = seq;
    return seq;
}

static int is_ours(int seq) {
    for (int i = 0; i < OURS && i < nours; i++)
        if (ours[i] == seq) return 1;
    return 0;
}

/* why a reply has nothing: "noaccess" (no right), tvh's error text, NULL = none */
static const char *refusal(const cJSON *j) {
    if (jnum(j, "noaccess")) return "noaccess";
    const char *e = jstr(j, "error");
    return *e ? e : NULL;
}

static cJSON *error_doc(const char *err) {
    cJSON *d = cJSON_CreateObject();
    cJSON_AddStringToObject(d, "error", err);
    return d;
}

void svcsrc_init(const svcsrc_actions *a) { act = *a; }

/* ---------------- Sources ---------------- */

void svcsrc_sources(void) {
    cJSON *a = cJSON_CreateObject();
    cJSON_AddNumberToObject(a, "summary", 1);
    cJSON_AddNumberToObject(a, "unique", 1);
    seq_sources = request("getServices", a);
    if (seq_sources < 0 && act.sources) act.sources(error_doc("offline"));
}

/* "19.2E" -> 19.2, "5W" -> -5; NAN for anything else */
static double orbital_pos(const char *s) {
    char *end;
    double v = strtod(s, &end);
    if (end == s || (*end != 'E' && *end != 'W') || end[1]) return NAN;
    return *end == 'W' ? -v : v;
}

static int cmp_source(const void *a, const void *b) {
    const cJSON *x = *(const cJSON *const *) a, *y = *(const cJSON *const *) b;
    double px = orbital_pos(jstr(x, "orbital")), py = orbital_pos(jstr(y, "orbital"));
    if (!isnan(px) && !isnan(py)) return px < py ? -1 : px > py;
    if (!isnan(px) != !isnan(py)) return isnan(px) ? 1 : -1; /* positions first */
    return strcasecmp(jstr(x, "label"), jstr(y, "label"));
}

static void on_sources(cJSON *j) {
    const char *err = refusal(j);
    if (err) {
        if (act.sources) act.sources(error_doc(err));
        return;
    }
    /* one entry per orbital position, one per network without one */
    cJSON *list = cJSON_CreateArray();
    const cJSON *n;
    cJSON_ArrayForEach(n, jget(j, "networks")) {
        const char *orb = jstr(n, "orbital"), *net = jstr(n, "network");
        const char *label = *orb ? orb : net;
        if (!*label) continue;
        cJSON *e = NULL, *x;
        cJSON_ArrayForEach(x, list)
        if (!strcmp(jstr(x, "label"), label)) e = x;
        if (!e) {
            e = cJSON_CreateObject();
            cJSON_AddStringToObject(e, "label", label);
            if (*orb) cJSON_AddStringToObject(e, "orbital", orb);
            else cJSON_AddStringToObject(e, "network", net);
            cJSON_AddNumberToObject(e, "services", 0);
            cJSON_AddItemToArray(list, e);
        }
        cJSON_SetNumberValue(cJSON_GetObjectItemCaseSensitive(e, "services"),
                             jnum(e, "services") + jnum(n, "services"));
    }
    /* sorted: the orbital positions from west to east, then the rest by name */
    int cnt = cJSON_GetArraySize(list);
    cJSON **v = cnt ? calloc((size_t) cnt, sizeof(*v)) : NULL;
    int k = 0;
    while (v && list->child) v[k++] = cJSON_DetachItemViaPointer(list, list->child);
    if (v) qsort(v, (size_t) k, sizeof(*v), cmp_source);
    for (int i = 0; i < k; i++) cJSON_AddItemToArray(list, v[i]);
    free(v);
    cJSON *d = cJSON_CreateObject();
    cJSON_AddItemToObject(d, "sources", list);
    mt_log("[svc] %d sources", k);
    if (act.sources) act.sources(d);
    else cJSON_Delete(d);
}

/* ---------------- Services ---------------- */

static void services_page(void) {
    cJSON *a = cJSON_CreateObject();
    if (svc_orbital[0]) cJSON_AddStringToObject(a, "orbital", svc_orbital);
    if (svc_network[0]) cJSON_AddStringToObject(a, "network", svc_network);
    cJSON_AddNumberToObject(a, "all", 0);
    /* a service of a dish that moves (BigDish) that a fixed one has too:
     * only the fixed one (as in the bouquets) */
    cJSON_AddNumberToObject(a, "unique", 1);
    cJSON_AddNumberToObject(a, "offset", svc_offset);
    cJSON_AddNumberToObject(a, "limit", PAGE);
    seq_services = request("getServices", a);
    if (seq_services < 0 && act.services) {
        cJSON_Delete(svc_acc);
        svc_acc = NULL;
        act.services(error_doc("offline"));
    }
}

void svcsrc_services(const char *orbital, const char *network) {
    snprintf(svc_orbital, sizeof(svc_orbital), "%s", orbital ? orbital : "");
    snprintf(svc_network, sizeof(svc_network), "%s", network ? network : "");
    svc_offset = 0;
    cJSON_Delete(svc_acc);
    svc_acc = cJSON_CreateArray();
    services_page();
}

static void on_services(cJSON *j) {
    const char *err = refusal(j);
    if (err) {
        cJSON_Delete(svc_acc);
        svc_acc = NULL;
        if (act.services) act.services(error_doc(err));
        return;
    }
    cJSON *page = cJSON_DetachItemFromObjectCaseSensitive(j, "services");
    int got = 0;
    while (page && page->child) {
        cJSON_AddItemToArray(svc_acc, cJSON_DetachItemViaPointer(page, page->child));
        got++;
    }
    cJSON_Delete(page);
    svc_offset += got;
    int total = (int) jnum(j, "total");
    if (got > 0 && svc_offset < total) {
        services_page();
        return;
    }
    cJSON *d = cJSON_CreateObject();
    if (svc_orbital[0]) cJSON_AddStringToObject(d, "orbital", svc_orbital);
    if (svc_network[0]) cJSON_AddStringToObject(d, "network", svc_network);
    cJSON_AddItemToObject(d, "services", svc_acc);
    svc_acc = NULL;
    mt_log("[svc] %d services of %s", svc_offset, svc_orbital[0] ? svc_orbital : svc_network);
    if (act.services) act.services(d);
    else cJSON_Delete(d);
}

/* ---------------- Bouquets ---------------- */

void svcsrc_bouquets(const char *orbital) {
    snprintf(bq_orbital, sizeof(bq_orbital), "%s", orbital ? orbital : "");
    cJSON_Delete(bq_todo);
    cJSON_Delete(bq_acc);
    bq_todo = bq_acc = NULL;
    seq_bq_one = -1; /* (what a run before still asked for) */
    /* (a bouquet sent on several transponders: once) */
    cJSON *a = cJSON_CreateObject();
    cJSON_AddNumberToObject(a, "unique", 1);
    seq_bq_list = request("getBouquets", a);
    if (seq_bq_list < 0 && act.bouquets) act.bouquets(error_doc("offline"));
}

static void bouquets_done(void) {
    cJSON *d = cJSON_CreateObject();
    if (bq_orbital[0]) cJSON_AddStringToObject(d, "orbital", bq_orbital);
    cJSON_AddItemToObject(d, "bouquets", bq_acc ? bq_acc : cJSON_CreateArray());
    bq_acc = NULL;
    cJSON_Delete(bq_todo);
    bq_todo = NULL;
    if (act.bouquets) act.bouquets(d);
    else cJSON_Delete(d);
}

static void bouquet_next(void) {
    const cJSON *b = cJSON_GetArrayItem(bq_todo, bq_idx);
    if (!b) {
        mt_log("[svc] %d bouquets of %s", cJSON_GetArraySize(bq_acc), bq_orbital[0] ? bq_orbital : "all");
        bouquets_done();
        return;
    }
    cJSON *a = cJSON_CreateObject();
    cJSON_AddStringToObject(a, "bouquetId", jstr(b, "bouquetId"));
    cJSON_AddNumberToObject(a, "unique", 1);
    seq_bq_one = request("getBouquets", a);
    if (seq_bq_one < 0) bouquets_done();
}

static int cmp_bouquet(const void *a, const void *b) {
    const cJSON *x = *(const cJSON *const *) a, *y = *(const cJSON *const *) b;
    int c = strcasecmp(jstr(x, "name"), jstr(y, "name"));
    return c ? c : strcmp(jstr(x, "bouquetId"), jstr(y, "bouquetId"));
}

static void on_bouquet_list(cJSON *j) {
    const char *err = refusal(j);
    if (err) {
        if (act.bouquets) act.bouquets(error_doc(err));
        return;
    }
    bq_todo = cJSON_CreateArray();
    bq_acc = cJSON_CreateArray();
    /* those of the position, by name */
    int cnt = cJSON_GetArraySize(jget(j, "bouquets")), k = 0;
    cJSON **v = cnt ? calloc((size_t) cnt, sizeof(*v)) : NULL;
    const cJSON *b;
    cJSON_ArrayForEach(b, jget(j, "bouquets")) {
        if (!v || (bq_orbital[0] && strcasecmp(jstr(b, "orbital"), bq_orbital))) continue;
        cJSON *d = cJSON_Duplicate(b, 1);
        if (!*jstr(d, "name")) {
            /* none (an empty one in its BAT): "Bouquet 615C", the id from its
             * source ("dvb-bouquet://dvbs,9.5E,0001,615C") */
            const char *c = strrchr(jstr(d, "source"), ',');
            char nm[64];
            snprintf(nm, sizeof(nm), "%s %s", _("Bouquet"), c ? c + 1 : "-");
            cJSON_DeleteItemFromObjectCaseSensitive(d, "name");
            cJSON_AddStringToObject(d, "name", nm);
        }
        v[k++] = d;
    }
    if (k) qsort(v, (size_t) k, sizeof(*v), cmp_bouquet);
    for (int i = 0; i < k; i++) cJSON_AddItemToArray(bq_todo, v[i]);
    free(v);
    bq_idx = 0;
    bouquet_next();
}

static void on_bouquet_one(cJSON *j) {
    cJSON *b = cJSON_Duplicate(cJSON_GetArrayItem(bq_todo, bq_idx), 1);
    if (b && !refusal(j)) {
        cJSON *svcs = cJSON_DetachItemFromObjectCaseSensitive(j, "services");
        cJSON_DeleteItemFromObjectCaseSensitive(b, "services"); /* the count */
        cJSON_AddItemToObject(b, "services", svcs ? svcs : cJSON_CreateArray());
        cJSON_AddItemToArray(bq_acc, b);
    } else {
        cJSON_Delete(b);
    }
    bq_idx++;
    bouquet_next();
}

/* ---------------- A channel of a service ---------------- */

void svcsrc_add_channel(const char *service_id) {
    snprintf(add_id, sizeof(add_id), "%s", service_id);
    cJSON *a = cJSON_CreateObject();
    cJSON_AddStringToObject(a, "serviceId", service_id);
    seq_add = request("addChannel", a);
    if (seq_add < 0 && act.channel_added) act.channel_added(add_id, 0, 0, "offline");
}

static void on_added(cJSON *j) {
    const char *err = refusal(j);
    uint32_t ch = (uint32_t) jnum(j, "channelId");
    mt_log("[svc] channel of service %s: %u%s%s", add_id, ch, err ? " - " : "", err ? err : "");
    if (act.channel_added) act.channel_added(add_id, err ? 0 : ch, (int) jnum(j, "existing"), err);
}

/* ---------------- Connection lost ---------------- */

void svcsrc_lost(void) {
    int src = seq_sources >= 0, svc = seq_services >= 0, bq = seq_bq_list >= 0 || seq_bq_one >= 0, add = seq_add >= 0;
    seq_sources = seq_services = seq_bq_list = seq_bq_one = seq_add = -1;
    cJSON_Delete(svc_acc);
    cJSON_Delete(bq_todo);
    cJSON_Delete(bq_acc);
    svc_acc = bq_todo = bq_acc = NULL;
    if (src && act.sources) act.sources(error_doc("offline"));
    if (svc && act.services) act.services(error_doc("offline"));
    if (bq && act.bouquets) act.bouquets(error_doc("offline"));
    if (add && act.channel_added) act.channel_added(add_id, 0, 0, "offline");
}

/* ---------------- Replies ---------------- */

int svcsrc_reply(int seq, cJSON *j) {
    if (seq < 0) return 0;
    if (seq == seq_sources) {
        seq_sources = -1;
        on_sources(j);
    } else if (seq == seq_services) {
        seq_services = -1;
        on_services(j);
    } else if (seq == seq_bq_list) {
        seq_bq_list = -1;
        on_bouquet_list(j);
    } else if (seq == seq_bq_one) {
        seq_bq_one = -1;
        on_bouquet_one(j);
    } else if (seq == seq_add) {
        seq_add = -1;
        on_added(j);
    } else {
        return is_ours(seq); /* a reply to a request given up (another position chosen) */
    }
    return 1;
}
