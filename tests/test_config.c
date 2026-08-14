#define _POSIX_C_SOURCE 200809L
#define _DEFAULT_SOURCE

/* test_config.c: default fill and save/load round-trip. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "config.h"
#include "keychain.h"

#define TEST_KEY "sk-test-not-a-real-key"

static int test_fail(const char *msg)
{
    fprintf(stderr, "FAIL: %s\n", msg);
    return 1;
}

int main(void)
{
    char tmpl[] = "/tmp/evedrop-cfg-XXXXXX";
    char *dir = mkdtemp(tmpl);
    if (dir == NULL)
        return test_fail("mkdtemp");
    if (setenv("XDG_CONFIG_HOME", dir, 1) != 0)
        return test_fail("setenv");

    cfg_t cfg = {0};
    if (cfg_init(&cfg) != CFG_OK)
        return test_fail("init");
    if (strcmp(cfg.providers[PROVIDER_OPENAI].model, "whisper-1") != 0)
        return test_fail("default model");

    strncpy(cfg.providers[PROVIDER_OPENAI].api_key, TEST_KEY, CFG_KEY_MAX - 1);
    cfg.active = PROVIDER_XAI;
    cfg.chunk_ms = 4000;
    cfg.save_mp3 = true;
    if (cfg_save(&cfg) != CFG_OK)
        return test_fail("save");

    cfg_t loaded = {0};
    if (cfg_load(&loaded) != CFG_OK)
        return test_fail("load");
    if (loaded.active != PROVIDER_XAI)
        return test_fail("active");
    if (loaded.chunk_ms != 4000)
        return test_fail("chunk_ms");
    if (!loaded.save_mp3)
        return test_fail("save_mp3");
    if (strcmp(loaded.providers[PROVIDER_OPENAI].api_key, TEST_KEY) != 0)
        return test_fail("keychain key");

    if (setenv("EVEDROP_DATA_HOME", dir, 1) != 0)
        return test_fail("data home");
    char data[CFG_PATH_MAX];
    if (cfg_data_dir(data, sizeof(data)) != CFG_OK)
        return test_fail("data_dir");
    if (strstr(data, ".evedrop") == NULL)
        return test_fail("data suffix");

    char path[CFG_PATH_MAX];
    if (cfg_path(path, sizeof(path)) != CFG_OK)
        return test_fail("path");
    FILE *fp = fopen(path, "rb");
    if (fp == NULL)
        return test_fail("open json");
    char buf[4096];
    size_t n = fread(buf, 1, sizeof(buf) - 1, fp);
    fclose(fp);
    buf[n] = '\0';
    if (strstr(buf, TEST_KEY) != NULL)
        return test_fail("key leaked to config.json");
    unlink(path);

    puts("ok config");
    return 0;
}
