#if !defined(_WIN32)
#define _POSIX_C_SOURCE 200809L
#define _DEFAULT_SOURCE
#endif

/* config.c: owns ~/.config/evedrop/config.json (or %APPDATA%\evedrop). */

#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#if defined(_WIN32) && !defined(__CYGWIN__)
#include <direct.h>
#include <io.h>
#define evedrop_mkdir(path) _mkdir(path)
#else
#include <fcntl.h>
#include <unistd.h>
#define evedrop_mkdir(path) mkdir((path), CFG_DIR_MODE)
#endif

#include "cJSON.h"
#include "config.h"
#include "keychain.h"

enum {
    CFG_DIR_MODE      = 0700,
    CFG_FILE_MODE     = 0600,
    CFG_FILE_MAX      = 65536,
    CFG_IO_CHUNK      = 4096
};

#define CFG_TRY(expr)                       \
    do {                                    \
        cfg_status_t cfg_try_s_ = (expr);   \
        if (cfg_try_s_ != CFG_OK)           \
            return cfg_try_s_;              \
    } while (0)

#define CFG_APP_DIR          "evedrop"
#define CFG_FILE_NAME        "config.json"
#define CFG_XDG_FALLBACK     ".config"
#define CFG_DATA_DOTDIR      ".evedrop"
#define CFG_KEY_ACTIVE       "active_provider"
#define CFG_KEY_DEVICE       "device"
#define CFG_KEY_CHUNK        "chunk_ms"
#define CFG_KEY_VAD          "vad_rms"
#define CFG_KEY_SAVE_MP3     "save_mp3"
#define CFG_KEY_CUSTOM_N     "custom_count"
#define CFG_KEY_PROVIDERS    "providers"
#define CFG_KEY_API_KEY      "api_key"
#define CFG_KEY_MODEL        "model"
#define CFG_KEY_BASE_URL     "base_url"
#define CFG_DEF_OPENAI_URL   "https://api.openai.com/v1"
#define CFG_DEF_OPENAI_MODEL "whisper-1"
#define CFG_DEF_ANTH_URL     "https://api.anthropic.com"
#define CFG_DEF_ANTH_MODEL   "claude-sonnet-4-5"
#define CFG_DEF_XAI_URL      "https://api.x.ai/v1"
#define CFG_DEF_XAI_MODEL    "grok-stt"
#define CFG_DEF_OR_URL       "https://openrouter.ai/api/v1"
#define CFG_DEF_OR_MODEL     "openai/whisper-1"

static const char *const CFG_LABELS[PROVIDER_COUNT] = {
    [PROVIDER_OPENAI]      = "openai",
    [PROVIDER_ANTHROPIC]   = "anthropic",
    [PROVIDER_XAI]         = "xai",
    [PROVIDER_OPENROUTER]  = "openrouter",
    [PROVIDER_CUSTOM_BASE + 0] = "custom-1",
    [PROVIDER_CUSTOM_BASE + 1] = "custom-2",
    [PROVIDER_CUSTOM_BASE + 2] = "custom-3",
    [PROVIDER_CUSTOM_BASE + 3] = "custom-4",
    [PROVIDER_CUSTOM_BASE + 4] = "custom-5",
    [PROVIDER_CUSTOM_BASE + 5] = "custom-6",
    [PROVIDER_CUSTOM_BASE + 6] = "custom-7",
    [PROVIDER_CUSTOM_BASE + 7] = "custom-8"
};

static cfg_status_t cfg_validate(const cfg_t *cfg);
static void cfg_set_defaults(cfg_t *cfg);
static void cfg_copy_str(char *dst, size_t cap, const char *src);
static void cfg_fill_provider(cfg_provider_t *row,
                              const char *name,
                              const char *model,
                              const char *url);
