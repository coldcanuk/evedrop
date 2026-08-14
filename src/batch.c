#if !defined(_WIN32)
#define _POSIX_C_SOURCE 200809L
#define _DEFAULT_SOURCE
#endif

/* batch.c: transcribe a queued MP3 in 30-second slices. */

#include <string.h>

#include "batch.h"
#include "evedrop_ffmpeg.h"
#include "provider_manager.h"

enum { BATCH_SLICE_S = 30 };

static batch_status_t batch_one_slice(const cfg_t *cfg,
                                      session_t *sess,
                                      const wav_blob_t *wav);

batch_status_t batch_run_job(const cfg_t *cfg, q_job_t *job, session_t *sess)
{
    if (cfg == NULL || job == NULL || sess == NULL)
        return BATCH_ERR_ARG;
    if (job->mp3[0] == '\0')
        return BATCH_ERR_ARG;

    uint32_t start = 0;
    size_t slices = 0;
    for (;;) {
        wav_blob_t wav = {0};
        ff_slice_t spec = {
            .path = job->mp3,
            .start_s = start,
            .dur_s = (uint32_t)BATCH_SLICE_S
        };
        ff_status_t st = ff_decode_slice(&wav, &spec);
        if (st != FF_OK || wav.len == 0)
            break;
        batch_status_t bt = batch_one_slice(cfg, sess, &wav);
        wav_blob_deinit(&wav);
        if (bt != BATCH_OK)
            return bt;
        start += (uint32_t)BATCH_SLICE_S;
        slices++;
        if (slices > 240)
            break;
    }
    if (slices == 0)
        return BATCH_ERR_FF;
    return BATCH_OK;
}

static batch_status_t batch_one_slice(const cfg_t *cfg,
                                      session_t *sess,
                                      const wav_blob_t *wav)
{
    prov_result_t result = {0};
    prov_job_spec_t spec = {
        .provider = &cfg->providers[cfg->active],
        .id = cfg->active,
        .wav = wav
    };
    if (prov_transcribe(&result, &spec) != PROV_OK)
        return BATCH_ERR_PROV;

    char ts[SESS_TS_MAX];
    if (sess_now_ts(ts, sizeof(ts)) != SESS_OK)
        return BATCH_ERR_IO;
    sess_line_t line = {
        .text = result.text,
        .kind = "batch"
    };
    memcpy(line.ts, ts, sizeof(line.ts));
    strncpy(line.provider, cfg_provider_label(cfg->active),
            sizeof(line.provider) - 1);
    if (sess_append(sess, &line) != SESS_OK)
        return BATCH_ERR_IO;
    return BATCH_OK;
}
