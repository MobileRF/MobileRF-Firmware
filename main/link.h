// Single central. All CC1101 and RMT operations stay on app_main.
#include "nvs_flash.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "host/ble_hs.h"
#include "host/util/util.h"
#include "host/ble_uuid.h"
#include "host/ble_sm.h"
#include "host/ble_store.h"
#include "esp_mac.h"
#include <unistd.h>
#include <fcntl.h>
void ble_store_config_init(void);
#include "services/gap/ble_svc_gap.h"
#include "services/gatt/ble_svc_gatt.h"

typedef struct { uint8_t b[244],len; uint32_t epoch; } request_t;
static QueueHandle_t requests;
static volatile uint16_t peer=BLE_HS_CONN_HANDLE_NONE;
static volatile uint32_t epoch;
static volatile bool subscribed,secured;
static char device_name[14];
static volatile int comparison=-1;
static volatile uint32_t connected_ms;
#if CONFIG_BT_NIMBLE_MAX_BONDS != 5 || !CONFIG_BT_NIMBLE_NVS_PERSIST || CONFIG_BT_NIMBLE_MAX_CCCDS < 10
#error "Refresh sdkconfig from sdkconfig.defaults for five persistent bonds and their subscriptions"
#endif
static int bond_count(void){
    ble_addr_t saved[CONFIG_BT_NIMBLE_MAX_BONDS];
    int n=0;
    return ble_store_util_bonded_peers(saved,&n,CONFIG_BT_NIMBLE_MAX_BONDS)==0 ? n : -1;
}
static void confirm_pairing(void){
    uint16_t conn=peer;
    if(comparison<0 || conn==BLE_HS_CONN_HANDLE_NONE)return;
    comparison=-1;
    struct ble_sm_io io={.action=BLE_SM_IOACT_NUMCMP,.numcmp_accept=1};
    int rc=ble_sm_inject_io(conn,&io);
    printf("Pairing confirm rc=%d\n",rc);
}
static void forget_all_bonds(void){
    secured=false;
    epoch++;
    if(peer!=BLE_HS_CONN_HANDLE_NONE)ble_gap_terminate(peer,BLE_ERR_REM_USER_CONN_TERM);
    int rc=ble_store_clear();
    printf("All local bindings cleared rc=%d\n",rc);
    if(!rc)esp_restart();
}

static uint16_t value_handle;
static uint8_t addr_type;
#define UUID(n) BLE_UUID128_INIT(0x9d,0xc2,0x9a,0x6b,0x43,0x73,0x29,0xbf,0x3c,0x48,0xee,0x5e,n,0xa0,0x13,0x0f)
static const ble_uuid128_t service=UUID(0), control=UUID(1);

static int access_cb(uint16_t conn,uint16_t attr,struct ble_gatt_access_ctxt *ctx,void *arg) {
    if(!secured || !subscribed || peer!=conn) return BLE_ATT_ERR_UNLIKELY;
    int len=OS_MBUF_PKTLEN(ctx->om);
    request_t r={.epoch=epoch};
    if(len<1||len>sizeof(r.b)||os_mbuf_copydata(ctx->om,0,len,r.b)) return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
    int expected=0;
    switch(r.b[0]){
    case 'O':expected=37;break;
    case 'W':if(len>5)expected=len;break;
    case 'A':expected=(len==2 && r.b[1]==1)?2:1;break;
    case 'F':case 'X': case '?':expected=1;break;
    case 'U':if(len>1 && len<=1+MAX_BYTES)expected=len;break;
    case 'V':if(len>HEADER)expected=len;break;
    case 'R':expected=7;break;
    }
    r.len=len;
    if(len!=expected) return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
    if(r.b[0]=='X'){r.epoch=++epoch;xQueueReset(requests);}
    return xQueueSend(requests,&r,0)?0:BLE_ATT_ERR_INSUFFICIENT_RES;
}

