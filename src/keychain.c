#if !defined(_WIN32)
#define _POSIX_C_SOURCE 200809L
#define _DEFAULT_SOURCE
#endif

/* keychain.c: OS secret store with a 0600 file fallback. */

#ifdef HAVE_CONFIG_H
#include "evedrop-autoconf.h"
#endif

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(_WIN32) && !defined(__CYGWIN__)
#include <windows.h>
#include <wincred.h>
#else
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

#ifdef HAVE_LIBSECRET
#include <libsecret/secret.h>
#endif

#include "cJSON.h"
#include "config.h"
#include "keychain.h"

#define KC_SCHEMA_NAME "ca.coldcanuk.evedrop"
#define KC_FILE_NAME   "keyring.json"
#define KC_FILE_MODE   0600

#ifdef HAVE_LIBSECRET
static const SecretSchema kc_schema = {
    .name = KC_SCHEMA_NAME,
    .flags = SECRET_SCHEMA_NONE,
    .attributes = {
        { "slot", SECRET_SCHEMA_ATTRIBUTE_STRING },
        { NULL, 0 }
    }
};
#endif

static kc_status_t kc_copy(char *dst, size_t cap, const char *src);
static kc_status_t kc_file_path(char *out, size_t cap);
static kc_status_t kc_file_load_root(cJSON **out);
static kc_status_t kc_file_store(const char *slot, const char *secret);
static kc_status_t kc_file_load(char *out, size_t cap, const char *slot);
static kc_status_t kc_file_delete(const char *slot);

kc_status_t kc_store(const char *slot, const char *secret)
{
    if (slot == NULL || slot[0] == '\0' || secret == NULL)
        return KC_ERR_ARG;
#ifdef HAVE_LIBSECRET
    GError *err = NULL;
    gboolean ok = secret_password_store_sync(&kc_schema, SECRET_COLLECTION_DEFAULT,
        "evedrop", secret, NULL, &err, "slot", slot, NULL);
    if (err != NULL)
        g_error_free(err);
    if (ok)
        return KC_OK;
#endif
#if defined(_WIN32) && !defined(__CYGWIN__)
    char target[128];
    snprintf(target, sizeof(target), "evedrop/%s", slot);
    CREDENTIALA cred = {0};
    cred.Type = CRED_TYPE_GENERIC;
    cred.TargetName = target;
    cred.CredentialBlobSize = (DWORD)strlen(secret);
    cred.CredentialBlob = (LPBYTE)(ULONG_PTR)secret;
    cred.Persist = CRED_PERSIST_LOCAL_MACHINE;
    if (CredWriteA(&cred, 0))
        return KC_OK;
#endif
    return kc_file_store(slot, secret);
}

kc_status_t kc_load(char *out, size_t cap, const char *slot)
{
    if (out == NULL || cap == 0 || slot == NULL || slot[0] == '\0')
        return KC_ERR_ARG;
    out[0] = '\0';
#ifdef HAVE_LIBSECRET
    GError *err = NULL;
    gchar *got = secret_password_lookup_sync(&kc_schema, NULL, &err, "slot", slot, NULL);
    if (err != NULL)
        g_error_free(err);
    if (got != NULL) {
        kc_status_t st = kc_copy(out, cap, got);
        secret_password_free(got);
        return st;
    }
#endif
#if defined(_WIN32) && !defined(__CYGWIN__)
    char target[128];
    snprintf(target, sizeof(target), "evedrop/%s", slot);
    PCREDENTIALA cred = NULL;
    if (CredReadA(target, CRED_TYPE_GENERIC, 0, &cred) && cred != NULL) {
        size_t n = cred->CredentialBlobSize;
        if (n >= cap)
            n = cap - 1;
        memcpy(out, cred->CredentialBlob, n);
        out[n] = '\0';
        CredFree(cred);
        return KC_OK;
    }
#endif
    return kc_file_load(out, cap, slot);
}

kc_status_t kc_delete(const char *slot)
{
    if (slot == NULL || slot[0] == '\0')
        return KC_ERR_ARG;
#ifdef HAVE_LIBSECRET
    GError *err = NULL;
    (void)secret_password_clear_sync(&kc_schema, NULL, &err, "slot", slot, NULL);
    if (err != NULL)
        g_error_free(err);
#endif
#if defined(_WIN32) && !defined(__CYGWIN__)
    char target[128];
    snprintf(target, sizeof(target), "evedrop/%s", slot);
    (void)CredDeleteA(target, CRED_TYPE_GENERIC, 0);
#endif
    return kc_file_delete(slot);
}

static kc_status_t kc_copy(char *dst, size_t cap, const char *src)
{
    if (dst == NULL || cap == 0)
        return KC_ERR_ARG;
    strncpy(dst, src != NULL ? src : "", cap - 1);
    dst[cap - 1] = '\0';
    return KC_OK;
}

