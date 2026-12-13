/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * FLAC frames -> PCM S16LE stereo (flac_pcm.h). The frame format of RFC
 * 9639: a header (checked with its CRC-8), one subframe per channel -
 * constant, verbatim, fixed or LPC prediction with a Rice coded residual -
 * the stereo decorrelation, a CRC-16 over the frame. Up to 24 bits a
 * sample; 32-bit frames are refused.
 */
#include "flac_pcm.h"

#include <stdlib.h>
#include <string.h>

#define FLAC_MAX_BLOCK 65535
#define FLAC_MAX_CH 8

struct flac_pcm {
    int sample_rate; /* of the last frame that said it */
    int bps;
    int64_t next_pts90; /* where the samples of the last frame end, -1 not known */
    int32_t ch[FLAC_MAX_CH][FLAC_MAX_BLOCK];
    int16_t out[2 * FLAC_MAX_BLOCK];
};

/* ------------------------------------------------------------------ */
/* Bits                                                                */
/* ------------------------------------------------------------------ */

typedef struct {
    const uint8_t *d;
    size_t len;
    size_t pos; /* bits */
    int err;    /* read past the end */
} bitrd;

static uint32_t br_bits(bitrd *b, int n) {
    uint32_t v = 0;
    while (n > 0) {
        if (b->pos >= b->len * 8) {
            b->err = 1;
            return 0;
        }
        int off = (int) (b->pos & 7), avail = 8 - off, take = n < avail ? n : avail;
        v = (v << take) | ((uint32_t) (b->d[b->pos >> 3] >> (avail - take)) & ((1u << take) - 1));
        n -= take;
        b->pos += (size_t) take;
    }
    return v;
}

static int32_t br_sbits(bitrd *b, int n) {
    if (n <= 0) return 0;
    uint32_t v = br_bits(b, n);
    if (n < 32 && (v & (1u << (n - 1)))) v |= ~0u << n;
    return (int32_t) v;
}

/* zeros up to the next one, which is read too */
static uint32_t br_unary(bitrd *b) {
    uint32_t n = 0;
    for (;;) {
        if (b->pos >= b->len * 8) {
            b->err = 1;
            return n;
        }
        int off = (int) (b->pos & 7);
        unsigned v = (uint8_t) (b->d[b->pos >> 3] << off);
        if (!v) {
            n += (uint32_t) (8 - off);
            b->pos += (size_t) (8 - off);
            continue;
        }
        int lz = __builtin_clz(v) - (int) (sizeof(unsigned) * 8 - 8);
        n += (uint32_t) lz;
        b->pos += (size_t) lz + 1;
        return n;
    }
}

/* the number of the frame or of its first sample, coded like UTF-8: skipped */
static int br_coded_number(bitrd *b) {
    uint32_t x = br_bits(b, 8);
    int extra;
    if (!(x & 0x80)) extra = 0;
    else if ((x & 0xe0) == 0xc0) extra = 1;
    else if ((x & 0xf0) == 0xe0) extra = 2;
    else if ((x & 0xf8) == 0xf0) extra = 3;
    else if ((x & 0xfc) == 0xf8) extra = 4;
    else if ((x & 0xfe) == 0xfc) extra = 5;
    else if (x == 0xfe) extra = 6;
    else return -1;
    while (extra--)
        if ((br_bits(b, 8) & 0xc0) != 0x80) return -1;
    return b->err ? -1 : 0;
}

/* ------------------------------------------------------------------ */
/* Checksums                                                           */
/* ------------------------------------------------------------------ */

static uint8_t crc8(const uint8_t *d, size_t n) {
    uint8_t c = 0;
    while (n--) {
        c ^= *d++;
        for (int i = 0; i < 8; i++) c = (uint8_t) (c & 0x80 ? (c << 1) ^ 0x07 : c << 1);
    }
    return c;
}

static uint16_t crc16(const uint8_t *d, size_t n) {
    static uint16_t tab[256];
    static int init;
    if (!init) {
        for (int i = 0; i < 256; i++) {
            uint16_t c = (uint16_t) (i << 8);
            for (int k = 0; k < 8; k++) c = (uint16_t) (c & 0x8000 ? (c << 1) ^ 0x8005 : c << 1);
            tab[i] = c;
        }
        init = 1;
    }
    uint16_t c = 0;
    while (n--) c = (uint16_t) ((c << 8) ^ tab[((c >> 8) ^ *d++) & 0xff]);
    return c;
}

/* ------------------------------------------------------------------ */
/* Header                                                              */
/* ------------------------------------------------------------------ */

typedef struct {
    int block;       /* samples a channel */
    int sample_rate; /* 0: left to STREAMINFO */
    int channels;
    int stereo;      /* 0 independent, 8 left/side, 9 side/right, 10 mid/side */
    int bps;         /* 0: left to STREAMINFO */
    size_t len;      /* bytes, with the CRC-8 */
} flac_hdr;

