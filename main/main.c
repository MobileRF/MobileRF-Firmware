#include "esp_system.h"
#include <string.h>
#include <stdio.h>
#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "esp_rom_sys.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

enum { CS=7, CLK=4, MOSI=6, MISO=5, GDO0=3, GDO2=10 };
enum { IOCFG2=0, IOCFG0=2, CHANNR=10, SRES=0x30, PARTNUM=0xf0, VERSION=0xf1, MARCSTATE=0xf5 };
static spi_device_handle_t dev;

static bool ready(void) {
    for (int i=0; i<5000; i++) {
        if (!gpio_get_level(MISO)) return true;
        esp_rom_delay_us(2);
    }
    gpio_set_level(CS,1);
    puts("FAIL SO/MISO stuck high after CSn low");
    return false;
}

static bool transfer(uint8_t cmd, uint8_t value, uint8_t *result) {
    gpio_set_level(CS,0);
    if (!ready()) return false;
    spi_transaction_t t = {
        .flags=SPI_TRANS_USE_TXDATA | SPI_TRANS_USE_RXDATA,
        .length=(cmd==SRES || cmd==0x34 || cmd==0x35 || cmd==0x36) ? 8 : 16, .tx_data={cmd,value}
    };
    esp_err_t err=spi_device_polling_transmit(dev,&t);
    if (cmd==SRES && !ready()) return false;
    gpio_set_level(CS,1);
    if (err!=ESP_OK) { printf("FAIL SPI %s\n",esp_err_to_name(err)); return false; }
    if (result) *result=t.rx_data[1];
    return true;
}

static bool read_reg(uint8_t cmd, uint8_t *out) { return transfer(cmd|0x80,0,out); }
static bool write_reg(uint8_t cmd,uint8_t value) { return transfer(cmd,value,NULL); }

#include "driver/rmt_tx.h"
#include "esp_timer.h"
#include "wave.h"
#include "link.h"
#include "ota.h"
#include <unistd.h>
#include <fcntl.h>

static rmt_channel_handle_t tx;
static rmt_encoder_handle_t encoder;
static rmt_symbol_word_t symbols[MAX_BITS+1];
static wave_t wave;
static unsigned sent_frames;

static bool booted;
static bool radio_init(uint32_t khz,uint8_t profile,uint8_t pa) {
    uint8_t n,v;
    if(!booted && !transfer(SRES,0,NULL)) return false;
    booted=true;
    esp_rom_delay_us(1000);
    if(!read_reg(PARTNUM,&n)||!read_reg(VERSION,&v)||n!=0||v!=0x14) return false;
    // 26 MHz crystal. Asynchronous OOK, GDO0 input, no packet engine.
    uint32_t f=((uint64_t)khz*65536+13000)/26000;
    const uint8_t cfg[][2]={
        {0x03,0x07},{IOCFG0,0x2e},{IOCFG2,0x0d},{0x08,0x32},{CHANNR,0},
        {0x0d,f>>16},{0x0e,f>>8},{0x0f,f},
        {0x0b,0x06},{0x10,profile==1?0x8c:0x8a},{0x11,0x83},
        {0x12,profile==2?0x00:profile==3?0x10:0x30},{0x15,0x47},
        {0x1b,0x03},{0x1c,0x00},{0x1d,0x91},{0x18,0x18},{0x22,profile>=2?0x10:0x11}
    };
    for(unsigned i=0;i<sizeof(cfg)/sizeof(cfg[0]);i++){
        if(!write_reg(cfg[i][0],cfg[i][1])||!read_reg(cfg[i][0],&v)||v!=cfg[i][1]) return false;
    }
    // PATABLE entry 0 off, entry 1 selectable power at 433 MHz.
    for(int pass=0;pass<2;pass++){
        spi_transaction_t t={.length=24,.flags=SPI_TRANS_USE_TXDATA|SPI_TRANS_USE_RXDATA,
                             .tx_data={pass?0xfe:0x7e,profile>=2?pa:0,pa}};
        gpio_set_level(CS,0);
        if(!ready()) return false;
        esp_err_t e=spi_device_polling_transmit(dev,&t);
        gpio_set_level(CS,1);
        if(e!=ESP_OK || (pass && (t.rx_data[1]!=(profile>=2?pa:0) || t.rx_data[2]!=pa))) return false;
    }
    return true;
}

static bool state(uint8_t expected) {
    uint8_t v=0xff;
    for(int i=0;i<100;i++){
        if(!read_reg(MARCSTATE,&v)) return false;
        if((v&31)==expected) return true;
        esp_rom_delay_us(100);
    }
    printf("MARCSTATE %02x expected %02x\n",v,expected);
    return false;
}

