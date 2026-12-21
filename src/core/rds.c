/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "rds.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* IEC 62106, annex E (the RDS G0 code table), 0x80..0xFE as Unicode */
static const uint16_t g0_high[127] = {
    0x00E1, 0x00E0, 0x00E9, 0x00E8, 0x00ED, 0x00EC, 0x00F3, 0x00F2, 0x00FA, 0x00F9, 0x00D1, 0x00C7, 0x015E, 0x00DF,
    0x00A1, 0x0132, 0x00E2, 0x00E4, 0x00EA, 0x00EB, 0x00EE, 0x00EF, 0x00F4, 0x00F6, 0x00FB, 0x00FC, 0x00F1, 0x00E7,
    0x015F, 0x01E7, 0x0131, 0x0133, 0x00AA, 0x03B1, 0x00A9, 0x2030, 0x01E6, 0x011B, 0x0148, 0x0151, 0x03C0, 0x20AC,
    0x00A3, 0x0024, 0x2190, 0x2191, 0x2192, 0x2193, 0x00BA, 0x00B9, 0x00B2, 0x00B3, 0x00B1, 0x0130, 0x0144, 0x0171,
    0x00B5, 0x00BF, 0x00F7, 0x00B0, 0x00BC, 0x00BD, 0x00BE, 0x00A7, 0x00C1, 0x00C0, 0x00C9, 0x00C8, 0x00CD, 0x00CC,
    0x00D3, 0x00D2, 0x00DA, 0x00D9, 0x0158, 0x010C, 0x0160, 0x017D, 0x00D0, 0x013F, 0x00C2, 0x00C4, 0x00CA, 0x00CB,
    0x00CE, 0x00CF, 0x00D4, 0x00D6, 0x00DB, 0x00DC, 0x0159, 0x010D, 0x0161, 0x017E, 0x0111, 0x0140, 0x00C3, 0x00C5,
    0x00C6, 0x0152, 0x0177, 0x00DD, 0x00D5, 0x00D8, 0x00DE, 0x014A, 0x0154, 0x0106, 0x015A, 0x0179, 0x0166, 0x00F0,
    0x00E3, 0x00E5, 0x00E6, 0x0153, 0x0175, 0x00FD, 0x00F5, 0x00F8, 0x00FE, 0x014B, 0x0155, 0x0107, 0x015B, 0x017A,
    0x0167};

static uint16_t g0(uint8_t c) {
    switch (c) {
    case 0x24: return 0x00A4;
    case 0x5E: return 0x2015;
    case 0x60: return 0x2016;
    case 0x7E: return 0x00AF;
    case 0x7F: return 0;
    case 0xFF: return 0;
    default: return c >= 0x80 ? g0_high[c - 0x80] : c >= 0x20 ? c : 0;
    }
}

/* ETSI TS 101 756, table 19 (the complete EBU Latin based repertoire of DAB) as
 * Unicode. 0x0A (preferred line break) and 0x0B (end of headline) are a space,
 * 0x1F (preferred word break) is nothing (0); 0x00 ends a label. */
