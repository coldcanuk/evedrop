#ifndef AUDIO_CAPTURE_H
#define AUDIO_CAPTURE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "wav.h"

enum {
    AUDIO_NAME_MAX      = 256,
    AUDIO_DESC_MAX      = 256,
    AUDIO_MAX_DEVICES   = 64,
    AUDIO_RATE_HZ       = WAV_RATE_HZ,
    AUDIO_CHANNELS      = WAV_CHANNELS,
    AUDIO_FRAME_MS      = 20,
    AUDIO_FRAME_SAMPLES = AUDIO_RATE_HZ * AUDIO_FRAME_MS / 1000,
    AUDIO_RING_SECONDS  = 12,
    AUDIO_READY_CAP     = 8,
    AUDIO_VAD_HANG_FRAMES = 15
};

typedef enum {
    AUDIO_OK          = 0,
    AUDIO_ERR_ARG     = -1,
    AUDIO_ERR_BACKEND = -2,
    AUDIO_ERR_ALLOC   = -3,
    AUDIO_ERR_BUSY    = -4,
    AUDIO_ERR_IO      = -5,
    AUDIO_ERR_EMPTY   = -6
} audio_status_t;

typedef enum {
    AUDIO_BACKEND_NONE     = 0,
    AUDIO_BACKEND_PIPEWIRE = 1,
    AUDIO_BACKEND_PULSE    = 2,
    AUDIO_BACKEND_WASAPI   = 3
} audio_backend_id_t;

typedef struct {
    char name[AUDIO_NAME_MAX];
    char description[AUDIO_DESC_MAX];
    bool is_monitor;
} audio_device_t;

typedef struct {
    audio_device_t *out;
    size_t          cap;
    size_t         *out_count;
} audio_list_t;

typedef struct {
    const char *device;
    uint32_t    chunk_ms;
    uint32_t    vad_rms;
} audio_start_t;

typedef struct audio audio_t;
typedef struct audio_backend audio_backend_t;

/* Optional PCM tap. Called on the capture thread for every 20 ms frame. */
typedef void (*audio_pcm_fn)(void *user, const int16_t *frame, size_t samples);

/* Allocates a capture context. out takes ownership. */
audio_status_t audio_create(audio_t **out);

/* Stops capture if running and frees the context. */
void audio_destroy(audio_t *ctx);

/* Lists record sources, monitors first. Writes at most spec->cap entries. */
audio_status_t audio_list_devices(audio_t *ctx, const audio_list_t *spec);

/* Starts the capture thread on spec->device (NULL = default monitor). */
audio_status_t audio_start(audio_t *ctx, const audio_start_t *spec);

audio_status_t audio_stop(audio_t *ctx);
audio_status_t audio_set_paused(audio_t *ctx, bool paused);

/* Pops one ready WAV chunk. Caller owns out and must wav_blob_deinit. */
audio_status_t audio_take_chunk(audio_t *ctx, wav_blob_t *out);

bool audio_is_running(const audio_t *ctx);
bool audio_is_paused(const audio_t *ctx);

/* Install or clear (fn == NULL) a PCM tap. Safe while running. */
audio_status_t audio_set_tap(audio_t *ctx, audio_pcm_fn fn, void *user);

/* First compiled-in driver: WASAPI on Windows, PipeWire then Pulse on Linux. */
audio_backend_id_t audio_preferred_backend(void);

/* Driver currently opened on ctx, or AUDIO_BACKEND_NONE. */
audio_backend_id_t audio_active_backend(const audio_t *ctx);

const char *audio_backend_label(audio_backend_id_t id);

#endif /* AUDIO_CAPTURE_H */
