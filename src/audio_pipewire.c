#if !defined(_WIN32)
#define _GNU_SOURCE
#endif

#ifdef HAVE_CONFIG_H
#include "evedrop-autoconf.h"
#endif

/* audio_pipewire.c: owns native PipeWire loopback capture and node listing. */

#include <stdlib.h>
#include <string.h>

#include "audio_backend.h"
#include "audio_convert.h"

#ifndef HAVE_PIPEWIRE

audio_status_t audio_pw_open(audio_backend_t **out, const char *device)
{
    (void)out;
    (void)device;
    return AUDIO_ERR_BACKEND;
}

void audio_pw_close(audio_backend_t *be)
{
    (void)be;
}

audio_status_t audio_pw_read(audio_backend_t *be, int16_t *frame)
{
    (void)be;
    (void)frame;
    return AUDIO_ERR_BACKEND;
}

audio_status_t audio_pw_list(const audio_list_t *spec)
{
    (void)spec;
    return AUDIO_ERR_BACKEND;
}

#else /* HAVE_PIPEWIRE */

#include <assert.h>
#include <pthread.h>

/* SPA headers trip -Wconversion under -Werror; the warnings are not ours. */
#if defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wconversion"
#pragma GCC diagnostic ignored "-Wsign-conversion"
#pragma GCC diagnostic ignored "-Wfloat-conversion"
#endif
#include <pipewire/pipewire.h>
#include <spa/param/audio/format-utils.h>
#include <spa/param/audio/raw.h>
#include <spa/pod/builder.h>
#if defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

enum {
    AUDIO_PW_QCAP = 8,
    AUDIO_PW_POD  = 1024,
    AUDIO_PW_TMP  = 2048
};

#define AUDIO_APP_NAME "evedrop"

typedef struct {
    struct pw_thread_loop *loop;
    struct pw_context     *context;
    struct pw_core        *core;
    struct pw_stream      *stream;
    struct spa_hook        hook;
    pthread_mutex_t        qlock;
    pthread_cond_t         qcv;
    int16_t                queue[AUDIO_PW_QCAP][AUDIO_FRAME_SAMPLES];
    size_t                 q_r;
    size_t                 q_n;
    int16_t                hold[AUDIO_FRAME_SAMPLES];
    size_t                 hold_n;
    audio_convert_t        cvt;
    audio_pcm_fmt_t        fmt;
    bool                   dead;
} audio_pw_t;

typedef struct {
    audio_device_t      *out;
    size_t               cap;
    size_t               count;
    struct pw_main_loop *loop;
} audio_pw_list_t;

typedef struct {
    struct pw_context  *ctx;
    struct pw_core     *core;
    struct pw_registry *reg;
} audio_pw_conn_t;

static pthread_once_t audio_pw_once_ctl = PTHREAD_ONCE_INIT;

static void audio_pw_once(void);
static void audio_pw_free(audio_backend_t *be);
static audio_status_t audio_pw_alloc(audio_backend_t **out_be, audio_pw_t **out_pw);
static audio_status_t audio_pw_sync_init(audio_pw_t *pw);
static void audio_pw_wire(audio_backend_t *be, audio_pw_t *pw);
static audio_status_t audio_pw_boot_loop(audio_pw_t *pw);
static audio_status_t audio_pw_list_bind(audio_pw_list_t *acc, audio_pw_conn_t *conn);
static void audio_pw_list_teardown(audio_pw_list_t *acc, audio_pw_conn_t *conn);
static void audio_pw_on_process(void *data);
static void audio_pw_on_param(void *data, uint32_t id, const struct spa_pod *param);
static void audio_pw_on_state(void *data,
                              enum pw_stream_state old,
                              enum pw_stream_state state,
                              const char *error);
static void audio_pw_queue_samples(audio_pw_t *pw, const int16_t *src, size_t n);
static void audio_pw_queue_frame(audio_pw_t *pw, const int16_t *frame);
static audio_status_t audio_pw_connect(audio_pw_t *pw, const char *device);
static struct pw_properties *audio_pw_props(const char *device);
static const struct spa_pod *audio_pw_format_pod(uint8_t *buf, size_t cap);
static void audio_pw_registry_global(void *data,
                                     uint32_t id,
                                     uint32_t permissions,
                                     const char *type,
                                     uint32_t version,
                                     const struct spa_dict *props);