static const uint16_t ebu_latin[256] = {
    0x0000, 0x0118, 0x012E, 0x0172, 0x0102, 0x0116, 0x010E, 0x0218, 0x021A, 0x010A, 0x0020, 0x0020,
    0x0120, 0x0139, 0x017B, 0x0143, 0x0105, 0x0119, 0x012F, 0x0173, 0x0103, 0x0117, 0x010F, 0x0219,
    0x021B, 0x010B, 0x0147, 0x011A, 0x0121, 0x013A, 0x017C, 0, 0x0020, 0x0021, 0x0022, 0x0023,
    0x0142, 0x0025, 0x0026, 0x0027, 0x0028, 0x0029, 0x002A, 0x002B, 0x002C, 0x002D, 0x002E, 0x002F,
    0x0030, 0x0031, 0x0032, 0x0033, 0x0034, 0x0035, 0x0036, 0x0037, 0x0038, 0x0039, 0x003A, 0x003B,
    0x003C, 0x003D, 0x003E, 0x003F, 0x0040, 0x0041, 0x0042, 0x0043, 0x0044, 0x0045, 0x0046, 0x0047,
    0x0048, 0x0049, 0x004A, 0x004B, 0x004C, 0x004D, 0x004E, 0x004F, 0x0050, 0x0051, 0x0052, 0x0053,
    0x0054, 0x0055, 0x0056, 0x0057, 0x0058, 0x0059, 0x005A, 0x005B, 0x016E, 0x005D, 0x0141, 0x005F,
    0x0104, 0x0061, 0x0062, 0x0063, 0x0064, 0x0065, 0x0066, 0x0067, 0x0068, 0x0069, 0x006A, 0x006B,
    0x006C, 0x006D, 0x006E, 0x006F, 0x0070, 0x0071, 0x0072, 0x0073, 0x0074, 0x0075, 0x0076, 0x0077,
    0x0078, 0x0079, 0x007A, 0x00AB, 0x016F, 0x00BB, 0x013D, 0x0126, 0x00E1, 0x00E0, 0x00E9, 0x00E8,
    0x00ED, 0x00EC, 0x00F3, 0x00F2, 0x00FA, 0x00F9, 0x00D1, 0x00C7, 0x015E, 0x00DF, 0x00A1, 0x0178,
    0x00E2, 0x00E4, 0x00EA, 0x00EB, 0x00EE, 0x00EF, 0x00F4, 0x00F6, 0x00FB, 0x00FC, 0x00F1, 0x00E7,
    0x015F, 0x011F, 0x0131, 0x00FF, 0x0136, 0x0145, 0x00A9, 0x0122, 0x011E, 0x011B, 0x0148, 0x0151,
    0x0150, 0x20AC, 0x00A3, 0x0024, 0x0100, 0x0112, 0x012A, 0x016A, 0x0137, 0x0146, 0x013B, 0x0123,
    0x013C, 0x0130, 0x0144, 0x0171, 0x0170, 0x00BF, 0x013E, 0x00B0, 0x0101, 0x0113, 0x012B, 0x016B,
    0x00C1, 0x00C0, 0x00C9, 0x00C8, 0x00CD, 0x00CC, 0x00D3, 0x00D2, 0x00DA, 0x00D9, 0x0158, 0x010C,
    0x0160, 0x017D, 0x00D0, 0x013F, 0x00C2, 0x00C4, 0x00CA, 0x00CB, 0x00CE, 0x00CF, 0x00D4, 0x00D6,
    0x00DB, 0x00DC, 0x0159, 0x010D, 0x0161, 0x017E, 0x0111, 0x0140, 0x00C3, 0x00C5, 0x00C6, 0x0152,
    0x0177, 0x00DD, 0x00D5, 0x00D8, 0x00DE, 0x014A, 0x0154, 0x0106, 0x015A, 0x0179, 0x0164, 0x00F0,
    0x00E3, 0x00E5, 0x00E6, 0x0153, 0x0175, 0x00FD, 0x00F5, 0x00F8, 0x00FE, 0x014B, 0x0155, 0x0107,
    0x015B, 0x017A, 0x0165, 0x0127
};

/* a character as UTF-8 at out + *o (n bytes in all, one kept for the end): 0 = no room */
static int put_utf8(uint32_t cp, char *out, size_t *o, size_t n) {
    char u[4];
    size_t k;
    if (cp < 0x80) u[0] = (char) cp, k = 1;
    else if (cp < 0x800) u[0] = (char) (0xC0 | cp >> 6), u[1] = (char) (0x80 | (cp & 0x3F)), k = 2;
    else if (cp < 0x10000)
        u[0] = (char) (0xE0 | cp >> 12), u[1] = (char) (0x80 | ((cp >> 6) & 0x3F)), u[2] = (char) (0x80 | (cp & 0x3F)), k = 3;
    else
        u[0] = (char) (0xF0 | cp >> 18), u[1] = (char) (0x80 | ((cp >> 12) & 0x3F)),
        u[2] = (char) (0x80 | ((cp >> 6) & 0x3F)), u[3] = (char) (0x80 | (cp & 0x3F)), k = 4;
    if (*o + k >= n) return 0;
    memcpy(out + *o, u, k);
    *o += k;
    return 1;
}

/* CRC of a UECP frame: CCITT, preset to ones, inverted */
static uint16_t crc16(const uint8_t *d, size_t len) {
    uint16_t crc = 0xFFFF;
    for (size_t i = 0; i < len; i++) {
        crc ^= (uint16_t) (d[i] << 8);
        for (int b = 0; b < 8; b++) crc = (crc & 0x8000) ? (uint16_t) ((crc << 1) ^ 0x1021) : (uint16_t) (crc << 1);
    }
    return (uint16_t) ~crc;
}

