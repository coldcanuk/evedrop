#define _POSIX_C_SOURCE 200809L
#define _DEFAULT_SOURCE

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "evedrop_ffmpeg.h"

static int fail(const char *msg)
{
    fprintf(stderr, "FAIL: %s\n", msg);
    return 1;
}

int main(void)
{
    if (!ff_available()) {
        puts("ok ffmpeg (skipped, no binary)");
        return 0;
    }

    char tmpl[] = "/tmp/evedrop-ff-XXXXXX";
    char *dir = mkdtemp(tmpl);
    if (dir == NULL)
        return fail("mkdtemp");

    char mp3[512];
    snprintf(mp3, sizeof(mp3), "%s/tone.mp3", dir);

    ff_enc_t *enc = NULL;
    if (ff_enc_open(&enc, mp3) != FF_OK)
        return fail("enc open");

    int16_t frame[1600];
    memset(frame, 0, sizeof(frame));
    size_t i;
    for (i = 0; i < 20; i++) {
        if (ff_enc_write(enc, frame, 1600) != FF_OK) {
            (void)ff_enc_close(enc);
            return fail("enc write");
        }
    }
    if (ff_enc_close(enc) != FF_OK)
        return fail("enc close");

    wav_blob_t wav = {0};
    ff_slice_t spec = {.path = mp3, .start_s = 0, .dur_s = 2};
    if (ff_decode_slice(&wav, &spec) != FF_OK)
        return fail("decode");
    if (wav.len < 100) {
        wav_blob_deinit(&wav);
        return fail("decode size");
    }
    wav_blob_deinit(&wav);
    unlink(mp3);
    puts("ok ffmpeg");
    return 0;
}
