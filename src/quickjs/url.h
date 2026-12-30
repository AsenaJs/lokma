#ifndef LOKMA_URL_H
#define LOKMA_URL_H

#include <stdint.h>

/// The memory of a `url::whatwg::Parsed` of Bun, which `URL__fromString` writes (src/url/whatwg/exports.rs).
typedef struct LkUrl {
    uint64_t storage[6];
} LkUrl;

_Static_assert(sizeof(LkUrl) == 48, "the size of Parsed in src/url/whatwg/exports.rs");

#endif
