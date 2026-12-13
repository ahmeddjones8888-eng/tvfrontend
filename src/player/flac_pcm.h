/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * FLAC frames -> PCM S16LE stereo.
 *
 * The sound of DAB+ as tvh passes it on without loss: a transcode profile
 * that makes FLAC of it (the TV decodes neither DAB+ nor FLAC, it takes
 * PCM). A packet is one frame, as an encoder gives them. A frame says in
 * its header what it is - sample rate, channels, bits - so the STREAMINFO
 * of the stream is not needed; where a frame leaves a value to it, the one
 * of the last frame that said it is taken.
 */
#pragma once

#include <stddef.h>
#include <stdint.h>

typedef struct flac_pcm flac_pcm;

/* pcm: interleaved stereo (mono doubled, of more channels the first two),
 * samples per channel; pts90 of the first sample. */
typedef void (*flac_pcm_out)(void *user, const int16_t *pcm, int samples, int64_t pts90, int sample_rate);

flac_pcm *flac_pcm_new(void);
void flac_pcm_free(flac_pcm *f);

/* A packet with one frame: decoded and put out. pts90 < 0 = no PTS (the
 * samples follow those before). 0, or -1 for a broken frame (nothing out). */
int flac_pcm_push(flac_pcm *f, const uint8_t *data, size_t len, int64_t pts90, flac_pcm_out out, void *user);

/* What the header of a frame at data says: its sample rate (0: left to
 * STREAMINFO) and channels. 0, or -1 when there is no frame header. */
int flac_pcm_info(const uint8_t *data, size_t len, int *sample_rate, int *channels);

/* The frame at data decoded into pcm (interleaved stereo, room for 2 *
 * 65535 samples): its length in bytes (both checksums right), or -1.
 * *samples per channel, *sample_rate. For flac_pcm_push and for tests. */
int flac_pcm_frame(flac_pcm *f, const uint8_t *data, size_t len, int16_t *pcm, int *samples, int *sample_rate);
