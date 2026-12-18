/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * Channel logos: cut away a uniformly coloured or transparent border (like
 * sharp trim). Thread-safe (stb, without LVGL),
 * for the fetch threads of the user interface.
 */
#pragma once

#include <stddef.h>
#include <stdint.h>

/* The largest image that is decoded, by what its header says: 8192 on a side and 8 Mi pixels (a
 * 4K frame, 32 MiB as ARGB8888). The functions below treat a larger one as not readable. */
#define IMG_MAX_SIDE 8192
#define IMG_MAX_PIXELS ((uint64_t) 8 << 20)

/* 1 = a PNG or JPEG whose header says a size that is not decoded. For data that goes on to
 * another decoder as it is (LVGL's), which has no limit of its own. */
int img_too_large(const uint8_t *in, size_t len);

/* PNG in, trimmed PNG in *out (malloc, to be freed by the caller).
 * 1 = trimmed, 0 = not a PNG, not readable or nothing to cut away. */
int img_trim_png(const uint8_t *in, size_t len, uint8_t **out, size_t *out_len);

/* JPEG (progressive too) -> pixels for LVGL (ARGB8888, byte order B,G,R,A) in
 * *out (malloc), scaled down by an integer factor to at most max_w x max_h.
 * 1 = ok, 0 = not a JPEG or not readable. */
int img_decode_jpeg(const uint8_t *in, size_t len, int max_w, int max_h, uint8_t **out, int *w, int *h);

/* The same for a JPEG or a PNG (with its transparency). 0 = neither, or not readable. */
int img_decode(const uint8_t *in, size_t len, int max_w, int max_h, uint8_t **out, int *w, int *h);
