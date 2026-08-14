#ifndef KEYCHAIN_H
#define KEYCHAIN_H

#include <stddef.h>

enum { KC_SECRET_MAX = 256 };

typedef enum {
    KC_OK       = 0,
    KC_ERR_ARG  = -1,
    KC_ERR_IO   = -2,
    KC_ERR_MISS = -3,
    KC_ERR_ALLOC = -4
} kc_status_t;

/* Stores secret under slot (provider label). Linux: Secret Service
 * then 0600 keyring file. Windows: Credential Manager. */
kc_status_t kc_store(const char *slot, const char *secret);

/* Writes the secret or an empty string if missing. */
kc_status_t kc_load(char *out, size_t cap, const char *slot);

kc_status_t kc_delete(const char *slot);

#endif /* KEYCHAIN_H */
