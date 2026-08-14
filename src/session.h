#ifndef SESSION_H
#define SESSION_H

#include <stddef.h>

#include "config.h"

enum {
    SESS_KIND_MAX = 16,
    SESS_TS_MAX   = 32
};

typedef enum {
    SESS_OK       = 0,
    SESS_ERR_ARG  = -1,
    SESS_ERR_IO   = -2,
    SESS_ERR_ALLOC = -3
} sess_status_t;

typedef struct {
    char        ts[SESS_TS_MAX];
    char        provider[CFG_NAME_MAX];
    char        kind[SESS_KIND_MAX];
    const char *text;
} sess_line_t;

typedef struct session session_t;

/* Opens (or creates) a JSONL file. path is borrowed. */
sess_status_t sess_open(session_t **out, const char *path);

/* Appends one JSON object and a newline. Flushes. */
sess_status_t sess_append(session_t *s, const sess_line_t *line);

void sess_close(session_t *s);

/* Writes UTC "YYYY-MM-DDTHH:MM:SSZ" into out. */
sess_status_t sess_now_ts(char *out, size_t cap);

/* Writes "YYYYMMDD-HHMMSS" (safe for file names). */
sess_status_t sess_file_stamp(char *out, size_t cap);

/* ~/.evedrop/transcripts/<stamp>.jsonl and ensures the folder. */
sess_status_t sess_new_path(char *out, size_t cap);

#endif /* SESSION_H */
