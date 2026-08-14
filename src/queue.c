#if !defined(_WIN32)
#define _POSIX_C_SOURCE 200809L
#define _DEFAULT_SOURCE
#endif

/* queue.c: persists the batch job list as ~/.evedrop/queue.json. */

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cJSON.h"
#include "queue.h"
#include "session.h"

#define Q_FILE_NAME "queue.json"
#define Q_TRY(expr)                     \
    do {                                \
        q_status_t s_ = (expr);         \
        if (s_ != Q_OK)                 \
            return s_;                  \
    } while (0)

static const char *const Q_STATE_NAMES[] = {
    [Q_PENDING] = "pending",
    [Q_RUNNING] = "running",
    [Q_DONE]    = "done",
    [Q_FAILED]  = "failed"
};

static q_status_t q_copy(char *dst, size_t cap, const char *src);
static q_status_t q_parse(q_list_t *list, const char *text);
static q_status_t q_build(char **out_text, const q_list_t *list);
static q_status_t q_read_all(char **out_text, const char *path);
static q_status_t q_write_all(const char *path, const char *text);
static q_state_t q_state_from(const char *label);
static void q_apply_job(q_job_t *job, const cJSON *obj);

q_status_t q_init(q_list_t *list)
{
    if (list == NULL)
        return Q_ERR_ARG;
    memset(list, 0, sizeof(*list));
    return Q_OK;
}

q_status_t q_load(q_list_t *list)
{
    Q_TRY(q_init(list));
    if (cfg_ensure_data(NULL) != CFG_OK)
        return Q_ERR_IO;

    char path[CFG_PATH_MAX];
    if (cfg_data_subpath(path, sizeof(path), Q_FILE_NAME) != CFG_OK)
        return Q_ERR_IO;

    char *text = NULL;
    q_status_t st = q_read_all(&text, path);
    if (st == Q_ERR_IO)
        return Q_OK;
    if (st != Q_OK)
        return st;
    st = q_parse(list, text);
    free(text);
    return st;
}

q_status_t q_save(const q_list_t *list)
{
    if (list == NULL)
        return Q_ERR_ARG;
    if (cfg_ensure_data(NULL) != CFG_OK)
        return Q_ERR_IO;

    char path[CFG_PATH_MAX];
    if (cfg_data_subpath(path, sizeof(path), Q_FILE_NAME) != CFG_OK)
        return Q_ERR_IO;

    char *text = NULL;
    Q_TRY(q_build(&text, list));
    q_status_t st = q_write_all(path, text);
    free(text);
    return st;
}

q_status_t q_add(q_list_t *list, const char *mp3, const char *label)
{
    if (list == NULL || mp3 == NULL || mp3[0] == '\0')
        return Q_ERR_ARG;
    if (list->count >= (size_t)Q_MAX_JOBS)
        return Q_ERR_FULL;

    q_job_t *job = &list->jobs[list->count];
    memset(job, 0, sizeof(*job));
    if (sess_now_ts(job->id, sizeof(job->id)) != SESS_OK)
        return Q_ERR_IO;
    Q_TRY(q_copy(job->mp3, sizeof(job->mp3), mp3));
    Q_TRY(q_copy(job->label, sizeof(job->label),
                 (label != NULL && label[0] != '\0') ? label : mp3));
    job->state = Q_PENDING;
    list->count++;
    return Q_OK;
}

q_status_t q_next_pending(q_list_t *list, size_t *out_idx)
{
    if (list == NULL || out_idx == NULL)
        return Q_ERR_ARG;
    size_t i;
    for (i = 0; i < list->count; i++) {
        if (list->jobs[i].state == Q_PENDING) {
            *out_idx = i;
            return Q_OK;
        }
    }
    return Q_ERR_EMPTY;
}

q_status_t q_set_state(q_job_t *job, q_state_t state, const char *errmsg)
{
    if (job == NULL)
        return Q_ERR_ARG;
    job->state = state;
    if (errmsg != NULL)
        return q_copy(job->errmsg, sizeof(job->errmsg), errmsg);
    job->errmsg[0] = '\0';
    return Q_OK;
}

const char *q_state_label(q_state_t state)
{
    if ((unsigned)state > (unsigned)Q_FAILED)
        return Q_STATE_NAMES[Q_PENDING];
    return Q_STATE_NAMES[state];
}

static q_status_t q_copy(char *dst, size_t cap, const char *src)
{
    if (dst == NULL || cap == 0 || src == NULL)
        return Q_ERR_ARG;
    strncpy(dst, src, cap - 1);
    dst[cap - 1] = '\0';
    return Q_OK;
}

