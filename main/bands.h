#pragma once
#include <stdint.h>
#include <stdbool.h>

static inline bool valid_frequency(uint32_t khz, bool receive) {
    if (khz >= 387000 && khz <= 464000) return true;
    return receive && ((khz >= 300000 && khz <= 348000) ||
                       (khz >= 779000 && khz <= 928000));
}
