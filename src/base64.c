/* base64.c: owns RFC 4648 base64 encoding for provider JSON bodies. */

#include <assert.h>
#include <stdlib.h>

#include "base64.h"

enum {
    B64_GROUP_IN  = 3,
    B64_GROUP_OUT = 4,
    B64_SHIFT_6   = 6,
    B64_SHIFT_8   = 8,
    B64_SHIFT_12  = 12,
    B64_SHIFT_16  = 16,
    B64_SHIFT_18  = 18,
    B64_MASK_6    = 63
};

#define B64_TRY(expr)                       \
    do {                                    \
        b64_status_t b64_try_s_ = (expr);   \
        if (b64_try_s_ != B64_OK)           \
            return b64_try_s_;              \
    } while (0)

static const char B64_ALPHABET[] =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

/* Rejects NULL out_text, or a NULL src with nonzero len. */
static b64_status_t b64_validate_args(char *const *out_text,
                                      const uint8_t *src,
                                      size_t len);

/* Encoded length including the terminating NUL. */
static size_t b64_encoded_len(size_t raw_len);

/* Writes one 4-character group from up to 3 input bytes. */
static void b64_encode_group(char *dst, const uint8_t *src, size_t remain);

/* Packs up to 3 bytes into a 24-bit word. */
static uint32_t b64_pack(const uint8_t *src, size_t remain);

b64_status_t b64_encode(char **out_text, const uint8_t *src, size_t len)
{
    B64_TRY(b64_validate_args(out_text, src, len));

    size_t out_len = b64_encoded_len(len);
    char *buf = malloc(out_len);
    if (buf == NULL)
        return B64_ERR_ALLOC;

    size_t oi = 0;
    size_t ii = 0;

    /* Bounded: ii advances by 3, len is the caller-supplied WAV size. */
    while (ii < len) {
        size_t remain = len - ii;
        b64_encode_group(buf + oi, src + ii, remain);
        oi += (size_t)B64_GROUP_OUT;
        if (remain < (size_t)B64_GROUP_IN)
            break;
        ii += (size_t)B64_GROUP_IN;
    }

    buf[out_len - 1] = '\0';
    *out_text = buf;
    return B64_OK;
}

static b64_status_t b64_validate_args(char *const *out_text,
                                      const uint8_t *src,
                                      size_t len)
{
    if (out_text == NULL)
        return B64_ERR_ARG;
    if (len > 0 && src == NULL)
        return B64_ERR_ARG;
    return B64_OK;
}

static size_t b64_encoded_len(size_t raw_len)
{
    size_t groups = (raw_len + (size_t)B64_GROUP_IN - 1) / (size_t)B64_GROUP_IN;
    return groups * (size_t)B64_GROUP_OUT + 1;
}

static void b64_encode_group(char *dst, const uint8_t *src, size_t remain)
{
    assert(dst != NULL);
    assert(src != NULL);

    uint32_t word = b64_pack(src, remain);
    dst[0] = B64_ALPHABET[(word >> B64_SHIFT_18) & (uint32_t)B64_MASK_6];
    dst[1] = B64_ALPHABET[(word >> B64_SHIFT_12) & (uint32_t)B64_MASK_6];
    dst[2] = '=';
    dst[3] = '=';
    if (remain > 1)
        dst[2] = B64_ALPHABET[(word >> B64_SHIFT_6) & (uint32_t)B64_MASK_6];
    if (remain > 2)
        dst[3] = B64_ALPHABET[word & (uint32_t)B64_MASK_6];
}

static uint32_t b64_pack(const uint8_t *src, size_t remain)
{
    assert(src != NULL);
    assert(remain > 0);

    uint32_t word = ((uint32_t)src[0]) << B64_SHIFT_16;
    if (remain > 1)
        word |= ((uint32_t)src[1]) << B64_SHIFT_8;
    if (remain > 2)
        word |= (uint32_t)src[2];
    return word;
}