static void audio_pw_core_done(void *data, uint32_t id, int seq);
static void audio_pw_fill_row(audio_device_t *row, const struct spa_dict *props);
static uint16_t audio_pw_spa_fmt(enum spa_audio_format fmt);

static const struct pw_stream_events audio_pw_stream_events = {
    PW_VERSION_STREAM_EVENTS,
    .process = audio_pw_on_process,
    .param_changed = audio_pw_on_param,
    .state_changed = audio_pw_on_state
};

static const struct pw_registry_events audio_pw_reg_events = {
    PW_VERSION_REGISTRY_EVENTS,
    .global = audio_pw_registry_global
};

static const struct pw_core_events audio_pw_core_events = {
    PW_VERSION_CORE_EVENTS,
    .done = audio_pw_core_done
};

audio_status_t audio_pw_open(audio_backend_t **out, const char *device)
{
    audio_backend_t *be = NULL;
    audio_pw_t *pw = NULL;
    audio_status_t st;

    if (out == NULL)
        return AUDIO_ERR_ARG;
    (void)pthread_once(&audio_pw_once_ctl, audio_pw_once);
    st = audio_pw_alloc(&be, &pw);
    if (st != AUDIO_OK)
        return st;
    if (audio_pw_boot_loop(pw) != AUDIO_OK) {
        audio_pw_free(be);
        return AUDIO_ERR_BACKEND;
    }
    pw_thread_loop_lock(pw->loop);
    st = audio_pw_connect(pw, device);
    pw_thread_loop_unlock(pw->loop);
    if (st != AUDIO_OK) {
        audio_pw_free(be);
        return st;
    }
    *out = be;
    return AUDIO_OK;
}

void audio_pw_close(audio_backend_t *be)
{
    audio_pw_free(be);
}

audio_status_t audio_pw_read(audio_backend_t *be, int16_t *frame)
{
    if (be == NULL || be->impl == NULL || frame == NULL)
        return AUDIO_ERR_ARG;

    audio_pw_t *pw = be->impl;
    pthread_mutex_lock(&pw->qlock);
    while (pw->q_n == 0 && !pw->dead)
        pthread_cond_wait(&pw->qcv, &pw->qlock);
    if (pw->q_n == 0) {
        pthread_mutex_unlock(&pw->qlock);
        return AUDIO_ERR_IO;
    }
    memcpy(frame, pw->queue[pw->q_r], AUDIO_FRAME_SAMPLES * sizeof(int16_t));
    pw->q_r = (pw->q_r + 1) % (size_t)AUDIO_PW_QCAP;
    pw->q_n--;
    pthread_mutex_unlock(&pw->qlock);
    return AUDIO_OK;
}

audio_status_t audio_pw_list(const audio_list_t *spec)
{
    audio_pw_conn_t conn = {0};
    struct spa_hook core_hook;
    struct spa_hook reg_hook;
    audio_pw_list_t acc;

    if (spec == NULL || spec->out == NULL || spec->out_count == NULL)
        return AUDIO_ERR_ARG;
    (void)pthread_once(&audio_pw_once_ctl, audio_pw_once);
    acc.out = spec->out;
    acc.cap = spec->cap;
    acc.count = 0;
    acc.loop = pw_main_loop_new(NULL);
    if (acc.loop == NULL)
        return AUDIO_ERR_ALLOC;
    if (audio_pw_list_bind(&acc, &conn) != AUDIO_OK) {
        audio_pw_list_teardown(&acc, &conn);
        return AUDIO_ERR_BACKEND;
    }
    memset(&core_hook, 0, sizeof(core_hook));
    memset(&reg_hook, 0, sizeof(reg_hook));
    pw_core_add_listener(conn.core, &core_hook, &audio_pw_core_events, &acc);
    pw_registry_add_listener(conn.reg, &reg_hook, &audio_pw_reg_events, &acc);
    pw_core_sync(conn.core, PW_ID_CORE, 0);
    pw_main_loop_run(acc.loop);
    *spec->out_count = acc.count;
    audio_pw_list_teardown(&acc, &conn);
    return AUDIO_OK;
}