static q_status_t q_parse(q_list_t *list, const char *text)
{
    cJSON *root = cJSON_Parse(text);
    if (root == NULL)
        return Q_ERR_PARSE;
    if (!cJSON_IsArray(root)) {
        cJSON_Delete(root);
        return Q_ERR_PARSE;
    }
    const cJSON *item = NULL;
    cJSON_ArrayForEach(item, root) {
        if (list->count >= (size_t)Q_MAX_JOBS)
            break;
        q_apply_job(&list->jobs[list->count], item);
        list->count++;
    }
    cJSON_Delete(root);
    return Q_OK;
}

static void q_apply_job(q_job_t *job, const cJSON *obj)
{
    assert(job != NULL);
    memset(job, 0, sizeof(*job));
    if (!cJSON_IsObject(obj))
        return;
    const cJSON *id = cJSON_GetObjectItemCaseSensitive(obj, "id");
    const cJSON *mp3 = cJSON_GetObjectItemCaseSensitive(obj, "mp3");
    const cJSON *label = cJSON_GetObjectItemCaseSensitive(obj, "label");
    const cJSON *state = cJSON_GetObjectItemCaseSensitive(obj, "state");
    const cJSON *err = cJSON_GetObjectItemCaseSensitive(obj, "errmsg");
    if (cJSON_IsString(id) && id->valuestring != NULL)
        (void)q_copy(job->id, sizeof(job->id), id->valuestring);
    if (cJSON_IsString(mp3) && mp3->valuestring != NULL)
        (void)q_copy(job->mp3, sizeof(job->mp3), mp3->valuestring);
    if (cJSON_IsString(label) && label->valuestring != NULL)
        (void)q_copy(job->label, sizeof(job->label), label->valuestring);
    if (cJSON_IsString(state) && state->valuestring != NULL)
        job->state = q_state_from(state->valuestring);
    if (cJSON_IsString(err) && err->valuestring != NULL)
        (void)q_copy(job->errmsg, sizeof(job->errmsg), err->valuestring);
}

static q_status_t q_build(char **out_text, const q_list_t *list)
{
    cJSON *root = cJSON_CreateArray();
    if (root == NULL)
        return Q_ERR_ALLOC;
    size_t i;
    for (i = 0; i < list->count; i++) {
        const q_job_t *job = &list->jobs[i];
        cJSON *obj = cJSON_CreateObject();
        if (obj == NULL) {
            cJSON_Delete(root);
            return Q_ERR_ALLOC;
        }
        cJSON_AddStringToObject(obj, "id", job->id);
        cJSON_AddStringToObject(obj, "mp3", job->mp3);
        cJSON_AddStringToObject(obj, "label", job->label);
        cJSON_AddStringToObject(obj, "state", q_state_label(job->state));
        cJSON_AddStringToObject(obj, "errmsg", job->errmsg);
        cJSON_AddItemToArray(root, obj);
    }
    char *printed = cJSON_Print(root);
    cJSON_Delete(root);
    if (printed == NULL)
        return Q_ERR_ALLOC;
    *out_text = printed;
    return Q_OK;
}

static q_state_t q_state_from(const char *label)
{
    unsigned i;
    for (i = 0; i <= (unsigned)Q_FAILED; i++) {
        if (strcmp(label, Q_STATE_NAMES[i]) == 0)
            return (q_state_t)i;
    }
    return Q_PENDING;
}

static q_status_t q_read_all(char **out_text, const char *path)
{
    FILE *fp = fopen(path, "rb");
    if (fp == NULL)
        return Q_ERR_IO;
    if (fseek(fp, 0, SEEK_END) != 0) {
        fclose(fp);
        return Q_ERR_IO;
    }
    long sz = ftell(fp);
    if (sz < 0 || sz > 65536) {
        fclose(fp);
        return Q_ERR_IO;
    }
    rewind(fp);
    char *buf = malloc((size_t)sz + 1);
    if (buf == NULL) {
        fclose(fp);
        return Q_ERR_ALLOC;
    }
    if (fread(buf, 1, (size_t)sz, fp) != (size_t)sz) {
        free(buf);
        fclose(fp);
        return Q_ERR_IO;
    }
    fclose(fp);
    buf[sz] = '\0';
    *out_text = buf;
    return Q_OK;
}

static q_status_t q_write_all(const char *path, const char *text)
{
    FILE *fp = fopen(path, "wb");
    if (fp == NULL)
        return Q_ERR_IO;
    size_t len = strlen(text);
    size_t n = fwrite(text, 1, len, fp);
    int err = fclose(fp);
    if (n != len || err != 0)
        return Q_ERR_IO;
    return Q_OK;
}
