// Exercise the radio state machine with an artificial RSSI map and GPIO edges.
#include "../main/survey.h"
#include <assert.h>
#include <string.h>
#define GDO2 10
static uint16_t edges[64],seq;
static unsigned head,tail,lost,notified_loss,mode,profile,frequency,error;
static bool stream_open,irq;
static int64_t now,last_us,deadline;
static int8_t gate,rssi;
static uint8_t packet[9];
static bool extended_lock=true;
static gain_control_t gain;
static unsigned attenuation,seen;
static bool set_attenuation(unsigned db){attenuation=db;return true;}
static int64_t esp_timer_get_time(void){return now;}
static void gpio_intr_enable(int pin){irq=true;}
static void gpio_intr_disable(int pin){irq=false;}
static bool transfer(int cmd,int value,void *p){return true;}
static bool state(int s){return true;}
static bool radio_init(unsigned f,unsigned p,int pa){assert(p>=1 && p<=3);frequency=f;profile=p;attenuation=0;seen|=1u<<p;return true;}
static bool read_reg(int reg,uint8_t *raw){
    int db=frequency==433900?-38:frequency==915000?-60:-100;
    *raw=(db-(int)attenuation+74)*2;
    return true;
}
static bool notify(const uint8_t *b,int n){assert(n==(extended_lock?9:8));memcpy(packet,b,n);return true;}
static void report(void){}
static void stop_radio(unsigned reason){mode=0;error=reason;}
#include "../main/search.h"

int main(void){
    frequency=sweep_frequency(0);search.profile=FIRST_AUTO;
    mode=3;
    for(now=0;now<20000000 && mode>=3;now+=1000){
        if(irq && profile==2 && frequency==433900){
            // The first observed levels are from the middle of a continuous stream.
            edges[head++]=0x8000|156;
            edges[head++]=302;
        }
        search_step(now);
    }
    assert(!error && mode==1 && irq && head==2 && !tail);
    assert(packet[0]=='L' && packet[5]==2 && (int8_t)packet[7]==-38);
    assert((int8_t)packet[6]==-56 && packet[8]==6 && seen==6);
    unsigned f;
    memcpy(&f,packet+1,4);
    assert(f==433900);
    // First automatic choice, including the previous client's shorter L packet.
    extended_lock=false;
    memset(&search,0,sizeof search);
    memset(search.power,-110,sizeof search.power);
    search.power[481+(433900-387000)/100]=-38;
    search.profile=FIRST_AUTO;
    seen=0;mode=4;irq=false;
    probe();
    now+=2000;search_step(now);
    edges[head++]=0x8001;edges[head++]=2;
    now+=1000;search_step(now);
    assert(mode==1 && profile==1 && seen==2 && (int8_t)packet[6]==-82);
    memset(&search,0,sizeof search);
    frequency=sweep_frequency(0);search.profile=FIRST_AUTO;
    mode=3;
    irq=false;
    for(now=0;now<20000000 && mode>=3;now+=1000)search_step(now);
    assert(mode==0 && error==8 && !irq && seen==14);
}
