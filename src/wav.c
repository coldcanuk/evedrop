/* wav.c: owns in-memory PCM16 LE RIFF/WAVE encoding. */

#include <assert.h>
#include <stdlib.h>
#include <string.h>

#include "wav.h"

enum {
    WAV_CHUNK_ID_SIZE   = 4,
    WAV_FMT_CHUNK_BYTES = 16,
    WAV_BYTE_MASK       = 255,
    WAV_SHIFT_8         = 8,
    WAV_SHIFT_16        = 16,
    WAV_SHIFT_24        = 24,
    WAV_RIFF_OVERHEAD   = 8,
    WAV_BITS_PER_BYTE   = 8,
    WAV_OFF_RIFF_ID     = 0,
    WAV_OFF_RIFF_SIZE   = 4,
    WAV_OFF_WAVE_ID     = 8,
    WAV_OFF_FMT_ID      = 12,
    WAV_OFF_FMT_SIZE    = 16,
    WAV_OFF_AUDIO_FMT   = 20,
    WAV_OFF_CHANNELS    = 22,
    WAV_OFF_RATE        = 24,
    WAV_OFF_BYTE_RATE   = 28,
    WAV_OFF_ALIGN       = 32,
    WAV_OFF_BITS        = 34,
    WAV_OFF_DATA_ID     = 36,
    WAV_OFF_DATA_SIZE   = 40
};

#define WAV_TRY(expr)                       \
    do {                                    \
        wav_status_t wav_try_s_ = (expr);   \
        if (wav_try_s_ != WAV_OK)           \
            return wav_try_s_;              \
    } while (0)

#define WAV_ID_RIFF "RIFF"
#define WAV_ID_WAVE "WAVE"
#define WAV_ID_FMT  "fmt "
#define WAV_ID_DATA "data"

typedef struct {
    size_t   pcm_bytes;
    size_t   total_bytes;
    uint32_t byte_rate;
    uint16_t block_align;
} wav_sizes_t;

/* Rejects NULL out or pcm. Fails with WAV_ERR_ARG. */
static wav_status_t wav_validate_args(const wav_blob_t *out, const int16_t *pcm);

/* Rejects empty or oversized sample counts. Fails with WAV_ERR_RANGE. */
static wav_status_t wav_validate_count(size_t sample_count);

/* Rejects a zero sample rate. Fails with WAV_ERR_ARG. */
static wav_status_t wav_validate_rate(uint32_t rate_hz);

/* Fills size fields for a mono PCM16 stream. */
static void wav_fill_sizes(wav_sizes_t *out, size_t sample_count, uint32_t rate_hz);

/* Writes one little-endian 16-bit field. */
static void wav_put_u16le(uint8_t *p, uint16_t value);

/* Writes one little-endian 32-bit field. */
static void wav_put_u32le(uint8_t *p, uint32_t value);

/* Writes the 44-byte RIFF header. */
static void wav_write_header(uint8_t *dst, const wav_sizes_t *sizes, uint32_t rate_hz);

wav_status_t wav_from_pcm16(wav_blob_t *out,
                            const int16_t *pcm,
                            size_t sample_count,
                            uint32_t rate_hz)
{
    WAV_TRY(wav_validate_args(out, pcm));
    WAV_TRY(wav_validate_count(sample_count));
    WAV_TRY(wav_validate_rate(rate_hz));

    wav_sizes_t sizes = {0};
    wav_fill_sizes(&sizes, sample_count, rate_hz);

    uint8_t *buf = malloc(sizes.total_bytes);
    if (buf == NULL)
        return WAV_ERR_ALLOC;

    wav_write_header(buf, &sizes, rate_hz);
    memcpy(buf + WAV_HEADER_BYTES, pcm, sizes.pcm_bytes);

    out->bytes = buf;
    out->len = sizes.total_bytes;
    out->cap = sizes.total_bytes;
    return WAV_OK;
}

