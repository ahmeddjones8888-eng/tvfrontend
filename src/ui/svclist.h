/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * All services of tvh, not only the channels (full screen, like the channel
 * list): one orbital position or network at a time (Red), grouped by
 * provider, by bouquet (in the order of its numbers), A-Z or by transponder
 * (Yellow), only one of these groups (Blue), filtered by kind
 * (TV/radio/HbbTV), encryption and the language of the sound (Green). A service
 * without a channel has no EPG and cannot be recorded; it can be made a
 * channel (tvh's service mapper, admin right).
 * The data comes from svcsrc (via main.c); main thread only.
 */
#pragma once

#include "cJSON.h"

#include <stddef.h>

typedef struct {
    void (*request_sources)(void);
    void (*request_services)(const char *orbital, const char *network);
    void (*request_bouquets)(const char *orbital);
    void (*play)(const char *service_id, const char *name);
    void (*add_channel)(const char *service_id, const char *name);
} svclist_actions;

void svclist_init(const svclist_actions *a);

/* open with the service playing selected (NULL/"" = none) */
void svclist_open(const char *playing_id);
void svclist_close(void);
int svclist_visible(void);

/* replies (svcsrc docs); take ownership */
void svclist_on_sources(cJSON *msg);
void svclist_on_services(cJSON *msg);
void svclist_on_bouquets(cJSON *msg);
/* tvh is there again: an open list that could not be loaded is */
void svclist_on_connected(void);

/* a note in the header of the open list (until the next key) */
void svclist_note(const char *text);

/* a channel was made of a service: mark it (the list reloads) */
void svclist_channel_added(const char *service_id);

/* app_key (keys.h); 1 = consumed (open: all keys) */
int svclist_key(int key);
int svclist_pointer(int ev, int x, int y);
void svclist_wheel(int dir);

/* zapping while a service plays: the service dir (+1/-1) away from cur_id in
 * the list as last shown (wrapping around); 0 = none */
int svclist_step(const char *cur_id, int dir, char *id, size_t idn, char *name, size_t namen);
