#define _POSIX_C_SOURCE 200809L
#define _DEFAULT_SOURCE

/* provider_manager.c: owns BYOK provider dispatch and curl workers. */

#ifdef HAVE_CONFIG_H
#include "evedrop-autoconf.h"
#endif

#include <assert.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef HAVE_LIBCURL
#include <curl/curl.h>
#endif

#if defined(HAVE_CJSON_CJSON_H)
#include <cjson/cJSON.h>
#elif defined(HAVE_CJSON_H)
#include <cJSON.h>
#else
#include "cJSON.h"
#endif

#include "base64.h"
#include "provider_manager.h"

enum {
    PROV_URL_MAX     = 384,
    PROV_AUTH_MAX    = 320,
    PROV_HEADER_MAX  = 384,
    PROV_MEM_INIT    = 4096,
    PROV_ANTH_TOKENS = 1024
};

#define PROV_USER_AGENT      "evedrop/0.1.0"
#define PROV_PATH_TRANSCRIBE "/audio/transcriptions"
#define PROV_PATH_STT        "/stt"
#define PROV_PATH_MESSAGES   "/v1/messages"
#define PROV_ANTH_VERSION    "2023-06-01"
#define PROV_ANTH_PROMPT     "Transcribe the audio verbatim. Return only the transcript text."
#define PROV_MIME_WAV        "audio/wav"
#define PROV_FILE_NAME       "chunk.wav"
#define PROV_FIELD_FILE      "file"
#define PROV_FIELD_MODEL     "model"
#define PROV_JSON_TEXT       "text"
#define PROV_JSON_CONTENT    "content"
#define PROV_JSON_TYPE       "type"
#define PROV_TYPE_TEXT       "text"

#define PROV_TRY(expr)                      \
    do {                                    \
        prov_status_t prov_try_s_ = (expr); \
        if (prov_try_s_ != PROV_OK)         \
            return prov_try_s_;             \
    } while (0)

typedef struct {
    char  *buf;
    size_t len;
    size_t cap;
} prov_membuf_t;

typedef struct {
    cfg_provider_t provider;
    provider_id_t  id;
    wav_blob_t     wav;
    prov_done_fn   done;
    void          *user;
    bool           occupied;
} prov_job_t;

struct prov {
    pthread_mutex_t lock;
    pthread_cond_t  cv;
    pthread_t       workers[PROV_WORKERS];
    size_t          worker_n;
    bool            alive;
    prov_job_t      jobs[PROV_QUEUE_CAP];
    size_t          job_r;
    size_t          job_n;
};

typedef prov_status_t (*prov_send_fn)(prov_result_t *out, const prov_job_spec_t *spec);

/* Rejects a NULL manager. */
static prov_status_t prov_validate_ctx(const prov_t *ctx);

/* Rejects a NULL or incomplete request. */
static prov_status_t prov_validate_req(const prov_request_t *req);

/* Rejects a NULL spec or missing wav/provider. */
static prov_status_t prov_validate_spec(const prov_job_spec_t *spec);

/* Copies req onto the queue. Fails with PROV_ERR_BUSY when full. */
static prov_status_t prov_job_push(prov_t *ctx, const prov_request_t *req);

/* Pops one job. Fails with PROV_ERR_EMPTY-equivalent PROV_ERR_BUSY. */
static prov_status_t prov_job_pop(prov_t *ctx, prov_job_t *out);

/* Worker pump. Intentionally loops while ctx->alive. */
static void *prov_worker_main(void *arg);

/* Dispatches to the provider table. */
static prov_status_t prov_dispatch(prov_result_t *out, const prov_job_spec_t *spec);

static prov_status_t prov_send_openai(prov_result_t *out, const prov_job_spec_t *spec);
static prov_status_t prov_send_xai(prov_result_t *out, const prov_job_spec_t *spec);
static prov_status_t prov_send_openrouter(prov_result_t *out, const prov_job_spec_t *spec);
static prov_status_t prov_send_anthropic(prov_result_t *out, const prov_job_spec_t *spec);

