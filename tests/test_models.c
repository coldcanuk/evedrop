#define _POSIX_C_SOURCE 200809L
#define _DEFAULT_SOURCE

#include <stdio.h>
#include <string.h>

#include "models.h"

static int fail(const char *msg)
{
    fprintf(stderr, "FAIL: %s\n", msg);
    return 1;
}

int main(void)
{
    const char *json =
        "{\"data\":[{\"id\":\"whisper-1\"},{\"id\":\"gpt-4o-mini-transcribe\"}]}";
    mod_list_t list = {0};
    if (mod_parse(&list, json) != MOD_OK)
        return fail("parse");
    if (list.count != 2)
        return fail("count");
    if (strcmp(list.names[0], "whisper-1") != 0)
        return fail("first");
    if (strcmp(list.names[1], "gpt-4o-mini-transcribe") != 0)
        return fail("second");
    puts("ok models");
    return 0;
}
