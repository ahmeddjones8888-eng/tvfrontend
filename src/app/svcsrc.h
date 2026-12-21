/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * All services of tvh, not only the channels (our tvheadend fork: HTSP getServices,
 * getBouquets, addChannel; the user needs tvh's "Advanced streaming" right,
 * a channel the admin right). The replies come back through tvsrc's
 * dispatch (svcsrc_reply) and go to the UI as cJSON documents.
 * A reply that refuses or fails carries "error": "noaccess" (no right) or
 * tvh's text ("unknown" where tvh does not have the method). Main thread only.
 */
#pragma once

#include "cJSON.h"

#include <stdint.h>

typedef struct {
    /* {"sources": [{label, orbital?, network?, services}]}: one entry per
     * orbital position (its networks together), one per network without one */
    void (*sources)(cJSON *msg);
    /* {"orbital"?, "network"?, "services": [{serviceId, name, provider?, kind,
     * network?, orbital?, mux?, sid?, audio?, subtitles?, ca?, encrypted?,
     * hbbtv? (it signals HbbTV applications), channelId?}]} */
    void (*services)(cJSON *msg);
    /* {"orbital"?, "bouquets": [{bouquetId, name (one without: "Bouquet
     * <id>"), source, services: [{serviceId, lcn?, lcnMinor?}]}]} */
    void (*bouquets)(cJSON *msg);
    /* addChannel done: channel = its HTSP id (0 = failed, err tells why) */
    void (*channel_added)(const char *service_id, uint32_t channel, int existing, const char *err);
} svcsrc_actions;

void svcsrc_init(const svcsrc_actions *a);

void svcsrc_sources(void);
/* the services of an orbital position ("19.2E") or of a network (its name);
 * a service of a network received only through a rotor that a network
 * without one has too comes once, as that one (tvh: unique) */
void svcsrc_services(const char *orbital, const char *network);
/* the bouquets of an orbital position (NULL: all) with their services, by
 * name; one sent on several transponders once (tvh: unique) */
void svcsrc_bouquets(const char *orbital);
void svcsrc_add_channel(const char *service_id);

/* from tvsrc: a reply with seq; 1 = it was one of ours (j stays the caller's) */
int svcsrc_reply(int seq, cJSON *j);
/* from tvsrc: the connection is gone - what was asked is answered "offline" */
void svcsrc_lost(void);
