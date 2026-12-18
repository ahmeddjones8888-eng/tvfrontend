/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * rdstest - the RDS part of the side data on the PC.
 *
 * Takes the RDS streams (PMT stream type 0x89) of a TS file - e.g. a DAB
 * service of tvheadend, /stream/service/<uuid>?profile=pass - and gives each
 * PES payload to src/core/rds.c as the player does with the packets of HTSP.
 * Prints the label and TP/TA whenever they change, each group 14B (a traffic
 * announcement at another station) and each slide that is to be shown (bytes, kind, FNV-1a hash); with a directory the slides are
 * written there.
 *
 *   cc -O2 -Wall -Wextra -Isrc/core tools/rdstest.c src/core/rds.c -o rdstest
 *   ./rdstest file.ts [dir]
 */
#include "rds.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PIDS 8192

static uint8_t *g_pes[PIDS];
static size_t g_len[PIDS], g_cap[PIDS];
static unsigned char g_rds[PIDS], g_pmt[PIDS];
static char g_label[PIDS][512];
static int g_traffic[PIDS];
static rds_slide g_slides[PIDS];
static int g_nslides[PIDS];
static const char *g_dir;

static void pes_done(int pid) {
    uint8_t *p = g_pes[pid];
    size_t n = g_len[pid];
    g_len[pid] = 0;
    if (n < 9 || p[0] || p[1] || p[2] != 1) return;
    size_t off = 9 + (size_t) p[8];
    if (off >= n) return;
    double pts = -1;
    if (p[7] & 0x80)
        pts = (double) (((uint64_t) (p[9] & 0x0E) << 29) | ((uint64_t) p[10] << 22) | ((uint64_t) (p[11] & 0xFE) << 14) |
                        ((uint64_t) p[12] << 7) | (p[13] >> 1)) / 90000.0;
    char t[512];
    if (rds_uecp_radiotext(p + off, n - off, t, sizeof(t)) && strcmp(t, g_label[pid])) {
        snprintf(g_label[pid], sizeof(g_label[pid]), "%s", t);
        printf("pid 0x%04x %9.1f  label (%zu bytes) \"%s\"\n", pid, pts, strlen(t), t);
    }
    uint16_t pi_on = 0;
    int other = rds_uecp_other_traffic(p + off, n - off, &pi_on);
    if (other >= 0) printf("pid 0x%04x %9.1f  EON: TA(ON) %d at PI %04X\n", pid, pts, other, pi_on);
    int traffic = rds_uecp_traffic(p + off, n - off);
    if (traffic >= 0 && traffic != g_traffic[pid]) {
        g_traffic[pid] = traffic;
        printf("pid 0x%04x %9.1f  TP %d, TA %d\n", pid, pts, traffic >> 1, traffic & 1);
    }
    uint8_t *img;
    size_t size;
    if (rds_uecp_slide(&g_slides[pid], p + off, n - off, &img, &size)) {
        uint32_t h = 2166136261u;
        for (size_t i = 0; i < size; i++) h = (h ^ img[i]) * 16777619u;
        const char *kind = size > 3 && img[0] == 0xFF && img[1] == 0xD8 ? "jpg" : size > 3 && img[1] == 'P' ? "png" : "bin";
        printf("pid 0x%04x %9.1f  slide %d: %zu bytes %s, hash %08x, %s\n", pid, pts, ++g_nslides[pid], size, kind, h,
               g_slides[pid].rds2 ? "RDS2 slideshow" : "\"dl\" pieces");
        if (g_dir) {
            char name[600];
            snprintf(name, sizeof(name), "%s/pid%04x-slide%d.%s", g_dir, pid, g_nslides[pid], kind);
            FILE *o = fopen(name, "wb");
            if (o) {
                fwrite(img, 1, size, o);
                fclose(o);
            }
        }
        free(img);
    }
}

int main(int argc, char **argv) {
    if (argc < 2) {
        fprintf(stderr, "usage: %s file.ts [dir]\n", argv[0]);
        return 2;
    }
    g_dir = argc > 2 ? argv[2] : NULL;
    FILE *f = fopen(argv[1], "rb");
    if (!f) {
        perror(argv[1]);
        return 1;
    }
    for (int i = 0; i < PIDS; i++) rds_slide_init(&g_slides[i]);
    uint8_t k[188];
    while (fread(k, 1, 188, f) == 188) {
        if (k[0] != 0x47) continue;
        int pid = (k[1] & 0x1F) << 8 | k[2], start = k[1] & 0x40;
        size_t o = 4;
        if (k[3] & 0x20) o += 1 + (size_t) k[4];
        if (!(k[3] & 0x10) || o >= 188) continue;
        if (pid == 0 && start) {
            /* PAT: the PIDs of the PMTs (a section in one packet) */
            const uint8_t *s = k + o + 1 + k[o];
            int sl = (s[1] & 0x0F) << 8 | s[2];
            for (int i = 8; i + 4 <= 3 + sl - 4 && s + i + 4 <= k + 188; i += 4)
                if (s[i] << 8 | s[i + 1]) g_pmt[(s[i + 2] & 0x1F) << 8 | s[i + 3]] = 1;
        } else if (g_pmt[pid] && start) {
            /* PMT: the streams of type 0x89 */
            const uint8_t *s = k + o + 1 + k[o];
            int sl = (s[1] & 0x0F) << 8 | s[2];
            int i = 12 + ((s[10] & 0x0F) << 8 | s[11]);
            while (i + 5 <= 3 + sl - 4 && s + i + 5 <= k + 188) {
                if (s[i] == 0x89) g_rds[(s[i + 1] & 0x1F) << 8 | s[i + 2]] = 1;
                i += 5 + ((s[i + 3] & 0x0F) << 8 | s[i + 4]);
            }
        } else if (g_rds[pid]) {
            if (start && g_len[pid]) pes_done(pid);
            if (!start && !g_len[pid]) continue;
            if (g_len[pid] + 188 > g_cap[pid]) {
                size_t cap = g_cap[pid] ? g_cap[pid] * 2 : 8192;
                uint8_t *p = realloc(g_pes[pid], cap);
                if (!p) return 1;
                g_pes[pid] = p;
                g_cap[pid] = cap;
            }
            memcpy(g_pes[pid] + g_len[pid], k + o, 188 - o);
            g_len[pid] += 188 - o;
        }
    }
    for (int i = 0; i < PIDS; i++)
        if (g_len[i]) pes_done(i);
    fclose(f);
    return 0;
}