static const struct ble_gatt_svc_def services[]={
    {.type=BLE_GATT_SVC_TYPE_PRIMARY,.uuid=&service.u,
     .characteristics=(struct ble_gatt_chr_def[]){
        {.uuid=&control.u,.access_cb=access_cb,.val_handle=&value_handle,
         .flags=BLE_GATT_CHR_F_WRITE|BLE_GATT_CHR_F_WRITE_ENC|BLE_GATT_CHR_F_WRITE_AUTHEN|BLE_GATT_CHR_F_NOTIFY},{0}}},
    {0}
};
static bool notify(const uint8_t *data,int len) {
    if(!secured || !subscribed || peer==BLE_HS_CONN_HANDLE_NONE) return false;
    struct os_mbuf *om=ble_hs_mbuf_from_flat(data,len);
    return om && ble_gatts_notify_custom(peer,value_handle,om)==0;
}
static volatile bool ble_started;
static void advertise(void);
static int gap_cb(struct ble_gap_event *e,void *arg){
    switch(e->type){
    case BLE_GAP_EVENT_CONNECT:
        if(e->connect.status) advertise();
        else {
            secured=false; subscribed=false; comparison=-1;
            connected_ms=esp_timer_get_time()/1000;
            peer=e->connect.conn_handle;
            epoch++;
            puts("BLE connected");
        }
        break;
    case BLE_GAP_EVENT_REPEAT_PAIRING:
        return BLE_GAP_REPEAT_PAIRING_IGNORE;
    case BLE_GAP_EVENT_PASSKEY_ACTION:
        if(e->passkey.params.action!=BLE_SM_IOACT_NUMCMP){
            ble_gap_terminate(e->passkey.conn_handle,BLE_ERR_REM_USER_CONN_TERM);
        }else{
            comparison=e->passkey.params.numcmp;
            printf("PAIR %06d - check phone then press BOOT\n",comparison);
            fflush(stdout);
        }
        break;
    case BLE_GAP_EVENT_ENC_CHANGE: {
        struct ble_gap_conn_desc d;
        secured=!e->enc_change.status && !ble_gap_conn_find(e->enc_change.conn_handle,&d)
            && d.sec_state.encrypted && d.sec_state.authenticated && d.sec_state.bonded;
        printf("Authenticated bond=%d\n",secured);
        if(!secured)ble_gap_terminate(e->enc_change.conn_handle,BLE_ERR_REM_USER_CONN_TERM);
        break;
    }
    case BLE_GAP_EVENT_SUBSCRIBE:
        if(e->subscribe.attr_handle==value_handle) {
            subscribed=e->subscribe.cur_notify;
            if(!subscribed) epoch++;
            printf("subscribe=%d\n",subscribed);
        }
        break;
    case BLE_GAP_EVENT_DISCONNECT:
        secured=false;comparison=-1;subscribed=false;peer=BLE_HS_CONN_HANDLE_NONE;epoch++;
        puts("BLE disconnected");advertise();break;
    case BLE_GAP_EVENT_ADV_COMPLETE:advertise();break;
    }
    return 0;
}
static void advertise(void){
    struct ble_hs_adv_fields f={.flags=BLE_HS_ADV_F_DISC_GEN|BLE_HS_ADV_F_BREDR_UNSUP,
        .uuids128=(ble_uuid128_t*)&service,.num_uuids128=1,.uuids128_is_complete=1,
    };
    struct ble_hs_adv_fields scan={.name=(uint8_t*)device_name,.name_len=strlen(device_name),.name_is_complete=1};
    struct ble_gap_adv_params p={.conn_mode=BLE_GAP_CONN_MODE_UND,.disc_mode=BLE_GAP_DISC_MODE_GEN};
    int rc=ble_gap_adv_set_fields(&f);
    if(!rc)rc=ble_gap_adv_rsp_set_fields(&scan);
    if(!rc)rc=ble_gap_adv_start(addr_type,NULL,BLE_HS_FOREVER,&p,gap_cb,NULL);
    if(!rc)ble_started=true;
    printf("MobileRF advertising rc=%d\n",rc);
}
static void sync_cb(void){
    if(!ble_hs_util_ensure_addr(0)&&!ble_hs_id_infer_auto(0,&addr_type)) advertise();
}
static void host(void *p){nimble_port_run();nimble_port_freertos_deinit();}
static void start_ble(void){
    ESP_ERROR_CHECK(nvs_flash_init());
    requests=xQueueCreate(16,sizeof(request_t));
    assert(requests);
    ESP_ERROR_CHECK(nimble_port_init());
    uint8_t mac[6];
    ESP_ERROR_CHECK(esp_read_mac(mac,ESP_MAC_BT));
    snprintf(device_name,sizeof(device_name),"MobileRF-%02X%02X",mac[4],mac[5]);
    ble_hs_cfg.sync_cb=sync_cb;
    ble_hs_cfg.sm_io_cap=BLE_HS_IO_DISPLAY_YESNO;
    ble_hs_cfg.sm_bonding=1;
    ble_hs_cfg.sm_mitm=1;
    ble_hs_cfg.sm_sc=1;
    ble_hs_cfg.sm_sc_only=1;
    ble_hs_cfg.sm_our_key_dist=BLE_SM_PAIR_KEY_DIST_ENC|BLE_SM_PAIR_KEY_DIST_ID;
    ble_hs_cfg.sm_their_key_dist=BLE_SM_PAIR_KEY_DIST_ENC|BLE_SM_PAIR_KEY_DIST_ID;
    ble_store_config_init();
    // FULL is a preflight check. Only evict when persisting a new bond
    // overflows the store. NimBLE restores NVS entries in bond_count order.
    ble_hs_cfg.store_status_cb=ble_store_util_status_rr;
    ble_svc_gap_init();ble_svc_gatt_init();
    ESP_ERROR_CHECK(ble_svc_gap_device_name_set(device_name));
    ESP_ERROR_CHECK(ble_gatts_count_cfg(services));
    ESP_ERROR_CHECK(ble_gatts_add_svcs(services));
    nimble_port_freertos_init(host);
}
