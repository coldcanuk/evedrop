/* ringbuf.c: owns a power-of-two int16 PCM ring. */

#include <assert.h>
#include <stdlib.h>
#include <string.h>

#include "ringbuf.h"

#define RB_TRY(expr)                      \
    do {                                  \
        rb_status_t rb_try_s_ = (expr);   \
        if (rb_try_s_ != RB_OK)           \
            return rb_try_s_;             \
    } while (0)

/* Rejects a NULL ring. Fails with RB_ERR_ARG. */
static rb_status_t rb_validate_ctx(const rb_t *ctx);

/* Rejects a NULL dest spec. Fails with RB_ERR_ARG. */
static rb_status_t rb_validate_copy(const rb_copy_t *spec);

/* Rounds n up to the next power of two, at least RB_MIN_CAP. */
static size_t rb_ceil_pow2(size_t n);

/* Copies count samples from the ring starting at idx into dst. */
static void rb_copy_from(const rb_t *ctx, int16_t *dst, size_t idx, size_t count);

/* Copies count samples from src into the ring starting at idx. */
static void rb_copy_into(rb_t *ctx, size_t idx, const int16_t *src, size_t count);

rb_status_t rb_init(rb_t *ctx, size_t min_cap)
{
    if (ctx == NULL)
        return RB_ERR_ARG;
    if (min_cap < (size_t)RB_MIN_CAP || min_cap > (size_t)RB_MAX_CAP)
        return RB_ERR_ARG;

    size_t cap = rb_ceil_pow2(min_cap);
    int16_t *buf = calloc(cap, sizeof(int16_t));
    if (buf == NULL)
        return RB_ERR_ALLOC;

    ctx->buf = buf;
    ctx->cap = cap;
    ctx->r = 0;
    ctx->w = 0;
    return RB_OK;
}

void rb_deinit(rb_t *ctx)
{
    if (ctx == NULL)
        return;
    free(ctx->buf);
    ctx->buf = NULL;
    ctx->cap = 0;
    ctx->r = 0;
    ctx->w = 0;
}

rb_status_t rb_push(rb_t *ctx, const int16_t *src, size_t count)
{
    RB_TRY(rb_validate_ctx(ctx));
    if (src == NULL)
        return RB_ERR_ARG;
    if (count == 0)
        return RB_OK;
    if (count > rb_space(ctx))
        return RB_ERR_FULL;

    rb_copy_into(ctx, ctx->w, src, count);
    ctx->w = (ctx->w + count) & (ctx->cap - 1);
    return RB_OK;
}

rb_status_t rb_pop(rb_t *ctx, const rb_copy_t *spec)
{
    RB_TRY(rb_validate_ctx(ctx));
    RB_TRY(rb_validate_copy(spec));

    size_t live = rb_count(ctx);
    size_t n = spec->max;
    if (n > live)
        n = live;

    rb_copy_from(ctx, spec->dst, ctx->r, n);
    ctx->r = (ctx->r + n) & (ctx->cap - 1);
    *spec->out_count = n;
    return RB_OK;
}

rb_status_t rb_peek(const rb_t *ctx, int16_t *dst, size_t count)
{
    RB_TRY(rb_validate_ctx(ctx));
    if (dst == NULL)
        return RB_ERR_ARG;
    if (count > rb_count(ctx))
        return RB_ERR_EMPTY;

    rb_copy_from(ctx, dst, ctx->r, count);
    return RB_OK;
}

rb_status_t rb_drop(rb_t *ctx, size_t count)
{
    RB_TRY(rb_validate_ctx(ctx));
    if (count > rb_count(ctx))
        return RB_ERR_EMPTY;

    ctx->r = (ctx->r + count) & (ctx->cap - 1);
    return RB_OK;
}

size_t rb_count(const rb_t *ctx)
{
    if (ctx == NULL || ctx->cap == 0)
        return 0;
    return (ctx->w - ctx->r) & (ctx->cap - 1);
}

size_t rb_space(const rb_t *ctx)
{
    if (ctx == NULL || ctx->cap == 0)
        return 0;
    return ctx->cap - 1 - rb_count(ctx);
}

static rb_status_t rb_validate_ctx(const rb_t *ctx)
{
    if (ctx == NULL || ctx->buf == NULL || ctx->cap == 0)
        return RB_ERR_ARG;
    return RB_OK;
}

static rb_status_t rb_validate_copy(const rb_copy_t *spec)
{
    if (spec == NULL || spec->dst == NULL || spec->out_count == NULL)
        return RB_ERR_ARG;
    return RB_OK;
}

static size_t rb_ceil_pow2(size_t n)
{
    size_t cap = (size_t)RB_MIN_CAP;

    /* Bounded: RB_MAX_CAP is 2^19, so this loop is at most 13 steps. */
    while (cap < n)
        cap <<= 1;
    return cap;
}

static void rb_copy_from(const rb_t *ctx, int16_t *dst, size_t idx, size_t count)
{
    assert(ctx != NULL);
    assert(dst != NULL);

    size_t first = ctx->cap - idx;
    if (first > count)
        first = count;
    memcpy(dst, ctx->buf + idx, first * sizeof(int16_t));
    if (first < count)
        memcpy(dst + first, ctx->buf, (count - first) * sizeof(int16_t));
}

static void rb_copy_into(rb_t *ctx, size_t idx, const int16_t *src, size_t count)
{
    assert(ctx != NULL);
    assert(src != NULL);

    size_t first = ctx->cap - idx;
    if (first > count)
        first = count;
    memcpy(ctx->buf + idx, src, first * sizeof(int16_t));
    if (first < count)
        memcpy(ctx->buf, src + first, (count - first) * sizeof(int16_t));
}