/* Copies msg into out->errmsg, always NUL-terminated. */
static void prov_set_err(prov_result_t *out, const char *msg);

#ifdef HAVE_LIBCURL
/* Joins base + path into out, stripping a trailing slash on base. */
static prov_status_t prov_join_url(char *out, size_t cap, const char *base, const char *path);

/* Parses a top-level JSON "text" field. */
static prov_status_t prov_parse_text(prov_result_t *out, const char *json);

/* Parses Anthropic messages content[0].text. */
static prov_status_t prov_parse_anthropic(prov_result_t *out, const char *json);

/* Builds the Anthropic messages body. Caller frees. */
static prov_status_t prov_build_anth_json(char **out_text, const prov_job_spec_t *spec);

static cJSON *prov_anth_source(const char *b64);
static cJSON *prov_anth_message(cJSON *source);
#endif

#ifdef HAVE_LIBCURL
/* Multipart file+model POST. */
static prov_status_t prov_curl_multipart(prov_result_t *out, const prov_job_spec_t *spec, const char *url);

/* JSON POST with Anthropic headers. */
static prov_status_t prov_curl_json(prov_result_t *out,
                                    const char *url,
                                    const char *api_key,
                                    const char *json);

/* curl write callback. Frozen libcurl signature. */
static size_t prov_write_cb(char *ptr, size_t size, size_t nmemb, void *user);

static prov_status_t prov_membuf_init(prov_membuf_t *buf);
static void prov_membuf_deinit(prov_membuf_t *buf);
static prov_status_t prov_status_from_http(long code);

/* Attaches file and model parts to mime. */
static void prov_mime_attach_wav(curl_mime *mime, const prov_job_spec_t *spec);

/* Applies common curl options for a POST. */
static void prov_curl_setup(CURL *curl,
                            const char *url,
                            struct curl_slist *hdrs,
                            prov_membuf_t *body);
#endif

static const prov_send_fn PROV_SEND_BUILTIN[] = {
    [PROVIDER_OPENAI]     = prov_send_openai,
    [PROVIDER_ANTHROPIC]  = prov_send_anthropic,
    [PROVIDER_XAI]        = prov_send_xai,
    [PROVIDER_OPENROUTER] = prov_send_openrouter
};

static prov_send_fn prov_sender_for(provider_id_t id)
{
    if ((unsigned)id < (unsigned)PROVIDER_CUSTOM_BASE)
        return PROV_SEND_BUILTIN[id];
    return prov_send_openai;
}

prov_status_t prov_create(prov_t **out)
{
    if (out == NULL)
        return PROV_ERR_ARG;

    prov_t *ctx = calloc(1, sizeof(*ctx));
    if (ctx == NULL)
        return PROV_ERR_ALLOC;
    if (pthread_mutex_init(&ctx->lock, NULL) != 0) {
        free(ctx);
        return PROV_ERR_ALLOC;
    }
    if (pthread_cond_init(&ctx->cv, NULL) != 0) {
        pthread_mutex_destroy(&ctx->lock);
        free(ctx);
        return PROV_ERR_ALLOC;
    }

#ifdef HAVE_LIBCURL
    curl_global_init(CURL_GLOBAL_DEFAULT);
#endif

    ctx->alive = true;
    size_t i;
    for (i = 0; i < (size_t)PROV_WORKERS; i++) {
        if (pthread_create(&ctx->workers[i], NULL, prov_worker_main, ctx) != 0)
            break;
        ctx->worker_n++;
    }
    if (ctx->worker_n == 0) {
        prov_destroy(ctx);
        return PROV_ERR_ALLOC;
    }
    *out = ctx;
    return PROV_OK;
}

