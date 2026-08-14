#ifndef BATCH_H
#define BATCH_H

#include "config.h"
#include "queue.h"
#include "session.h"

typedef enum {
    BATCH_OK       = 0,
    BATCH_ERR_ARG  = -1,
    BATCH_ERR_FF   = -2,
    BATCH_ERR_PROV = -3,
    BATCH_ERR_IO   = -4
} batch_status_t;

/* Decodes job->mp3 in 30 s slices and transcribes each. Appends JSONL. */
batch_status_t batch_run_job(const cfg_t *cfg, q_job_t *job, session_t *sess);

#endif /* BATCH_H */
