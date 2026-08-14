#define _POSIX_C_SOURCE 200809L
#define _DEFAULT_SOURCE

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

#ifdef HAVE_PULSE
#include <pulse/error.h>
#include <pulse/pulseaudio.h>
#include <pulse/simple.h>
#endif

#include "audio_capture.h"
#include "ringbuf.h"

enum {
    AUDIO_RMS_SHIFT     = 15,
    AUDIO_SLEEP_NS      = 20000000,
    AUDIO_RING_MIN      = AUDIO_RATE_HZ * AUDIO_RING_SECONDS,
    AUDIO_PA_UNLIMITED  = 0xFFFFFFFFu
};

#define AUDIO_APP_NAME "evedrop"
#define AUDIO_STREAM_NAME "loopback"

#define AUDIO_TRY(expr)                         \
    do {                                        \
        audio_status_t audio_try_s_ = (expr);   \
        if (audio_try_s_ != AUDIO_OK)           \
            return audio_try_s_;                \
    } while (0)

struct audio {
    pthread_mutex_t lock;
    pthread_t       thread;
    bool            thread_live;
    bool            running;
    bool            paused;
    bool            stop_req;
    uint32_t        chunk_ms;
    uint32_t        vad_rms;
    uint32_t        speech_frames;
    uint32_t        silence_frames;
    rb_t            ring;
    wav_blob_t      ready[AUDIO_READY_CAP];
    size_t          ready_r;
    size_t          ready_n;
    char            device[AUDIO_NAME_MAX];
#ifdef HAVE_PULSE
    pa_simple      *pulse;
#endif
};

#ifdef HAVE_PULSE
typedef struct {
    audio_device_t *out;
    size_t          cap;
    size_t          count;
} audio_pulse_accum_t;
#endif

/* Rejects a NULL context pointer. */
static audio_status_t audio_validate_ctx(const audio_t *ctx);

/* Rejects a NULL start spec. */
static audio_status_t audio_validate_start(const audio_start_t *spec);

/* Zeroes the ready queue under no lock. Caller holds no live blobs. */
static void audio_ready_clear(audio_t *ctx);

/* Pushes a finished WAV, dropping the oldest if the queue is full. */
static void audio_ready_push(audio_t *ctx, wav_blob_t *blob);

/* Capture thread body. Intentionally loops until stop_req. */
static void *audio_thread_main(void *arg);

/* Reads one frame and runs VAD. */
static audio_status_t audio_step(audio_t *ctx);

/* Integer RMS of a frame. */
static uint32_t audio_frame_rms(const int16_t *frame, size_t count);

/* True when hangover silence or the chunk timer fires on speech. */
static bool audio_should_flush(const audio_t *ctx);

/* Encodes the ring contents and queues a WAV. */
static audio_status_t audio_flush_chunk(audio_t *ctx);

/* Opens the compiled-in backend. */
static audio_status_t audio_backend_open(audio_t *ctx, const char *device);

/* Closes the compiled-in backend. */
static void audio_backend_close(audio_t *ctx);

/* Reads exactly one frame from the backend. */
static audio_status_t audio_backend_read(audio_t *ctx, int16_t *frame);

#ifdef HAVE_PULSE
/* Pulse adapter: open a record stream on device or the default source. */
static audio_status_t audio_pulse_open(audio_t *ctx, const char *device);

/* Pulse adapter: close the simple stream. */
static void audio_pulse_close(audio_t *ctx);

/* Pulse adapter: blocking read of one frame. */
static audio_status_t audio_pulse_read(audio_t *ctx, int16_t *frame);

/* Pulse adapter: enumerate sources into spec. */
static audio_status_t audio_pulse_list(const audio_list_t *spec);

/* Connects a temporary Pulse context for listing. */
static audio_status_t audio_pulse_attach(pa_mainloop **out_ml, pa_context **out_ctx);