static kc_status_t kc_file_path(char *out, size_t cap)
{
    char cfg[CFG_PATH_MAX];
    if (cfg_path(cfg, sizeof(cfg)) != CFG_OK)
        return KC_ERR_IO;
    char *slash = strrchr(cfg, '/');
#if defined(_WIN32)
    char *bslash = strrchr(cfg, '\\');
    if (bslash != NULL && (slash == NULL || bslash > slash))
        slash = bslash;
#endif
    if (slash == NULL)
        return KC_ERR_IO;
    slash[1] = '\0';
    int n = snprintf(out, cap, "%s%s", cfg, KC_FILE_NAME);
    if (n < 0 || (size_t)n >= cap)
        return KC_ERR_IO;
    return KC_OK;
}

static kc_status_t kc_file_load_root(cJSON **out)
{
    char path[CFG_PATH_MAX];
    if (kc_file_path(path, sizeof(path)) != KC_OK)
        return KC_ERR_IO;
    FILE *fp = fopen(path, "rb");
    if (fp == NULL) {
        *out = cJSON_CreateObject();
        return (*out != NULL) ? KC_OK : KC_ERR_ALLOC;
    }
    if (fseek(fp, 0, SEEK_END) != 0) {
        fclose(fp);
        return KC_ERR_IO;
    }
    long sz = ftell(fp);
    rewind(fp);
    if (sz < 0 || sz > 65536) {
        fclose(fp);
        return KC_ERR_IO;
    }
    char *buf = malloc((size_t)sz + 1);
    if (buf == NULL) {
        fclose(fp);
        return KC_ERR_ALLOC;
    }
    if (fread(buf, 1, (size_t)sz, fp) != (size_t)sz) {
        free(buf);
        fclose(fp);
        return KC_ERR_IO;
    }
    fclose(fp);
    buf[sz] = '\0';
    *out = cJSON_Parse(buf);
    free(buf);
    if (*out == NULL)
        *out = cJSON_CreateObject();
    return (*out != NULL) ? KC_OK : KC_ERR_ALLOC;
}

static kc_status_t kc_file_store(const char *slot, const char *secret)
{
    cJSON *root = NULL;
    kc_status_t st = kc_file_load_root(&root);
    if (st != KC_OK)
        return st;
    cJSON_DeleteItemFromObject(root, slot);
    cJSON_AddStringToObject(root, slot, secret);
    char *text = cJSON_Print(root);
    cJSON_Delete(root);
    if (text == NULL)
        return KC_ERR_ALLOC;

    char path[CFG_PATH_MAX];
    if (kc_file_path(path, sizeof(path)) != KC_OK) {
        free(text);
        return KC_ERR_IO;
    }
#if defined(_WIN32) && !defined(__CYGWIN__)
    FILE *fp = fopen(path, "wb");
    if (fp == NULL) {
        free(text);
        return KC_ERR_IO;
    }
    size_t len = strlen(text);
    size_t n = fwrite(text, 1, len, fp);
    int err = fclose(fp);
    free(text);
    return (n == len && err == 0) ? KC_OK : KC_ERR_IO;
#else
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, KC_FILE_MODE);
    if (fd < 0) {
        free(text);
        return KC_ERR_IO;
    }
    size_t len = strlen(text);
    ssize_t n = write(fd, text, len);
    int err = close(fd);
    free(text);
    if (n < 0 || (size_t)n != len || err != 0)
        return KC_ERR_IO;
    return KC_OK;
#endif
}

static kc_status_t kc_file_load(char *out, size_t cap, const char *slot)
{
    cJSON *root = NULL;
    kc_status_t st = kc_file_load_root(&root);
    if (st != KC_OK)
        return st;
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(root, slot);
    if (cJSON_IsString(item) && item->valuestring != NULL)
        st = kc_copy(out, cap, item->valuestring);
    else
        st = KC_ERR_MISS;
    cJSON_Delete(root);
    return st;
}

static kc_status_t kc_file_delete(const char *slot)
{
    cJSON *root = NULL;
    kc_status_t st = kc_file_load_root(&root);
    if (st != KC_OK)
        return st;
    cJSON_DeleteItemFromObject(root, slot);
    char *text = cJSON_Print(root);
    cJSON_Delete(root);
    if (text == NULL)
        return KC_ERR_ALLOC;
    char path[CFG_PATH_MAX];
    if (kc_file_path(path, sizeof(path)) != KC_OK) {
        free(text);
        return KC_ERR_IO;
    }
    FILE *fp = fopen(path, "wb");
    if (fp == NULL) {
        free(text);
        return KC_ERR_IO;
    }
    size_t len = strlen(text);
    size_t n = fwrite(text, 1, len, fp);
    int err = fclose(fp);
    free(text);
    return (n == len && err == 0) ? KC_OK : KC_ERR_IO;
}
