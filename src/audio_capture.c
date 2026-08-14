#if !defined(_WIN32)
#define _POSIX_C_SOURCE 200809L
#define _DEFAULT_SOURCE
#endif

/* audio_capture.c: owns loopback capture, VAD chunking, and device listing. */

#ifdef HAVE_CONFIG_H
#include "evedrop-autoconf.h"
#endif

#include <assert.h>
#include <errno.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#if defined(_WIN32)
#include <windows.h>
#endif

#include "audio_backend.h"
#include "audio_capture.h"
#include "ringbuf.h"

enum {
    AUDIO_RMS_SHIFT = 15,
    AUDIO_SLEEP_NS  = 20000000,
    AUDIO_RING_MIN  = AUDIO_RATE_HZ * AUDIO_RING_SECONDS,
    AUDIO_SLEEP_MS  = 20
};

#define AUDIO_TRY(expr)                         \
    do {                                        \
        audio_status_t audio_try_s_ = (expr);   \
        if (audio_try_s_ != AUDIO_OK)           \
            return audio_try_s_;                \
    } while (0)

struct audio {
    pthread_mutex_t   lock;
    pthread_t         thread;
    bool              thread_live;
    bool              running;
    bool              paused;
    bool              stop_req;
    uint32_t          chunk_ms;
    uint32_t          vad_rms;
    uint32_t          speech_frames;
    uint32_t          silence_frames;
    rb_t              ring;
    wav_blob_t        ready[AUDIO_READY_CAP];
    size_t            ready_r;
    size_t            ready_n;
    char              device[AUDIO_NAME_MAX];
    audio_backend_t  *be;
    audio_pcm_fn      tap;
    void             *tap_user;
};

static const char *const AUDIO_BACKEND_NAMES[] = {
    [AUDIO_BACKEND_NONE]     = "none",
    [AUDIO_BACKEND_PIPEWIRE] = "pipewire",
    [AUDIO_BACKEND_PULSE]    = "pulse",
    [AUDIO_BACKEND_WASAPI]   = "wasapi"
};

static audio_status_t audio_validate_ctx(const audio_t *ctx);
static audio_status_t audio_validate_start(const audio_start_t *spec);
static void audio_ready_clear(audio_t *ctx);
static void audio_ready_push(audio_t *ctx, wav_blob_t *blob);
static void *audio_thread_main(void *arg);
static audio_status_t audio_step(audio_t *ctx);
static uint32_t audio_frame_rms(const int16_t *frame, size_t count);
static bool audio_should_flush(const audio_t *ctx);
static audio_status_t audio_flush_chunk(audio_t *ctx);
static audio_status_t audio_backend_open(audio_t *ctx, const char *device);
static audio_status_t audio_backend_open_linux(audio_t *ctx, const char *device);
static void audio_backend_close(audio_t *ctx);
static audio_status_t audio_backend_read(audio_t *ctx, int16_t *frame);
static audio_status_t audio_backend_list(const audio_list_t *spec);
static void audio_sleep_idle(void);

audio_status_t audio_create(audio_t **out)
{
    if (out == NULL)
        return AUDIO_ERR_ARG;

    audio_t *ctx = calloc(1, sizeof(*ctx));
    if (ctx == NULL)
        return AUDIO_ERR_ALLOC;
    if (pthread_mutex_init(&ctx->lock, NULL) != 0) {
        free(ctx);
        return AUDIO_ERR_ALLOC;
    }
    if (rb_init(&ctx->ring, AUDIO_RING_MIN) != RB_OK) {
        pthread_mutex_destroy(&ctx->lock);
        free(ctx);
        return AUDIO_ERR_ALLOC;
    }
    *out = ctx;
    return AUDIO_OK;
}

void audio_destroy(audio_t *ctx)
{
    if (ctx == NULL)
        return;
    (void)audio_stop(ctx);
    rb_deinit(&ctx->ring);
    pthread_mutex_destroy(&ctx->lock);
    free(ctx);
}

