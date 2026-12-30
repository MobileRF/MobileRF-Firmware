#include "../main/survey.h"
#include <assert.h>
#include <string.h>
int main(void) {
    int8_t power[POINTS];
    memset(power,-110,sizeof power);
    peak_t peaks[CANDIDATES];
    assert(rank_peaks(power,peaks)==0);
    for(unsigned i=0;i<POINTS;i++){
        uint32_t f=sweep_frequency(i);
        assert(valid_frequency(f,true));
        if(i)assert(f>sweep_frequency(i-1));
        if(f==433900)power[i]=-44;
        if(f==434000)power[i]=-45;
        if(f==915000)power[i]=-60;
    }
    assert(sweep_frequency(POINTS-1)==928000);
    assert(rank_peaks(power,peaks)==2);
    assert(peaks[0].khz==433900 && peaks[1].khz==915000);
    uint16_t v[162*6];
    uint32_t seed=140;
    for(unsigned i=0;i<162*6;i++){
        seed=1664525*seed+1013904223;
        v[i]=(i%2?0:32768)+(i%162==161?890:((i%162*29)%79>40?280:140))+(seed>>28);
    }
    assert(repetition_score(v,162*6)>=95);
    assert(!repetition_score(v,32));
    for(unsigned i=0;i<162*6;i++)v[i]=(i%2?0:32768)+150;
    assert(!repetition_score(v,162*6));
    for(unsigned i=0;i<162*6;i++){seed=1664525*seed+1013904223;v[i]=(i%2?0:32768)+20+(seed>>22);}
    assert(repetition_score(v,162*6)<80);
}
