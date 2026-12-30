#include "../main/bands.h"
#include <assert.h>

int main(void) {
    for (uint32_t k = 0; k <= 1000000; ++k) {
        bool tx = k >= 387000 && k <= 464000;
        assert(valid_frequency(k, false) == tx);
        assert(valid_frequency(k, true) == (tx || (k >= 300000 && k <= 348000) ||
                                              (k >= 779000 && k <= 928000)));
    }
    assert(!valid_frequency(UINT32_MAX, true));
}