/* text in the RDS character set to UTF-8 */
static void to_utf8(const uint8_t *t, size_t len, char *out, size_t n) {
    size_t o = 0;
    for (size_t i = 0; i < len; i++) {
        uint16_t cp = g0(t[i]);
        if (!cp) continue;
        if (!put_utf8(cp, out, &o, n)) break;
    }
    while (o && out[o - 1] == ' ') o--;
    out[o] = 0;
}

/* The text of a DAB dynamic label in its character set (ETSI TS 101 756: 0 =
 * EBU Latin, 6 = UCS-2, 15 = UTF-8) to UTF-8. 0 = a character set not known. */
static int dab_to_utf8(int charset, const uint8_t *t, size_t len, char *out, size_t n) {
    size_t o = 0;
    if (n == 0) return 0;
    if (charset == 0) {
        for (size_t i = 0; i < len && t[i]; i++)
            if (ebu_latin[t[i]] && !put_utf8(ebu_latin[t[i]], out, &o, n)) break;
    } else if (charset == 6) {
        for (size_t i = 0; i + 1 < len; i += 2) {
            uint32_t cp = (uint32_t) (t[i] << 8 | t[i + 1]);
            if (!cp) break;
            if (cp >= 0xD800 && cp < 0xE000) cp = 0xFFFD; /* no surrogates in UCS-2 */
            if (!put_utf8(cp, out, &o, n)) break;
        }
    } else if (charset == 15) {
        while (o < len && t[o]) o++;
        if (o > n - 1) {
            o = n - 1;
            while (o && (t[o] & 0xC0) == 0x80) o--; /* not inside a character */
        }
        memcpy(out, t, o);
    } else {
        return 0;
    }
    while (o && out[o - 1] == ' ') o--;
    out[o] = 0;
    return 1;
}

#define UECP_MAX 300 /* a frame without its stuffing: at most 4 + 255 + 2 bytes */

/* One frame between 0xFE and 0xFF (both left out), still stuffed, into u
 * (UECP_MAX bytes): its message field, and the length of that into *mfl.
 * NULL = not a frame with a good CRC. */
static const uint8_t *message(const uint8_t *s, size_t len, uint8_t *u, size_t *mfl) {
    /* unstuffing: FD 00 / FD 01 / FD 02 stand for FD / FE / FF */
    size_t m = 0;
    for (size_t i = 0; i < len && m < UECP_MAX; i++) {
        if (s[i] == 0xFD && i + 1 < len && s[i + 1] <= 2) u[m++] = (uint8_t) (0xFD + s[++i]);
        else u[m++] = s[i];
    }
    /* address (2), sequence counter, message field length, message field, CRC (2) */
    if (m < 6 || (size_t) u[3] + 6 != m) return NULL;
    if (crc16(u, m - 2) != (uint16_t) (u[m - 2] << 8 | u[m - 1])) return NULL;
    *mfl = u[3];
    return u + 4;
}

/* one frame between 0xFE and 0xFF (both left out), still stuffed: 1 = a
 * RadioText, 2 = the whole dynamic label, 0 = neither */
static int frame(const uint8_t *s, size_t len, char *out, size_t n) {
    uint8_t u[UECP_MAX];
    size_t mfl = 0;
    const uint8_t *msg = message(s, len, u, &mfl);
    if (!msg) return 0;
    /* The whole dynamic label of DAB as UECP carries one (IEC 62106-10: "DAB
     * dynamic label message", libdvbdab 2.10 sends it after the RadioText): MEC
     * 0xAA, length, the DAB character set in the high nibble, the text (up to
     * 128 bytes). RadioText has 64 characters of the RDS character set; a
     * longer label comes there in parts that take turns. */
    if (mfl >= 4 && msg[0] == 0xAA && msg[1] >= 2 && (size_t) msg[1] + 2 <= mfl)
        return dab_to_utf8(msg[2] >> 4, msg + 3, (size_t) msg[1] - 1, out, n) ? 2 : 0;
    /* a label that ended: the dynamic label command (MEC 0x48, length, command
     * in the low nibble) "remove label" (1) */
    if (mfl >= 3 && msg[0] == 0x48 && msg[1] >= 1 && (size_t) msg[1] + 2 <= mfl && (msg[2] & 0x0F) == 1) {
        if (n) out[0] = 0;
        return n ? 2 : 0;
    }
    /* The same label as libdvbdab before 2.10 sent it (and still does): a
     * manufacturer's specific command, MEC 0x2D, length, the designation
     * "dl", the command 0x01, the text in UTF-8. */
    if (mfl >= 5 && msg[0] == 0x2D && msg[1] >= 3 && (size_t) msg[1] + 2 <= mfl && msg[2] == 'd' && msg[3] == 'l' &&
        msg[4] == 0x01) {
        size_t tl = (size_t) msg[1] - 3;
        if (n == 0) return 0;
        if (tl > n - 1) {
            tl = n - 1;
            while (tl && ((uint8_t) msg[5 + tl] & 0xC0) == 0x80) tl--; /* not inside a character */
        }
        memcpy(out, msg + 5, tl);
        while (tl && out[tl - 1] == ' ') tl--;
        out[tl] = 0;
        return 2;
    }
    /* RadioText: MEC 0x0A, data set, programme service, length, configuration, text */
    if (mfl < 5 || msg[0] != 0x0A || (size_t) msg[3] + 4 > mfl || msg[3] < 1) return 0;
    to_utf8(msg + 5, (size_t) msg[3] - 1, out, n);
    return 1;
}