static void audio_pw_once(void)
{
    pw_init(NULL, NULL);
}

static audio_status_t audio_pw_sync_init(audio_pw_t *pw)
{
    if (pthread_mutex_init(&pw->qlock, NULL) != 0)
        return AUDIO_ERR_ALLOC;
    if (pthread_cond_init(&pw->qcv, NULL) != 0) {
        pthread_mutex_destroy(&pw->qlock);
        return AUDIO_ERR_ALLOC;
    }
    return AUDIO_OK;
}

static void audio_pw_wire(audio_backend_t *be, audio_pw_t *pw)
{
    pw->fmt.rate_hz = AUDIO_RATE_HZ;
    pw->fmt.channels = AUDIO_CHANNELS;
    pw->fmt.sample_fmt = (uint16_t)AUDIO_CVT_S16;
    be->id = AUDIO_BACKEND_PIPEWIRE;
    be->impl = pw;
    be->read_fn = audio_pw_read;
    be->close_fn = audio_pw_free;
}

static audio_status_t audio_pw_alloc(audio_backend_t **out_be, audio_pw_t **out_pw)
{
    audio_backend_t *be = calloc(1, sizeof(*be));
    audio_pw_t *pw = calloc(1, sizeof(*pw));

    if (be == NULL || pw == NULL) {
        free(be);
        free(pw);
        return AUDIO_ERR_ALLOC;
    }
    if (audio_pw_sync_init(pw) != AUDIO_OK) {
        free(pw);
        free(be);
        return AUDIO_ERR_ALLOC;
    }
    audio_pw_wire(be, pw);
    *out_be = be;
    *out_pw = pw;
    return AUDIO_OK;
}

static audio_status_t audio_pw_boot_loop(audio_pw_t *pw)
{
    pw->loop = pw_thread_loop_new(AUDIO_APP_NAME, NULL);
    if (pw->loop == NULL)
        return AUDIO_ERR_BACKEND;
    if (pw_thread_loop_start(pw->loop) < 0)
        return AUDIO_ERR_BACKEND;
    return AUDIO_OK;
}

static audio_status_t audio_pw_list_bind(audio_pw_list_t *acc, audio_pw_conn_t *conn)
{
    conn->ctx = pw_context_new(pw_main_loop_get_loop(acc->loop), NULL, 0);
    if (conn->ctx != NULL)
        conn->core = pw_context_connect(conn->ctx, NULL, 0);
    if (conn->core != NULL)
        conn->reg = pw_core_get_registry(conn->core, PW_VERSION_REGISTRY, 0);
    if (conn->reg == NULL)
        return AUDIO_ERR_BACKEND;
    return AUDIO_OK;
}

static void audio_pw_list_teardown(audio_pw_list_t *acc, audio_pw_conn_t *conn)
{
    if (conn->reg != NULL)
        pw_proxy_destroy((struct pw_proxy *)conn->reg);
    if (conn->core != NULL)
        pw_core_disconnect(conn->core);
    if (conn->ctx != NULL)
        pw_context_destroy(conn->ctx);
    if (acc->loop != NULL)
        pw_main_loop_destroy(acc->loop);
    acc->loop = NULL;
}

static void audio_pw_free(audio_backend_t *be)
{
    if (be == NULL)
        return;
    audio_pw_t *pw = be->impl;
    if (pw == NULL) {
        free(be);
        return;
    }
    if (pw->loop != NULL)
        pw_thread_loop_stop(pw->loop);
    if (pw->stream != NULL)
        pw_stream_destroy(pw->stream);
    if (pw->core != NULL)
        pw_core_disconnect(pw->core);
    if (pw->context != NULL)
        pw_context_destroy(pw->context);
    if (pw->loop != NULL)
        pw_thread_loop_destroy(pw->loop);
    pthread_cond_destroy(&pw->qcv);
    pthread_mutex_destroy(&pw->qlock);
    free(pw);
    free(be);
}