audio_status_t audio_list_devices(audio_t *ctx, const audio_list_t *spec)
{
    AUDIO_TRY(audio_validate_ctx(ctx));
    if (spec == NULL || spec->out == NULL || spec->out_count == NULL)
        return AUDIO_ERR_ARG;
    if (spec->cap == 0)
        return AUDIO_ERR_ARG;
    return audio_backend_list(spec);
}

audio_status_t audio_start(audio_t *ctx, const audio_start_t *spec)
{
    AUDIO_TRY(audio_validate_ctx(ctx));
    AUDIO_TRY(audio_validate_start(spec));

    pthread_mutex_lock(&ctx->lock);
    bool busy = ctx->running;
    pthread_mutex_unlock(&ctx->lock);
    if (busy)
        return AUDIO_ERR_BUSY;

    const char *device = spec->device;
    if (device != NULL)
        strncpy(ctx->device, device, sizeof(ctx->device) - 1);
    ctx->device[sizeof(ctx->device) - 1] = '\0';
    ctx->chunk_ms = spec->chunk_ms;
    ctx->vad_rms = spec->vad_rms;
    ctx->speech_frames = 0;
    ctx->silence_frames = 0;
    ctx->stop_req = false;
    ctx->paused = false;

    audio_status_t st = audio_backend_open(ctx, spec->device);
    if (st != AUDIO_OK)
        return st;

    ctx->running = true;
    if (pthread_create(&ctx->thread, NULL, audio_thread_main, ctx) != 0) {
        audio_backend_close(ctx);
        ctx->running = false;
        return AUDIO_ERR_BACKEND;
    }
    ctx->thread_live = true;
    return AUDIO_OK;
}

audio_status_t audio_stop(audio_t *ctx)
{
    AUDIO_TRY(audio_validate_ctx(ctx));

    pthread_mutex_lock(&ctx->lock);
    ctx->stop_req = true;
    bool live = ctx->thread_live;
    pthread_mutex_unlock(&ctx->lock);

    if (live)
        pthread_join(ctx->thread, NULL);

    audio_backend_close(ctx);
    audio_ready_clear(ctx);
    ctx->thread_live = false;
    ctx->running = false;
    ctx->paused = false;
    return AUDIO_OK;
}

audio_status_t audio_set_paused(audio_t *ctx, bool paused)
{
    AUDIO_TRY(audio_validate_ctx(ctx));
    pthread_mutex_lock(&ctx->lock);
    ctx->paused = paused;
    pthread_mutex_unlock(&ctx->lock);
    return AUDIO_OK;
}

audio_status_t audio_take_chunk(audio_t *ctx, wav_blob_t *out)
{
    AUDIO_TRY(audio_validate_ctx(ctx));
    if (out == NULL)
        return AUDIO_ERR_ARG;

    pthread_mutex_lock(&ctx->lock);
    if (ctx->ready_n == 0) {
        pthread_mutex_unlock(&ctx->lock);
        return AUDIO_ERR_EMPTY;
    }
    *out = ctx->ready[ctx->ready_r];
    ctx->ready[ctx->ready_r].bytes = NULL;
    ctx->ready[ctx->ready_r].len = 0;
    ctx->ready_r = (ctx->ready_r + 1) % (size_t)AUDIO_READY_CAP;
    ctx->ready_n--;
    pthread_mutex_unlock(&ctx->lock);
    return AUDIO_OK;
}

bool audio_is_running(const audio_t *ctx)
{
    if (ctx == NULL)
        return false;
    return ctx->running;
}

bool audio_is_paused(const audio_t *ctx)
{
    if (ctx == NULL)
        return false;
    return ctx->paused;
}

audio_status_t audio_set_tap(audio_t *ctx, audio_pcm_fn fn, void *user)
{
    AUDIO_TRY(audio_validate_ctx(ctx));
    pthread_mutex_lock(&ctx->lock);
    ctx->tap = fn;
    ctx->tap_user = user;
    pthread_mutex_unlock(&ctx->lock);
    return AUDIO_OK;
}