static int read_header(const uint8_t *d, size_t len, flac_hdr *h) {
    static const int sizes[16] = {0, 192, 576, 1152, 2304, 4608, 0, 0, 256, 512, 1024, 2048, 4096, 8192, 16384, 32768};
    static const int rates[12] = {0, 88200, 176400, 192000, 8000, 16000, 22050, 24000, 32000, 44100, 48000, 96000};
    static const int bits[8] = {0, 8, 12, -1, 16, 20, 24, 32};
    bitrd b = {d, len, 0, 0};
    if (br_bits(&b, 15) != 0x7ffc) return -1; /* sync and a reserved 0 */
    br_bits(&b, 1);                            /* fixed or variable blocks */
    int bs = (int) br_bits(&b, 4), sr = (int) br_bits(&b, 4), ca = (int) br_bits(&b, 4), ss = (int) br_bits(&b, 3);
    if (br_bits(&b, 1) || br_coded_number(&b)) return -1;
    if (bs == 0) return -1;
    h->block = bs == 6 ? (int) br_bits(&b, 8) + 1 : bs == 7 ? (int) br_bits(&b, 16) + 1 : sizes[bs];
    if (sr < 12) h->sample_rate = rates[sr];
    else if (sr == 12) h->sample_rate = (int) br_bits(&b, 8) * 1000;
    else if (sr == 13) h->sample_rate = (int) br_bits(&b, 16);
    else if (sr == 14) h->sample_rate = (int) br_bits(&b, 16) * 10;
    else return -1;
    if (ca < 8) {
        h->channels = ca + 1;
        h->stereo = 0;
    } else if (ca <= 10) {
        h->channels = 2;
        h->stereo = ca;
    } else {
        return -1;
    }
    h->bps = bits[ss];
    if (h->bps < 0 || h->bps > 24) return -1;
    if (b.err || (b.pos & 7)) return -1;
    size_t n = b.pos / 8;
    if (n >= len || crc8(d, n) != d[n]) return -1;
    h->len = n + 1;
    return 0;
}

int flac_pcm_info(const uint8_t *data, size_t len, int *sample_rate, int *channels) {
    flac_hdr h;
    if (read_header(data, len, &h)) return -1;
    if (sample_rate) *sample_rate = h.sample_rate;
    if (channels) *channels = h.channels;
    return 0;
}

/* ------------------------------------------------------------------ */
/* Subframes                                                           */
/* ------------------------------------------------------------------ */

/* the residual after the first `order` samples of s */
static int residual(bitrd *b, int32_t *s, int block, int order) {
    int method = (int) br_bits(b, 2);
    if (method > 1) return -1;
    int pbits = method ? 5 : 4;
    uint32_t escape = method ? 31 : 15;
    int porder = (int) br_bits(b, 4);
    int parts = 1 << porder, per = block >> porder;
    if ((per << porder) != block || per < order) return -1;
    int i = order;
    for (int p = 0; p < parts; p++) {
        int n = per - (p == 0 ? order : 0);
        uint32_t k = br_bits(b, pbits);
        if (k == escape) {
            int nb = (int) br_bits(b, 5);
            for (int j = 0; j < n; j++) s[i++] = br_sbits(b, nb);
        } else {
            for (int j = 0; j < n; j++) {
                uint32_t v = (br_unary(b) << k) | br_bits(b, (int) k);
                s[i++] = (int32_t) (v >> 1) ^ -(int32_t) (v & 1);
            }
        }
        if (b->err) return -1;
    }
    return 0;
}

