#ifndef PROVIDER_MANAGER_H
#define PROVIDER_MANAGER_H

#include "config.h"
#include "wav.h"

enum {
    PROV_TEXT_MAX   = 8192,
    PROV_ERRMSG_MAX = 512,
    PROV_WORKERS    = 2,
    PROV_QUEUE_CAP  = 8,
    PROV_TIMEOUT_S  = 60
};

typedef enum {
    PROV_OK        = 0,
    PROV_ERR_ARG   = -1,
    PROV_ERR_NET   = -2,
    PROV_ERR_HTTP  = -3,
    PROV_ERR_PARSE = -4,
    PROV_ERR_AUTH  = -5,
    PROV_ERR_ALLOC = -6,
    PROV_ERR_BUSY  = -7
} prov_status_t;

typedef struct {
    char text[PROV_TEXT_MAX];
    char errmsg[PROV_ERRMSG_MAX];
    long http_code;
} prov_result_t;

typedef struct prov prov_t;

typedef void (*prov_done_fn)(void *user,
                             prov_status_t status,
                             const prov_result_t *result);

typedef struct {
    const cfg_t      *cfg;
    const wav_blob_t *wav;
    prov_done_fn      done;
    void             *user;
} prov_request_t;

typedef struct {
    const cfg_provider_t *provider;
    provider_id_t         id;
    const wav_blob_t     *wav;
} prov_job_spec_t;

/* Allocates the worker pool. out takes ownership. */
prov_status_t prov_create(prov_t **out);

void prov_destroy(prov_t *ctx);

/* Copies wav and queues a worker job. done runs on the worker thread. */
prov_status_t prov_submit(prov_t *ctx, const prov_request_t *req);

/* Synchronous transcription. Used by tests and the CLI. */
prov_status_t prov_transcribe(prov_result_t *out, const prov_job_spec_t *spec);

#endif /* PROVIDER_MANAGER_H */
