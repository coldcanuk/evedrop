/* test_wav.c: checks RIFF header fields and PCM payload copy. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "wav.h"

enum {
    TEST_SAMPLES = 4,
    TEST_RATE    = 16000,
    TEST_PCM0    = 1000,
    TEST_PCM1    = -1000,
    TEST_PCM2    = 2000,
    TEST_PCM3    = -2000
};

static int test_fail(const char *msg)
{
    fprintf(stderr, "FAIL: %s\n", msg);
    return 1;
}

static uint16_t test_u16le(const uint8_t *p)
{
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static uint32_t test_u32le(const uint8_t *p)
{
    return (uint32_t)p[0]
         | ((uint32_t)p[1] << 8)
         | ((uint32_t)p[2] << 16)
         | ((uint32_t)p[3] << 24);
}

int main(void)
{
    int16_t pcm[TEST_SAMPLES] = {
        TEST_PCM0, TEST_PCM1, TEST_PCM2, TEST_PCM3
    };
    wav_blob_t blob = {0};
    wav_status_t st = wav_from_pcm16(&blob, pcm, TEST_SAMPLES, TEST_RATE);

    if (st != WAV_OK)
        return test_fail("wav_from_pcm16");
    if (blob.len != (size_t)WAV_HEADER_BYTES + sizeof(pcm))
        return test_fail("blob length");
    if (memcmp(blob.bytes, "RIFF", 4) != 0)
        return test_fail("RIFF id");
    if (memcmp(blob.bytes + 8, "WAVE", 4) != 0)
        return test_fail("WAVE id");
    if (test_u16le(blob.bytes + 22) != (uint16_t)WAV_CHANNELS)
        return test_fail("channels");
    if (test_u32le(blob.bytes + 24) != (uint32_t)TEST_RATE)
        return test_fail("sample rate");
    if (memcmp(blob.bytes + WAV_HEADER_BYTES, pcm, sizeof(pcm)) != 0)
        return test_fail("pcm payload");
    if (wav_from_pcm16(&blob, pcm, 0, TEST_RATE) != WAV_ERR_RANGE)
        return test_fail("empty range");

    wav_blob_deinit(&blob);
    puts("ok wav");
    return 0;
}
