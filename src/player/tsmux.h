/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * One video and one audio stream packed into a transport stream.
 *
 * The media pipeline of webOS takes elementary streams ("format":"RAW") only
 * of some video codecs: it knows the name MPEG2 but makes no caps for it, so
 * every picture is refused. Out of a transport stream ("format":"TS") it plays
 * MPEG-2 like a broadcast.
 */
#pragma once

#include "ts.h"

#include <stddef.h>
#include <stdint.h>

/* the clock starts so long before the first time stamp: the picture begins to
 * move later by it, but the B pictures after the entry lie before that stamp */
#define TSMUX_LEAD90 (90 * 200)

typedef struct {
    es_codec video, audio; /* audio ES_NONE: none */
    uint8_t cc[8];         /* continuity counters: PAT, PMT, clock, video, audio */
    int started;
    int64_t clock90;       /* last PCR sent, 90 kHz */
    int64_t first90;       /* the first one */
    int64_t last90[2];     /* last time stamp: audio, video (-1 = none yet) */
    int64_t psi90;         /* clock at the last PAT/PMT */
    uint8_t *buf;
    size_t len, cap;
} tsmux;

/* 1 = the codec fits (audio) */
int tsmux_audio_ok(es_codec c);

void tsmux_init(tsmux *m, es_codec video, es_codec audio);
void tsmux_free(tsmux *m);

/* one PES (an access unit) at pts90 >= 0: the packets to feed (valid until the
 * next call), NULL = no memory */
const uint8_t *tsmux_pes(tsmux *m, int video, const uint8_t *data, size_t len, int64_t pts90, size_t *out);
