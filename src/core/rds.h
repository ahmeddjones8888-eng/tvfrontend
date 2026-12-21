/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * RDS in UECP frames (IEC 62106-10), as DVB radio carries it next to the audio
 * and tvheadend passes it on (HTSP stream type "RDS"; libdvbdab puts the
 * dynamic label of DAB there): the RadioText.
 */
#pragma once

#include <stddef.h>
#include <stdint.h>

/* The RadioText of the UECP frames in a packet (one or more, each from 0xFE to
 * 0xFF): the last RadioText message (MEC 0x0A) with a good CRC into out as
 * UTF-8 ("" = none) - or, when the packet has it, the whole dynamic label of
 * DAB in a frame of its own (a RadioText has 64 characters of the RDS
 * character set, a longer label comes there in parts): the "DAB dynamic label
 * message" of UECP (MEC 0xAA: the DAB character set and up to 128 bytes), a
 * label removed with the dynamic label command 1 (MEC 0x48), or the
 * manufacturer's command "dl" 0x01 of libdvbdab before 2.10 (UTF-8; deprecated,
 * see below). 1 = one was there, 0 = none. */
int rds_uecp_radiotext(const uint8_t *d, size_t len, char *out, size_t n);

/* Traffic announcements (the TA/TP message, MEC 0x03; libdvbdab from 2.12
 * sets them from the announcements of DAB): of the last such frame in the
 * packet, TP (bit 1: the station has traffic announcements) and TA (bit 0:
 * one is on now); -1 = the packet has none. */
int rds_uecp_traffic(const uint8_t *d, size_t len);

/* A traffic announcement at another station that may interrupt this one
 * (EON: the RDS group 14B in a free-format group of UECP, MEC 0x24; libdvbdab
 * from 2.12 sends it for a service of the cluster of a DAB announcement that
 * another service carries): of the last such group in the packet, TA(ON) (1
 * on now, 0 over) and the PI of that station into *pi_on; -1 = none. */
int rds_uecp_other_traffic(const uint8_t *d, size_t len, uint16_t *pi_on);

/* The programme type (PTY: MEC 0x07 - data set, programme service, the type
 * in its 5 low bits, the European table of IEC 62106-2 annex D) and its
 * name (PTYN: MEC 0x3A - data set, programme service, 8 characters of the
 * RDS set) of the last such messages in a packet: bit 0 of the result = a
 * PTY came (*pty), bit 1 = a PTYN came (ptyn, UTF-8, spaces at the ends left
 * out); 0 = neither. */
int rds_uecp_pty(const uint8_t *d, size_t len, int *pty, char *ptyn, size_t n);

/* RadioText Plus (RT+, IEC 62106-6 annex A; the ODA 0x4BD7 in UECP's ODA data,
 * MEC 0x46): tags that mark parts of the RadioText - a start and a length in
 * its characters, and a class (Table A.2) - here the title (1) and the artist
 * (4; or the band, 9) of the item that is on, a song. Tags of an item gather
 * until its 'item toggle bit' changes (a new item: what is known goes) or its
 * 'item running bit' is 0 (none is on: nothing is shown). A tag of spaces
 * clears its class. Stations of the ARD send RT+ with almost every RadioText;
 * libdvbdab makes it of the DL Plus of DAB.
 * DL Plus (ETSI TS 102 980) does the same for the dynamic label of DAB, with
 * the same classes; in UECP it is the dynamic label command (MEC 0x48) "DL
 * Plus" after the label (MEC 0xAA). The SRG SSR sends it so on satellite, with
 * no RT+. */
typedef struct {
    uint8_t rt[64];      /* the last RadioText, in the RDS character set as sent */
    size_t rt_len;
    int toggle;          /* the RT+ item toggle bit of the item gathered, -1 = none yet */
    int dl_toggle;       /* the DL Plus one */
    int running;         /* its item running bit */
    char title[256];     /* UTF-8, "" = none */
    char artist[256];
    int covered;         /* the text the last tags refer to says nothing but the tagged
                          * title and artist: all its other characters are spaces or marks */
    char rt_utf8[256];   /* that RadioText as UTF-8 */
    char dl_utf8[400];   /* the last dynamic label as UTF-8 (128 characters) */
    char covers[400];    /* the text covered (RadioText or label), to know it when it is shown */
} rds_rtplus;
void rds_rtplus_init(rds_rtplus *p);
/* the RadioText, label, RT+ and DL Plus messages of a packet, in their order
 * (the tags refer to the RadioText or label before them); 1 = title, artist,
 * running or covered changed */
int rds_uecp_rtplus(rds_rtplus *p, const uint8_t *d, size_t len);

/* The slideshow of a DAB service (an image now and then: the cover of the
 * title, the programme that is on, news ...), in the same stream. Two forms:
 *
 * - The slideshow of RDS2 (IEC 62106-6 annex F, the ODA 0xFF80) as UECP
 *   carries it (IEC 62106-10 A.8; libdvbdab from 2.10): the image of slide S
 *   (0..15) is the file 4 * S of the RDS2 file transfer, in frames of up to 246
 *   bytes (MEC 0x55, with the version of the file, the number of the frame
 *   from 1 and of the frames); the directory trigger group (MEC 0x56) says
 *   which slide is on, with the version of its image.
 * - Pieces in manufacturer's specific commands (MEC 0x2D) with the
 *   designation "dl" and the command 0x02 (libdvbdab before 2.10, and still):
 *   the number of the slide, the number of the piece and of the pieces (2
 *   bytes each) and up to 240 bytes of the file. Left alone once the stream
 *   has the first form.
 *
 * The "dl" commands (0x01 and 0x02) are deprecated: libdvbdab marks them so
 * after 2.10.0 and stops sending them in a later version, and a later release
 * of TVF no longer reads them.
 *
 * A slide is sent again every 20 s. */
typedef struct {
    int id;          /* "dl": the slide being collected, -1 = none */
    int done;        /* the slide that was complete last, -1 = none */
    unsigned count;  /* its pieces */
    unsigned have;
    size_t last;     /* bytes of its last piece */
    uint8_t *got;    /* per piece: there */
    uint8_t *buf;
    /* RDS2: the image of each slide as far as it came (count 0 = none) */
    struct {
        unsigned version, count, have; /* count: its frames */
        size_t last;                   /* bytes of its last frame */
        uint8_t *got, *buf;
    } file[16];
    unsigned on;     /* the slide the directory says is on: 1 + 8 * slide + version, 0 = none */
    unsigned shown;  /* the one given out last, the same way */
    int rds2;        /* the stream has the RDS2 slideshow */
    int hashed;      /* an image was given out: its hash, not to give the same one twice */
    uint32_t hash;
} rds_slide;

void rds_slide_init(rds_slide *s);
void rds_slide_free(rds_slide *s);

/* The slides of the UECP frames in a packet. 1 = an image is to be shown that
 * was not before: the file in *data and *size, a copy that the caller frees
 * (the last one, when the packet completes several); 0 = none, *data is NULL. */
int rds_uecp_slide(rds_slide *s, const uint8_t *d, size_t len, uint8_t **data, size_t *size);
