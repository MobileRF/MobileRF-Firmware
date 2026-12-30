#pragma once
#include <stdint.h>
#include <stddef.h>
#include "bands.h"

// Three separate sweeps at 100 kHz spacing (203 kHz IF bandwidth).
enum { POINTS=481+771+1491, CANDIDATES=4, PROFILES=4 };
typedef struct { uint32_t khz; int dbm; } peak_t;

static inline uint32_t sweep_frequency(unsigned i) {
    if (i < 481) return 300000 + 100*i;
    if (i < 1252) return 387000 + 100*(i-481);
    return 779000 + 100*(i-1252);
}

// Select distinct peaks. Adjacent bins often see the same transmitter.
static inline unsigned rank_peaks(const int8_t *power, peak_t *peaks) {
    for (unsigned k=0;k<CANDIDATES;k++) {
        peak_t best={0,-105};
        for (unsigned i=0;i<POINTS;i++) {
            if (power[i]<=best.dbm) continue;
            uint32_t f=sweep_frequency(i);
            unsigned j=0;
            for (;j<k;j++) if (f+250>=peaks[j].khz && f<=peaks[j].khz+250) break;
            if (j==k) best=(peak_t){f,power[i]};
        }
        if (!best.khz) return k;
        peaks[k]=best;
    }
    return CANDIDATES;
}

// Compare three repetitions without assuming an encoding or payload.
// Reject steady carriers, uniform clocks, chatter and isolated bursts.
static inline unsigned repetition_score(const uint16_t *v,unsigned n) {
    unsigned best=0;
    if (n>4096) n=4096;
    for (unsigned lag=16;lag<=1024 && lag*3<=n;lag+=2) {
        unsigned matches=0, total=0, short_us=32768, long_us=0;
        unsigned span=n-lag;
        if (span>lag*5) span=lag*5;
        for (unsigned i=0;i<span;i++) {
            unsigned a=v[i]&32767,b=v[i+lag]&32767;
            if (a<15 || b<15 || ((v[i]^v[i+lag])&0x8000)) continue;
            if (a<short_us) short_us=a;
            if (a>long_us) long_us=a;
            total++;
            if ((a>b?a-b:b-a)<=10+a/6) matches++;
        }
        if (total*10<span*9 || long_us*10<short_us*14) continue;
        unsigned pct=100*matches/span;
        if (pct>best) best=pct;
    }
    return best;
}