#include "boot.h"
#include "survey.h"
#define MASK 32767
static uint16_t edges[MASK+1],seq;
static volatile unsigned head,tail;
static volatile uint32_t lost,last_us;
static uint8_t mode,packet[MAX_BYTES],fault;
static int8_t rssi=-127,gate;
static int64_t deadline,next_frame;
static uint32_t current_epoch;
static bool stream_open;
static uint32_t notified_loss;
static void edge(void *p){
    uint32_t now=esp_timer_get_time(),dt=now-last_us;
    last_us=now;
    unsigned next=(head+1)&MASK;
    if(next==tail){lost++;return;}
    edges[head]=(gpio_get_level(GDO2)?0:0x8000)|(dt>32767?32767:dt);
    head=next;
}
static bool automatic_rx,extended_lock;
static gain_control_t gain;
static bool set_attenuation(unsigned db) {
    // FIFOTHR bits 5:4 only. Never reset the receiver or GDO interrupt.
    uint8_t old,check;
    if(!read_reg(0x03,&old))return false;
    uint8_t value=(old&~0x30u)|((db/6)<<4);
    return (old==value || write_reg(0x03,value)) &&
           read_reg(0x03,&check) && check==value;
}
static void report(void){
    uint8_t b[20]={'S',mode,(uint8_t)rssi,fault,3};
    uint32_t n=lost;
    memcpy(b+5,&n,4);
    b[9]=1;
    b[10]=esp_ota_get_running_partition()->subtype-ESP_PARTITION_SUBTYPE_APP_OTA_0;
    memcpy(b+11,esp_app_get_description()->version,9);
    notify(b,sizeof(b));
}
static void stop_radio(uint8_t error){
    gpio_intr_disable(GDO2);
    mode=0;fault=error;automatic_rx=false;
    if(!transfer(0x36,0,NULL)||!state(1)) {
        fault=5;
        puts("CC1101 idle failed, resetting");
        esp_restart();
    }
    printf("IDLE fault=%u\n",fault);
    report();
}
static void drain(void){
    uint8_t raw;
    if(!read_reg(0xf4,&raw)){stop_radio(1);return;}
    int db=(int8_t)raw/2-74;
    rssi=db< -127?-127:db;
    if(automatic_rx){
        unsigned target=gain_target(&gain,rssi,esp_timer_get_time());
        if(target!=gain.db){
            if(!set_attenuation(target)){stop_radio(1);return;}
            gain.db=target;
            if(extended_lock){
                uint8_t event[]={'J',target,(uint8_t)rssi};
                notify(event,sizeof event);
            }
        }
    }else if(rssi<gate){
        tail=head;
        if(stream_open)seq++;
        stream_open=false;
        return;
    }
    stream_open=true;
    int limit=ble_att_mtu(peer)-3;
    if(limit>244)limit=244;
    if(limit<20)return;
    if(notified_loss!=lost){
        notified_loss=lost;
        seq++;
    }
    uint8_t b[244]={'D',seq,seq>>8,(uint8_t)rssi};
    unsigned end=head,pos=tail;
    static int64_t flushed;
    int64_t now=esp_timer_get_time();
    // Pace BLE to leave airtime and mbufs for ATT control and status.
    if(now-flushed<6500 || (((end-pos)&MASK)<limit-4 && now-flushed<12000))return;
    int k=4;
    while(pos!=end && k<limit){
        uint16_t v=edges[pos];
        unsigned width=v&32767;
        if(width>0 && width<=127) b[k++]=(v>>8 & 0x80)|width;
        else {
            if(k+3>limit)break;
            b[k++]=0;b[k++]=v;b[k++]=v>>8;
        }
        pos=(pos+1)&MASK;
    }
    if(k==4)return;
    if(notify(b,k)){tail=pos;seq++;flushed=now;}
}
#include "search.h"
static void process(request_t *req){
    uint8_t *b=req->b;
    if(req->epoch!=epoch||!secured||!subscribed)return;
    if(*b=='?'){report();return;}
    if(*b=='X'){pause_update();stop_radio(0);return;}
    if(*b=='O'||*b=='W'||*b=='F'){
        if(mode)ack(*b,7);else upgrade(req);
        return;
    }
    if(updating)return;
    if(*b=='U'){
        if(mode==2){
            if(req->len!=1+(wave.bits+7)/8){stop_radio(2);return;}
            memcpy(packet,b+1,req->len-1);
            deadline=esp_timer_get_time()+1500000;
        }
        return;
    }
    if(*b=='A'){
        if(mode){report();return;}
        current_epoch=req->epoch;
        memset(&search,0,sizeof search);
        extended_lock=req->len==2;
        search.profile=FIRST_AUTO;
        lost=0;fault=0;rssi=-127;
        if(!radio_init(sweep_frequency(0),FIRST_AUTO,0x12) || !transfer(0x34,0,NULL) || !state(0x0d)){
            stop_radio(1);return;
        }
        automatic_rx=true;
        mode=3;
        search.due=esp_timer_get_time()+1800;
        report();
        return;
    }
    // Never interpret a legacy arm request ('T') as an immediate start.
    if(*b!='R' && *b!='V')return;
    if(mode){report();return;}
    uint32_t khz;
    memcpy(&khz,b+1,4);
    bool rx=*b=='R';
    // TI CC1101 PATABLE, 433 MHz nominal dBm. BLE V indices are append-only.
    //                   -30  -20  -15  -10    0   +5   +7  +10
    static const uint8_t pa[]={0x12,0x0e,0x1d,0x34,0x60,0x84,0xc8,0xc0};
    if(!valid_frequency(khz,rx)||(rx?b[5]>3:(b[5]>=sizeof(pa)/sizeof(pa[0])||!parse_wave(&wave,b,req->len)))){
        stop_radio(2);return;
    }
    current_epoch=epoch;
    if(!radio_init(khz,rx?b[5]:b[6],rx?pa[0]:pa[b[5]])){stop_radio(1);return;}
    rssi=-127;lost=0;notified_loss=0;fault=0;
    if(rx){
        gate=(int8_t)b[6];
        if(!transfer(0x34,0,NULL)||!state(0x0d)){stop_radio(1);return;}
        head=tail=seq=0;stream_open=false;last_us=esp_timer_get_time();
        mode=1;gpio_intr_enable(GDO2);
        printf("RX %lu kHz profile=%u\n",(unsigned long)khz,b[5]);
    }else{
        memcpy(packet,b+HEADER,req->len-HEADER);
        sent_frames=0;
        if(!gpio_get_level(9) || !secured || !subscribed || req->epoch!=epoch){
            stop_radio(6);return;
        }
        if(!transfer(0x35,0,NULL)||!state(0x13)){stop_radio(1);return;}
        next_frame=esp_timer_get_time();
        deadline=next_frame+1500000;
        mode=2;
    }
    report();
}
void app_main(void){
    init_board();
    ESP_ERROR_CHECK(gpio_install_isr_service(0));
    ESP_ERROR_CHECK(gpio_set_intr_type(GDO2,GPIO_INTR_ANYEDGE));
    ESP_ERROR_CHECK(gpio_isr_handler_add(GDO2,edge,NULL));
    gpio_intr_disable(GDO2);
    ESP_ERROR_CHECK(psa_crypto_init()==PSA_SUCCESS?ESP_OK:ESP_FAIL);
    start_ble();
    boot_check();
    int64_t tick=0,heartbeat=0;
    bool held=false;
    int64_t reset_start=0;
    fcntl(STDIN_FILENO,F_SETFL,O_NONBLOCK);
    while(true){
        request_t req;
        int64_t left=next_frame-esp_timer_get_time();
        TickType_t timeout=pdMS_TO_TICKS(mode!=2?1:left>2500?1:0);
        if(xQueueReceive(requests,&req,timeout))process(&req);
        int64_t now=esp_timer_get_time();
        if(updating && (update_epoch!=epoch || !secured || !subscribed || now-activity>15000000))pause_update();
        bool down=!gpio_get_level(9);
        bool press=down&&!held;
        if(!mode && comparison>=0){
            char buf[32]={0};
            int n=read(STDIN_FILENO,buf,sizeof(buf)-1);
            char expected[16];
            snprintf(expected,sizeof(expected),"PAIR %06d",comparison);
            if(press || (n>=11 && !strncmp(buf,expected,11)))confirm_pairing();
        }else if(press && mode==0 && peer==BLE_HS_CONN_HANDLE_NONE){
            reset_start=now;
        }
        if(!down || mode || peer!=BLE_HS_CONN_HANDLE_NONE)reset_start=0;
        if(reset_start && now-reset_start>8000000)forget_all_bonds();
        if(down)tick=now;
        if(down||now-tick>80000)held=down;
        if(mode && (!secured || !subscribed || current_epoch!=epoch)){stop_radio(0);continue;}
        if(mode==2 && now>deadline){stop_radio(3);continue;}
        if(press && mode){stop_radio(0);continue;}
        if(mode==3 || mode==4)search_step(now);
        if(mode==1 && automatic_rx && now>=deadline){stop_radio(0);continue;}
        if(mode==1)drain();
        if(mode==2 && now>=next_frame-400){
            if(!state(0x13)){stop_radio(1);continue;}
            unsigned count=encode_wave(&wave,packet,symbols);
            int64_t dt=next_frame-esp_timer_get_time();
            if(dt>0 && dt<=400)esp_rom_delay_us(dt);
            if(dt< -3000)next_frame=esp_timer_get_time();
            next_frame+=wave.interval;
            const rmt_transmit_config_t opts={0};
            if(rmt_transmit(tx,encoder,symbols,count*sizeof(*symbols),&opts)!=ESP_OK||
               rmt_tx_wait_all_done(tx,250)!=ESP_OK){stop_radio(4);continue;}
            if(wave.repeat && ++sent_frames>=wave.repeat)stop_radio(0);
        }
        if(now>=heartbeat){
            if(peer!=BLE_HS_CONN_HANDLE_NONE && !secured &&
               (uint32_t)(now/1000)-connected_ms>35000)
                ble_gap_terminate(peer,BLE_ERR_REM_USER_CONN_TERM);
            if(subscribed && secured)report();
            printf("%s mode=%u BLE=%u secure=%d bonds=%d/5 RSSI=%d overflow=%lu\n",device_name,mode,subscribed,secured,bond_count(),rssi,(unsigned long)lost);
            heartbeat=now+1000000;
        }
    }
}
