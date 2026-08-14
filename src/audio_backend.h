#ifndef AUDIO_BACKEND_H
#define AUDIO_BACKEND_H

#include "audio_capture.h"

/* Opaque driver handle. id names the compiled-in implementation. */
struct audio_backend {
    audio_backend_id_t id;
    void              *impl;
    audio_status_t   (*read_fn)(struct audio_backend *, int16_t *);
    void             (*close_fn)(struct audio_backend *);
};

/* PipeWire: system loopback via stream.capture.sink, then named nodes. */
audio_status_t audio_pw_open(audio_backend_t **out, const char *device);
void audio_pw_close(audio_backend_t *be);
audio_status_t audio_pw_read(audio_backend_t *be, int16_t *frame);
audio_status_t audio_pw_list(const audio_list_t *spec);

/* PulseAudio / pipewire-pulse monitor sources. */
audio_status_t audio_pa_open(audio_backend_t **out, const char *device);
void audio_pa_close(audio_backend_t *be);
audio_status_t audio_pa_read(audio_backend_t *be, int16_t *frame);
audio_status_t audio_pa_list(const audio_list_t *spec);

/* WASAPI shared-mode loopback (Windows 11 / MinGW). */
audio_status_t audio_wasapi_open(audio_backend_t **out, const char *device);
void audio_wasapi_close(audio_backend_t *be);
audio_status_t audio_wasapi_read(audio_backend_t *be, int16_t *frame);
audio_status_t audio_wasapi_list(const audio_list_t *spec);

#endif /* AUDIO_BACKEND_H */