int rds_uecp_radiotext(const uint8_t *d, size_t len, char *out, size_t n) {
    int found = 0;
    char t[256];
    for (size_t i = 0; i < len; i++) {
        if (d[i] != 0xFE) continue;
        size_t j = i + 1;
        while (j < len && d[j] != 0xFF) j++;
        if (j >= len) break;
        int what = frame(d + i + 1, j - i - 1, t, sizeof(t));
        /* the whole label comes before a RadioText, which may be a part of it */
        if (what >= found && what) {
            snprintf(out, n, "%s", t);
            found = what;
        }
        i = j;
    }
    return found != 0;
}

int rds_uecp_pty(const uint8_t *d, size_t len, int *pty, char *ptyn, size_t n) {
    int found = 0;
    for (size_t i = 0; i < len; i++) {
        if (d[i] != 0xFE) continue;
        size_t j = i + 1;
        while (j < len && d[j] != 0xFF) j++;
        if (j >= len) break;
        uint8_t u[UECP_MAX];
        size_t mfl = 0;
        const uint8_t *msg = message(d + i + 1, j - i - 1, u, &mfl);
        i = j;
        if (!msg) continue;
        if (mfl >= 4 && msg[0] == 0x07) {
            *pty = msg[3] & 0x1F;
            found |= 1;
        } else if (mfl >= 11 && msg[0] == 0x3A) {
            char t[64];
            to_utf8(msg + 3, 8, t, sizeof(t));
            const char *b = t;
            while (*b == ' ') b++;
            snprintf(ptyn, n, "%s", b);
            found |= 2;
        }
    }
    return found;
}

int rds_uecp_traffic(const uint8_t *d, size_t len) {
    int flags = -1;
    for (size_t i = 0; i < len; i++) {
        if (d[i] != 0xFE) continue;
        size_t j = i + 1;
        while (j < len && d[j] != 0xFF) j++;
        if (j >= len) break;
        uint8_t u[UECP_MAX];
        size_t mfl = 0;
        const uint8_t *msg = message(d + i + 1, j - i - 1, u, &mfl);
        /* TA/TP: MEC 0x03, data set, programme service, TP (bit 1) and TA (bit 0) */
        if (msg && mfl >= 4 && msg[0] == 0x03) flags = msg[3] & 0x03;
        i = j;
    }
    return flags;
}

int rds_uecp_other_traffic(const uint8_t *d, size_t len, uint16_t *pi_on) {
    int ta = -1;
    for (size_t i = 0; i < len; i++) {
        if (d[i] != 0xFE) continue;
        size_t j = i + 1;
        while (j < len && d[j] != 0xFF) j++;
        if (j >= len) break;
        uint8_t u[UECP_MAX];
        size_t mfl = 0;
        const uint8_t *msg = message(d + i + 1, j - i - 1, u, &mfl);
        /* free-format group (MEC 0x24): group type and version, buffer
         * configuration and the 5 low bits of block 2, blocks 3 and 4; group
         * 14B: TP(ON) bit 4, TA(ON) bit 3 of those 5 bits, PI(ON) in block 4 */
        if (msg && mfl >= 7 && msg[0] == 0x24 && msg[1] == (14 << 1 | 1)) {
            ta = (msg[2] >> 3) & 1;
            *pi_on = (uint16_t) (msg[5] << 8 | msg[6]);
        }
        i = j;
    }
    return ta;
}

