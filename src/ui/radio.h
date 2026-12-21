/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * Radio: a channel without a picture gets a screen of its own - logo, name,
 * RadioText and programme on black. The card moves to another place every
 * minute (an OLED must not show the same still picture for hours). Lowest
 * layer: banner, menus and the rest lie above it. Main thread only.
 */
#pragma once

#include "osd.h"

#include <stddef.h>
#include <stdint.h>

void radio_init(void);

/* the channel, its RadioText (DAB: the dynamic label; NULL/"" = none), its
 * traffic announcements (RDS TP, bit 1: it has them - "TP" after the name;
 * TA, bit 0: one is on now - said there) and its programme from the guide
 * (now/next NULL = none); unchanged data redraws nothing */
void radio_set(int number, const char *name, const char *icon_url, const char *text, int traffic,
               const epg_entry *now, const epg_entry *next);

/* the item that is on, by RT+ ("artist – title"; NULL/"" = none): a line of
 * its own above the RadioText, which is shown dimmer then */
void radio_set_playing(const char *text);

/* the programme type of the station by its RDS (PTY 1-31, else none) and the
 * name it gives it (PTYN): a line under the name, "Pop music: Charts" -
 * red for an alarm (31), yellow for an alarm test (30) */
void radio_set_pty(int pty, const char *ptyn);
/* the name of a programme type of RDS (IEC 62106-2, the European table),
 * translated; "" for 0 and what is out of the table */
const char *radio_pty_name(int pty);
/* The slide of the station's slideshow that is on (DAB: an image now and
 * then - the cover of the title, the programme, news): the image file, JPEG
 * or PNG, under a serial number that changes with the slide; 0 = none. It
 * takes the place of the logo, larger. The same serial again does nothing. */
void radio_set_slide(unsigned serial, const uint8_t *data, size_t len);

/* show (1) or hide (0) the radio screen */
void radio_show(int on);
int radio_visible(void);

/* periodically: clock, progress, moving the card */
void radio_tick(void);
