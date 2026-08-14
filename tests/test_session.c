#define _POSIX_C_SOURCE 200809L
#define _DEFAULT_SOURCE

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "session.h"

static int fail(const char *msg)
{
    fprintf(stderr, "FAIL: %s\n", msg);
    return 1;
}

int main(void)
{
    char tmpl[] = "/tmp/evedrop-sess-XXXXXX";
    char *dir = mkdtemp(tmpl);
    if (dir == NULL)
        return fail("mkdtemp");
    if (setenv("EVEDROP_DATA_HOME", dir, 1) != 0)
        return fail("setenv");
    if (cfg_ensure_data("transcripts") != CFG_OK)
        return fail("ensure");

    char path[CFG_PATH_MAX];
    if (cfg_data_subpath(path, sizeof(path), "transcripts/t.jsonl") != CFG_OK)
        return fail("subpath");

    session_t *s = NULL;
    if (sess_open(&s, path) != SESS_OK)
        return fail("open");

    sess_line_t line = {
        .ts = "2026-08-14T01:00:00Z",
        .provider = "openai",
        .kind = "live",
        .text = "hello from the loopback"
    };
    if (sess_append(s, &line) != SESS_OK)
        return fail("append");
    sess_close(s);

    FILE *fp = fopen(path, "rb");
    if (fp == NULL)
        return fail("reopen");
    char buf[512];
    if (fgets(buf, sizeof(buf), fp) == NULL) {
        fclose(fp);
        return fail("read");
    }
    fclose(fp);
    if (strstr(buf, "hello from the loopback") == NULL)
        return fail("text");
    if (strstr(buf, "\"kind\":\"live\"") == NULL)
        return fail("kind");

    unlink(path);
    puts("ok session");
    return 0;
}