/* ---------------- RadioText Plus ---------------- */

#define RTPLUS_AID 0x4BD7
#define RTPLUS_TITLE 1
#define RTPLUS_ARTIST 4
#define RTPLUS_BAND 9

void rds_rtplus_init(rds_rtplus *p) {
    memset(p, 0, sizeof(*p));
    p->toggle = p->dl_toggle = -1;
}

/* a character of the RDS set that says something: a letter or a digit
 * (0x80..0xFE are letters with accents and the like) */
static int rt_word_char(uint8_t c) {
    return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c >= 0x80;
}

/* the part of the RadioText a tag marks, as UTF-8 ("" = spaces only: the
 * class is cleared); 0 = it lies outside the RadioText */
static int rtplus_part(const rds_rtplus *p, unsigned start, unsigned add, char *out, size_t n) {
    if (start + add >= p->rt_len) return 0;
    char t[256];
    to_utf8(p->rt + start, add + 1, t, sizeof(t));
    const char *b = t;
    while (*b == ' ') b++;
    snprintf(out, n, "%s", b);
    return 1;
}

/* whether all characters of the RadioText outside the tags of the title and
 * the artist are spaces or marks */
static int rtplus_covered(const rds_rtplus *p, const unsigned *type, const unsigned *start, const unsigned *add) {
    uint8_t in[64] = {0};
    int tagged = 0;
    for (int k = 0; k < 2; k++) {
        if (type[k] != RTPLUS_TITLE && type[k] != RTPLUS_ARTIST && type[k] != RTPLUS_BAND) continue;
        if (start[k] + add[k] >= p->rt_len) continue;
        memset(in + start[k], 1, add[k] + 1);
        tagged = 1;
    }
    if (!tagged) return 0;
    for (size_t i = 0; i < p->rt_len; i++)
        if (!in[i] && rt_word_char(p->rt[i])) return 0;
    return 1;
}

/* The bytes of the dynamic label where its characters start (UTF-8): off[k] of
 * the character k, off[chars] its end; the number of characters */
static unsigned dl_chars(const char *s, unsigned *off, unsigned max) {
    unsigned k = 0, i = 0;
    while (s[i] && k < max) {
        off[k++] = i++;
        while (((uint8_t) s[i] & 0xC0) == 0x80) i++;
    }
    off[k] = i;
    return k;
}

/* a character of the label that says something: a letter or a digit (any
 * not of ASCII is taken for a letter) */
static int dl_word_char(const char *c) {
    uint8_t b = (uint8_t) *c;
    return (b >= '0' && b <= '9') || (b >= 'A' && b <= 'Z') || (b >= 'a' && b <= 'z') || b >= 0x80;
}

/* the dynamic label command "DL Plus" (MEC 0x48, length, the command 2 in the
 * low nibble, then the DL Plus command of TS 102 980: CId 0 "tags" in the high
 * nibble, the item toggle (0x08), the item running bit (0x04) and the number of
 * tags - 1; each tag: class, start, length - 1, 7 bits each) on the label
 * before it; 1 = something changed */
static int dlplus(rds_rtplus *p, const uint8_t *msg, size_t mfl) {
    if (mfl < 7 || msg[1] < 5 || (size_t) msg[1] + 2 > mfl || (msg[2] & 0x0F) != 2 || msg[3] >> 4) return 0;
    unsigned ntags = (msg[3] & 3) + 1;
    if ((size_t) msg[1] < 2 + 3 * ntags) return 0;
    int toggle = (msg[3] >> 3) & 1, running = (msg[3] >> 2) & 1;
    unsigned off[130];
    unsigned chars = dl_chars(p->dl_utf8, off, 128);
    char title[256], artist[256];
    snprintf(title, sizeof(title), "%s", p->title);
    snprintf(artist, sizeof(artist), "%s", p->artist);
    if (toggle != p->dl_toggle || !running) title[0] = artist[0] = 0;
    uint8_t in[128] = {0};
    int tagged = 0;
    for (unsigned k = 0; running && k < ntags; k++) {
        const uint8_t *t = msg + 4 + 3 * k;
        unsigned type = t[0] & 0x7F, start = t[1] & 0x7F, add = t[2] & 0x7F;
        if (type != RTPLUS_TITLE && type != RTPLUS_ARTIST && type != RTPLUS_BAND) continue;
        if (start + add >= chars) continue;
        /* the characters tagged, without the spaces at their ends ("" = only spaces) */
        unsigned a = off[start], b = off[start + add + 1];
        while (a < b && p->dl_utf8[a] == ' ') a++;
        while (b > a && p->dl_utf8[b - 1] == ' ') b--;
        char part[256];
        snprintf(part, sizeof(part), "%.*s", (int) (b - a), p->dl_utf8 + a);
        snprintf(type == RTPLUS_TITLE ? title : artist, 256, "%s", part);
        memset(in + start, 1, add + 1);
        tagged = 1;
    }
    int covered = 0;
    if (running && tagged) {
        covered = 1;
        for (unsigned k = 0; k < chars && covered; k++)
            if (!in[k] && dl_word_char(p->dl_utf8 + off[k])) covered = 0;
    }
    int changed = strcmp(title, p->title) || strcmp(artist, p->artist) || running != p->running || covered != p->covered;
    snprintf(p->title, sizeof(p->title), "%s", title);
    snprintf(p->artist, sizeof(p->artist), "%s", artist);
    p->dl_toggle = toggle;
    p->running = running;
    p->covered = covered;
    snprintf(p->covers, sizeof(p->covers), "%s", p->dl_utf8);
    return changed;
}