void prov_destroy(prov_t *ctx)
{
    if (ctx == NULL)
        return;

    pthread_mutex_lock(&ctx->lock);
    ctx->alive = false;
    pthread_cond_broadcast(&ctx->cv);
    pthread_mutex_unlock(&ctx->lock);

    size_t i;
    for (i = 0; i < ctx->worker_n; i++)
        pthread_join(ctx->workers[i], NULL);

    for (i = 0; i < (size_t)PROV_QUEUE_CAP; i++)
        wav_blob_deinit(&ctx->jobs[i].wav);

    pthread_cond_destroy(&ctx->cv);
    pthread_mutex_destroy(&ctx->lock);
    free(ctx);
}

prov_status_t prov_submit(prov_t *ctx, const prov_request_t *req)
{
    PROV_TRY(prov_validate_ctx(ctx));
    PROV_TRY(prov_validate_req(req));
    return prov_job_push(ctx, req);
}

prov_status_t prov_transcribe(prov_result_t *out, const prov_job_spec_t *spec)
{
    if (out == NULL)
        return PROV_ERR_ARG;
    memset(out, 0, sizeof(*out));
    PROV_TRY(prov_validate_spec(spec));
    return prov_dispatch(out, spec);
}

static prov_status_t prov_validate_ctx(const prov_t *ctx)
{
    if (ctx == NULL)
        return PROV_ERR_ARG;
    return PROV_OK;
}

static prov_status_t prov_validate_req(const prov_request_t *req)
{
    if (req == NULL || req->cfg == NULL || req->wav == NULL || req->done == NULL)
        return PROV_ERR_ARG;
    if (req->wav->bytes == NULL || req->wav->len == 0)
        return PROV_ERR_ARG;
    return PROV_OK;
}

static prov_status_t prov_validate_spec(const prov_job_spec_t *spec)
{
    if (spec == NULL || spec->provider == NULL || spec->wav == NULL)
        return PROV_ERR_ARG;
    if (spec->wav->bytes == NULL || spec->wav->len == 0)
        return PROV_ERR_ARG;
    if ((unsigned)spec->id >= (unsigned)PROVIDER_COUNT)
        return PROV_ERR_ARG;
    return PROV_OK;
}

static prov_status_t prov_job_push(prov_t *ctx, const prov_request_t *req)
{
    assert(ctx != NULL);
    assert(req != NULL);

    wav_blob_t copy = {0};
    copy.bytes = malloc(req->wav->len);
    if (copy.bytes == NULL)
        return PROV_ERR_ALLOC;
    memcpy(copy.bytes, req->wav->bytes, req->wav->len);
    copy.len = req->wav->len;
    copy.cap = req->wav->len;

    pthread_mutex_lock(&ctx->lock);
    if (ctx->job_n == (size_t)PROV_QUEUE_CAP) {
        pthread_mutex_unlock(&ctx->lock);
        wav_blob_deinit(&copy);
        return PROV_ERR_BUSY;
    }

    size_t w = (ctx->job_r + ctx->job_n) % (size_t)PROV_QUEUE_CAP;
    ctx->jobs[w] = (prov_job_t){
        .provider = req->cfg->providers[req->cfg->active],
        .id = req->cfg->active,
        .wav = copy,
        .done = req->done,
        .user = req->user,
        .occupied = true
    };
    ctx->job_n++;
    pthread_cond_signal(&ctx->cv);
    pthread_mutex_unlock(&ctx->lock);
    return PROV_OK;
}

static prov_status_t prov_job_pop(prov_t *ctx, prov_job_t *out)
{
    assert(ctx != NULL);
    assert(out != NULL);

    pthread_mutex_lock(&ctx->lock);
    while (ctx->alive && ctx->job_n == 0)
        pthread_cond_wait(&ctx->cv, &ctx->lock);
    if (!ctx->alive) {
        pthread_mutex_unlock(&ctx->lock);
        return PROV_ERR_BUSY;
    }

    *out = ctx->jobs[ctx->job_r];
    memset(&ctx->jobs[ctx->job_r], 0, sizeof(ctx->jobs[0]));
    ctx->job_r = (ctx->job_r + 1) % (size_t)PROV_QUEUE_CAP;
    ctx->job_n--;
    pthread_mutex_unlock(&ctx->lock);
    return PROV_OK;
}

