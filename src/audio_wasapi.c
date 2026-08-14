#ifdef HAVE_CONFIG_H
#include "evedrop-autoconf.h"
#endif

/* audio_wasapi.c: owns WASAPI shared-mode loopback capture (Windows 11). */

#include <stdlib.h>
#include <string.h>

#include "audio_backend.h"
#include "audio_convert.h"

#if !defined(_WIN32) && !defined(__MINGW32__) && !defined(HAVE_WASAPI)

audio_status_t audio_wasapi_open(audio_backend_t **out, const char *device)
{
    (void)out;
    (void)device;
    return AUDIO_ERR_BACKEND;
}

void audio_wasapi_close(audio_backend_t *be)
{
    (void)be;
}

audio_status_t audio_wasapi_read(audio_backend_t *be, int16_t *frame)
{
    (void)be;
    (void)frame;
    return AUDIO_ERR_BACKEND;
}

audio_status_t audio_wasapi_list(const audio_list_t *spec)
{
    (void)spec;
    return AUDIO_ERR_BACKEND;
}

#else /* _WIN32 / HAVE_WASAPI */

#define COBJMACROS
#define WIN32_LEAN_AND_MEAN
#ifndef WINVER
#define WINVER 0x0A00
#endif
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif

#include <windows.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <functiondiscoverykeys_devpkey.h>

#ifndef AUDCLNT_STREAMFLAGS_LOOPBACK
#define AUDCLNT_STREAMFLAGS_LOOPBACK 0x00020000
#endif

enum {
    AUDIO_WASAPI_HNS     = 2000000,
    AUDIO_WASAPI_STAGE   = 8192,
    AUDIO_WASAPI_TMP     = 4096,
    AUDIO_WASAPI_SLEEP   = 10,
    AUDIO_WASAPI_FLOAT_ID = 3
};

#define AUDIO_WASAPI_WAIT_MS 50

typedef struct {
    IMMDeviceEnumerator  *enumerator;
    IMMDevice            *device;
    IAudioClient         *client;
    IAudioCaptureClient  *capture;
    WAVEFORMATEX         *mix;
    audio_convert_t       cvt;
    audio_pcm_fmt_t       fmt;
    int16_t               stage[AUDIO_WASAPI_STAGE];
    size_t                stage_n;
    int                   com_ok;
} audio_wasapi_t;

static void audio_wasapi_free(audio_backend_t *be);
static audio_status_t audio_wasapi_build(audio_wasapi_t *w, const char *device);
static audio_status_t audio_wasapi_pick(audio_wasapi_t *w, const char *device);
static audio_status_t audio_wasapi_start(audio_wasapi_t *w);
static audio_status_t audio_wasapi_pull(audio_wasapi_t *w);
static void audio_wasapi_note_format(audio_wasapi_t *w);
static bool audio_wasapi_is_float(const WAVEFORMATEX *fmt);
static audio_status_t audio_wasapi_utf8(char *out, size_t cap, LPCWSTR wide);
static bool audio_wasapi_match(IMMDevice *dev, const char *want);

audio_status_t audio_wasapi_open(audio_backend_t **out, const char *device)
{
    if (out == NULL)
        return AUDIO_ERR_ARG;

    audio_backend_t *be = calloc(1, sizeof(*be));
    audio_wasapi_t *w = calloc(1, sizeof(*w));
    if (be == NULL || w == NULL) {
        free(be);
        free(w);
        return AUDIO_ERR_ALLOC;
    }

    HRESULT hr = CoInitializeEx(NULL, COINIT_MULTITHREADED);
    if (SUCCEEDED(hr))
        w->com_ok = 1;
    else if (hr != RPC_E_CHANGED_MODE) {
        free(w);
        free(be);
        return AUDIO_ERR_BACKEND;
    }

    be->id = AUDIO_BACKEND_WASAPI;
    be->impl = w;
    be->read_fn = audio_wasapi_read;
    be->close_fn = audio_wasapi_free;

    audio_status_t st = audio_wasapi_build(w, device);
    if (st != AUDIO_OK) {
        audio_wasapi_free(be);
        return st;
    }
    *out = be;
    return AUDIO_OK;
}

