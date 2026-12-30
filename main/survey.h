#pragma once
#include <stdint.h>
#include <stddef.h>
#include "bands.h"

// Three separate sweeps at 100 kHz spacing (203 kHz IF bandwidth).
enum { POINTS=481+771+1491, SEARCH_GATE=-92, PROFILES=4 };
typedef struct { uint32_t khz; int dbm; } peak_t;

static inline uint32_t sweep_frequency(unsigned i) {
    if (i < 481) return 300000 + 100*i;
    if (i < 1252) return 387000 + 100*(i-481);
    return 779000 + 100*(i-1252);
}

// Consume the strongest remaining frequency above the normal receive gate.
static inline peak_t next_peak(int8_t *power) {
    peak_t best={0,SEARCH_GATE-1};
    for (unsigned i=0;i<POINTS;i++) {
        if (power[i]>best.dbm) best=(peak_t){sweep_frequency(i),power[i]};
    }
    // Nearby bins in the same receiver passband see the same transmitter.
    for (unsigned i=0;i<POINTS;i++) {
        uint32_t f=sweep_frequency(i);
        if (f+100>=best.khz && f<=best.khz+100) power[i]=-127;
    }
    return best;
}

// A high and a low duration suffice. No symbol rate, encoding or frame assumptions.
static inline bool has_data(const uint16_t *v,unsigned n) {
    unsigned levels=0;
    for(unsigned i=0;i<n;i++) {
        if(v[i]&32767) levels|=1u<<(v[i]>>15);
        if(levels==3)return true;
    }
    return false;
}