int rds_uecp_rtplus(rds_rtplus *p, const uint8_t *d, size_t len) {
    int changed = 0;
    for (size_t i = 0; i < len; i++) {
        if (d[i] != 0xFE) continue;
        size_t j = i + 1;
        while (j < len && d[j] != 0xFF) j++;
        if (j >= len) break;
        uint8_t u[UECP_MAX];
        size_t mfl = 0;
        const uint8_t *msg = message(d + i + 1, j - i - 1, u, &mfl);
        i = j;
        if (!msg) continue;
        /* RadioText: MEC 0x0A, data set, programme service, length,
         * configuration, the text (up to 64 characters) */
        if (mfl >= 5 && msg[0] == 0x0A && msg[3] >= 1 && (size_t) msg[3] + 4 <= mfl) {
            size_t n = (size_t) msg[3] - 1;
            if (n > sizeof(p->rt)) n = sizeof(p->rt);
            memcpy(p->rt, msg + 5, n);
            p->rt_len = n;
            to_utf8(p->rt, n, p->rt_utf8, sizeof(p->rt_utf8));
            continue;
        }
        /* the dynamic label of DAB: MEC 0xAA, length, the character set in the
         * high nibble, the text */
        if (mfl >= 4 && msg[0] == 0xAA && msg[1] >= 2 && (size_t) msg[1] + 2 <= mfl) {
            if (!dab_to_utf8(msg[2] >> 4, msg + 3, (size_t) msg[1] - 1, p->dl_utf8, sizeof(p->dl_utf8)))
                p->dl_utf8[0] = 0;
            continue;
        }
        if (mfl >= 3 && msg[0] == 0x48) {
            changed |= dlplus(p, msg, mfl);
            continue;
        }
        /* ODA data: MEC 0x46, length (8), AID, the group type it goes in, the 5
         * low bits of block 2 and blocks 3 and 4 of the RT+ group: a spare bit,
         * the item toggle bit, the item running bit, then tag 1 (class 6 bits,
         * start 6, length 6) and tag 2 (class 6, start 6, length 5) */
        if (mfl < 10 || msg[0] != 0x46 || msg[1] != 8 || (msg[2] << 8 | msg[3]) != RTPLUS_AID) continue;
        const uint8_t *b = msg + 5;
        int toggle = (b[0] >> 4) & 1, running = (b[0] >> 3) & 1;
        unsigned type[2], start[2], add[2];
        type[0] = (unsigned) (b[0] & 7) << 3 | b[1] >> 5;
        start[0] = (unsigned) (b[1] & 0x1F) << 1 | b[2] >> 7;
        add[0] = (b[2] >> 1) & 0x3F;
        type[1] = (unsigned) (b[2] & 1) << 5 | b[3] >> 3;
        start[1] = (unsigned) (b[3] & 7) << 3 | b[4] >> 5;
        add[1] = b[4] & 0x1F;
        char title[256], artist[256];
        snprintf(title, sizeof(title), "%s", p->title);
        snprintf(artist, sizeof(artist), "%s", p->artist);
        /* a new item: what was gathered goes; none on: nothing to show */
        if (toggle != p->toggle || !running) title[0] = artist[0] = 0;
        for (int k = 0; running && k < 2; k++) {
            char part[256];
            if (type[k] == RTPLUS_TITLE && rtplus_part(p, start[k], add[k], part, sizeof(part)))
                snprintf(title, sizeof(title), "%s", part);
            else if ((type[k] == RTPLUS_ARTIST || type[k] == RTPLUS_BAND) &&
                     rtplus_part(p, start[k], add[k], part, sizeof(part)))
                snprintf(artist, sizeof(artist), "%s", part);
        }
        int covered = running && rtplus_covered(p, type, start, add);
        if (strcmp(title, p->title) || strcmp(artist, p->artist) || running != p->running || covered != p->covered)
            changed = 1;
        snprintf(p->title, sizeof(p->title), "%s", title);
        snprintf(p->artist, sizeof(p->artist), "%s", artist);
        p->toggle = toggle;
        p->running = running;
        p->covered = covered;
        snprintf(p->covers, sizeof(p->covers), "%s", p->rt_utf8);
    }
    return changed;
}

