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

typedef struct {
    char sink[AUDIO_NAME_MAX];
    char monitor[AUDIO_NAME_MAX];
    int  have_sink;
    int  have_mon;
} audio_pa_def_t;

static audio_status_t audio_pa_attach(pa_mainloop **out_ml, pa_context **out_ctx);
static audio_status_t audio_pa_collect(pa_mainloop *ml,
                                       pa_context *pctx,
                                       audio_pa_accum_t *acc);
static audio_status_t audio_pa_wait_ready(pa_mainloop *ml, pa_context *pctx);
static audio_status_t audio_pa_wait_op(pa_mainloop *ml, pa_operation *op);
static audio_status_t audio_pa_default_monitor(char *out, size_t cap);
static audio_status_t audio_pa_lookup_monitor(pa_mainloop *ml,
                                              pa_context *pctx,
                                              audio_pa_def_t *def);
static const char *audio_pa_pick_name(const char *device, char *buf, size_t cap);
static void audio_pa_fill_ss(pa_sample_spec *ss, pa_buffer_attr *attr);
static audio_status_t audio_pa_simple_open(audio_pa_t *pa, const char *name);
static void audio_pa_source_cb(pa_context *c,
                               const pa_source_info *info,
                               int eol,
                               void *userdata);
static void audio_pa_server_cb(pa_context *c,
                               const pa_server_info *info,
                               void *userdata);
static void audio_pa_sink_mon_cb(pa_context *c,
                                 const pa_sink_info *info,
                                 int eol,
                                 void *userdata);
static void audio_pa_free(audio_backend_t *be);
static void audio_pa_copy_name(char *dst, size_t cap, const char *src);

static void audio_pa_copy_name(char *dst, size_t cap, const char *src)
{
    size_t n;

    if (dst == NULL || cap == 0)
        return;
    if (src == NULL) {
        dst[0] = '\0';
        return;
    }
    n = strlen(src);
    if (n >= cap)
        n = cap - 1;
    memcpy(dst, src, n);
    dst[n] = '\0';
}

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

    char monitor[AUDIO_NAME_MAX];
    const char *name = audio_pa_pick_name(device, monitor, sizeof(monitor));
    if (audio_pa_simple_open(pa, name) != AUDIO_OK) {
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

static const char *audio_pa_pick_name(const char *device, char *buf, size_t cap)
{
    if (device != NULL && device[0] != '\0')
        return device;
    if (audio_pa_default_monitor(buf, cap) == AUDIO_OK)
        return buf;
    return NULL;
}

static void audio_pa_fill_ss(pa_sample_spec *ss, pa_buffer_attr *attr)
{
    ss->format = PA_SAMPLE_S16LE;
    ss->rate = AUDIO_RATE_HZ;
    ss->channels = AUDIO_CHANNELS;
    attr->maxlength = AUDIO_PA_UNLIMITED;
    attr->tlength = AUDIO_PA_UNLIMITED;
    attr->prebuf = AUDIO_PA_UNLIMITED;
    attr->minreq = AUDIO_PA_UNLIMITED;
    attr->fragsize = (uint32_t)(AUDIO_FRAME_SAMPLES * sizeof(int16_t));
}

static audio_status_t audio_pa_simple_open(audio_pa_t *pa, const char *name)
{
    pa_sample_spec ss;
    pa_buffer_attr attr;
    int err = 0;

    audio_pa_fill_ss(&ss, &attr);
    pa->pulse = pa_simple_new(NULL,
                              AUDIO_APP_NAME,
                              PA_STREAM_RECORD,
                              name,
                              AUDIO_STREAM_NAME,
                              &ss,
                              NULL,
                              &attr,
                              &err);
    if (pa->pulse == NULL)
        return AUDIO_ERR_BACKEND;
    return AUDIO_OK;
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

static audio_status_t audio_pa_wait_op(pa_mainloop *ml, pa_operation *op)
{
    if (op == NULL)
        return AUDIO_ERR_BACKEND;
    while (pa_operation_get_state(op) == PA_OPERATION_RUNNING) {
        if (pa_mainloop_iterate(ml, 1, NULL) < 0)
            break;
    }
    pa_operation_unref(op);
    return AUDIO_OK;
}

static audio_status_t audio_pa_collect(pa_mainloop *ml,
                                       pa_context *pctx,
                                       audio_pa_accum_t *acc)
{
    assert(ml != NULL);
    assert(pctx != NULL);
    assert(acc != NULL);
    return audio_pa_wait_op(ml,
                            pa_context_get_source_info_list(pctx,
                                                           audio_pa_source_cb,
                                                           acc));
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
    audio_pa_copy_name(row->name, sizeof(row->name), info->name);
    if (info->description != NULL)
        audio_pa_copy_name(row->description, sizeof(row->description), info->description);
    row->is_monitor = (info->monitor_of_sink != PA_INVALID_INDEX);
    acc->count++;
}

static void audio_pa_server_cb(pa_context *c,
                               const pa_server_info *info,
                               void *userdata)
{
    (void)c;
    audio_pa_def_t *def = userdata;
    if (info == NULL || info->default_sink_name == NULL)
        return;
    audio_pa_copy_name(def->sink, sizeof(def->sink), info->default_sink_name);
    def->have_sink = 1;
}

/* Deviation: PulseAudio callback signature is frozen; cannot return status. */
static void audio_pa_sink_mon_cb(pa_context *c,
                                 const pa_sink_info *info,
                                 int eol,
                                 void *userdata)
{
    (void)c;
    (void)eol;
    audio_pa_def_t *def = userdata;
    if (info == NULL || info->monitor_source_name == NULL)
        return;
    audio_pa_copy_name(def->monitor, sizeof(def->monitor), info->monitor_source_name);
    def->have_mon = 1;
}

static audio_status_t audio_pa_lookup_monitor(pa_mainloop *ml,
                                              pa_context *pctx,
                                              audio_pa_def_t *def)
{
    audio_status_t st;

    st = audio_pa_wait_op(ml, pa_context_get_server_info(pctx,
                                                         audio_pa_server_cb,
                                                         def));
    if (st != AUDIO_OK || def->have_sink == 0)
        return AUDIO_ERR_BACKEND;
    st = audio_pa_wait_op(ml, pa_context_get_sink_info_by_name(pctx,
                                                              def->sink,
                                                              audio_pa_sink_mon_cb,
                                                              def));
    if (st != AUDIO_OK || def->have_mon == 0)
        return AUDIO_ERR_BACKEND;
    return AUDIO_OK;
}

static audio_status_t audio_pa_default_monitor(char *out, size_t cap)
{
    pa_mainloop *ml = NULL;
    pa_context *pctx = NULL;
    audio_pa_def_t def;
    audio_status_t st;

    memset(&def, 0, sizeof(def));
    st = audio_pa_attach(&ml, &pctx);
    if (st != AUDIO_OK)
        return st;
    st = audio_pa_lookup_monitor(ml, pctx, &def);
    pa_context_disconnect(pctx);
    pa_context_unref(pctx);
    pa_mainloop_free(ml);
    if (st != AUDIO_OK)
        return st;
    audio_pa_copy_name(out, cap, def.monitor);
    return AUDIO_OK;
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
