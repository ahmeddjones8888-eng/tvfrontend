/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * Traffic announcements of other stations: when to leave a radio station for
 * the one that carries the announcement, and when to go back. Only the
 * decision - main.c says what is going on and tunes. No clock, no state of
 * the app in here (tools/tatest.c).
 */
#pragma once

#include <stdint.h>

#define TA_WAIT_MS 10000   /* the other station has to show its TA within so long */
#define TA_AGAIN_MS 300000 /* after going back without a TA seen there, or when the user left it by hand: not again
                            * to the same one for so long */

typedef struct {
    uint32_t now;      /* ms, may wrap */
    int channel;       /* the channel tuned */
    int live;          /* it plays in the foreground */
    int recording;     /* a recording plays instead */
    int radio;         /* the channel is a radio station */
    int paused;        /* timeshift: paused */
    int shifted;       /* timeshift: behind live (or paused) */
    int hbbtv;         /* the user is in the HbbTV app of the station */
    int ta;            /* the station played has its TA on */
    unsigned other_pi; /* PI of the station with an announcement for this one, 0 = none */
    int other_channel; /* the channel of that PI, 0 = none */
} ta_input;

typedef struct {
    int from, to, seen; /* left for the announcement, tuned for it (0 = not switched), its TA was on */
    unsigned pi, done_pi;
    uint32_t at, done_at, done_for;
} ta_state;

typedef enum {
    TA_NONE,
    TA_GO,     /* tune s->to */
    TA_BACK,   /* tune s->from: the announcement is over, or was not there (!s->seen) */
    TA_LEFT,   /* another channel was tuned meanwhile: not going back */
} ta_action;

ta_action ta_tick(ta_state *s, const ta_input *in);