static void *prov_worker_main(void *arg)
{
    prov_t *ctx = arg;

    /* Intentionally nonterminating while ctx->alive: provider worker pump. */
    for (;;) {
        prov_job_t job = {0};
        if (prov_job_pop(ctx, &job) != PROV_OK)
            break;

        prov_result_t result = {0};
        prov_job_spec_t spec = {
            .provider = &job.provider,
            .id = job.id,
            .wav = &job.wav
        };
        prov_status_t st = prov_dispatch(&result, &spec);
        job.done(job.user, st, &result);
        wav_blob_deinit(&job.wav);
    }
    return NULL;
}

static prov_status_t prov_dispatch(prov_result_t *out, const prov_job_spec_t *spec)
{
    assert(out != NULL);
    assert(spec != NULL);
    return prov_sender_for(spec->id)(out, spec);
}

#ifdef HAVE_LIBCURL

static prov_status_t prov_join_url(char *out, size_t cap, const char *base, const char *path)
{
    if (out == NULL || cap == 0 || base == NULL || path == NULL)
        return PROV_ERR_ARG;

    size_t blen = strlen(base);
    while (blen > 0 && base[blen - 1] == '/')
        blen--;

    int n = snprintf(out, cap, "%.*s%s", (int)blen, base, path);
    if (n < 0 || (size_t)n >= cap)
        return PROV_ERR_ARG;
    return PROV_OK;
}

#endif /* HAVE_LIBCURL */

static void prov_set_err(prov_result_t *out, const char *msg)
{
    assert(out != NULL);
    if (msg == NULL)
        msg = "";
    strncpy(out->errmsg, msg, sizeof(out->errmsg) - 1);
    out->errmsg[sizeof(out->errmsg) - 1] = '\0';
}

#ifdef HAVE_LIBCURL

static prov_status_t prov_parse_text(prov_result_t *out, const char *json)
{
    assert(out != NULL);
    if (json == NULL)
        return PROV_ERR_PARSE;

    cJSON *root = cJSON_Parse(json);
    if (root == NULL)
        return PROV_ERR_PARSE;

    const cJSON *text = cJSON_GetObjectItemCaseSensitive(root, PROV_JSON_TEXT);
    if (!cJSON_IsString(text) || text->valuestring == NULL) {
        cJSON_Delete(root);
        return PROV_ERR_PARSE;
    }
    strncpy(out->text, text->valuestring, sizeof(out->text) - 1);
    out->text[sizeof(out->text) - 1] = '\0';
    cJSON_Delete(root);
    return PROV_OK;
}

static prov_status_t prov_parse_anthropic(prov_result_t *out, const char *json)
{
    assert(out != NULL);
    if (json == NULL)
        return PROV_ERR_PARSE;

    cJSON *root = cJSON_Parse(json);
    if (root == NULL)
        return PROV_ERR_PARSE;

    const cJSON *content = cJSON_GetObjectItemCaseSensitive(root, PROV_JSON_CONTENT);
    const cJSON *first = cJSON_IsArray(content) ? cJSON_GetArrayItem(content, 0) : NULL;
    const cJSON *text = first ? cJSON_GetObjectItemCaseSensitive(first, PROV_JSON_TEXT) : NULL;
    if (!cJSON_IsString(text) || text->valuestring == NULL) {
        cJSON_Delete(root);
        return PROV_ERR_PARSE;
    }
    strncpy(out->text, text->valuestring, sizeof(out->text) - 1);
    out->text[sizeof(out->text) - 1] = '\0';
    cJSON_Delete(root);
    return PROV_OK;
}

