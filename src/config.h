#ifndef CONFIG_H
#define CONFIG_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum {
    CFG_KEY_MAX     = 256,
    CFG_MODEL_MAX   = 128,
    CFG_URL_MAX     = 256,
    CFG_NAME_MAX    = 32,
    CFG_DEVICE_MAX  = 256,
    CFG_PATH_MAX    = 512,
    CFG_DEFAULT_CHUNK_MS = 3000,
    CFG_MIN_CHUNK_MS     = 500,
    CFG_MAX_CHUNK_MS     = 10000,
    CFG_DEFAULT_VAD_RMS  = 400,
    CFG_MAX_VAD_RMS      = 32767
};

typedef enum {
    CFG_OK        = 0,
    CFG_ERR_ARG   = -1,
    CFG_ERR_IO    = -2,
    CFG_ERR_PARSE = -3,
    CFG_ERR_ALLOC = -4
} cfg_status_t;

typedef enum {
    PROVIDER_OPENAI        = 0,
    PROVIDER_ANTHROPIC     = 1,
    PROVIDER_XAI           = 2,
    PROVIDER_OPENROUTER    = 3,
    PROVIDER_CUSTOM_BASE   = 4,
    PROVIDER_CUSTOM_SLOTS  = 8,
    PROVIDER_COUNT         = 12
} provider_id_t;

typedef struct {
    char name[CFG_NAME_MAX];
    char api_key[CFG_KEY_MAX];
    char model[CFG_MODEL_MAX];
    char base_url[CFG_URL_MAX];
} cfg_provider_t;

/*
 * User configuration. providers[i] matches provider_id_t.
 * device empty means "default monitor".
 * save_mp3 default false (live MP3 is opt-in).
 */
typedef struct {
    provider_id_t  active;
    cfg_provider_t providers[PROVIDER_COUNT];
    char           device[CFG_DEVICE_MAX];
    uint32_t       chunk_ms;
    uint32_t       vad_rms;
    bool           save_mp3;
    uint32_t       custom_count;
} cfg_t;

cfg_status_t cfg_init(cfg_t *cfg);
cfg_status_t cfg_load(cfg_t *cfg);
cfg_status_t cfg_save(const cfg_t *cfg);

/* Linux: $XDG_CONFIG_HOME/evedrop/config.json
 * Windows: %APPDATA%/evedrop/config.json */
cfg_status_t cfg_path(char *out, size_t cap);

/* Linux: $HOME/.evedrop
 * Windows: %USERPROFILE%/.evedrop */
cfg_status_t cfg_data_dir(char *out, size_t cap);

/* Joins data dir + name (e.g. "queue.json", "audio"). */
cfg_status_t cfg_data_subpath(char *out, size_t cap, const char *name);

/* mkdir -p the data dir (and optional child). child may be NULL. */
cfg_status_t cfg_ensure_data(const char *child);

const char *cfg_provider_label(provider_id_t id);

#endif /* CONFIG_H */