void wav_blob_deinit(wav_blob_t *blob)
{
    if (blob == NULL)
        return;
    free(blob->bytes);
    blob->bytes = NULL;
    blob->len = 0;
    blob->cap = 0;
}

static wav_status_t wav_validate_args(const wav_blob_t *out, const int16_t *pcm)
{
    if (out == NULL)
        return WAV_ERR_ARG;
    if (pcm == NULL)
        return WAV_ERR_ARG;
    return WAV_OK;
}

static wav_status_t wav_validate_count(size_t sample_count)
{
    if (sample_count == 0)
        return WAV_ERR_RANGE;
    if (sample_count > (size_t)WAV_MAX_SAMPLES)
        return WAV_ERR_RANGE;
    return WAV_OK;
}

static wav_status_t wav_validate_rate(uint32_t rate_hz)
{
    if (rate_hz == 0)
        return WAV_ERR_ARG;
    return WAV_OK;
}

static void wav_fill_sizes(wav_sizes_t *out, size_t sample_count, uint32_t rate_hz)
{
    assert(out != NULL);
    out->pcm_bytes = sample_count * sizeof(int16_t);
    out->total_bytes = (size_t)WAV_HEADER_BYTES + out->pcm_bytes;
    out->block_align = (uint16_t)(WAV_CHANNELS * (WAV_BITS / WAV_BITS_PER_BYTE));
    out->byte_rate = rate_hz * out->block_align;
}

static void wav_put_u16le(uint8_t *p, uint16_t value)
{
    assert(p != NULL);
    p[0] = (uint8_t)(value & (uint16_t)WAV_BYTE_MASK);
    p[1] = (uint8_t)((value >> WAV_SHIFT_8) & (uint16_t)WAV_BYTE_MASK);
}

static void wav_put_u32le(uint8_t *p, uint32_t value)
{
    assert(p != NULL);
    p[0] = (uint8_t)(value & (uint32_t)WAV_BYTE_MASK);
    p[1] = (uint8_t)((value >> WAV_SHIFT_8) & (uint32_t)WAV_BYTE_MASK);
    p[2] = (uint8_t)((value >> WAV_SHIFT_16) & (uint32_t)WAV_BYTE_MASK);
    p[3] = (uint8_t)((value >> WAV_SHIFT_24) & (uint32_t)WAV_BYTE_MASK);
}

static void wav_write_header(uint8_t *dst, const wav_sizes_t *sizes, uint32_t rate_hz)
{
    assert(dst != NULL);
    assert(sizes != NULL);

    memcpy(dst + WAV_OFF_RIFF_ID, WAV_ID_RIFF, WAV_CHUNK_ID_SIZE);
    wav_put_u32le(dst + WAV_OFF_RIFF_SIZE,
                  (uint32_t)(sizes->total_bytes - WAV_RIFF_OVERHEAD));
    memcpy(dst + WAV_OFF_WAVE_ID, WAV_ID_WAVE, WAV_CHUNK_ID_SIZE);
    memcpy(dst + WAV_OFF_FMT_ID, WAV_ID_FMT, WAV_CHUNK_ID_SIZE);
    wav_put_u32le(dst + WAV_OFF_FMT_SIZE, WAV_FMT_CHUNK_BYTES);
    wav_put_u16le(dst + WAV_OFF_AUDIO_FMT, WAV_PCM_FORMAT);
    wav_put_u16le(dst + WAV_OFF_CHANNELS, WAV_CHANNELS);
    wav_put_u32le(dst + WAV_OFF_RATE, rate_hz);
    wav_put_u32le(dst + WAV_OFF_BYTE_RATE, sizes->byte_rate);
    wav_put_u16le(dst + WAV_OFF_ALIGN, sizes->block_align);
    wav_put_u16le(dst + WAV_OFF_BITS, WAV_BITS);
    memcpy(dst + WAV_OFF_DATA_ID, WAV_ID_DATA, WAV_CHUNK_ID_SIZE);
    wav_put_u32le(dst + WAV_OFF_DATA_SIZE, (uint32_t)sizes->pcm_bytes);
}
