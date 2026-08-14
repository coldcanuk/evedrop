#if !defined(_WIN32)
#define _POSIX_C_SOURCE 200809L
#define _DEFAULT_SOURCE
#endif

/* session.c: appends JSONL transcript lines under the data dir. */

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "cJSON.h"
#include "session.h"

#define SESS_TRY(expr)                      \
    do {                                    \
        sess_status_t s_ = (expr);          \
        if (s_ != SESS_OK)                  \
            return s_;                      \
    } while (0)

struct session {
    FILE *fp;
};

static sess_status_t sess_stamp_name(char *out, size_t cap);

sess_status_t sess_file_stamp(char *out, size_t cap)
{
    return sess_stamp_name(out, cap);
}
static sess_status_t sess_json_line(char **out_text, const sess_line_t *line);

sess_status_t sess_open(session_t **out, const char *path)
{
    if (out == NULL || path == NULL || path[0] == '\0')
        return SESS_ERR_ARG;

    session_t *s = calloc(1, sizeof(*s));
    if (s == NULL)
        return SESS_ERR_ALLOC;
    s->fp = fopen(path, "ab");
    if (s->fp == NULL) {
        free(s);
        return SESS_ERR_IO;
    }
    *out = s;
    return SESS_OK;
}

sess_status_t sess_append(session_t *s, const sess_line_t *line)
{
    if (s == NULL || s->fp == NULL || line == NULL || line->text == NULL)
        return SESS_ERR_ARG;

    char *json = NULL;
    SESS_TRY(sess_json_line(&json, line));
    int n = fprintf(s->fp, "%s\n", json);
    free(json);
    if (n < 0)
        return SESS_ERR_IO;
    if (fflush(s->fp) != 0)
        return SESS_ERR_IO;
    return SESS_OK;
}

void sess_close(session_t *s)
{
    if (s == NULL)
        return;
    if (s->fp != NULL)
        fclose(s->fp);
    free(s);
}

sess_status_t sess_now_ts(char *out, size_t cap)
{
    if (out == NULL || cap < 21)
        return SESS_ERR_ARG;

    time_t now = time(NULL);
    struct tm tm;
#if defined(_WIN32) && !defined(__CYGWIN__)
    if (gmtime_s(&tm, &now) != 0)
        return SESS_ERR_IO;
#else
    if (gmtime_r(&now, &tm) == NULL)
        return SESS_ERR_IO;
#endif
    if (strftime(out, cap, "%Y-%m-%dT%H:%M:%SZ", &tm) == 0)
        return SESS_ERR_IO;
    return SESS_OK;
}

sess_status_t sess_new_path(char *out, size_t cap)
{
    if (out == NULL || cap == 0)
        return SESS_ERR_ARG;
    if (cfg_ensure_data("transcripts") != CFG_OK)
        return SESS_ERR_IO;

    char dir[CFG_PATH_MAX];
    char stamp[32];
    if (cfg_data_subpath(dir, sizeof(dir), "transcripts") != CFG_OK)
        return SESS_ERR_IO;
    SESS_TRY(sess_stamp_name(stamp, sizeof(stamp)));
    int n = snprintf(out, cap, "%s/%s.jsonl", dir, stamp);
    if (n < 0 || (size_t)n >= cap)
        return SESS_ERR_IO;
    return SESS_OK;
}

static sess_status_t sess_stamp_name(char *out, size_t cap)
{
    if (out == NULL || cap < 16)
        return SESS_ERR_ARG;

    time_t now = time(NULL);
    struct tm tm;
#if defined(_WIN32) && !defined(__CYGWIN__)
    if (gmtime_s(&tm, &now) != 0)
        return SESS_ERR_IO;
#else
    if (gmtime_r(&now, &tm) == NULL)
        return SESS_ERR_IO;
#endif
    if (strftime(out, cap, "%Y%m%d-%H%M%S", &tm) == 0)
        return SESS_ERR_IO;
    return SESS_OK;
}

static sess_status_t sess_json_line(char **out_text, const sess_line_t *line)
{
    assert(out_text != NULL);
    assert(line != NULL);

    cJSON *root = cJSON_CreateObject();
    if (root == NULL)
        return SESS_ERR_ALLOC;
    cJSON_AddStringToObject(root, "ts", line->ts);
    cJSON_AddStringToObject(root, "provider", line->provider);
    cJSON_AddStringToObject(root, "kind", line->kind);
    cJSON_AddStringToObject(root, "text", line->text);
    char *printed = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    if (printed == NULL)
        return SESS_ERR_ALLOC;
    *out_text = printed;
    return SESS_OK;
}