static cfg_status_t cfg_xdg_home(char *out, size_t cap);
static cfg_status_t cfg_data_home(char *out, size_t cap);
static cfg_status_t cfg_ensure_dir(const char *dir);
static cfg_status_t cfg_read_file(char **out_text, const char *path);
static cfg_status_t cfg_open_size(FILE **out_fp, long *out_sz, const char *path);
static cfg_status_t cfg_slurp_fp(char **out_text, FILE *fp, long sz);
static cfg_status_t cfg_write_file(const char *path, const char *text);
static cfg_status_t cfg_parse_json(cfg_t *cfg, const char *text);
static void cfg_apply_root(cfg_t *cfg, const cJSON *root);
static void cfg_apply_provider(cfg_provider_t *row, const cJSON *obj);
static cfg_status_t cfg_build_json(char **out_text, const cfg_t *cfg);
static provider_id_t cfg_id_from_label(const char *label);
static uint32_t cfg_clamp_chunk(uint32_t value);
static uint32_t cfg_clamp_vad(uint32_t value);
static void cfg_copy_json_str(char *dst, size_t cap, const cJSON *obj, const char *key);
static void cfg_load_secrets(cfg_t *cfg);
static void cfg_save_secrets(const cfg_t *cfg);

cfg_status_t cfg_init(cfg_t *cfg)
{
    if (cfg == NULL)
        return CFG_ERR_ARG;
    memset(cfg, 0, sizeof(*cfg));
    cfg_set_defaults(cfg);
    return CFG_OK;
}

cfg_status_t cfg_load(cfg_t *cfg)
{
    CFG_TRY(cfg_init(cfg));

    char path[CFG_PATH_MAX];
    CFG_TRY(cfg_path(path, sizeof(path)));

    char *text = NULL;
    cfg_status_t st = cfg_read_file(&text, path);
    if (st == CFG_ERR_IO && errno == ENOENT)
        return CFG_OK;
    if (st != CFG_OK)
        return st;

    st = cfg_parse_json(cfg, text);
    free(text);
    if (st == CFG_OK)
        cfg_load_secrets(cfg);
    return st;
}

cfg_status_t cfg_save(const cfg_t *cfg)
{
    CFG_TRY(cfg_validate(cfg));

    char path[CFG_PATH_MAX];
    CFG_TRY(cfg_path(path, sizeof(path)));

    char dir[CFG_PATH_MAX];
    char home[CFG_PATH_MAX];
    CFG_TRY(cfg_xdg_home(home, sizeof(home)));
    CFG_TRY(cfg_ensure_dir(home));
    if (snprintf(dir, sizeof(dir), "%s/%s", home, CFG_APP_DIR) >= (int)sizeof(dir))
        return CFG_ERR_IO;
    CFG_TRY(cfg_ensure_dir(dir));
    cfg_save_secrets(cfg);

    char *text = NULL;
    CFG_TRY(cfg_build_json(&text, cfg));
    cfg_status_t st = cfg_write_file(path, text);
    free(text);
    return st;
}

cfg_status_t cfg_path(char *out, size_t cap)
{
    if (out == NULL || cap == 0)
        return CFG_ERR_ARG;

    char home[CFG_PATH_MAX];
    CFG_TRY(cfg_xdg_home(home, sizeof(home)));
    int n = snprintf(out, cap, "%s/%s/%s", home, CFG_APP_DIR, CFG_FILE_NAME);
    if (n < 0 || (size_t)n >= cap)
        return CFG_ERR_IO;
    return CFG_OK;
}

cfg_status_t cfg_data_dir(char *out, size_t cap)
{
    if (out == NULL || cap == 0)
        return CFG_ERR_ARG;

    char home[CFG_PATH_MAX];
    CFG_TRY(cfg_data_home(home, sizeof(home)));
    int n = snprintf(out, cap, "%s/%s", home, CFG_DATA_DOTDIR);
    if (n < 0 || (size_t)n >= cap)
        return CFG_ERR_IO;
    return CFG_OK;
}

