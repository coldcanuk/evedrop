/* audio_convert.c: owns PCM downmix and resample to 16 kHz mono S16. */

#include <assert.h>
#include <string.h>

#include "audio_convert.h"

enum {
    AUDIO_CVT_S16_PEAK = 32767
};

#define AUDIO_CVT_F32_SCALE 32767.0f

/* Rejects a NULL state or destination. */
static int audio_convert_ok(const audio_convert_t *st,
                            const int16_t *dst,
                            const audio_convert_src_t *src);

/* Mixes one interleaved frame to a single S16 sample. */
static int16_t audio_convert_mix(const audio_convert_src_t *src, size_t frame);

/* Reads one S16 or F32 channel at byte offset. */
static int16_t audio_convert_load(const audio_convert_src_t *src, size_t index);

/* Clamps a float in [-1, 1] to S16. */
static int16_t audio_convert_from_f32(float sample);

/* Bytes in one interleaved frame of src. */
static size_t audio_convert_frame_bytes(const audio_pcm_fmt_t *fmt);

/* Decimates mono S16 at fmt->rate_hz into 16 kHz using st->acc. */
static size_t audio_convert_decimate(audio_convert_t *st,
                                     int16_t *dst,
                                     size_t cap,
                                     const int16_t *mono,
                                     size_t count,
                                     uint32_t in_rate);

void audio_convert_reset(audio_convert_t *st)
{
    if (st == NULL)
        return;
    memset(st, 0, sizeof(*st));
}

size_t audio_convert_samples(audio_convert_t *st,
                             int16_t *dst,
                             size_t dst_cap,
                             const audio_convert_src_t *src)
{
    if (!audio_convert_ok(st, dst, src) || dst_cap == 0)
        return 0;

    size_t fb = audio_convert_frame_bytes(&src->fmt);
    if (fb == 0 || src->nbytes < fb)
        return 0;

    size_t frames = src->nbytes / fb;
    size_t written = 0;
    size_t i;
    for (i = 0; i < frames && written < dst_cap; i++) {
        int16_t mono = audio_convert_mix(src, i);
        size_t n = audio_convert_decimate(st,
                                          dst + written,
                                          dst_cap - written,
                                          &mono,
                                          1,
                                          src->fmt.rate_hz);
        written += n;
    }
    return written;
}

static int audio_convert_ok(const audio_convert_t *st,
                            const int16_t *dst,
                            const audio_convert_src_t *src)
{
    if (st == NULL || dst == NULL || src == NULL)
        return 0;
    if (src->bytes == NULL || src->fmt.channels == 0)
        return 0;
    if (src->fmt.rate_hz == 0)
        return 0;
    return 1;
}

static int16_t audio_convert_mix(const audio_convert_src_t *src, size_t frame)
{
    assert(src != NULL);
    uint16_t ch = src->fmt.channels;
    int32_t acc = 0;
    uint16_t c;
    for (c = 0; c < ch; c++) {
        size_t index = frame * (size_t)ch + (size_t)c;
        acc += (int32_t)audio_convert_load(src, index);
    }
    return (int16_t)(acc / (int32_t)ch);
}

static int16_t audio_convert_load(const audio_convert_src_t *src, size_t index)
{
    assert(src != NULL);
    if (src->fmt.sample_fmt == (uint16_t)AUDIO_CVT_F32) {
        const float *f = src->bytes;
        return audio_convert_from_f32(f[index]);
    }
    const int16_t *s = src->bytes;
    return s[index];
}

static int16_t audio_convert_from_f32(float sample)
{
    if (sample > 1.0f)
        sample = 1.0f;
    if (sample < -1.0f)
        sample = -1.0f;
    return (int16_t)(sample * AUDIO_CVT_F32_SCALE);
}

static size_t audio_convert_frame_bytes(const audio_pcm_fmt_t *fmt)
{
    assert(fmt != NULL);
    size_t width = (fmt->sample_fmt == (uint16_t)AUDIO_CVT_F32)
        ? sizeof(float)
        : sizeof(int16_t);
    return width * (size_t)fmt->channels;
}

static size_t audio_convert_decimate(audio_convert_t *st,
                                     int16_t *dst,
                                     size_t cap,
                                     const int16_t *mono,
                                     size_t count,
                                     uint32_t in_rate)
{
    assert(st != NULL);
    assert(dst != NULL);
    assert(mono != NULL);
    if (in_rate == 0 || cap == 0)
        return 0;

    size_t written = 0;
    size_t i;
    for (i = 0; i < count && written < cap; i++) {
        st->acc += (uint32_t)AUDIO_CVT_RATE_HZ;
        if (st->acc < in_rate)
            continue;
        st->acc -= in_rate;
        dst[written] = mono[i];
        written++;
    }
    return written;
}
