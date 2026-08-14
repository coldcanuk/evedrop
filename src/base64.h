#ifndef BASE64_H
#define BASE64_H

#include <stddef.h>
#include <stdint.h>

typedef enum {
    B64_OK        = 0,
    B64_ERR_ARG   = -1,
    B64_ERR_ALLOC = -2
} b64_status_t;

/* Encodes src into a newly allocated NUL-terminated string. out_text
 * takes ownership. Fails with B64_ERR_ARG on NULL and B64_ERR_ALLOC
 * on malloc failure. */
b64_status_t b64_encode(char **out_text, const uint8_t *src, size_t len);

#endif /* BASE64_H */
