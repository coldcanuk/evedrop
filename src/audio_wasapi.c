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
    AUDIO_WASAPI_HNS      = 2000000,
    AUDIO_WASAPI_STAGE    = 8192,
    AUDIO_WASAPI_TMP      = 4096,
    AUDIO_WASAPI_SLEEP    = 10,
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
static int audio_wasapi_com_enter(void);
static void audio_wasapi_com_leave(int owned);
static void audio_wasapi_fill_row(audio_device_t *row, IMMDevice *dev);
static void audio_wasapi_fill_name(audio_device_t *row, IMMDevice *dev);
static audio_status_t audio_wasapi_enum(const audio_list_t *spec,
                                        IMMDeviceCollection *col);

audio_status_t audio_wasapi_open(audio_backend_t **out, const char *device)
{
    audio_backend_t *be;
    audio_wasapi_t *w;
    HRESULT hr;

    if (out == NULL)
        return AUDIO_ERR_ARG;
    be = calloc(1, sizeof(*be));
    w = calloc(1, sizeof(*w));
    if (be == NULL || w == NULL) {
        free(be);
        free(w);
        return AUDIO_ERR_ALLOC;
    }
    hr = CoInitializeEx(NULL, COINIT_MULTITHREADED);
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
    if (audio_wasapi_build(w, device) != AUDIO_OK) {
        audio_wasapi_free(be);
        return AUDIO_ERR_BACKEND;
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
    audio_wasapi_t *w;

    if (be == NULL || be->impl == NULL || frame == NULL)
        return AUDIO_ERR_ARG;
    w = be->impl;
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
    int com;
    IMMDeviceEnumerator *en = NULL;
    IMMDeviceCollection *col = NULL;
    HRESULT hr;

    if (spec == NULL || spec->out == NULL || spec->out_count == NULL)
        return AUDIO_ERR_ARG;
    com = audio_wasapi_com_enter();
    if (com < 0)
        return AUDIO_ERR_BACKEND;
    hr = CoCreateInstance(&CLSID_MMDeviceEnumerator, NULL, CLSCTX_ALL,
                          &IID_IMMDeviceEnumerator, (void **)&en);
    if (FAILED(hr)) {
        audio_wasapi_com_leave(com);
        return AUDIO_ERR_BACKEND;
    }
    hr = IMMDeviceEnumerator_EnumAudioEndpoints(en, eRender,
                                                DEVICE_STATE_ACTIVE, &col);
    if (FAILED(hr)) {
        IMMDeviceEnumerator_Release(en);
        audio_wasapi_com_leave(com);
        return AUDIO_ERR_BACKEND;
    }
    (void)audio_wasapi_enum(spec, col);
    IMMDeviceCollection_Release(col);
    IMMDeviceEnumerator_Release(en);
    audio_wasapi_com_leave(com);
    return AUDIO_OK;
}

static int audio_wasapi_com_enter(void)
{
    HRESULT hr = CoInitializeEx(NULL, COINIT_MULTITHREADED);
    if (SUCCEEDED(hr))
        return 1;
    if (hr == RPC_E_CHANGED_MODE)
        return 0;
    return -1;
}

static void audio_wasapi_com_leave(int owned)
{
    if (owned > 0)
        CoUninitialize();
}

static void audio_wasapi_fill_name(audio_device_t *row, IMMDevice *dev)
{
    LPWSTR wid = NULL;
    IPropertyStore *store = NULL;
    PROPVARIANT pv;

    if (SUCCEEDED(IMMDevice_GetId(dev, &wid)) && wid != NULL) {
        (void)audio_wasapi_utf8(row->name, sizeof(row->name), wid);
        CoTaskMemFree(wid);
    }
    if (FAILED(IMMDevice_OpenPropertyStore(dev, STGM_READ, &store)))
        return;
    PropVariantInit(&pv);
    if (SUCCEEDED(IPropertyStore_GetValue(store, &PKEY_Device_FriendlyName, &pv)) &&
        pv.vt == VT_LPWSTR && pv.pwszVal != NULL)
        (void)audio_wasapi_utf8(row->description,
                                sizeof(row->description),
                                pv.pwszVal);
    PropVariantClear(&pv);
    IPropertyStore_Release(store);
}

static void audio_wasapi_fill_row(audio_device_t *row, IMMDevice *dev)
{
    memset(row, 0, sizeof(*row));
    row->is_monitor = true;
    audio_wasapi_fill_name(row, dev);
}

static audio_status_t audio_wasapi_enum(const audio_list_t *spec,
                                        IMMDeviceCollection *col)
{
    UINT n = 0;
    size_t count = 0;
    UINT i;

    IMMDeviceCollection_GetCount(col, &n);
    for (i = 0; i < n && count < spec->cap; i++) {
        IMMDevice *dev = NULL;
        if (FAILED(IMMDeviceCollection_Item(col, i, &dev)) || dev == NULL)
            continue;
        audio_wasapi_fill_row(&spec->out[count], dev);
        IMMDevice_Release(dev);
        count++;
    }
    *spec->out_count = count;
    return AUDIO_OK;
}

static void audio_wasapi_free(audio_backend_t *be)
{
    audio_wasapi_t *w;

    if (be == NULL)
        return;
    w = be->impl;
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
    if (audio_wasapi_pick(w, device) != AUDIO_OK)
        return AUDIO_ERR_BACKEND;
    return audio_wasapi_start(w);
}

static audio_status_t audio_wasapi_pick(audio_wasapi_t *w, const char *device)
{
    IMMDeviceCollection *col = NULL;
    HRESULT hr;
    UINT n = 0;
    UINT i;

    if (device == NULL || device[0] == '\0') {
        hr = IMMDeviceEnumerator_GetDefaultAudioEndpoint(
            w->enumerator, eRender, eConsole, &w->device);
        return FAILED(hr) ? AUDIO_ERR_BACKEND : AUDIO_OK;
    }
    hr = IMMDeviceEnumerator_EnumAudioEndpoints(
        w->enumerator, eRender, DEVICE_STATE_ACTIVE, &col);
    if (FAILED(hr))
        return AUDIO_ERR_BACKEND;
    IMMDeviceCollection_GetCount(col, &n);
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
    HRESULT hr;

    hr = IMMDevice_Activate(w->device, &IID_IAudioClient, CLSCTX_ALL,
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
    const WAVEFORMATEXTENSIBLE *ext;

    if (fmt->wFormatTag == WAVE_FORMAT_IEEE_FLOAT)
        return true;
    if (fmt->wFormatTag != WAVE_FORMAT_EXTENSIBLE)
        return false;
    ext = (const WAVEFORMATEXTENSIBLE *)fmt;
    return ext->SubFormat.Data1 == (unsigned long)AUDIO_WASAPI_FLOAT_ID;
}

static audio_status_t audio_wasapi_pull(audio_wasapi_t *w)
{
    UINT32 packet = 0;
    BYTE *data = NULL;
    UINT32 frames = 0;
    DWORD flags = 0;
    HRESULT hr;

    hr = IAudioCaptureClient_GetNextPacketSize(w->capture, &packet);
    if (FAILED(hr))
        return AUDIO_ERR_IO;
    if (packet == 0) {
        Sleep(AUDIO_WASAPI_SLEEP);
        return AUDIO_OK;
    }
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
        w->stage_n += audio_convert_samples(&w->cvt,
                                            w->stage + w->stage_n,
                                            room,
                                            &src);
    }
    IAudioCaptureClient_ReleaseBuffer(w->capture, frames);
    return AUDIO_OK;
}

static audio_status_t audio_wasapi_utf8(char *out, size_t cap, LPCWSTR wide)
{
    int n;

    if (out == NULL || cap == 0 || wide == NULL)
        return AUDIO_ERR_ARG;
    n = WideCharToMultiByte(CP_UTF8, 0, wide, -1, out, (int)cap, NULL, NULL);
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
    IPropertyStore *store = NULL;
    PROPVARIANT pv;

    id[0] = '\0';
    nice[0] = '\0';
    if (SUCCEEDED(IMMDevice_GetId(dev, &wid)) && wid != NULL) {
        (void)audio_wasapi_utf8(id, sizeof(id), wid);
        CoTaskMemFree(wid);
    }
    if (SUCCEEDED(IMMDevice_OpenPropertyStore(dev, STGM_READ, &store))) {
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
