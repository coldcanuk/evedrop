#ifdef HAVE_CONFIG_H
#include "evedrop-autoconf.h"
#endif

/* audio_pulse.c: owns PulseAudio / pipewire-pulse monitor capture. */

#include <assert.h>
#include <stdlib.h>
#include <string.h>

#include "audio_backend.h"

#ifndef HAVE_PULSE

audio_status_t audio_pa_open(audio_backend_t **out, const char *device)
{
    (void)out;
    (void)device;
    return AUDIO_ERR_BACKEND;
}

void audio_pa_close(audio_backend_t *be)
{
    (void)be;
}

audio_status_t audio_pa_read(audio_backend_t *be, int16_t *frame)
{
    (void)be;
    (void)frame;
    return AUDIO_ERR_BACKEND;
}

audio_status_t audio_pa_list(const audio_list_t *spec)
{
    (void)spec;
    return AUDIO_ERR_BACKEND;
}

#else /* HAVE_PULSE */

#include <pulse/error.h>
#include <pulse/pulseaudio.h>
#include <pulse/simple.h>

enum { AUDIO_PA_UNLIMITED = 0xFFFFFFFFu };

#define AUDIO_APP_NAME    "evedrop"
#define AUDIO_STREAM_NAME "loopback"

typedef struct {
    pa_simple *pulse;
} audio_pa_t;

typedef struct {
    audio_device_t *out;
    size_t          cap;
    size_t          count;
} audio_pa_accum_t;

static audio_status_t audio_pa_attach(pa_mainloop **out_ml, pa_context **out_ctx);
static audio_status_t audio_pa_collect(pa_mainloop *ml,
                                       pa_context *pctx,
                                       audio_pa_accum_t *acc);
static audio_status_t audio_pa_wait_ready(pa_mainloop *ml, pa_context *pctx);
static void audio_pa_source_cb(pa_context *c,
                               const pa_source_info *info,
                               int eol,
                               void *userdata);
static void audio_pa_free(audio_backend_t *be);

audio_status_t audio_pa_open(audio_backend_t **out, const char *device)
{
    if (out == NULL)
        return AUDIO_ERR_ARG;

    audio_backend_t *be = calloc(1, sizeof(*be));
    audio_pa_t *pa = calloc(1, sizeof(*pa));
    if (be == NULL || pa == NULL) {
        free(be);
        free(pa);
        return AUDIO_ERR_ALLOC;
    }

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
    pa->pulse = pa_simple_new(NULL,
                              AUDIO_APP_NAME,
                              PA_STREAM_RECORD,
                              name,
                              AUDIO_STREAM_NAME,
                              &ss,
                              NULL,
                              &attr,
                              &err);
    if (pa->pulse == NULL) {
        free(pa);
        free(be);
        return AUDIO_ERR_BACKEND;
    }

    be->id = AUDIO_BACKEND_PULSE;
    be->impl = pa;
    be->read_fn = audio_pa_read;
    be->close_fn = audio_pa_free;
    *out = be;
    return AUDIO_OK;
}

void audio_pa_close(audio_backend_t *be)
{
    audio_pa_free(be);
}

audio_status_t audio_pa_read(audio_backend_t *be, int16_t *frame)
{
    if (be == NULL || be->impl == NULL || frame == NULL)
        return AUDIO_ERR_ARG;

    audio_pa_t *pa = be->impl;
    if (pa->pulse == NULL)
        return AUDIO_ERR_BACKEND;

    int err = 0;
    int rc = pa_simple_read(pa->pulse,
                            frame,
                            AUDIO_FRAME_SAMPLES * sizeof(int16_t),
                            &err);
    if (rc < 0)
        return AUDIO_ERR_IO;
    return AUDIO_OK;
}

audio_status_t audio_pa_list(const audio_list_t *spec)
{
    if (spec == NULL || spec->out == NULL || spec->out_count == NULL)
        return AUDIO_ERR_ARG;

    pa_mainloop *ml = NULL;
    pa_context *pctx = NULL;
    audio_status_t st = audio_pa_attach(&ml, &pctx);
    if (st != AUDIO_OK)
        return st;

    audio_pa_accum_t acc = {
        .out = spec->out,
        .cap = spec->cap,
        .count = 0
    };
    st = audio_pa_collect(ml, pctx, &acc);
    pa_context_disconnect(pctx);
    pa_context_unref(pctx);
    pa_mainloop_free(ml);
    *spec->out_count = acc.count;
    return st;
}

static void audio_pa_free(audio_backend_t *be)
{
    if (be == NULL)
        return;
    audio_pa_t *pa = be->impl;
    if (pa != NULL && pa->pulse != NULL)
        pa_simple_free(pa->pulse);
    free(pa);
    free(be);
}

static audio_status_t audio_pa_attach(pa_mainloop **out_ml, pa_context **out_ctx)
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

    audio_status_t st = audio_pa_wait_ready(ml, pctx);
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

static audio_status_t audio_pa_collect(pa_mainloop *ml,
                                       pa_context *pctx,
                                       audio_pa_accum_t *acc)
{
    assert(ml != NULL);
    assert(pctx != NULL);
    assert(acc != NULL);

    pa_operation *op = pa_context_get_source_info_list(pctx,
                                                       audio_pa_source_cb,
                                                       acc);
    if (op == NULL)
        return AUDIO_ERR_BACKEND;

    while (pa_operation_get_state(op) == PA_OPERATION_RUNNING) {
        if (pa_mainloop_iterate(ml, 1, NULL) < 0)
            break;
    }
    pa_operation_unref(op);
    return AUDIO_OK;
}

/* Deviation: PulseAudio callback signature is frozen; cannot return status. */
static void audio_pa_source_cb(pa_context *c,
                               const pa_source_info *info,
                               int eol,
                               void *userdata)
{
    (void)c;
    audio_pa_accum_t *acc = userdata;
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

static audio_status_t audio_pa_wait_ready(pa_mainloop *ml, pa_context *pctx)
{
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