void audio_wasapi_close(audio_backend_t *be)
{
    audio_wasapi_free(be);
}

audio_status_t audio_wasapi_read(audio_backend_t *be, int16_t *frame)
{
    if (be == NULL || be->impl == NULL || frame == NULL)
        return AUDIO_ERR_ARG;

    audio_wasapi_t *w = be->impl;
    while (w->stage_n < (size_t)AUDIO_FRAME_SAMPLES) {
        audio_status_t st = audio_wasapi_pull(w);
        if (st != AUDIO_OK)
            return st;
    }
    memcpy(frame, w->stage, AUDIO_FRAME_SAMPLES * sizeof(int16_t));
    w->stage_n -= (size_t)AUDIO_FRAME_SAMPLES;
    memmove(w->stage,
            w->stage + AUDIO_FRAME_SAMPLES,
            w->stage_n * sizeof(int16_t));
    return AUDIO_OK;
}

audio_status_t audio_wasapi_list(const audio_list_t *spec)
{
    if (spec == NULL || spec->out == NULL || spec->out_count == NULL)
        return AUDIO_ERR_ARG;

    int com_ok = 0;
    HRESULT hr = CoInitializeEx(NULL, COINIT_MULTITHREADED);
    if (SUCCEEDED(hr))
        com_ok = 1;
    else if (hr != RPC_E_CHANGED_MODE)
        return AUDIO_ERR_BACKEND;

    IMMDeviceEnumerator *en = NULL;
    IMMDeviceCollection *col = NULL;
    hr = CoCreateInstance(&CLSID_MMDeviceEnumerator, NULL, CLSCTX_ALL,
                          &IID_IMMDeviceEnumerator, (void **)&en);
    if (FAILED(hr)) {
        if (com_ok)
            CoUninitialize();
        return AUDIO_ERR_BACKEND;
    }
    hr = IMMDeviceEnumerator_EnumAudioEndpoints(en, eRender, DEVICE_STATE_ACTIVE, &col);
    if (FAILED(hr)) {
        IMMDeviceEnumerator_Release(en);
        if (com_ok)
            CoUninitialize();
        return AUDIO_ERR_BACKEND;
    }

    UINT n = 0;
    IMMDeviceCollection_GetCount(col, &n);
    size_t count = 0;
    UINT i;
    for (i = 0; i < n && count < spec->cap; i++) {
        IMMDevice *dev = NULL;
        if (FAILED(IMMDeviceCollection_Item(col, i, &dev)) || dev == NULL)
            continue;

        audio_device_t *row = &spec->out[count];
        memset(row, 0, sizeof(*row));
        row->is_monitor = true;

        LPWSTR wid = NULL;
        if (SUCCEEDED(IMMDevice_GetId(dev, &wid)) && wid != NULL) {
            (void)audio_wasapi_utf8(row->name, sizeof(row->name), wid);
            CoTaskMemFree(wid);
        }

        IPropertyStore *store = NULL;
        if (SUCCEEDED(IMMDevice_OpenPropertyStore(dev, STGM_READ, &store))) {
            PROPVARIANT pv;
            PropVariantInit(&pv);
            if (SUCCEEDED(IPropertyStore_GetValue(store, &PKEY_Device_FriendlyName, &pv)) &&
                pv.vt == VT_LPWSTR && pv.pwszVal != NULL)
                (void)audio_wasapi_utf8(row->description,
                                        sizeof(row->description),
                                        pv.pwszVal);
            PropVariantClear(&pv);
            IPropertyStore_Release(store);
        }
        IMMDevice_Release(dev);
        count++;
    }

    IMMDeviceCollection_Release(col);
    IMMDeviceEnumerator_Release(en);
    if (com_ok)
        CoUninitialize();
    *spec->out_count = count;
    return AUDIO_OK;
}

