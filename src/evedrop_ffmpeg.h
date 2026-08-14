#ifndef EVEDROP_FFMPEG_H
#define EVEDROP_FFMPEG_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "wav.h"

typedef enum {
    FF_OK       = 0,
    FF_ERR_ARG  = -1,
    FF_ERR_EXEC = -2,
    FF_ERR_IO   = -3,
    FF_ERR_ALLOC = -4,
    FF_ERR_MISS = -5
} ff_status_t;

typedef struct ff_enc ff_enc_t;

/* True when an ffmpeg binary is on PATH. */
bool ff_available(void);

/* Copies the resolved binary path, or FF_ERR_MISS. */
ff_status_t ff_bin_path(char *out, size_t cap);

/* PCM16 LE 16 kHz mono → MP3 file (libmp3lame). */
ff_status_t ff_enc_open(ff_enc_t **out, const char *mp3_path);
ff_status_t ff_enc_write(ff_enc_t *enc, const int16_t *pcm, size_t samples);
ff_status_t ff_enc_close(ff_enc_t *enc);

/*
 * Decodes [start_s, start_s+dur_s) of path into a 16 kHz mono WAV.
 * Empty output (EOF) returns FF_ERR_IO with out->len == 0.
 */
typedef struct {
    const char *path;
    uint32_t    start_s;
    uint32_t    dur_s;
} ff_slice_t;

ff_status_t ff_decode_slice(wav_blob_t *out, const ff_slice_t *spec);

#endif /* EVEDROP_FFMPEG_H */
