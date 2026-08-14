/* test_convert.c: 48 kHz stereo float downmixes to 16 kHz mono S16. */

#include <stdio.h>
#include <string.h>

#include "audio_convert.h"

enum { TEST_IN_RATE = 48000, TEST_FRAMES = 480 };

static int test_fail(const char *msg)
{
    fprintf(stderr, "FAIL: %s\n", msg);
    return 1;
}

int main(void)
{
    float src[TEST_FRAMES * 2];
    size_t i;
    for (i = 0; i < (size_t)TEST_FRAMES; i++) {
        src[i * 2] = 0.5f;
        src[i * 2 + 1] = 0.5f;
    }

    audio_convert_t st;
    audio_convert_reset(&st);
    audio_convert_src_t job = {
        .bytes = src,
        .nbytes = sizeof(src),
        .fmt = {
            .rate_hz = TEST_IN_RATE,
            .channels = 2,
            .sample_fmt = (uint16_t)AUDIO_CVT_F32
        }
    };

    int16_t dst[256];
    size_t n = audio_convert_samples(&st, dst, 256, &job);
    if (n != 160)
        return test_fail("expected 160 samples from 480 @ 48 kHz");
    if (dst[0] < 14000)
        return test_fail("downmix amplitude too low");

    audio_convert_reset(&st);
    int16_t s16[320];
    memset(s16, 0, sizeof(s16));
    for (i = 0; i < 320; i++)
        s16[i] = 1000;
    audio_convert_src_t same = {
        .bytes = s16,
        .nbytes = sizeof(s16),
        .fmt = {
            .rate_hz = AUDIO_CVT_RATE_HZ,
            .channels = 1,
            .sample_fmt = (uint16_t)AUDIO_CVT_S16
        }
    };
    n = audio_convert_samples(&st, dst, 256, &same);
    if (n != 256)
        return test_fail("16 kHz identity should fill dest cap");

    puts("ok convert");
    return 0;
}
