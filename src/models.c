#if !defined(_WIN32)
#define _POSIX_C_SOURCE 200809L
#define _DEFAULT_SOURCE
#endif

/* models.c: lists models from an OpenAI-compatible /models endpoint. */

#ifdef HAVE_CONFIG_H
#include "evedrop-autoconf.h"
#endif

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef HAVE_LIBCURL
#include <curl/curl.h>
#endif

#include "cJSON.h"
#include "models.h"

enum { MOD_URL_MAX = 384, MOD_AUTH_MAX = 320, MOD_BODY_INIT = 4096 };

typedef struct {
    char  *buf;
    size_t len;
    size_t cap;
} mod_buf_t;

#ifdef HAVE_LIBCURL
static size_t mod_write_cb(char *ptr, size_t size, size_t nmemb, void *user);
static mod_status_t mod_buf_grow(mod_buf_t *b, size_t add);
static struct curl_slist *mod_headers(const cfg_provider_t *provider);
static mod_status_t mod_http_status(long http, CURLcode cr, const mod_buf_t *body);
#endif
static void mod_add_id(mod_list_t *out, const char *id);

mod_status_t mod_parse(mod_list_t *out, const char *json)
{
    if (out == NULL || json == NULL)
        return MOD_ERR_ARG;
    memset(out, 0, sizeof(*out));

    cJSON *root = cJSON_Parse(json);
    if (root == NULL)
        return MOD_ERR_PARSE;
    const cJSON *data = cJSON_GetObjectItemCaseSensitive(root, "data");
    if (!cJSON_IsArray(data)) {
        cJSON_Delete(root);
        return MOD_ERR_PARSE;
    }
    const cJSON *item = NULL;
    cJSON_ArrayForEach(item, data) {
        const cJSON *id = cJSON_GetObjectItemCaseSensitive(item, "id");
        if (cJSON_IsString(id) && id->valuestring != NULL)
            mod_add_id(out, id->valuestring);
    }
    cJSON_Delete(root);
    return MOD_OK;
}

#ifdef HAVE_LIBCURL
mod_status_t mod_fetch(mod_list_t *out, const cfg_provider_t *provider)
{
    if (out == NULL || provider == NULL)
        return MOD_ERR_ARG;
    if (provider->api_key[0] == '\0' || provider->base_url[0] == '\0')
        return MOD_ERR_AUTH;

    char url[MOD_URL_MAX];
    const char *base = provider->base_url;
    size_t blen = strlen(base);
    const char *slash = (blen > 0 && base[blen - 1] == '/') ? "" : "/";
    if (snprintf(url, sizeof(url), "%s%smodels", base, slash) >= (int)sizeof(url))
        return MOD_ERR_ARG;

    mod_buf_t body = {0};
    CURL *curl = curl_easy_init();
    if (curl == NULL)
        return MOD_ERR_ALLOC;
    struct curl_slist *hdrs = mod_headers(provider);
    curl_easy_setopt(curl, CURLOPT_URL, url);
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, hdrs);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, mod_write_cb);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &body);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 30L);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, "evedrop/0.1.0");
    CURLcode cr = curl_easy_perform(curl);
    long http = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &http);
    curl_slist_free_all(hdrs);
    curl_easy_cleanup(curl);
    mod_status_t st = mod_http_status(http, cr, &body);
    if (st == MOD_OK)
        st = mod_parse(out, body.buf);
    free(body.buf);
    return st;
}

static struct curl_slist *mod_headers(const cfg_provider_t *provider)
{
    char auth[MOD_AUTH_MAX];
    snprintf(auth, sizeof(auth), "Authorization: Bearer %s", provider->api_key);
    struct curl_slist *hdrs = curl_slist_append(NULL, auth);
    hdrs = curl_slist_append(hdrs, "Accept: application/json");
    if (strcmp(provider->name, "anthropic") == 0) {
        char keyhdr[MOD_AUTH_MAX];
        snprintf(keyhdr, sizeof(keyhdr), "x-api-key: %s", provider->api_key);
        hdrs = curl_slist_append(hdrs, keyhdr);
        hdrs = curl_slist_append(hdrs, "anthropic-version: 2023-06-01");
    }
    return hdrs;
}

static mod_status_t mod_http_status(long http, CURLcode cr, const mod_buf_t *body)
{
    if (cr != CURLE_OK || body->buf == NULL)
        return MOD_ERR_NET;
    if (http == 401 || http == 403)
        return MOD_ERR_AUTH;
    if (http < 200 || http >= 300)
        return MOD_ERR_NET;
    return MOD_OK;
}
#else
mod_status_t mod_fetch(mod_list_t *out, const cfg_provider_t *provider)
{
    (void)out;
    (void)provider;
    return MOD_ERR_NET;
}
#endif

static void mod_add_id(mod_list_t *out, const char *id)
{
    if (out->count >= (size_t)MOD_MAX)
        return;
    strncpy(out->names[out->count], id, (size_t)MOD_NAME_MAX - 1);
    out->names[out->count][(size_t)MOD_NAME_MAX - 1] = '\0';
    out->count++;
}

#ifdef HAVE_LIBCURL
static size_t mod_write_cb(char *ptr, size_t size, size_t nmemb, void *user)
{
    mod_buf_t *b = user;
    size_t add = size * nmemb;
    if (mod_buf_grow(b, add) != MOD_OK)
        return 0;
    memcpy(b->buf + b->len, ptr, add);
    b->len += add;
    b->buf[b->len] = '\0';
    return add;
}

static mod_status_t mod_buf_grow(mod_buf_t *b, size_t add)
{
    size_t need = b->len + add + 1;
    if (need <= b->cap)
        return MOD_OK;
    size_t cap = b->cap == 0 ? (size_t)MOD_BODY_INIT : b->cap;
    while (cap < need)
        cap *= 2;
    char *p = realloc(b->buf, cap);
    if (p == NULL)
        return MOD_ERR_ALLOC;
    b->buf = p;
    b->cap = cap;
    return MOD_OK;
}
#endif
