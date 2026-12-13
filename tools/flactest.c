/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * flactest <in.flac> <out.raw> - decodes a FLAC file frame by frame with
 * src/player/flac_pcm.c (the frames after "fLaC" and the metadata blocks)
 * into 16-bit interleaved stereo, for comparing with another decoder.
 * flactest -p <in.pkts> <out.raw> - the same for packets, each after a
 * 4-byte big-endian length, as tvh sends them over HTSP (a frame each).
 *
 *   cc -O2 -Isrc/player -o flactest tools/flactest.c src/player/flac_pcm.c
 */
#include "flac_pcm.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int packets(const char *in_name, const char *out_name) {
    FILE *in = fopen(in_name, "rb"), *out = fopen(out_name, "wb");
    if (!in || !out) return 1;
    flac_pcm *f = flac_pcm_new();
    static int16_t pcm[2 * 65535];
    static uint8_t pkt[1 << 20];
    uint8_t h[4];
    long n = 0, bad = 0, samples_all = 0;
    int rate = 0;
    while (fread(h, 1, 4, in) == 4) {
        size_t len = (size_t) h[0] << 24 | (size_t) h[1] << 16 | (size_t) h[2] << 8 | h[3];
        if (len > sizeof(pkt) || fread(pkt, 1, len, in) != len) break;
        int samples = 0;
        int used = flac_pcm_frame(f, pkt, len, pcm, &samples, &rate);
        n++;
        if (used < 0 || (size_t) used != len) {
            bad++;
            continue;
        }
        fwrite(pcm, 4, (size_t) samples, out);
        samples_all += samples;
    }
    fclose(in);
    fclose(out);
    flac_pcm_free(f);
    fprintf(stderr, "%ld packets, %ld broken, %ld samples, %d Hz\n", n, bad, samples_all, rate);
    return bad ? 1 : 0;
}

int main(int argc, char **argv) {
    if (argc == 4 && !strcmp(argv[1], "-p")) return packets(argv[2], argv[3]);
    if (argc != 3) {
        fprintf(stderr, "usage: %s [-p] <in.flac | in.pkts> <out.raw>\n", argv[0]);
        return 2;
    }
    FILE *in = fopen(argv[1], "rb");
    if (!in) return 1;
    fseek(in, 0, SEEK_END);
    long n = ftell(in);
    fseek(in, 0, SEEK_SET);
    uint8_t *d = malloc((size_t) n);
    if (!d || fread(d, 1, (size_t) n, in) != (size_t) n) return 1;
    fclose(in);
    if (n < 4 || memcmp(d, "fLaC", 4)) {
        fprintf(stderr, "no FLAC file\n");
        return 1;
    }
    long pos = 4;
    for (;;) { /* metadata blocks */
        if (pos + 4 > n) return 1;
        int last = d[pos] & 0x80;
        long blen = (long) d[pos + 1] << 16 | (long) d[pos + 2] << 8 | d[pos + 3];
        pos += 4 + blen;
        if (last) break;
    }
    FILE *out = fopen(argv[2], "wb");
    flac_pcm *f = flac_pcm_new();
    static int16_t pcm[2 * 65535];
    long frames = 0, samples_all = 0;
    int rate = 0, ch = 0;
    flac_pcm_info(d + pos, (size_t) (n - pos), &rate, &ch);
    while (pos < n) {
        int samples = 0, sr = 0;
        int used = flac_pcm_frame(f, d + pos, (size_t) (n - pos), pcm, &samples, &sr);
        if (used < 0) {
            fprintf(stderr, "frame %ld at byte %ld: broken\n", frames, pos);
            return 1;
        }
        fwrite(pcm, 4, (size_t) samples, out);
        pos += used;
        frames++;
        samples_all += samples;
    }
    fclose(out);
    flac_pcm_free(f);
    fprintf(stderr, "%ld frames, %ld samples, %d Hz, %d channels\n", frames, samples_all, rate, ch);
    return 0;
}