cfg_status_t cfg_data_subpath(char *out, size_t cap, const char *name)
{
    if (out == NULL || cap == 0 || name == NULL || name[0] == '\0')
        return CFG_ERR_ARG;

    char dir[CFG_PATH_MAX];
    CFG_TRY(cfg_data_dir(dir, sizeof(dir)));
    int n = snprintf(out, cap, "%s/%s", dir, name);
    if (n < 0 || (size_t)n >= cap)
        return CFG_ERR_IO;
    return CFG_OK;
}

cfg_status_t cfg_ensure_data(const char *child)
{
    char dir[CFG_PATH_MAX];
    CFG_TRY(cfg_data_dir(dir, sizeof(dir)));
    CFG_TRY(cfg_ensure_dir(dir));
    if (child == NULL || child[0] == '\0')
        return CFG_OK;
    char sub[CFG_PATH_MAX];
    CFG_TRY(cfg_data_subpath(sub, sizeof(sub), child));
    return cfg_ensure_dir(sub);
}

const char *cfg_provider_label(provider_id_t id)
{
    if ((unsigned)id >= (unsigned)PROVIDER_COUNT)
        return CFG_LABELS[PROVIDER_OPENAI];
    return CFG_LABELS[id];
}

static cfg_status_t cfg_validate(const cfg_t *cfg)
{
    if (cfg == NULL)
        return CFG_ERR_ARG;
    return CFG_OK;
}

static void cfg_set_defaults(cfg_t *cfg)
{
    assert(cfg != NULL);
    cfg->active = PROVIDER_OPENAI;
    cfg->chunk_ms = CFG_DEFAULT_CHUNK_MS;
    cfg->vad_rms = CFG_DEFAULT_VAD_RMS;
    cfg->device[0] = '\0';
    cfg->save_mp3 = false;
    cfg->custom_count = 1;
    cfg_fill_provider(&cfg->providers[PROVIDER_OPENAI],
                      CFG_LABELS[PROVIDER_OPENAI],
                      CFG_DEF_OPENAI_MODEL,
                      CFG_DEF_OPENAI_URL);
    cfg_fill_provider(&cfg->providers[PROVIDER_ANTHROPIC],
                      CFG_LABELS[PROVIDER_ANTHROPIC],
                      CFG_DEF_ANTH_MODEL,
                      CFG_DEF_ANTH_URL);
    cfg_fill_provider(&cfg->providers[PROVIDER_XAI],
                      CFG_LABELS[PROVIDER_XAI],
                      CFG_DEF_XAI_MODEL,
                      CFG_DEF_XAI_URL);
    cfg_fill_provider(&cfg->providers[PROVIDER_OPENROUTER],
                      CFG_LABELS[PROVIDER_OPENROUTER],
                      CFG_DEF_OR_MODEL,
                      CFG_DEF_OR_URL);
    {
        size_t i;
        for (i = 0; i < (size_t)PROVIDER_CUSTOM_SLOTS; i++) {
            provider_id_t id = (provider_id_t)(PROVIDER_CUSTOM_BASE + (int)i);
            cfg_fill_provider(&cfg->providers[id],
                              CFG_LABELS[id],
                              CFG_DEF_OPENAI_MODEL,
                              "");
        }
    }
}

static void cfg_copy_str(char *dst, size_t cap, const char *src)
{
    assert(dst != NULL);
    assert(cap > 0);
    if (src == NULL) {
        dst[0] = '\0';
        return;
    }
    size_t n = strlen(src);
    if (n >= cap)
        n = cap - 1;
    memcpy(dst, src, n);
    dst[n] = '\0';
}

static void cfg_fill_provider(cfg_provider_t *row,
                              const char *name,
                              const char *model,
                              const char *url)
{
    assert(row != NULL);
    memset(row, 0, sizeof(*row));
    cfg_copy_str(row->name, sizeof(row->name), name);
    cfg_copy_str(row->model, sizeof(row->model), model);
    cfg_copy_str(row->base_url, sizeof(row->base_url), url);
}

