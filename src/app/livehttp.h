/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * Live picture over tvheadend's HTTP server (profile "pass") instead of HTSP, for an audio track the
 * HTSP subscription lacks: a tvheadend without a parser for AC-4 leaves such a track out of the
 * subscription, while the pass profile hands the transport stream on as it is. That the track is
 * there says the PMT (pmtinfo.c, player_track.http). Only the channel whose track is chosen plays
 * so, without what comes with the HTSP subscription: timeshift, teletext, subtitles, HbbTV and
 * reception.
 * The choice is remembered with the channel's audio track (prefs "audio.<number>", field "http" = the
 * version of tvheadend it was made with): the next time the channel starts over HTTP at once. With
 * another version it starts over HTSP, whose stream list then tells whether HTTP is still needed.
 * Main thread only, except livehttp_pmt_merged().
 */
#pragma once

#include "player.h"

#include <stddef.h>

void livehttp_init(const char *host, int http_port, const char *user, const char *pass);

/* a channel starts (number num, live_url as from tvsrc): HTTP or HTSP by what is remembered */
void livehttp_channel(int num, const char *live_url);

/* the channel plays over HTTP */
int livehttp_on(void);

/* 1 = play url (the HTTP stream, with the login) with audio PID *pid (0 = by preference);
 * 0 = play the channel's own URL */
int livehttp_url(char *url, size_t n, int *pid);

/* Audio track t of the running channel is chosen: remember it (one over HTTP only when it has
 * played) and go over to HTTP or back. 1 = start the live picture again (livehttp_url), 0 = a track
 * of the running HTSP subscription */
int livehttp_choose(const player_track *t);

/* the live picture plays: what livehttp_choose() held back is remembered */
void livehttp_playing(void);

/* the live picture broke off, this often in a row without a first frame: 1 = HTTP is given up for this
 * channel start, back to HTSP (not when it has played before: then the server is gone for a while) */
int livehttp_failed(int times);

/* the PMT has given the running session more tracks (any thread) */
void livehttp_pmt_merged(void);

/* 1 = it has, since the last call */
int livehttp_merged(void);

/* the track remembered for the channel, when only the HTTP stream has it (index), otherwise -1.
 * cur = index of the track that plays */
int livehttp_wanted(const player_track *t, int n, int cur);

/* why something of the HTSP subscription is missing: text, or that the audio track comes over HTTP */
const char *livehttp_or(const char *text);
