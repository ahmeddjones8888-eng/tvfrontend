/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "ta.h"

ta_action ta_tick(ta_state *s, const ta_input *in) {
    if (s->to) {
        if (in->channel != s->to) {
            /* the user does not want this one: not again to that station soon */
            s->done_pi = s->pi;
            s->done_at = in->now;
            s->done_for = TA_AGAIN_MS;
            s->to = 0;
            return TA_LEFT;
        }
        /* what the user does there goes on: a recording, a pause, the app.
         * After it the station of before comes back like after the
         * announcement */
        if (in->recording || in->paused || in->hbbtv) return TA_NONE;
        if (in->ta) s->seen = 1;
        if (s->seen ? in->ta : in->now - s->at < TA_WAIT_MS) return TA_NONE;
        s->done_pi = s->pi;
        s->done_at = in->now;
        s->done_for = s->seen ? TA_WAIT_MS : TA_AGAIN_MS;
        s->to = 0;
        return TA_BACK;
    }
    /* behind live the announcement is long over, and the switch would throw
     * the timeshift away */
    if (!in->other_pi || !in->live || in->recording || !in->radio || in->shifted || in->paused || in->hbbtv)
        return TA_NONE;
    if (in->other_pi == s->done_pi && in->now - s->done_at < s->done_for) return TA_NONE; /* just back from it */
    if (!in->other_channel || in->other_channel == in->channel) return TA_NONE;
    s->from = in->channel;
    s->to = in->other_channel;
    s->seen = 0;
    s->at = in->now;
    s->pi = in->other_pi;
    return TA_GO;
}