static cfg_status_t cfg_xdg_home(char *out, size_t cap)
{
#if defined(_WIN32) && !defined(__CYGWIN__)
    const char *appdata = getenv("APPDATA");
    if (appdata != NULL && appdata[0] != '\0') {
        cfg_copy_str(out, cap, appdata);
        return CFG_OK;
    }
#endif
    const char *xdg = getenv("XDG_CONFIG_HOME");
    if (xdg != NULL && xdg[0] != '\0') {
        cfg_copy_str(out, cap, xdg);
        return CFG_OK;
    }

    const char *home = getenv("HOME");
    if (home == NULL || home[0] == '\0')
        return CFG_ERR_IO;
    int n = snprintf(out, cap, "%s/%s", home, CFG_XDG_FALLBACK);
    if (n < 0 || (size_t)n >= cap)
        return CFG_ERR_IO;
    return CFG_OK;
}

static cfg_status_t cfg_data_home(char *out, size_t cap)
{
#if defined(_WIN32) && !defined(__CYGWIN__)
    const char *profile = getenv("USERPROFILE");
    if (profile != NULL && profile[0] != '\0') {
        cfg_copy_str(out, cap, profile);
        return CFG_OK;
    }
#endif
    const char *override = getenv("EVEDROP_DATA_HOME");
    if (override != NULL && override[0] != '\0') {
        cfg_copy_str(out, cap, override);
        return CFG_OK;
    }
    const char *home = getenv("HOME");
    if (home == NULL || home[0] == '\0')
        return CFG_ERR_IO;
    cfg_copy_str(out, cap, home);
    return CFG_OK;
}

static cfg_status_t cfg_ensure_dir(const char *dir)
{
    assert(dir != NULL);
    if (evedrop_mkdir(dir) == 0)
        return CFG_OK;
    if (errno == EEXIST)
        return CFG_OK;
    return CFG_ERR_IO;
}

static cfg_status_t cfg_read_file(char **out_text, const char *path)
{
    assert(out_text != NULL);
    assert(path != NULL);

    FILE *fp = NULL;
    long sz = 0;
    cfg_status_t st = cfg_open_size(&fp, &sz, path);
    if (st != CFG_OK)
        return st;

    st = cfg_slurp_fp(out_text, fp, sz);
    fclose(fp);
    return st;
}

static cfg_status_t cfg_open_size(FILE **out_fp, long *out_sz, const char *path)
{
    assert(out_fp != NULL);
    assert(out_sz != NULL);
    assert(path != NULL);

    FILE *fp = fopen(path, "rb");
    if (fp == NULL)
        return CFG_ERR_IO;
    if (fseek(fp, 0, SEEK_END) != 0) {
        fclose(fp);
        return CFG_ERR_IO;
    }

    long sz = ftell(fp);
    if (sz < 0 || sz > CFG_FILE_MAX) {
        fclose(fp);
        return CFG_ERR_IO;
    }
    if (fseek(fp, 0, SEEK_SET) != 0) {
        fclose(fp);
        return CFG_ERR_IO;
    }

    *out_fp = fp;
    *out_sz = sz;
    return CFG_OK;
}

static cfg_status_t cfg_slurp_fp(char **out_text, FILE *fp, long sz)
{
    assert(out_text != NULL);
    assert(fp != NULL);

    char *buf = malloc((size_t)sz + 1);
    if (buf == NULL)
        return CFG_ERR_ALLOC;
    if (fread(buf, 1, (size_t)sz, fp) != (size_t)sz) {
        free(buf);
        return CFG_ERR_IO;
    }
    buf[sz] = '\0';
    *out_text = buf;
    return CFG_OK;
}