/* Drains source info into acc then tears the context down. */
static audio_status_t audio_pulse_collect(pa_mainloop *ml,
                                          pa_context *pctx,
                                          audio_pulse_accum_t *acc);

/* Pulse source-info callback. Frozen Pulse signature. */
static void audio_pulse_source_cb(pa_context *c,
                                  const pa_source_info *info,
                                  int eol,
                                  void *userdata);

/* Drive a Pulse mainloop until the context is ready or failed. */
static audio_status_t audio_pulse_wait_ready(pa_mainloop *ml, pa_context *pctx);
#endif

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

#ifdef HAVE_PULSE
    return audio_pulse_list(spec);
#else
    *spec->out_count = 0;
    return AUDIO_OK;
#endif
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

    /* Intentionally nonterminating while stop_req is false: capture pump. */
    for (;;) {
        pthread_mutex_lock(&ctx->lock);
        bool stop = ctx->stop_req;
        bool paused = ctx->paused;
        pthread_mutex_unlock(&ctx->lock);
        if (stop)
            break;
        if (paused) {
            struct timespec ts = {.tv_sec = 0, .tv_nsec = AUDIO_SLEEP_NS};
            nanosleep(&ts, NULL);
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
#ifdef HAVE_PULSE
    return audio_pulse_open(ctx, device);
#else
    (void)ctx;
    (void)device;
    return AUDIO_ERR_BACKEND;
#endif
}

static void audio_backend_close(audio_t *ctx)
{
#ifdef HAVE_PULSE
    audio_pulse_close(ctx);
#else
    (void)ctx;
#endif
}

static audio_status_t audio_backend_read(audio_t *ctx, int16_t *frame)
{
#ifdef HAVE_PULSE
    return audio_pulse_read(ctx, frame);
#else
    (void)ctx;
    (void)frame;
    return AUDIO_ERR_BACKEND;
#endif
}

#ifdef HAVE_PULSE

static audio_status_t audio_pulse_open(audio_t *ctx, const char *device)
{
    assert(ctx != NULL);

    pa_sample_spec ss = {
        .format = PA_SAMPLE_S16LE,
        .rate = AUDIO_RATE_HZ,
        .channels = AUDIO_CHANNELS
    };
    pa_buffer_attr attr = {
        .maxlength = AUDIO_PA_UNLIMITED,
        .tlength = AUDIO_PA_UNLIMITED,
        .prebuf = AUDIO_PA_UNLIMITED,
        .minreq = AUDIO_PA_UNLIMITED,
        .fragsize = (uint32_t)(AUDIO_FRAME_SAMPLES * sizeof(int16_t))
    };

    const char *name = device;
    if (name != NULL && name[0] == '\0')
        name = NULL;

    int err = 0;
    pa_simple *s = pa_simple_new(NULL,
                                 AUDIO_APP_NAME,
                                 PA_STREAM_RECORD,
                                 name,
                                 AUDIO_STREAM_NAME,
                                 &ss,
                                 NULL,
                                 &attr,
                                 &err);
    if (s == NULL)
        return AUDIO_ERR_BACKEND;
    ctx->pulse = s;
    return AUDIO_OK;
}

static void audio_pulse_close(audio_t *ctx)
{
    assert(ctx != NULL);
    if (ctx->pulse == NULL)
        return;
    pa_simple_free(ctx->pulse);
    ctx->pulse = NULL;
}

static audio_status_t audio_pulse_read(audio_t *ctx, int16_t *frame)
{
    assert(ctx != NULL);
    assert(frame != NULL);
    if (ctx->pulse == NULL)
        return AUDIO_ERR_BACKEND;

    int err = 0;
    int rc = pa_simple_read(ctx->pulse,
                            frame,
                            AUDIO_FRAME_SAMPLES * sizeof(int16_t),
                            &err);
    if (rc < 0)
        return AUDIO_ERR_IO;
    return AUDIO_OK;
}

static audio_status_t audio_pulse_list(const audio_list_t *spec)
{
    assert(spec != NULL);

    pa_mainloop *ml = NULL;
    pa_context *pctx = NULL;
    audio_status_t st = audio_pulse_attach(&ml, &pctx);
    if (st != AUDIO_OK)
        return st;

    audio_pulse_accum_t acc = {
        .out = spec->out,
        .cap = spec->cap,
        .count = 0
    };
    st = audio_pulse_collect(ml, pctx, &acc);
    pa_context_disconnect(pctx);
    pa_context_unref(pctx);
    pa_mainloop_free(ml);
    *spec->out_count = acc.count;
    return st;
}

static audio_status_t audio_pulse_attach(pa_mainloop **out_ml, pa_context **out_ctx)
{
    assert(out_ml != NULL);
    assert(out_ctx != NULL);

    pa_mainloop *ml = pa_mainloop_new();
    if (ml == NULL)
        return AUDIO_ERR_ALLOC;

    pa_context *pctx = pa_context_new(pa_mainloop_get_api(ml), AUDIO_APP_NAME);
    if (pctx == NULL) {
        pa_mainloop_free(ml);
        return AUDIO_ERR_ALLOC;
    }
    if (pa_context_connect(pctx, NULL, PA_CONTEXT_NOFLAGS, NULL) < 0) {
        pa_context_unref(pctx);
        pa_mainloop_free(ml);
        return AUDIO_ERR_BACKEND;
    }

    audio_status_t st = audio_pulse_wait_ready(ml, pctx);
    if (st != AUDIO_OK) {
        pa_context_disconnect(pctx);
        pa_context_unref(pctx);
        pa_mainloop_free(ml);
        return st;
    }
    *out_ml = ml;
    *out_ctx = pctx;
    return AUDIO_OK;
}

static audio_status_t audio_pulse_collect(pa_mainloop *ml,
                                          pa_context *pctx,
                                          audio_pulse_accum_t *acc)
{
    assert(ml != NULL);
    assert(pctx != NULL);
    assert(acc != NULL);

    pa_operation *op = pa_context_get_source_info_list(pctx,
                                                       audio_pulse_source_cb,
                                                       acc);
    if (op == NULL)
        return AUDIO_ERR_BACKEND;

    /* Bounded: Pulse finishes the list operation or the context dies. */
    while (pa_operation_get_state(op) == PA_OPERATION_RUNNING) {
        if (pa_mainloop_iterate(ml, 1, NULL) < 0)
            break;
    }
    pa_operation_unref(op);
    return AUDIO_OK;
}

/* Deviation: PulseAudio callback signature is frozen; cannot return status. */
static void audio_pulse_source_cb(pa_context *c,
                                  const pa_source_info *info,
                                  int eol,
                                  void *userdata)
{
    (void)c;
    audio_pulse_accum_t *acc = userdata;
    if (eol || info == NULL || acc->count >= acc->cap)
        return;

    audio_device_t *row = &acc->out[acc->count];
    memset(row, 0, sizeof(*row));
    strncpy(row->name, info->name, sizeof(row->name) - 1);
    if (info->description != NULL)
        strncpy(row->description, info->description, sizeof(row->description) - 1);
    row->is_monitor = (info->monitor_of_sink != PA_INVALID_INDEX);
    acc->count++;
}

static audio_status_t audio_pulse_wait_ready(pa_mainloop *ml, pa_context *pctx)
{
    /* Bounded: Pulse reaches READY or FAILED. */
    for (;;) {
        pa_context_state_t state = pa_context_get_state(pctx);
        if (state == PA_CONTEXT_READY)
            return AUDIO_OK;
        if (!PA_CONTEXT_IS_GOOD(state))
            return AUDIO_ERR_BACKEND;
        if (pa_mainloop_iterate(ml, 1, NULL) < 0)
            return AUDIO_ERR_BACKEND;
    }
}

#endif /* HAVE_PULSE */