static cJSON *prov_anth_source(const char *b64)
{
    cJSON *audio = cJSON_CreateObject();
    cJSON *source = cJSON_CreateObject();
    if (audio == NULL || source == NULL) {
        cJSON_Delete(audio);
        cJSON_Delete(source);
        return NULL;
    }
    cJSON_AddStringToObject(source, "type", "base64");
    cJSON_AddStringToObject(source, "media_type", PROV_MIME_WAV);
    cJSON_AddStringToObject(source, "data", b64);
    cJSON_AddStringToObject(audio, "type", "audio");
    cJSON_AddItemToObject(audio, "source", source);
    return audio;
}

static cJSON *prov_anth_message(cJSON *audio)
{
    cJSON *msg = cJSON_CreateObject();
    cJSON *content = cJSON_CreateArray();
    cJSON *text = cJSON_CreateObject();
    if (msg == NULL || content == NULL || text == NULL) {
        cJSON_Delete(msg);
        cJSON_Delete(content);
        cJSON_Delete(text);
        cJSON_Delete(audio);
        return NULL;
    }
    cJSON_AddStringToObject(text, "type", PROV_TYPE_TEXT);
    cJSON_AddStringToObject(text, PROV_JSON_TEXT, PROV_ANTH_PROMPT);
    cJSON_AddItemToArray(content, audio);
    cJSON_AddItemToArray(content, text);
    cJSON_AddStringToObject(msg, "role", "user");
    cJSON_AddItemToObject(msg, PROV_JSON_CONTENT, content);
    return msg;
}

static prov_status_t prov_build_anth_json(char **out_text, const prov_job_spec_t *spec)
{
    assert(out_text != NULL);
    assert(spec != NULL);

    char *b64 = NULL;
    if (b64_encode(&b64, spec->wav->bytes, spec->wav->len) != B64_OK)
        return PROV_ERR_ALLOC;

    cJSON *audio = prov_anth_source(b64);
    free(b64);
    if (audio == NULL)
        return PROV_ERR_ALLOC;

    cJSON *msg = prov_anth_message(audio);
    if (msg == NULL)
        return PROV_ERR_ALLOC;

    cJSON *root = cJSON_CreateObject();
    cJSON *msgs = cJSON_CreateArray();
    if (root == NULL || msgs == NULL) {
        cJSON_Delete(root);
        cJSON_Delete(msgs);
        cJSON_Delete(msg);
        return PROV_ERR_ALLOC;
    }
    cJSON_AddItemToArray(msgs, msg);
    cJSON_AddStringToObject(root, "model", spec->provider->model);
    cJSON_AddNumberToObject(root, "max_tokens", PROV_ANTH_TOKENS);
    cJSON_AddItemToObject(root, "messages", msgs);

    char *printed = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    if (printed == NULL)
        return PROV_ERR_ALLOC;
    *out_text = printed;
    return PROV_OK;
}

#endif /* HAVE_LIBCURL */

#ifndef HAVE_LIBCURL

static prov_status_t prov_send_openai(prov_result_t *out, const prov_job_spec_t *spec)
{
    (void)spec;
    prov_set_err(out, "libcurl was not enabled at build time");
    return PROV_ERR_NET;
}

static prov_status_t prov_send_xai(prov_result_t *out, const prov_job_spec_t *spec)
{
    return prov_send_openai(out, spec);
}

static prov_status_t prov_send_openrouter(prov_result_t *out, const prov_job_spec_t *spec)
{
    return prov_send_openai(out, spec);
}

static prov_status_t prov_send_anthropic(prov_result_t *out, const prov_job_spec_t *spec)
{
    return prov_send_openai(out, spec);
}

#else /* HAVE_LIBCURL */

static prov_status_t prov_send_openai(prov_result_t *out, const prov_job_spec_t *spec)
{
    char url[PROV_URL_MAX];
    PROV_TRY(prov_join_url(url, sizeof(url), spec->provider->base_url, PROV_PATH_TRANSCRIBE));
    return prov_curl_multipart(out, spec, url);
}

