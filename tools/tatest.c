/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * tatest - the switch for traffic announcements of other stations (src/app/ta.c) on the PC.
 *
 *   cc -O2 -Wall -Wextra -Isrc/app tools/tatest.c src/app/ta.c -o tatest && ./tatest
 */
#include "ta.h"

#include <stdio.h>
#include <string.h>

static int failed;
static ta_state s;
static ta_input in;

static void check(const char *what, ta_action want) {
    ta_action got = ta_tick(&s, &in);
    if (got == TA_GO) in.channel = s.to, in.ta = 0, in.other_pi = 0, in.other_channel = 0; /* as the app does */
    if (got == TA_BACK) in.channel = s.from, in.ta = 0;
    if (got != want) failed = 1, printf("FAILED %s: %d instead of %d\n", what, got, want);
}

/* radio on channel 10, the station with PI D313 (channel 20) has an announcement */
static void start(uint32_t t) {
    memset(&s, 0, sizeof(s));
    memset(&in, 0, sizeof(in));
    in.now = t;
    in.channel = 10;
    in.live = in.radio = 1;
    in.other_pi = 0xD313;
    in.other_channel = 20;
}

static void on_other(uint32_t t) {
    start(t);
    check("switch", TA_GO);
}

int main(void) {
    on_other(1000);
    in.now += 2000, in.ta = 1, check("announcement on", TA_NONE);
    in.now += 60000, check("still on", TA_NONE);
    in.ta = 0, check("over", TA_BACK);
    if (in.channel != 10) failed = 1, printf("FAILED back to %d\n", in.channel);
    in.other_pi = 0xD313, in.other_channel = 20;
    in.now += 5000, check("flag of the others still on", TA_NONE);
    in.now += 6000, check("the next one", TA_GO);

    on_other(0xFFFFF000u); /* the clock wraps */
    in.now += 9000, check("wait", TA_NONE);
    in.now += 1000, check("none seen", TA_BACK);
    in.other_pi = 0xD313, in.other_channel = 20;
    in.now += 299000, check("not again soon", TA_NONE);
    in.now += 1000, check("again", TA_GO);

    on_other(1000);
    in.channel = 30, check("another channel tuned", TA_LEFT);
    check("forgotten", TA_NONE);

    on_other(1000);
    in.ta = 1, check("on", TA_NONE);
    in.channel = 10, in.ta = 0, check("back by hand", TA_LEFT);
    in.other_pi = 0xD313, in.other_channel = 20, in.now += 60000, check("the flag still on", TA_NONE);
    in.other_pi = 0xD314, in.other_channel = 21, check("another station's", TA_GO);

    on_other(1000); /* a recording before the TA was seen */
    in.recording = 1;
    for (int i = 0; i < 100; i++) in.now += 1000, check("recording goes on", TA_NONE);
    in.recording = 0, check("back after it", TA_BACK);

    on_other(1000);
    in.paused = in.shifted = 1, in.now += 30000, check("pause there", TA_NONE);
    in.paused = 0, in.ta = 1, check("played on", TA_NONE);
    in.ta = 0, check("over behind live", TA_BACK);

    on_other(1000);
    in.ta = 1, check("on", TA_NONE);
    in.ta = 0, in.hbbtv = 1, check("in the app", TA_NONE);
    in.hbbtv = 0, check("app closed", TA_BACK);

    int *not_while[] = {&in.shifted, &in.paused, &in.hbbtv, &in.recording};
    for (int i = 0; i < 4; i++) {
        start(1000);
        *not_while[i] = 1, check("no switch while busy", TA_NONE);
        *not_while[i] = 0, check("switch after it", TA_GO);
    }
    start(1000), in.live = 0, check("background", TA_NONE);
    start(1000), in.radio = 0, check("TV channel", TA_NONE);
    start(1000), in.other_channel = 0, check("station unknown", TA_NONE);
    start(1000), in.other_channel = 10, check("the same channel", TA_NONE);
    printf(failed ? "failed\n" : "all checks passed\n");
    return failed;
}
