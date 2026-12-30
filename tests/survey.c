#include "../main/survey.h"
#include <assert.h>
#include <string.h>
int main(void) {
    int8_t power[POINTS];
    memset(power,-110,sizeof power);
    assert(!next_peak(power).khz);
    for(unsigned i=0;i<POINTS;i++){
        uint32_t f=sweep_frequency(i);
        assert(valid_frequency(f,true));
        if(i)assert(f>sweep_frequency(i-1));
        if(f==433900)power[i]=-44;
        if(f==434000)power[i]=-45;
        if(f==915000)power[i]=-60;
    }
    assert(sweep_frequency(POINTS-1)==928000);
    assert(next_peak(power).khz==433900);
    assert(next_peak(power).khz==915000);
    assert(!next_peak(power).khz);
    power[0]=SEARCH_GATE;
    assert(next_peak(power).khz==300000);
    uint16_t once[]={0x8000|73,513};
    uint16_t varied[]={27,0x8000|274,189,0x8000|95,901};
    uint16_t empty[]={0,0x8000};
    assert(!has_data(empty,2));
    assert(!has_data(once,1));
    assert(has_data(once,2));
    assert(has_data(varied,5));
}
