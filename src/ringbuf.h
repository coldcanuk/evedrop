#ifndef RINGBUF_H
#define RINGBUF_H

#include <stddef.h>
#include <stdint.h>

enum {
    RB_MIN_CAP = 64,
    RB_MAX_CAP = 16000 * 32
};

typedef enum {
    RB_OK        = 0,
    RB_ERR_ARG   = -1,
    RB_ERR_ALLOC = -2,
    RB_ERR_FULL  = -3,
    RB_ERR_EMPTY = -4
} rb_status_t;

/*
 * Power-of-two int16 ring. buf is owned. r == w means empty.
 * (w - r) & (cap - 1) is the live count. One slot stays unused
 * so full and empty are distinct.
 */
typedef struct {
    int16_t *buf;
    size_t   cap;
    size_t   r;
    size_t   w;
} rb_t;

typedef struct {
    int16_t *dst;
    size_t   max;
    size_t  *out_count;
} rb_copy_t;

/* Allocates a power-of-two capacity at least min_cap. Fails with
 * RB_ERR_ARG when ctx is NULL or min_cap is out of range, and
 * RB_ERR_ALLOC on malloc failure. */
rb_status_t rb_init(rb_t *ctx, size_t min_cap);

/* Frees the buffer. Safe on a zeroed ring. */
void rb_deinit(rb_t *ctx);

/* Pushes count samples. Fails with RB_ERR_FULL if they do not fit. */
rb_status_t rb_push(rb_t *ctx, const int16_t *src, size_t count);

/* Pops up to spec->max samples into spec->dst. */
rb_status_t rb_pop(rb_t *ctx, const rb_copy_t *spec);

/* Copies count samples without advancing the read index. */
rb_status_t rb_peek(const rb_t *ctx, int16_t *dst, size_t count);

/* Drops count samples from the read side. */
rb_status_t rb_drop(rb_t *ctx, size_t count);

size_t rb_count(const rb_t *ctx);
size_t rb_space(const rb_t *ctx);

#endif /* RINGBUF_H */