/* ---------------- the slideshow ---------------- */

#define SLIDE_PIECE 240
#define SLIDE_PIECES 600 /* more than libdvbdab sends (128 KiB) */

void rds_slide_init(rds_slide *s) {
    memset(s, 0, sizeof(*s));
    s->id = s->done = -1;
}

void rds_slide_free(rds_slide *s) {
    free(s->got);
    free(s->buf);
    for (int i = 0; i < 16; i++) {
        free(s->file[i].got);
        free(s->file[i].buf);
    }
    rds_slide_init(s);
}

/* a piece: slide, piece, pieces, the bytes. 1 = the slide is complete */
static int slide_piece(rds_slide *s, int id, unsigned piece, unsigned count, const uint8_t *b, size_t n) {
    if (count == 0 || count > SLIDE_PIECES || piece >= count || n == 0 || n > SLIDE_PIECE) return 0;
    if (piece + 1 < count && n != SLIDE_PIECE) return 0; /* only the last one is shorter */
    if (id == s->done) return 0;                         /* that one again, for those who came later */
    if (id != s->id || count != s->count) {
        /* another slide begins: what was collected of the last one is of no use */
        uint8_t *got = calloc(count, 1), *buf = malloc((size_t) count * SLIDE_PIECE);
        if (!got || !buf) {
            free(got);
            free(buf);
            return 0;
        }
        free(s->got);
        free(s->buf);
        s->got = got;
        s->buf = buf;
        s->id = id;
        s->count = count;
        s->have = 0;
        s->last = 0;
    }
    if (!s->got[piece]) {
        s->got[piece] = 1;
        s->have++;
    }
    memcpy(s->buf + (size_t) piece * SLIDE_PIECE, b, n);
    if (piece + 1 == count) s->last = n;
    if (s->have < s->count) return 0;
    s->done = id;
    s->id = -1; /* complete: the same number later is that slide again */
    return 1;
}

/* ---- the slideshow of RDS2 ---- */

#define RDS2_SLIDESHOW 0xFF80
#define RFT_FRAME 246
#define RFT_FRAMES 666 /* a file of the RDS2 file transfer has at most 163 833 bytes */

/* a frame of the image of a slide: 1 = the file is complete with it */
static int file_frame(rds_slide *s, unsigned slide, unsigned version, unsigned frame, unsigned count, const uint8_t *b,
                      size_t n) {
    if (count == 0 || count > RFT_FRAMES || frame == 0 || frame > count || n == 0 || n > RFT_FRAME) return 0;
    if (frame < count && n != RFT_FRAME) return 0; /* only the last one is shorter */
    if (s->file[slide].count != count || s->file[slide].version != version) {
        /* another image for this slide: what was there of the last one is of no use */
        uint8_t *got = calloc(count, 1), *buf = malloc((size_t) count * RFT_FRAME);
        if (!got || !buf) {
            free(got);
            free(buf);
            return 0;
        }
        free(s->file[slide].got);
        free(s->file[slide].buf);
        s->file[slide].got = got;
        s->file[slide].buf = buf;
        s->file[slide].version = version;
        s->file[slide].count = count;
        s->file[slide].have = 0;
        s->file[slide].last = 0;
    }
    if (s->file[slide].got[frame - 1]) return 0; /* sent again */
    s->file[slide].got[frame - 1] = 1;
    memcpy(s->file[slide].buf + (size_t) (frame - 1) * RFT_FRAME, b, n);
    if (frame == count) s->file[slide].last = n;
    return ++s->file[slide].have == count;
}

