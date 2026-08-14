#ifndef MODELS_H
#define MODELS_H

#include <stddef.h>

#include "config.h"

enum { MOD_NAME_MAX = CFG_MODEL_MAX, MOD_MAX = 64 };

typedef enum {
    MOD_OK       = 0,
    MOD_ERR_ARG  = -1,
    MOD_ERR_NET  = -2,
    MOD_ERR_PARSE = -3,
    MOD_ERR_AUTH = -4,
    MOD_ERR_ALLOC = -5
} mod_status_t;

typedef struct {
    char   names[MOD_MAX][MOD_NAME_MAX];
    size_t count;
} mod_list_t;

/* Fills ids from an OpenAI-style {"data":[{"id":...}]} body. */
mod_status_t mod_parse(mod_list_t *out, const char *json);

/* GET {base}/models using the provider key. Requires libcurl. */
mod_status_t mod_fetch(mod_list_t *out, const cfg_provider_t *provider);

#endif /* MODELS_H */