static cfg_status_t cfg_write_file(const char *path, const char *text)
{
    assert(path != NULL);
    assert(text != NULL);

#if defined(_WIN32) && !defined(__CYGWIN__)
    FILE *fp = fopen(path, "wb");
    if (fp == NULL)
        return CFG_ERR_IO;
    size_t len = strlen(text);
    size_t n = fwrite(text, 1, len, fp);
    int err = fclose(fp);
    if (n != len || err != 0)
        return CFG_ERR_IO;
    return CFG_OK;
#else
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, CFG_FILE_MODE);
    if (fd < 0)
        return CFG_ERR_IO;

    size_t len = strlen(text);
    ssize_t n = write(fd, text, len);
    int err = close(fd);
    if (n < 0 || (size_t)n != len || err != 0) {
        unlink(path);
        return CFG_ERR_IO;
    }
    return CFG_OK;
#endif
}

static cfg_status_t cfg_parse_json(cfg_t *cfg, const char *text)
{
    assert(cfg != NULL);
    assert(text != NULL);

    cJSON *root = cJSON_Parse(text);
    if (root == NULL)
        return CFG_ERR_PARSE;
    cfg_apply_root(cfg, root);
    cJSON_Delete(root);
    return CFG_OK;
}

static void cfg_apply_root(cfg_t *cfg, const cJSON *root)
{
    assert(cfg != NULL);
    assert(root != NULL);

    const cJSON *active = cJSON_GetObjectItemCaseSensitive(root, CFG_KEY_ACTIVE);
    if (cJSON_IsString(active) && active->valuestring != NULL)
        cfg->active = cfg_id_from_label(active->valuestring);

    cfg_copy_json_str(cfg->device, sizeof(cfg->device), root, CFG_KEY_DEVICE);

    const cJSON *chunk = cJSON_GetObjectItemCaseSensitive(root, CFG_KEY_CHUNK);
    if (cJSON_IsNumber(chunk))
        cfg->chunk_ms = cfg_clamp_chunk((uint32_t)chunk->valuedouble);

    const cJSON *vad = cJSON_GetObjectItemCaseSensitive(root, CFG_KEY_VAD);
    if (cJSON_IsNumber(vad))
        cfg->vad_rms = cfg_clamp_vad((uint32_t)vad->valuedouble);

    const cJSON *mp3 = cJSON_GetObjectItemCaseSensitive(root, CFG_KEY_SAVE_MP3);
    if (cJSON_IsBool(mp3))
        cfg->save_mp3 = cJSON_IsTrue(mp3);

    const cJSON *extra = cJSON_GetObjectItemCaseSensitive(root, CFG_KEY_CUSTOM_N);
    if (cJSON_IsNumber(extra)) {
        uint32_t n = (uint32_t)extra->valuedouble;
        if (n < 1)
            n = 1;
        if (n > (uint32_t)PROVIDER_CUSTOM_SLOTS)
            n = (uint32_t)PROVIDER_CUSTOM_SLOTS;
        cfg->custom_count = n;
    }

    const cJSON *group = cJSON_GetObjectItemCaseSensitive(root, CFG_KEY_PROVIDERS);
    if (!cJSON_IsObject(group))
        return;

    size_t i;
    for (i = 0; i < (size_t)PROVIDER_COUNT; i++) {
        const cJSON *row = cJSON_GetObjectItemCaseSensitive(group, CFG_LABELS[i]);
        cfg_apply_provider(&cfg->providers[i], row);
    }
}

static void cfg_apply_provider(cfg_provider_t *row, const cJSON *obj)
{
    assert(row != NULL);
    if (!cJSON_IsObject(obj))
        return;
    cfg_copy_json_str(row->api_key, sizeof(row->api_key), obj, CFG_KEY_API_KEY);
    cfg_copy_json_str(row->model, sizeof(row->model), obj, CFG_KEY_MODEL);
    cfg_copy_json_str(row->base_url, sizeof(row->base_url), obj, CFG_KEY_BASE_URL);
}

