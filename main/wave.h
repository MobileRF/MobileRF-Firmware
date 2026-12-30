#pragma once
#include <stdint.h>
#include <stdbool.h>
#include <string.h>

// V: opcode, kHz, PA, profile, line code, bits, three pulse pairs,
// period in ns (0 for variable width), interval in us, repeats, on-air bytes.
enum { HEADER=31, MAX_BITS=512, MAX_BYTES=MAX_BITS/8 };
typedef struct {
    uint16_t bits, pair[3][2];
    uint32_t period, interval;
    uint8_t coding,repeat;
} wave_t;

static uint16_t get16(const uint8_t *p){return p[0]|((uint16_t)p[1]<<8);}
static uint32_t get32(const uint8_t *p){return get16(p)|((uint32_t)get16(p+2)<<16);}
static bool parse_wave(wave_t *w,const uint8_t *b,unsigned len){
    if(len<=HEADER || b[0]!='V' || b[6]>3 || b[7]>3)return false;
    w->coding=b[7];w->bits=get16(b+8);
    w->period=get32(b+22);w->interval=get32(b+26);w->repeat=b[30];
    if(!w->bits || w->bits>MAX_BITS || len!=HEADER+(w->bits+7u)/8 ||
       w->interval<3000 || w->interval>500000 || w->period>30000000)return false;
    uint32_t max_width=0;
    for(int i=0;i<3;i++){
        uint16_t a=get16(b+10+i*4),z=get16(b+12+i*4);
        w->pair[i][0]=a;w->pair[i][1]=z;
        if(i==2 && !a && !z)continue;
        if(a<10||a>15000||z<10||z>15000)return false;
        if(i<2){
            if(w->period && w->period/1000<a+10)return false;
            if(a+z>max_width)max_width=a+z;
        }
    }
    uint64_t total=w->period?((uint64_t)w->period*w->bits+500)/1000:max_width*w->bits;
    return total+w->pair[2][0]+w->pair[2][1]<=w->interval && total+w->pair[2][0]<=200000;
}
static unsigned encode_wave(const wave_t *w,const uint8_t *data,rmt_symbol_word_t *out){
    uint32_t phase=500;
    for(unsigned j=0;j<w->bits;j++){
        unsigned bit=(data[j/8]>>(7-j%8))&1;
        unsigned a=w->pair[bit][0],z=w->pair[bit][1];
        if(w->period){
            phase+=w->period;
            z=phase/1000-a;
            phase%=1000;
        }
        // PWM/PPM high then low. Manchester 0=01, 1=10. NRZ holds the bit.
        out[j]=(rmt_symbol_word_t){.level0=w->coding<2?1:bit,.duration0=a,
            .level1=w->coding<2?0:w->coding==2?!bit:bit,.duration1=z};
    }
    if(!w->pair[2][0])return w->bits;
    // Let RMT finish during the low guard. Next frame starts on the absolute clock.
    unsigned low=w->pair[2][1];
    out[w->bits]=(rmt_symbol_word_t){.level0=1,.duration0=w->pair[2][0],
        .level1=0,.duration1=low>214?214:low};
    return w->bits+1;
}
