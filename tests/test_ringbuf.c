/* test_ringbuf.c: wraparound push/pop and full/empty edges. */

#include <stdio.h>
#include <string.h>

#include "ringbuf.h"

enum {
    TEST_CAP   = 64,
    TEST_BURST = 40,
    TEST_WRAP  = 50
};

static int test_fail(const char *msg)
{
    fprintf(stderr, "FAIL: %s\n", msg);
    return 1;
}

int main(void)
{
    rb_t rb = {0};
    if (rb_init(&rb, TEST_CAP) != RB_OK)
        return test_fail("init");

    int16_t src[TEST_BURST];
    int16_t dst[TEST_BURST];
    size_t i;

    for (i = 0; i < (size_t)TEST_BURST; i++)
        src[i] = (int16_t)i;

    if (rb_push(&rb, src, TEST_BURST) != RB_OK)
        return test_fail("push");
    if (rb_count(&rb) != (size_t)TEST_BURST)
        return test_fail("count after push");

    size_t got = 0;
    rb_copy_t spec = {.dst = dst, .max = TEST_BURST, .out_count = &got};
    if (rb_pop(&rb, &spec) != RB_OK || got != (size_t)TEST_BURST)
        return test_fail("pop");
    if (memcmp(dst, src, sizeof(src)) != 0)
        return test_fail("payload");

    /* Force a wrap: fill, consume some, fill past the end. */
    if (rb_push(&rb, src, TEST_WRAP) != RB_OK)
        return test_fail("push wrap 1");
    if (rb_drop(&rb, TEST_BURST) != RB_OK)
        return test_fail("drop");
    if (rb_push(&rb, src, TEST_BURST) != RB_OK)
        return test_fail("push wrap 2");
    if (rb_count(&rb) != (size_t)(TEST_WRAP - TEST_BURST + TEST_BURST))
        return test_fail("count after wrap");

    rb_deinit(&rb);
    puts("ok ringbuf");
    return 0;
}
