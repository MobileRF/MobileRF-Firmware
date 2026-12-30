// Called only by the radio task. Each step yields to BLE, STOP and BOOT.
static struct {
    int8_t power[POINTS];
    peak_t peaks[CANDIDATES];
    unsigned index,count,candidate,profile,best_score,best_profile;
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
    if(search.candidate>=search.count){stop_radio(8);return;}
    peak_t p=search.peaks[search.candidate];
    if(!tune_rx(p.khz,search.profile)){stop_radio(1);return;}
    reset_edges();
    search.due=esp_timer_get_time()+400000;
}

static void search_step(int64_t now) {
    if(now<search.due)return;
    if(mode==3){
        uint8_t raw;
        if(!read_reg(0xf4,&raw)){stop_radio(1);return;}
        int db=(int8_t)raw/2-74;
        // Avoid signed int8 wrap at the receiver noise floor.
        search.power[search.index++]=db< -127?-127:db;
        if(search.index<POINTS){
            if(!tune_rx(sweep_frequency(search.index),0)){stop_radio(1);return;}
            search.due=esp_timer_get_time()+1800;
            return;
        }
        search.count=rank_peaks(search.power,search.peaks);
        mode=4;
        report();
        probe();
        return;
    }
    gpio_intr_disable(GDO2);
    unsigned score=repetition_score(edges,head);
    if(score>search.best_score){
        search.best_score=score;
        search.best_profile=search.profile;
    }
    if(++search.profile<PROFILES){probe();return;}
    if(search.best_score<80){
        search.candidate++;
        search.profile=search.best_score=0;
        probe();
        return;
    }
    peak_t p=search.peaks[search.candidate];
    if(!tune_rx(p.khz,search.best_profile)){stop_radio(1);return;}
    gate=p.dbm-35;
    if(gate> -82)gate=-82;
    if(gate< -115)gate=-115;
    uint8_t lock[9]={'L',0,0,0,0,search.best_profile,(uint8_t)gate,(uint8_t)p.dbm,search.best_score};
    memcpy(lock+1,&p.khz,4);
    if(!notify(lock,sizeof lock)){stop_radio(9);return;}
    reset_edges();
    mode=1;
    deadline=esp_timer_get_time()+24000000;
    report();
}
