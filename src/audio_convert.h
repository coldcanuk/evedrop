#ifndef AUDIO_CONVERT_H
#define AUDIO_CONVERT_H

#include <stddef.h>
#include <stdint.h>

enum {
    AUDIO_CVT_S16     = 0,
    AUDIO_CVT_F32     = 1,
    AUDIO_CVT_RATE_HZ = 16000,
    AUDIO_CVT_HOLD    = 320
};

typedef struct {
    uint32_t rate_hz;
    uint16_t channels;
    uint16_t sample_fmt;
} audio_pcm_fmt_t;

typedef struct {
    const void    *bytes;
    size_t         nbytes;
    audio_pcm_fmt_t fmt;
} audio_convert_src_t;

typedef struct {
    uint32_t acc;
    int16_t  hold[AUDIO_CVT_HOLD];
    size_t   hold_n;
} audio_convert_t;

/* Writes 16 kHz mono S16 samples into dst. Partial input stays in st. */
size_t audio_convert_samples(audio_convert_t *st,
                             int16_t *dst,
                             size_t dst_cap,
                             const audio_convert_src_t *src);

void audio_convert_reset(audio_convert_t *st);

#endif /* AUDIO_CONVERT_H */