static audio_status_t audio_pw_connect(audio_pw_t *pw, const char *device)
{
    uint8_t buffer[AUDIO_PW_POD];
    const struct spa_pod *params[1];
    uint32_t flags;
    int rc;

    assert(pw != NULL);
    pw->context = pw_context_new(pw_thread_loop_get_loop(pw->loop), NULL, 0);
    if (pw->context == NULL)
        return AUDIO_ERR_BACKEND;
    pw->core = pw_context_connect(pw->context, NULL, 0);
    if (pw->core == NULL)
        return AUDIO_ERR_BACKEND;
    pw->stream = pw_stream_new(pw->core, AUDIO_APP_NAME, audio_pw_props(device));
    if (pw->stream == NULL)
        return AUDIO_ERR_BACKEND;
    pw_stream_add_listener(pw->stream, &pw->hook, &audio_pw_stream_events, pw);
    params[0] = audio_pw_format_pod(buffer, sizeof(buffer));
    if (params[0] == NULL)
        return AUDIO_ERR_BACKEND;
    flags = (uint32_t)(PW_STREAM_FLAG_AUTOCONNECT |
                       PW_STREAM_FLAG_MAP_BUFFERS |
                       PW_STREAM_FLAG_RT_PROCESS);
    rc = pw_stream_connect(pw->stream, PW_DIRECTION_INPUT, PW_ID_ANY,
                           flags, params, 1);
    if (rc < 0)
        return AUDIO_ERR_BACKEND;
    return AUDIO_OK;
}

static struct pw_properties *audio_pw_props(const char *device)
{
    struct pw_properties *props = pw_properties_new(
        PW_KEY_MEDIA_TYPE, "Audio",
        PW_KEY_MEDIA_CATEGORY, "Capture",
        PW_KEY_MEDIA_ROLE, "Accessibility",
        PW_KEY_APP_NAME, AUDIO_APP_NAME,
        NULL);
    if (props == NULL)
        return NULL;
    if (device != NULL && device[0] != '\0')
        pw_properties_set(props, PW_KEY_TARGET_OBJECT, device);
    else
        pw_properties_set(props, PW_KEY_STREAM_CAPTURE_SINK, "true");
    return props;
}

static const struct spa_pod *audio_pw_format_pod(uint8_t *buf, size_t cap)
{
    struct spa_pod_builder b = SPA_POD_BUILDER_INIT(buf, (uint32_t)cap);
    struct spa_audio_info_raw info = {
        .format = SPA_AUDIO_FORMAT_S16,
        .channels = AUDIO_CHANNELS,
        .rate = AUDIO_RATE_HZ
    };
    return spa_format_audio_raw_build(&b, SPA_PARAM_EnumFormat, &info);
}

static void audio_pw_on_process(void *data)
{
    audio_pw_t *pw = data;
    struct pw_buffer *buf = pw_stream_dequeue_buffer(pw->stream);
    struct spa_data *d;
    audio_convert_src_t src;
    int16_t tmp[AUDIO_PW_TMP];
    size_t n;

    if (buf == NULL || buf->buffer == NULL)
        return;
    d = &buf->buffer->datas[0];
    if (d->data == NULL || d->chunk == NULL) {
        pw_stream_queue_buffer(pw->stream, buf);
        return;
    }
    src.bytes = (const uint8_t *)d->data + d->chunk->offset;
    src.nbytes = (size_t)d->chunk->size;
    src.fmt = pw->fmt;
    n = audio_convert_samples(&pw->cvt, tmp, AUDIO_PW_TMP, &src);
    audio_pw_queue_samples(pw, tmp, n);
    pw_stream_queue_buffer(pw->stream, buf);
}

static void audio_pw_on_param(void *data, uint32_t id, const struct spa_pod *param)
{
    audio_pw_t *pw = data;
    struct spa_audio_info_raw info;

    if (param == NULL || id != SPA_PARAM_Format)
        return;
    if (spa_format_audio_raw_parse(param, &info) < 0)
        return;
    pw->fmt.rate_hz = info.rate != 0 ? info.rate : AUDIO_RATE_HZ;
    pw->fmt.channels = info.channels != 0 ? (uint16_t)info.channels : AUDIO_CHANNELS;
    pw->fmt.sample_fmt = audio_pw_spa_fmt(info.format);
    audio_convert_reset(&pw->cvt);
}