/* the image the directory says is on, when its file is complete and it was not given out yet */
static int slide_on(rds_slide *s, const uint8_t **data, size_t *size) {
    if (!s->on || s->on == s->shown) return 0;
    unsigned slide = (s->on - 1) >> 3, version = (s->on - 1) & 7;
    if (!s->file[slide].count || s->file[slide].version != version || s->file[slide].have < s->file[slide].count)
        return 0;
    s->shown = s->on;
    *data = s->file[slide].buf;
    *size = (size_t) (s->file[slide].count - 1) * RFT_FRAME + s->file[slide].last;
    return 1;
}

int rds_uecp_slide(rds_slide *s, const uint8_t *d, size_t len, uint8_t **data, size_t *size) {
    *data = NULL;
    *size = 0;
    for (size_t i = 0; i < len; i++) {
        if (d[i] != 0xFE) continue;
        size_t j = i + 1;
        while (j < len && d[j] != 0xFF) j++;
        if (j >= len) break;
        uint8_t u[UECP_MAX];
        size_t mfl = 0;
        const uint8_t *msg = message(d + i + 1, j - i - 1, u, &mfl);
        i = j;
        if (!msg) continue;
        /* an image this frame made complete: in the buffers of s, good until the next frame only */
        const uint8_t *img = NULL;
        size_t n = 0;
        int now = 0;
        if (mfl >= 10 && msg[0] == 0x55 && msg[1] >= 8 && (size_t) msg[1] + 2 <= mfl &&
            (msg[2] << 8 | msg[3]) == RDS2_SLIDESHOW) {
            /* MEC 0x55, length, AID, file ID (6 bits), version (bits 4-2) and frames (10 bits), CRC flag and
             * frame (10 bits), the bytes. The image of slide S is the file 4 * S (the next three: its texts). */
            s->rds2 = 1;
            if ((msg[4] & 0x03) == 0 &&
                file_frame(s, (msg[4] & 0x3F) >> 2, (msg[5] >> 2) & 7, (unsigned) ((msg[7] & 3) << 8 | msg[8]),
                           (unsigned) ((msg[5] & 3) << 8 | msg[6]), msg + 9, (size_t) msg[1] - 7))
                now = slide_on(s, &img, &n);
        } else if (mfl >= 11 && msg[0] == 0x56 && (msg[1] << 8 | msg[2]) == RDS2_SLIDESHOW) {
            /* MEC 0x56 (no length), AID, configuration, the low byte of block A and blocks B to D: the
             * directory trigger group. Block A: mode (bit 7, 0 = directory), toggle, 2 reserved, image
             * (bit 3), its version; block B: the texts and, in its low nibble, the slide. */
            s->rds2 = 1;
            if (!(msg[4] & 0x80) && (msg[4] & 0x08)) {
                s->on = 1 + 8u * (msg[6] & 0x0F) + (msg[4] & 7);
                now = slide_on(s, &img, &n);
            }
        } else if (!s->rds2 && mfl >= 11 && msg[0] == 0x2D && msg[1] >= 9 && (size_t) msg[1] + 2 <= mfl &&
                   msg[2] == 'd' && msg[3] == 'l' && msg[4] == 0x02 &&
                   slide_piece(s, msg[5], (unsigned) (msg[6] << 8 | msg[7]), (unsigned) (msg[8] << 8 | msg[9]),
                               msg + 10, (size_t) msg[1] - 8)) {
            /* MEC 0x2D, length, "dl", 0x02, slide, piece (2), pieces (2), the bytes */
            img = s->buf;
            n = (size_t) (s->count - 1) * SLIDE_PIECE + s->last;
            now = 1;
        }
        if (now) {
            /* (the first image after tuning can come in both forms) */
            uint32_t h = 2166136261u;
            for (size_t k = 0; k < n; k++) h = (h ^ img[k]) * 16777619u;
            if (s->hashed && h == s->hash) continue;
            /* copied at once: a later frame of this packet can begin another image, and that frees
             * the buffer this one is in */
            uint8_t *copy = malloc(n);
            if (!copy) continue;
            memcpy(copy, img, n);
            free(*data);
            *data = copy;
            *size = n;
            s->hashed = 1;
            s->hash = h;
        }
    }
    return *data != NULL;
}