static void cfg_copy_json_str(char *dst, size_t cap, const cJSON *obj, const char *key)
{
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(obj, key);
    if (cJSON_IsString(item) && item->valuestring != NULL)
        cfg_copy_str(dst, cap, item->valuestring);
}

static cfg_status_t cfg_build_json(char **out_text, const cfg_t *cfg)
{
    assert(out_text != NULL);
    assert(cfg != NULL);

    cJSON *root = cJSON_CreateObject();
    cJSON *group = cJSON_CreateObject();
    if (root == NULL || group == NULL) {
        cJSON_Delete(root);
        cJSON_Delete(group);
        return CFG_ERR_ALLOC;
    }

    cJSON_AddStringToObject(root, CFG_KEY_ACTIVE, cfg_provider_label(cfg->active));
    cJSON_AddStringToObject(root, CFG_KEY_DEVICE, cfg->device);
    cJSON_AddNumberToObject(root, CFG_KEY_CHUNK, cfg->chunk_ms);
    cJSON_AddNumberToObject(root, CFG_KEY_VAD, cfg->vad_rms);
    cJSON_AddBoolToObject(root, CFG_KEY_SAVE_MP3, cfg->save_mp3);
    cJSON_AddNumberToObject(root, CFG_KEY_CUSTOM_N, cfg->custom_count);
    cJSON_AddItemToObject(root, CFG_KEY_PROVIDERS, group);

    size_t i;
    for (i = 0; i < (size_t)PROVIDER_COUNT; i++) {
        const cfg_provider_t *row = &cfg->providers[i];
        cJSON *obj = cJSON_CreateObject();
        if (obj == NULL) {
            cJSON_Delete(root);
            return CFG_ERR_ALLOC;
        }
        cJSON_AddStringToObject(obj, CFG_KEY_API_KEY, "");
        cJSON_AddStringToObject(obj, CFG_KEY_MODEL, row->model);
        cJSON_AddStringToObject(obj, CFG_KEY_BASE_URL, row->base_url);
        cJSON_AddItemToObject(group, row->name, obj);
    }

    char *printed = cJSON_Print(root);
    cJSON_Delete(root);
    if (printed == NULL)
        return CFG_ERR_ALLOC;
    *out_text = printed;
    return CFG_OK;
}

static provider_id_t cfg_id_from_label(const char *label)
{
    size_t i;
    for (i = 0; i < (size_t)PROVIDER_COUNT; i++) {
        if (strcmp(label, CFG_LABELS[i]) == 0)
            return (provider_id_t)i;
    }
    return PROVIDER_OPENAI;
}

static uint32_t cfg_clamp_chunk(uint32_t value)
{
    if (value < (uint32_t)CFG_MIN_CHUNK_MS)
        return CFG_MIN_CHUNK_MS;
    if (value > (uint32_t)CFG_MAX_CHUNK_MS)
        return CFG_MAX_CHUNK_MS;
    return value;
}

static uint32_t cfg_clamp_vad(uint32_t value)
{
    if (value > (uint32_t)CFG_MAX_VAD_RMS)
        return CFG_MAX_VAD_RMS;
    return value;
}

static void cfg_load_secrets(cfg_t *cfg)
{
    size_t i;
    for (i = 0; i < (size_t)PROVIDER_COUNT; i++) {
        char secret[CFG_KEY_MAX];
        if (kc_load(secret, sizeof(secret), cfg->providers[i].name) != KC_OK)
            continue;
        cfg_copy_str(cfg->providers[i].api_key, sizeof(cfg->providers[i].api_key),
                     secret);
    }
}

static void cfg_save_secrets(const cfg_t *cfg)
{
    size_t i;
    for (i = 0; i < (size_t)PROVIDER_COUNT; i++) {
        const char *slot = cfg->providers[i].name;
        const char *key = cfg->providers[i].api_key;
        if (key[0] == '\0')
            (void)kc_delete(slot);
        else
            (void)kc_store(slot, key);
    }
}