static void audio_pw_on_state(void *data,
                              enum pw_stream_state old,
                              enum pw_stream_state state,
                              const char *error)
{
    audio_pw_t *pw = data;
    (void)old;
    (void)error;
    if (state != PW_STREAM_STATE_ERROR && state != PW_STREAM_STATE_UNCONNECTED)
        return;
    pthread_mutex_lock(&pw->qlock);
    pw->dead = true;
    pthread_cond_signal(&pw->qcv);
    pthread_mutex_unlock(&pw->qlock);
}

static void audio_pw_queue_samples(audio_pw_t *pw, const int16_t *src, size_t n)
{
    size_t i = 0;
    while (i < n) {
        size_t room = (size_t)AUDIO_FRAME_SAMPLES - pw->hold_n;
        size_t take = n - i;
        if (take > room)
            take = room;
        memcpy(pw->hold + pw->hold_n, src + i, take * sizeof(int16_t));
        pw->hold_n += take;
        i += take;
        if (pw->hold_n == (size_t)AUDIO_FRAME_SAMPLES) {
            audio_pw_queue_frame(pw, pw->hold);
            pw->hold_n = 0;
        }
    }
}

static void audio_pw_queue_frame(audio_pw_t *pw, const int16_t *frame)
{
    pthread_mutex_lock(&pw->qlock);
    if (pw->q_n == (size_t)AUDIO_PW_QCAP) {
        pw->q_r = (pw->q_r + 1) % (size_t)AUDIO_PW_QCAP;
        pw->q_n--;
    }
    size_t w = (pw->q_r + pw->q_n) % (size_t)AUDIO_PW_QCAP;
    memcpy(pw->queue[w], frame, AUDIO_FRAME_SAMPLES * sizeof(int16_t));
    pw->q_n++;
    pthread_cond_signal(&pw->qcv);
    pthread_mutex_unlock(&pw->qlock);
}

static uint16_t audio_pw_spa_fmt(enum spa_audio_format fmt)
{
    if (fmt == SPA_AUDIO_FORMAT_F32 || fmt == SPA_AUDIO_FORMAT_F32_LE)
        return (uint16_t)AUDIO_CVT_F32;
    return (uint16_t)AUDIO_CVT_S16;
}

/* Deviation: PipeWire registry callback signature is frozen. */
static void audio_pw_registry_global(void *data,
                                     uint32_t id,
                                     uint32_t permissions,
                                     const char *type,
                                     uint32_t version,
                                     const struct spa_dict *props)
{
    audio_pw_list_t *acc = data;
    const char *class;
    (void)id;
    (void)permissions;
    (void)version;

    if (props == NULL || acc->count >= acc->cap)
        return;
    if (strcmp(type, PW_TYPE_INTERFACE_Node) != 0)
        return;
    class = spa_dict_lookup(props, PW_KEY_MEDIA_CLASS);
    if (class == NULL)
        return;
    if (strcmp(class, "Audio/Sink") != 0 && strcmp(class, "Audio/Source") != 0)
        return;
    audio_pw_fill_row(&acc->out[acc->count], props);
    acc->out[acc->count].is_monitor = (strcmp(class, "Audio/Sink") == 0);
    acc->count++;
}

static void audio_pw_core_done(void *data, uint32_t id, int seq)
{
    audio_pw_list_t *acc = data;
    (void)id;
    (void)seq;
    pw_main_loop_quit(acc->loop);
}

static void audio_pw_fill_row(audio_device_t *row, const struct spa_dict *props)
{
    const char *name = spa_dict_lookup(props, PW_KEY_NODE_NAME);
    const char *desc = spa_dict_lookup(props, PW_KEY_NODE_DESCRIPTION);
    memset(row, 0, sizeof(*row));
    if (name != NULL)
        strncpy(row->name, name, sizeof(row->name) - 1);
    if (desc != NULL)
        strncpy(row->description, desc, sizeof(row->description) - 1);
    else if (name != NULL)
        strncpy(row->description, name, sizeof(row->description) - 1);
}

#endif /* HAVE_PIPEWIRE */
