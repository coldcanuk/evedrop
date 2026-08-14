#define _POSIX_C_SOURCE 200809L
#define _DEFAULT_SOURCE

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "queue.h"

static int fail(const char *msg)
{
    fprintf(stderr, "FAIL: %s\n", msg);
    return 1;
}

int main(void)
{
    char tmpl[] = "/tmp/evedrop-q-XXXXXX";
    char *dir = mkdtemp(tmpl);
    if (dir == NULL)
        return fail("mkdtemp");
    if (setenv("EVEDROP_DATA_HOME", dir, 1) != 0)
        return fail("setenv");

    q_list_t list;
    if (q_init(&list) != Q_OK)
        return fail("init");
    if (q_add(&list, "/tmp/talk.mp3", "talk") != Q_OK)
        return fail("add");
    if (list.count != 1)
        return fail("count");
    if (q_save(&list) != Q_OK)
        return fail("save");

    q_list_t loaded;
    if (q_load(&loaded) != Q_OK)
        return fail("load");
    if (loaded.count != 1)
        return fail("load count");
    if (strcmp(loaded.jobs[0].label, "talk") != 0)
        return fail("label");
    if (loaded.jobs[0].state != Q_PENDING)
        return fail("state");

    size_t idx = 99;
    if (q_next_pending(&loaded, &idx) != Q_OK || idx != 0)
        return fail("next");
    if (q_set_state(&loaded.jobs[0], Q_DONE, NULL) != Q_OK)
        return fail("set");
    if (q_next_pending(&loaded, &idx) != Q_ERR_EMPTY)
        return fail("empty");

    puts("ok queue");
    return 0;
}