audio_backend_id_t audio_preferred_backend(void)
{
#if defined(_WIN32) || defined(__MINGW32__)
    return AUDIO_BACKEND_WASAPI;
#elif defined(HAVE_PIPEWIRE)
    return AUDIO_BACKEND_PIPEWIRE;
#elif defined(HAVE_PULSE)
    return AUDIO_BACKEND_PULSE;
#else
    return AUDIO_BACKEND_NONE;
#endif
}

audio_backend_id_t audio_active_backend(const audio_t *ctx)
{
    if (ctx == NULL || ctx->be == NULL)
        return AUDIO_BACKEND_NONE;
    return ctx->be->id;
}

const char *audio_backend_label(audio_backend_id_t id)
{
    if ((unsigned)id > (unsigned)AUDIO_BACKEND_WASAPI)
        return AUDIO_BACKEND_NAMES[AUDIO_BACKEND_NONE];
    return AUDIO_BACKEND_NAMES[id];
}

static audio_status_t audio_validate_ctx(const audio_t *ctx)
{
    if (ctx == NULL)
        return AUDIO_ERR_ARG;
    return AUDIO_OK;
}

static audio_status_t audio_validate_start(const audio_start_t *spec)
{
    if (spec == NULL)
        return AUDIO_ERR_ARG;
    if (spec->chunk_ms == 0)
        return AUDIO_ERR_ARG;
    return AUDIO_OK;
}

static void audio_ready_clear(audio_t *ctx)
{
    assert(ctx != NULL);
    size_t i;
    for (i = 0; i < (size_t)AUDIO_READY_CAP; i++)
        wav_blob_deinit(&ctx->ready[i]);
    ctx->ready_r = 0;
    ctx->ready_n = 0;
}

static void audio_ready_push(audio_t *ctx, wav_blob_t *blob)
{
    assert(ctx != NULL);
    assert(blob != NULL);

    pthread_mutex_lock(&ctx->lock);
    if (ctx->ready_n == (size_t)AUDIO_READY_CAP) {
        wav_blob_deinit(&ctx->ready[ctx->ready_r]);
        ctx->ready_r = (ctx->ready_r + 1) % (size_t)AUDIO_READY_CAP;
        ctx->ready_n--;
    }
    size_t w = (ctx->ready_r + ctx->ready_n) % (size_t)AUDIO_READY_CAP;
    ctx->ready[w] = *blob;
    blob->bytes = NULL;
    blob->len = 0;
    ctx->ready_n++;
    pthread_mutex_unlock(&ctx->lock);
}

static void *audio_thread_main(void *arg)
{
    audio_t *ctx = arg;

    for (;;) {
        pthread_mutex_lock(&ctx->lock);
        bool stop = ctx->stop_req;
        bool paused = ctx->paused;
        pthread_mutex_unlock(&ctx->lock);
        if (stop)
            break;
        if (paused) {
            audio_sleep_idle();
            continue;
        }
        if (audio_step(ctx) != AUDIO_OK)
            break;
    }
    return NULL;
}

static audio_status_t audio_step(audio_t *ctx)
{
    int16_t frame[AUDIO_FRAME_SAMPLES];
    AUDIO_TRY(audio_backend_read(ctx, frame));

    pthread_mutex_lock(&ctx->lock);
    audio_pcm_fn tap = ctx->tap;
    void *user = ctx->tap_user;
    pthread_mutex_unlock(&ctx->lock);
    if (tap != NULL)
        tap(user, frame, (size_t)AUDIO_FRAME_SAMPLES);

    uint32_t rms = audio_frame_rms(frame, AUDIO_FRAME_SAMPLES);
    if (rms >= ctx->vad_rms) {
        ctx->speech_frames++;
        ctx->silence_frames = 0;
    } else if (ctx->speech_frames > 0) {
        ctx->silence_frames++;
    }

    if (rb_push(&ctx->ring, frame, AUDIO_FRAME_SAMPLES) != RB_OK)
        (void)audio_flush_chunk(ctx);

    if (audio_should_flush(ctx))
        return audio_flush_chunk(ctx);
    return AUDIO_OK;
}

