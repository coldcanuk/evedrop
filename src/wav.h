#ifndef WAV_H
#define WAV_H

#include <stddef.h>
#include <stdint.h>

enum {
    WAV_RATE_HZ       = 16000,
    WAV_CHANNELS      = 1,
    WAV_BITS          = 16,
    WAV_HEADER_BYTES  = 44,
    WAV_PCM_FORMAT    = 1,
    WAV_MAX_SAMPLES   = 16000 * 30
};

typedef enum {
    WAV_OK        = 0,
    WAV_ERR_ARG   = -1,
    WAV_ERR_ALLOC = -2,
    WAV_ERR_RANGE = -3
} wav_status_t;

/*
 * Owned PCM16 LE RIFF blob. bytes is NULL when len is 0.
 * Destroy with wav_blob_deinit.
 */
typedef struct {
    uint8_t *bytes;
    size_t   len;
    size_t   cap;
} wav_blob_t;

/* Builds a mono or stereo PCM16 LE WAVE in heap memory. out takes
 * ownership of the buffer. pcm is borrowed. Fails with WAV_ERR_ARG
 * on NULL, WAV_ERR_RANGE on an empty or oversized sample count,
 * WAV_ERR_ALLOC on malloc failure. */
wav_status_t wav_from_pcm16(wav_blob_t *out,
                            const int16_t *pcm,
                            size_t sample_count,
                            uint32_t rate_hz);

/* Releases any heap buffer. Safe on a zeroed blob. */
void wav_blob_deinit(wav_blob_t *blob);

#endif /* WAV_H */