static int subframe(bitrd *b, int32_t *s, int block, int bps) {
    if (br_bits(b, 1)) return -1;
    int type = (int) br_bits(b, 6);
    int wasted = 0;
    if (br_bits(b, 1)) {
        wasted = (int) br_unary(b) + 1;
        bps -= wasted;
        if (bps <= 0) return -1;
    }
    if (type == 0) { /* constant */
        int32_t v = br_sbits(b, bps);
        for (int i = 0; i < block; i++) s[i] = v;
    } else if (type == 1) { /* verbatim */
        for (int i = 0; i < block; i++) s[i] = br_sbits(b, bps);
    } else if (type >= 8 && type <= 12) { /* fixed prediction */
        int order = type - 8;
        if (order > block) return -1;
        for (int i = 0; i < order; i++) s[i] = br_sbits(b, bps);
        if (residual(b, s, block, order)) return -1;
        for (int i = order; i < block; i++) {
            int64_t p = 0;
            switch (order) {
            case 1: p = s[i - 1]; break;
            case 2: p = 2 * (int64_t) s[i - 1] - s[i - 2]; break;
            case 3: p = 3 * (int64_t) s[i - 1] - 3 * (int64_t) s[i - 2] + s[i - 3]; break;
            case 4: p = 4 * (int64_t) s[i - 1] - 6 * (int64_t) s[i - 2] + 4 * (int64_t) s[i - 3] - s[i - 4]; break;
            default: break;
            }
            s[i] = (int32_t) (p + s[i]);
        }
    } else if (type >= 32) { /* linear prediction */
        int order = type - 31;
        int32_t coef[32];
        if (order > block) return -1;
        for (int i = 0; i < order; i++) s[i] = br_sbits(b, bps);
        int precision = (int) br_bits(b, 4) + 1;
        int shift = br_sbits(b, 5);
        if (precision == 16 || shift < 0) return -1;
        for (int i = 0; i < order; i++) coef[i] = br_sbits(b, precision);
        if (residual(b, s, block, order)) return -1;
        for (int i = order; i < block; i++) {
            int64_t sum = 0;
            for (int j = 0; j < order; j++) sum += (int64_t) coef[j] * s[i - 1 - j];
            s[i] = (int32_t) ((sum >> shift) + s[i]);
        }
    } else {
        return -1;
    }
    if (wasted)
        for (int i = 0; i < block; i++) s[i] = (int32_t) ((uint32_t) s[i] << wasted);
    return b->err ? -1 : 0;
}

/* ------------------------------------------------------------------ */
/* Frames                                                              */
/* ------------------------------------------------------------------ */

int flac_pcm_frame(flac_pcm *f, const uint8_t *data, size_t len, int16_t *pcm, int *samples, int *sample_rate) {
    flac_hdr h;
    if (!f || read_header(data, len, &h)) return -1;
    if (h.sample_rate) f->sample_rate = h.sample_rate;
    if (h.bps) f->bps = h.bps;
    if (!f->sample_rate || !f->bps || h.block > FLAC_MAX_BLOCK) return -1;
    int bps = f->bps;
    bitrd b = {data, len, h.len * 8, 0};
    for (int c = 0; c < h.channels; c++) {
        /* the side channel has a bit more */
        int side = (h.stereo == 8 && c == 1) || (h.stereo == 9 && c == 0) || (h.stereo == 10 && c == 1);
        if (subframe(&b, f->ch[c], h.block, bps + side)) return -1;
    }
    int32_t *l = f->ch[0], *r = f->ch[h.channels > 1 ? 1 : 0];
    for (int i = 0; i < h.block; i++) {
        if (h.stereo == 8) {
            r[i] = l[i] - r[i];
        } else if (h.stereo == 9) {
            l[i] += r[i];
        } else if (h.stereo == 10) {
            int32_t mid = (int32_t) ((uint32_t) l[i] << 1) | (r[i] & 1), sd = r[i];
            l[i] = (mid + sd) >> 1;
            r[i] = (mid - sd) >> 1;
        }
    }
    /* the end of the frame: zeros to the byte, the CRC-16 over all before */
    b.pos = (b.pos + 7) & ~(size_t) 7;
    size_t end = b.pos / 8;
    if (end + 2 > len || crc16(data, end) != (uint16_t) (data[end] << 8 | data[end + 1])) return -1;
    for (int i = 0; i < h.block; i++) {
        int32_t a = l[i], c = r[i];
        if (bps > 16) {
            a >>= bps - 16;
            c >>= bps - 16;
        } else if (bps < 16) {
            a = (int32_t) ((uint32_t) a << (16 - bps));
            c = (int32_t) ((uint32_t) c << (16 - bps));
        }
        pcm[2 * i] = (int16_t) a;
        pcm[2 * i + 1] = (int16_t) c;
    }
    *samples = h.block;
    *sample_rate = f->sample_rate;
    return (int) (end + 2);
}

/* ------------------------------------------------------------------ */
/* Packets                                                             */
/* ------------------------------------------------------------------ */

flac_pcm *flac_pcm_new(void) {
    flac_pcm *f = calloc(1, sizeof(*f));
    if (f) f->next_pts90 = -1;
    return f;
}

void flac_pcm_free(flac_pcm *f) { free(f); }

int flac_pcm_push(flac_pcm *f, const uint8_t *data, size_t len, int64_t pts90, flac_pcm_out out, void *user) {
    int samples = 0, rate = 0;
    if (!f || flac_pcm_frame(f, data, len, f->out, &samples, &rate) < 0) return -1;
    if (pts90 < 0) pts90 = f->next_pts90;
    if (pts90 >= 0) f->next_pts90 = pts90 + (int64_t) samples * 90000 / rate;
    if (out && pts90 >= 0) out(user, f->out, samples, pts90, rate);
    return 0;
}