static uint32_t audio_frame_rms(const int16_t *frame, size_t count)
{
    assert(frame != NULL);
    uint64_t acc = 0;
    size_t i;
    for (i = 0; i < count; i++) {
        int32_t s = frame[i];
        acc += (uint64_t)(s * s);
    }
    if (count == 0)
        return 0;
    uint64_t mean = acc / count;
    uint64_t est = mean >> AUDIO_RMS_SHIFT;
    return (uint32_t)est;
}

static bool audio_should_flush(const audio_t *ctx)
{
    assert(ctx != NULL);
    if (ctx->speech_frames == 0)
        return false;

    uint32_t frames = ctx->speech_frames + ctx->silence_frames;
    uint32_t elapsed_ms = frames * (uint32_t)AUDIO_FRAME_MS;
    if (elapsed_ms >= ctx->chunk_ms)
        return true;
    if (ctx->silence_frames >= (uint32_t)AUDIO_VAD_HANG_FRAMES)
        return true;
    return false;
}

static audio_status_t audio_flush_chunk(audio_t *ctx)
{
    assert(ctx != NULL);

    size_t live = rb_count(&ctx->ring);
    if (live == 0) {
        ctx->speech_frames = 0;
        ctx->silence_frames = 0;
        return AUDIO_OK;
    }

    int16_t *pcm = malloc(live * sizeof(int16_t));
    if (pcm == NULL)
        return AUDIO_ERR_ALLOC;

    rb_copy_t spec = {.dst = pcm, .max = live, .out_count = &live};
    if (rb_pop(&ctx->ring, &spec) != RB_OK) {
        free(pcm);
        return AUDIO_ERR_IO;
    }

    wav_blob_t blob = {0};
    wav_status_t wst = wav_from_pcm16(&blob, pcm, live, AUDIO_RATE_HZ);
    free(pcm);
    if (wst != WAV_OK)
        return AUDIO_ERR_ALLOC;

    audio_ready_push(ctx, &blob);
    ctx->speech_frames = 0;
    ctx->silence_frames = 0;
    return AUDIO_OK;
}

static audio_status_t audio_backend_open(audio_t *ctx, const char *device)
{
#if defined(_WIN32) || defined(__MINGW32__)
    return audio_wasapi_open(&ctx->be, device);
#else
    return audio_backend_open_linux(ctx, device);
#endif
}

static audio_status_t audio_backend_open_linux(audio_t *ctx, const char *device)
{
#ifdef HAVE_PIPEWIRE
    if (audio_pw_open(&ctx->be, device) == AUDIO_OK)
        return AUDIO_OK;
#endif
#ifdef HAVE_PULSE
    return audio_pa_open(&ctx->be, device);
#else
    (void)ctx;
    (void)device;
    return AUDIO_ERR_BACKEND;
#endif
}

static void audio_backend_close(audio_t *ctx)
{
    if (ctx->be == NULL)
        return;
    if (ctx->be->close_fn != NULL)
        ctx->be->close_fn(ctx->be);
    ctx->be = NULL;
}

static audio_status_t audio_backend_read(audio_t *ctx, int16_t *frame)
{
    if (ctx->be == NULL || ctx->be->read_fn == NULL)
        return AUDIO_ERR_BACKEND;
    return ctx->be->read_fn(ctx->be, frame);
}

static audio_status_t audio_backend_list(const audio_list_t *spec)
{
#if defined(_WIN32) || defined(__MINGW32__)
    return audio_wasapi_list(spec);
#else
#ifdef HAVE_PIPEWIRE
    audio_status_t st = audio_pw_list(spec);
    if (st == AUDIO_OK && spec->out_count != NULL && *spec->out_count > 0)
        return st;
#endif
#ifdef HAVE_PULSE
    return audio_pa_list(spec);
#else
    *spec->out_count = 0;
    return AUDIO_OK;
#endif
#endif
}

static void audio_sleep_idle(void)
{
#if defined(_WIN32)
    Sleep((DWORD)AUDIO_SLEEP_MS);
#else
    struct timespec ts = {.tv_sec = 0, .tv_nsec = AUDIO_SLEEP_NS};
    nanosleep(&ts, NULL);
#endif
}
