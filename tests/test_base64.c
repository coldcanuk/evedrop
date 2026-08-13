/* test_base64.c: RFC 4648 vectors and empty input. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "base64.h"

static int test_fail(const char *msg)
{
    fprintf(stderr, "FAIL: %s\n", msg);
    return 1;
}

static int test_vector(const char *raw, const char *expect)
{
    char *out = NULL;
    size_t len = strlen(raw);
    b64_status_t st = b64_encode(&out, (const uint8_t *)raw, len);

    if (st != B64_OK)
        return test_fail("encode status");
    if (strcmp(out, expect) != 0) {
        fprintf(stderr, "FAIL: got '%s' want '%s'\n", out, expect);
        free(out);
        return 1;
    }
    free(out);
    return 0;
}

int main(void)
{
    if (test_vector("", "") != 0)
        return 1;
    if (test_vector("f", "Zg==") != 0)
        return 1;
    if (test_vector("fo", "Zm8=") != 0)
        return 1;
    if (test_vector("foo", "Zm9v") != 0)
        return 1;
    if (test_vector("foob", "Zm9vYg==") != 0)
        return 1;
    if (test_vector("fooba", "Zm9vYmE=") != 0)
        return 1;
    if (test_vector("foobar", "Zm9vYmFy") != 0)
        return 1;

    puts("ok base64");
    return 0;
}
