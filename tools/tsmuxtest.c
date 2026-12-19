/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * tsmuxtest - packs the first video and audio stream of a TS file anew (src/player/tsmux.c), as the player
 * does for MPEG-2 video.
 *
 *   cc -O2 -Wall -Isrc/player -Isrc/core tools/tsmuxtest.c src/player/tsmux.c src/player/ts.c src/player/flac_pcm.c -o tsmuxtest
 *   ./tsmuxtest in.ts out.ts [audio pid]      (check: ffmpeg -i out.ts -f null -)
 */
#include "ts.h"
#include "tsmux.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>

void mt_log(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fputc('\n', stderr);
}

static ts_demux d;
static tsmux m;
static FILE *out;
static int vpid = -1, apid = -1, want = -1;
static es_codec vc, ac;
static int64_t base = -1;
static unsigned long long nv, na;

static void on_pmt(void *u, const ts_pmt *pm) {
    (void) u;
    if (vpid >= 0) return;
    for (int i = 0; i < pm->n; i++) {
        const ts_es *e = &pm->es[i];
        if (vpid < 0 && es_is_video(e->codec)) vpid = e->pid, vc = e->codec;
        if ((apid < 0 || e->pid == want) && tsmux_audio_ok(e->codec)) apid = e->pid, ac = e->codec;
    }
    fprintf(stderr, "video %d (%s), audio %d (%s)\n", vpid, es_codec_name(vc), apid, es_codec_name(ac));
    ts_select(&d, vpid, apid);
    tsmux_init(&m, vc, ac);
}

static void on_pes(void *u, int pid, const uint8_t *data, size_t len, int64_t pts, int64_t dts, int rai, int cc_err) {
    (void) u, (void) dts, (void) rai, (void) cc_err;
    if (pts == TS_NO_PTS) return;
    if (base < 0) {
        if (pid != vpid || es_keyframe(vc, data, len) < 1) return;
        base = pts - 90000;
    }
    int64_t t = pts - base;
    size_t n;
    if (t < 0) return;
    const uint8_t *p = tsmux_pes(&m, pid == vpid, data, len, t, &n);
    if (p) fwrite(p, 1, n, out);
    if (pid == vpid) nv++;
    else na++;
}

int main(int argc, char **argv) {
    if (argc < 3) return 2;
    FILE *in = fopen(argv[1], "rb");
    out = fopen(argv[2], "wb");
    if (!in || !out) return 1;
    if (argc > 3) want = atoi(argv[3]);
    ts_init(&d, on_pmt, on_pes, NULL);
    uint8_t b[188 * 64];
    size_t n;
    while ((n = fread(b, 1, sizeof(b), in)) > 0) ts_feed(&d, b, n);
    fclose(out);
    fclose(in);
    fprintf(stderr, "%llu video and %llu audio PES, clock %.3f..%.3f s\n", nv, na, m.first90 / 90000.0, m.clock90 / 90000.0);
    tsmux_free(&m);
    return 0;
}
