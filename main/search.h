// Called only by the radio task. Each step yields to BLE, STOP and BOOT.
static struct {
    int8_t power[POINTS];
    peak_t peak;
    unsigned index,profile;
    bool settling;
    int64_t due;
} search;

static bool tune_rx(uint32_t khz,uint8_t profile) {
    if(!valid_frequency(khz,true) || !transfer(0x36,0,NULL) || !state(1)) return false;
    if(!radio_init(khz,profile,0x12) || !transfer(0x34,0,NULL) || !state(0x0d))return false;
    return true;
}

static void reset_edges(void) {
    head=tail=seq=0;
    lost=notified_loss=0;
    stream_open=false;
    last_us=esp_timer_get_time();
    gpio_intr_enable(GDO2);
}

static void probe(void) {
    if(search.profile==FIRST_AUTO)search.peak=next_peak(search.power);
    peak_t p=search.peak;
    if(!p.khz){stop_radio(8);return;}
    if(!tune_rx(p.khz,search.profile)){stop_radio(1);return;}
    gain_start(&gain,p.dbm,esp_timer_get_time());
    if(!set_attenuation(gain.db)){stop_radio(1);return;}
    gate=acquisition_gate(p.dbm);
    // 0.6.0 clients only accept lock thresholds up to -82 dBm.
    if(!extended_lock && gate> -82)gate=-82;
    search.settling=true;
    search.due=esp_timer_get_time()+1800;
}

static void search_step(int64_t now) {
    if((mode==3 || search.settling) && now<search.due)return;
    if(mode==3){
        uint8_t raw;
        if(!read_reg(0xf4,&raw)){stop_radio(1);return;}
        int db=(int8_t)raw/2-74;
        // Avoid signed int8 wrap at the receiver noise floor.
        search.power[search.index++]=db< -127?-127:db;
        if(search.index<POINTS){
            if(!tune_rx(sweep_frequency(search.index),FIRST_AUTO)){stop_radio(1);return;}
            search.due=esp_timer_get_time()+1800;
            return;
        }

        mode=4;
        report();
        probe();
        return;
    }
    if(search.settling){
        search.settling=false;
        reset_edges();
        search.due=now+400000;
        return;
    }
    uint8_t raw;
    if(!read_reg(0xf4,&raw)){stop_radio(1);return;}
    int db=(int8_t)raw/2-74;
    unsigned end=head;
    // Preserve pre-trigger edges, including low portions of OOK symbols.
    if(db+(int)gain.db>=gate && end>tail && has_data(edges+tail,end-tail)){
        // Retain the short burst that triggered the lock, without retuning.
        rssi=db;
        uint8_t lock[9]={'L',0,0,0,0,search.profile,(uint8_t)gate,(uint8_t)search.peak.dbm,gain.db};
        memcpy(lock+1,&search.peak.khz,4);
        if(!notify(lock,extended_lock?9:8)){stop_radio(9);return;}
        mode=1;
        deadline=esp_timer_get_time()+24000000;
        report();
        return;
    }
    if(now>=search.due){
        gpio_intr_disable(GDO2);
        if(++search.profile>LAST_AUTO)search.profile=FIRST_AUTO;
        probe();
    }
}