static prov_status_t prov_send_xai(prov_result_t *out, const prov_job_spec_t *spec)
{
    char url[PROV_URL_MAX];
    PROV_TRY(prov_join_url(url, sizeof(url), spec->provider->base_url, PROV_PATH_STT));
    return prov_curl_multipart(out, spec, url);
}

static prov_status_t prov_send_openrouter(prov_result_t *out, const prov_job_spec_t *spec)
{
    return prov_send_openai(out, spec);
}

static prov_status_t prov_send_anthropic(prov_result_t *out, const prov_job_spec_t *spec)
{
    char url[PROV_URL_MAX];
    PROV_TRY(prov_join_url(url, sizeof(url), spec->provider->base_url, PROV_PATH_MESSAGES));

    char *json = NULL;
    PROV_TRY(prov_build_anth_json(&json, spec));
    prov_status_t st = prov_curl_json(out, url, spec->provider->api_key, json);
    free(json);
    if (st != PROV_OK)
        return st;
    return prov_parse_anthropic(out, out->text[0] ? out->text : out->errmsg);
}

static prov_status_t prov_membuf_init(prov_membuf_t *buf)
{
    assert(buf != NULL);
    buf->buf = malloc(PROV_MEM_INIT);
    if (buf->buf == NULL)
        return PROV_ERR_ALLOC;
    buf->buf[0] = '\0';
    buf->len = 0;
    buf->cap = PROV_MEM_INIT;
    return PROV_OK;
}

static void prov_membuf_deinit(prov_membuf_t *buf)
{
    if (buf == NULL)
        return;
    free(buf->buf);
    buf->buf = NULL;
    buf->len = 0;
    buf->cap = 0;
}

/* Deviation: libcurl CURLOPT_WRITEFUNCTION signature is frozen. */
static size_t prov_write_cb(char *ptr, size_t size, size_t nmemb, void *user)
{
    prov_membuf_t *buf = user;
    size_t nbytes = size * nmemb;
    if (buf->len + nbytes + 1 > buf->cap) {
        size_t ncap = buf->cap * 2;
        if (ncap < buf->len + nbytes + 1)
            ncap = buf->len + nbytes + 1;
        char *nbuf = realloc(buf->buf, ncap);
        if (nbuf == NULL)
            return 0;
        buf->buf = nbuf;
        buf->cap = ncap;
    }
    memcpy(buf->buf + buf->len, ptr, nbytes);
    buf->len += nbytes;
    buf->buf[buf->len] = '\0';
    return nbytes;
}

static prov_status_t prov_status_from_http(long code)
{
    if (code >= 200 && code < 300)
        return PROV_OK;
    if (code == 401 || code == 403)
        return PROV_ERR_AUTH;
    return PROV_ERR_HTTP;
}

static void prov_mime_attach_wav(curl_mime *mime, const prov_job_spec_t *spec)
{
    assert(mime != NULL);
    assert(spec != NULL);

    curl_mimepart *file = curl_mime_addpart(mime);
    curl_mime_name(file, PROV_FIELD_FILE);
    curl_mime_filename(file, PROV_FILE_NAME);
    curl_mime_type(file, PROV_MIME_WAV);
    curl_mime_data(file, (const char *)spec->wav->bytes, spec->wav->len);

    curl_mimepart *model = curl_mime_addpart(mime);
    curl_mime_name(model, PROV_FIELD_MODEL);
    curl_mime_data(model, spec->provider->model, CURL_ZERO_TERMINATED);
}

static void prov_curl_setup(CURL *curl,
                            const char *url,
                            struct curl_slist *hdrs,
                            prov_membuf_t *body)
{
    assert(curl != NULL);
    curl_easy_setopt(curl, CURLOPT_URL, url);
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, hdrs);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, prov_write_cb);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, body);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, (long)PROV_TIMEOUT_S);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, PROV_USER_AGENT);
}