static void audio_wasapi_free(audio_backend_t *be)
{
    if (be == NULL)
        return;
    audio_wasapi_t *w = be->impl;
    if (w == NULL) {
        free(be);
        return;
    }
    if (w->client != NULL)
        IAudioClient_Stop(w->client);
    if (w->capture != NULL)
        IAudioCaptureClient_Release(w->capture);
    if (w->client != NULL)
        IAudioClient_Release(w->client);
    if (w->device != NULL)
        IMMDevice_Release(w->device);
    if (w->enumerator != NULL)
        IMMDeviceEnumerator_Release(w->enumerator);
    if (w->mix != NULL)
        CoTaskMemFree(w->mix);
    if (w->com_ok)
        CoUninitialize();
    free(w);
    free(be);
}

static audio_status_t audio_wasapi_build(audio_wasapi_t *w, const char *device)
{
    HRESULT hr = CoCreateInstance(&CLSID_MMDeviceEnumerator, NULL, CLSCTX_ALL,
                                  &IID_IMMDeviceEnumerator,
                                  (void **)&w->enumerator);
    if (FAILED(hr))
        return AUDIO_ERR_BACKEND;
    audio_status_t st = audio_wasapi_pick(w, device);
    if (st != AUDIO_OK)
        return st;
    return audio_wasapi_start(w);
}

static audio_status_t audio_wasapi_pick(audio_wasapi_t *w, const char *device)
{
    if (device == NULL || device[0] == '\0') {
        HRESULT hr = IMMDeviceEnumerator_GetDefaultAudioEndpoint(
            w->enumerator, eRender, eConsole, &w->device);
        return FAILED(hr) ? AUDIO_ERR_BACKEND : AUDIO_OK;
    }

    IMMDeviceCollection *col = NULL;
    HRESULT hr = IMMDeviceEnumerator_EnumAudioEndpoints(
        w->enumerator, eRender, DEVICE_STATE_ACTIVE, &col);
    if (FAILED(hr))
        return AUDIO_ERR_BACKEND;

    UINT n = 0;
    IMMDeviceCollection_GetCount(col, &n);
    UINT i;
    for (i = 0; i < n && w->device == NULL; i++) {
        IMMDevice *dev = NULL;
        if (FAILED(IMMDeviceCollection_Item(col, i, &dev)) || dev == NULL)
            continue;
        if (audio_wasapi_match(dev, device))
            w->device = dev;
        else
            IMMDevice_Release(dev);
    }
    IMMDeviceCollection_Release(col);
    return w->device != NULL ? AUDIO_OK : AUDIO_ERR_BACKEND;
}

static audio_status_t audio_wasapi_start(audio_wasapi_t *w)
{
    HRESULT hr = IMMDevice_Activate(w->device, &IID_IAudioClient, CLSCTX_ALL,
                                    NULL, (void **)&w->client);
    if (FAILED(hr))
        return AUDIO_ERR_BACKEND;
    hr = IAudioClient_GetMixFormat(w->client, &w->mix);
    if (FAILED(hr) || w->mix == NULL)
        return AUDIO_ERR_BACKEND;

    audio_wasapi_note_format(w);
    hr = IAudioClient_Initialize(w->client,
                                 AUDCLNT_SHAREMODE_SHARED,
                                 AUDCLNT_STREAMFLAGS_LOOPBACK,
                                 AUDIO_WASAPI_HNS,
                                 0,
                                 w->mix,
                                 NULL);
    if (FAILED(hr))
        return AUDIO_ERR_BACKEND;
    hr = IAudioClient_GetService(w->client, &IID_IAudioCaptureClient,
                                 (void **)&w->capture);
    if (FAILED(hr))
        return AUDIO_ERR_BACKEND;
    hr = IAudioClient_Start(w->client);
    if (FAILED(hr))
        return AUDIO_ERR_BACKEND;
    return AUDIO_OK;
}

static void audio_wasapi_note_format(audio_wasapi_t *w)
{
    w->fmt.rate_hz = w->mix->nSamplesPerSec;
    w->fmt.channels = w->mix->nChannels;
    w->fmt.sample_fmt = audio_wasapi_is_float(w->mix)
        ? (uint16_t)AUDIO_CVT_F32
        : (uint16_t)AUDIO_CVT_S16;
    audio_convert_reset(&w->cvt);
}

