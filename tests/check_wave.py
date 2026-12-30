"""Host test: verify each RMT edge against the USB-tested firmware. No radio."""
import ctypes as c
import json
from pathlib import Path
import struct
import subprocess
import tempfile
root=Path(__file__).resolve().parents[1]
assets=root/'tests'
cfg=json.loads((assets/'dongguan.json').read_text())
enc=cfg['encoding']
src=r'''
#include <stdint.h>
typedef struct { uint32_t duration0:15, level0:1, duration1:15, level1:1; } rmt_symbol_word_t;
#include "wave.h"
int wave(uint8_t *buf,int size,rmt_symbol_word_t *out){
    wave_t w;
    if(!parse_wave(&w,buf,size))return -1;
    return encode_wave(&w,buf+HEADER,out);
}
'''
with tempfile.TemporaryDirectory() as tmp:
    lib=Path(tmp)/'test.so'
    subprocess.run(['cc','-x','c','-std=c11','-shared','-fPIC','-I',str(root/'main'),'-o',str(lib),'-'],input=src.encode(),check=True)
    test=c.CDLL(str(lib)).wave
    out=(c.c_uint32*513)()
    header=struct.pack('<cIBBBH6HIIB',b'V',433920,0,0,0,80,*enc['zero'],*enc['one'],*enc['stop'],enc['periodNs'],cfg['radio']['frameIntervalUs'],0)
    assert len(header)==31
    rows=(assets/'redgreen.jsonl').read_text().splitlines()
    assert len(rows)==286
    for row in rows:
        data=bytes.fromhex(json.loads(row)['hex'])
        payload=header+data
        assert test(payload,len(payload),out)==81
        for j in range(81):
            h=286 if j==80 else (280 if data[j//8]&(128>>(j%8)) else 140)
            duration=500 if j==80 else ((j+1)*33694+40)//80-(j*33694+40)//80
            assert out[j]==(h|0x8000|((duration-h)<<16))
    for invalid in [payload[:-1],payload[:26]+bytes(4)+payload[30:],b'L'+payload[1:]]:
        assert test(invalid,len(invalid),out)==-1
    print('PASS 286 frames, 23166 symbols identical, malformed requests rejected')