static prov_status_t prov_take_body(prov_result_t *out, CURLcode rc, prov_membuf_t *body)
{
    assert(out != NULL);
    assert(body != NULL);

    if (rc != CURLE_OK) {
        prov_set_err(out, curl_easy_strerror(rc));
        return PROV_ERR_NET;
    }

    prov_status_t st = prov_status_from_http(out->http_code);
    if (st != PROV_OK) {
        prov_set_err(out, body->buf);
        return st;
    }
    strncpy(out->text, body->buf, sizeof(out->text) - 1);
    out->text[sizeof(out->text) - 1] = '\0';
    return PROV_OK;
}

static prov_status_t prov_curl_multipart(prov_result_t *out,
                                         const prov_job_spec_t *spec,
                                         const char *url)
{
    assert(out != NULL);
    assert(spec != NULL);
    assert(url != NULL);

    CURL *curl = curl_easy_init();
    if (curl == NULL)
        return PROV_ERR_NET;

    curl_mime *mime = curl_mime_init(curl);
    prov_mime_attach_wav(mime, spec);

    char auth[PROV_AUTH_MAX];
    snprintf(auth, sizeof(auth), "Authorization: Bearer %s", spec->provider->api_key);
    struct curl_slist *hdrs = curl_slist_append(NULL, auth);

    prov_membuf_t body = {0};
    if (prov_membuf_init(&body) != PROV_OK) {
        curl_slist_free_all(hdrs);
        curl_mime_free(mime);
        curl_easy_cleanup(curl);
        return PROV_ERR_ALLOC;
    }

    prov_curl_setup(curl, url, hdrs, &body);
    curl_easy_setopt(curl, CURLOPT_MIMEPOST, mime);
    CURLcode rc = curl_easy_perform(curl);
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &out->http_code);
    curl_slist_free_all(hdrs);
    curl_mime_free(mime);
    curl_easy_cleanup(curl);

    prov_status_t st = prov_take_body(out, rc, &body);
    if (st == PROV_OK)
        st = prov_parse_text(out, body.buf);
    prov_membuf_deinit(&body);
    return st;
}

static struct curl_slist *prov_anth_headers(const char *api_key)
{
    char keyhdr[PROV_HEADER_MAX];
    char verhdr[PROV_HEADER_MAX];
    snprintf(keyhdr, sizeof(keyhdr), "x-api-key: %s", api_key);
    snprintf(verhdr, sizeof(verhdr), "anthropic-version: %s", PROV_ANTH_VERSION);

    struct curl_slist *hdrs = NULL;
    hdrs = curl_slist_append(hdrs, "content-type: application/json");
    hdrs = curl_slist_append(hdrs, keyhdr);
    hdrs = curl_slist_append(hdrs, verhdr);
    return hdrs;
}

static prov_status_t prov_curl_json(prov_result_t *out,
                                    const char *url,
                                    const char *api_key,
                                    const char *json)
{
    assert(out != NULL);
    assert(url != NULL);
    assert(api_key != NULL);
    assert(json != NULL);

    CURL *curl = curl_easy_init();
    if (curl == NULL)
        return PROV_ERR_NET;

    struct curl_slist *hdrs = prov_anth_headers(api_key);
    prov_membuf_t body = {0};
    if (prov_membuf_init(&body) != PROV_OK) {
        curl_slist_free_all(hdrs);
        curl_easy_cleanup(curl);
        return PROV_ERR_ALLOC;
    }

    prov_curl_setup(curl, url, hdrs, &body);
    curl_easy_setopt(curl, CURLOPT_POSTFIELDS, json);
    CURLcode rc = curl_easy_perform(curl);
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &out->http_code);
    curl_slist_free_all(hdrs);
    curl_easy_cleanup(curl);

    prov_status_t st = prov_take_body(out, rc, &body);
    prov_membuf_deinit(&body);
    return st;
}

#endif /* HAVE_LIBCURL */
