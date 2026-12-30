"""Run production drain and attenuator code with mocked SPI, RSSI and BLE."""
from pathlib import Path
import subprocess
import tempfile

root = Path(__file__).resolve().parents[1]
main = (root / "main/main.c").read_text()
source = """
#include "survey.h"
#include <assert.h>
#include <string.h>
#define MASK 63
static uint16_t edges[MASK+1],seq;
static unsigned head,tail,lost,notified_loss,peer;
static int8_t rssi,gate=-36;
static bool stream_open,accept;
static uint8_t fifo=0x47,block[244];
static int db=-100;
static int64_t now=20000;
static int64_t esp_timer_get_time(void){return now;}
static int ble_att_mtu(int p){return 247;}
static void stop_radio(int why){assert(!why);}
static bool notify(const uint8_t *p,int n){
    if(p[0]=='D')memcpy(block,p,n);
    return accept;
}
static bool read_reg(uint8_t r,uint8_t *v){
    *v=r==3?fifo:(db+74)*2;
    return true;
}
static bool write_reg(uint8_t r,uint8_t v){assert(r==3);fifo=v;return true;}
"""
source += main[main.index('static bool automatic_rx'):main.index('static void report(void)')]
source += main[main.index('static void drain(void)'):main.index('#include "search.h"')]
source += """
int main(void){
    automatic_rx=extended_lock=true;
    gain_start(&gain,-18,now);
    assert(set_attenuation(gain.db) && fifo==0x77);
    // Below the acquisition gate: keep zero, short, ordinary and clipped widths.
    uint16_t words[]={0x8000,1,0x8002,127,0x8080,32767};
    memcpy(edges,words,sizeof words);
    head=6;
    drain();assert(tail==0);
    now+=100000;accept=true;drain();
    assert(tail==head && fifo==0x47 && gain.db==0);
    uint8_t expect[]={0,0,128,1,130,127,0,128,128,0,255,127};
    assert(block[0]=='D' && !memcmp(block+4,expect,sizeof expect));
    now+=100000;db=-16;drain();assert(fifo==0x77);
    now+=100000;db=-95;automatic_rx=false;head++;drain();
    assert(tail==head && !stream_open);
}
"""
with tempfile.TemporaryDirectory() as out:
    exe = Path(out) / "check_raw"
    subprocess.run(["cc","-std=c11","-Wall","-Werror","-I",str(root/"main"),
                    "-x","c","-","-o",str(exe)],input=source,text=True,check=True)
    subprocess.run([exe], check=True)
print("PASS raw edges, BLE retry, weak RSSI and attenuation switching")
