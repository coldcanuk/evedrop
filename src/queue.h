#ifndef QUEUE_H
#define QUEUE_H

#include "config.h"

enum {
    Q_ID_MAX    = 32,
    Q_LABEL_MAX = 128,
    Q_ERR_MAX   = 256,
    Q_MAX_JOBS  = 32
};

typedef enum {
    Q_OK        = 0,
    Q_ERR_ARG   = -1,
    Q_ERR_IO    = -2,
    Q_ERR_PARSE = -3,
    Q_ERR_ALLOC = -4,
    Q_ERR_FULL  = -5,
    Q_ERR_EMPTY = -6
} q_status_t;

typedef enum {
    Q_PENDING = 0,
    Q_RUNNING = 1,
    Q_DONE    = 2,
    Q_FAILED  = 3
} q_state_t;

typedef struct {
    char      id[Q_ID_MAX];
    char      mp3[CFG_PATH_MAX];
    char      label[Q_LABEL_MAX];
    q_state_t state;
    char      errmsg[Q_ERR_MAX];
} q_job_t;

typedef struct {
    q_job_t jobs[Q_MAX_JOBS];
    size_t  count;
} q_list_t;

q_status_t q_init(q_list_t *list);
q_status_t q_load(q_list_t *list);
q_status_t q_save(const q_list_t *list);

/* Adds a pending job. id is a UTC stamp. */
q_status_t q_add(q_list_t *list, const char *mp3, const char *label);

/* First pending job, or Q_ERR_EMPTY. */
q_status_t q_next_pending(q_list_t *list, size_t *out_idx);

q_status_t q_set_state(q_job_t *job, q_state_t state, const char *errmsg);

const char *q_state_label(q_state_t state);

#endif /* QUEUE_H */