static bool audio_wasapi_is_float(const WAVEFORMATEX *fmt)
{
    if (fmt->wFormatTag == WAVE_FORMAT_IEEE_FLOAT)
        return true;
    if (fmt->wFormatTag != WAVE_FORMAT_EXTENSIBLE)
        return false;
    const WAVEFORMATEXTENSIBLE *ext = (const WAVEFORMATEXTENSIBLE *)fmt;
    return ext->SubFormat.Data1 == (unsigned long)AUDIO_WASAPI_FLOAT_ID;
}

static audio_status_t audio_wasapi_pull(audio_wasapi_t *w)
{
    UINT32 packet = 0;
    HRESULT hr = IAudioCaptureClient_GetNextPacketSize(w->capture, &packet);
    if (FAILED(hr))
        return AUDIO_ERR_IO;
    if (packet == 0) {
        Sleep(AUDIO_WASAPI_SLEEP);
        return AUDIO_OK;
    }

    BYTE *data = NULL;
    UINT32 frames = 0;
    DWORD flags = 0;
    hr = IAudioCaptureClient_GetBuffer(w->capture, &data, &frames, &flags,
                                       NULL, NULL);
    if (FAILED(hr))
        return AUDIO_ERR_IO;

    if ((flags & AUDCLNT_BUFFERFLAGS_SILENT) == 0 && data != NULL) {
        size_t width = (w->fmt.sample_fmt == (uint16_t)AUDIO_CVT_F32)
            ? sizeof(float)
            : sizeof(int16_t);
        audio_convert_src_t src = {
            .bytes = data,
            .nbytes = (size_t)frames * width * (size_t)w->fmt.channels,
            .fmt = w->fmt
        };
        size_t room = (size_t)AUDIO_WASAPI_STAGE - w->stage_n;
        if (room > (size_t)AUDIO_WASAPI_TMP)
            room = (size_t)AUDIO_WASAPI_TMP;
        size_t n = audio_convert_samples(&w->cvt,
                                         w->stage + w->stage_n,
                                         room,
                                         &src);
        w->stage_n += n;
    }

    IAudioCaptureClient_ReleaseBuffer(w->capture, frames);
    return AUDIO_OK;
}

static audio_status_t audio_wasapi_utf8(char *out, size_t cap, LPCWSTR wide)
{
    if (out == NULL || cap == 0 || wide == NULL)
        return AUDIO_ERR_ARG;
    int n = WideCharToMultiByte(CP_UTF8, 0, wide, -1, out, (int)cap, NULL, NULL);
    if (n <= 0) {
        out[0] = '\0';
        return AUDIO_ERR_IO;
    }
    out[cap - 1] = '\0';
    return AUDIO_OK;
}

static bool audio_wasapi_match(IMMDevice *dev, const char *want)
{
    char id[AUDIO_NAME_MAX];
    char nice[AUDIO_DESC_MAX];
    LPWSTR wid = NULL;
    id[0] = '\0';
    nice[0] = '\0';

    if (SUCCEEDED(IMMDevice_GetId(dev, &wid)) && wid != NULL) {
        (void)audio_wasapi_utf8(id, sizeof(id), wid);
        CoTaskMemFree(wid);
    }

    IPropertyStore *store = NULL;
    if (SUCCEEDED(IMMDevice_OpenPropertyStore(dev, STGM_READ, &store))) {
        PROPVARIANT pv;
        PropVariantInit(&pv);
        if (SUCCEEDED(IPropertyStore_GetValue(store, &PKEY_Device_FriendlyName, &pv)) &&
            pv.vt == VT_LPWSTR && pv.pwszVal != NULL)
            (void)audio_wasapi_utf8(nice, sizeof(nice), pv.pwszVal);
        PropVariantClear(&pv);
        IPropertyStore_Release(store);
    }
    return strcmp(id, want) == 0 || strcmp(nice, want) == 0;
}

#endif /* _WIN32 / HAVE_WASAPI */
