// Only called on app_main after authenticated BLE dispatch. Never update the running slot.
#include "esp_ota_ops.h"
#include "esp_app_desc.h"
#include "psa/crypto.h"
#include "nvs.h"
#if !CONFIG_SECURE_SIGNED_ON_UPDATE || !CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE
#error "MobileRF requires signed OTA and rollback"
#endif

typedef struct {
    uint32_t slot, size, offset;
    uint8_t sha[32];
} resume_t;
static resume_t progress;
static esp_ota_handle_t writer;
static const esp_partition_t *target;
static uint32_t update_epoch;
static int64_t activity;
static bool updating;
static bool checkpoint(bool store){
    nvs_handle_t nv;
    if(nvs_open("fw_update",NVS_READWRITE,&nv)!=ESP_OK)return false;
    size_t len=sizeof(progress);
    esp_err_t rc=store?nvs_set_blob(nv,"checkpoint",&progress,len):
        nvs_get_blob(nv,"checkpoint",&progress,&len);
    if(store && !rc)rc=nvs_commit(nv);
    nvs_close(nv);
    return !rc && len==sizeof(progress);
}
static void pause_update(void){
    if(updating)esp_ota_abort(writer);
    updating=false;
}
static void ack(uint8_t kind,uint8_t error){
    uint8_t reply[7]={'K',kind,error};
    memcpy(reply+3,&progress.offset,4);
    if(error){
        printf("OTA error=%u at %lu\n",error,(unsigned long)progress.offset);
        pause_update();
    }
    notify(reply,sizeof(reply));
}
static bool image_matches(void){
    const void *ptr;
    esp_partition_mmap_handle_t map;
    if(esp_partition_mmap(target,0,progress.size,ESP_PARTITION_MMAP_DATA,&ptr,&map)!=ESP_OK)return false;
    uint8_t sha[32];
    size_t len=0;
    bool ok=psa_hash_compute(PSA_ALG_SHA_256,ptr,progress.size,sha,sizeof sha,&len)==PSA_SUCCESS
        && len==sizeof sha && !memcmp(sha,progress.sha,len);
    esp_partition_munmap(map);
    return ok;
}
static void upgrade(request_t *req){
    const uint8_t *b=req->b;
    activity=esp_timer_get_time();
    if(*b=='O'){
        pause_update();
        target=esp_ota_get_next_update_partition(NULL);
        uint32_t size=get32(b+1);
        if(!target || size<4096 || size>target->size || size%4096){ack(*b,1);return;}
        if(!checkpoint(false) || progress.slot!=target->address || progress.size!=size ||
           memcmp(progress.sha,b+5,32) || progress.offset%65536 || progress.offset>=size){
            progress=(resume_t){.slot=target->address,.size=size};
            memcpy(progress.sha,b+5,32);
            if(!checkpoint(true)){ack(*b,2);return;}
        }
        esp_err_t err=progress.offset?
            esp_ota_resume(target,OTA_WITH_SEQUENTIAL_WRITES,progress.offset,&writer):
            esp_ota_begin(target,OTA_WITH_SEQUENTIAL_WRITES,&writer);
        if(err){ack(*b,2);return;}
        updating=true;
        update_epoch=req->epoch;
        printf("OTA %s offset=%lu total=%lu\n",target->label,(unsigned long)progress.offset,(unsigned long)size);
        ack(*b,0);
        return;
    }
    if(!updating || update_epoch!=req->epoch){ack(*b,3);return;}
    if(*b=='W'){
        unsigned n=req->len-5;
        if(get32(b+1)!=progress.offset || n>progress.size-progress.offset){ack(*b,3);return;}
        if(esp_ota_write(writer,b+5,n)!=ESP_OK){ack(*b,2);return;}
        progress.offset+=n;
        if(progress.offset%65536==0 && progress.offset<progress.size && !checkpoint(true)){ack(*b,2);return;}
        ack(*b,0);
        return;
    }
    if(progress.offset!=progress.size){ack(*b,3);return;}
    progress.offset=0;
    if(!checkpoint(true)){ack(*b,2);return;}
    if(!image_matches()){ack(*b,4);return;}
    // esp_ota_end validates the image against the running firmware's RSA signing key.
    updating=false;
    esp_err_t err=esp_ota_end(writer);
    esp_app_desc_t desc;
    if(err || esp_ota_get_partition_description(target,&desc)!=ESP_OK ||
       strncmp(desc.project_name,"mobilerf",sizeof desc.project_name)){
        printf("OTA validation: %s\n",esp_err_to_name(err));ack(*b,5);return;
    }
    if(!secured || !subscribed || epoch!=update_epoch || esp_ota_set_boot_partition(target)!=ESP_OK){
        ack(*b,6);return;
    }
    progress.offset=progress.size;
    ack(*b,0);
    printf("OTA verified %s; reboot\n",desc.version);
    vTaskDelay(pdMS_TO_TICKS(650));
    esp_restart();
}
static void boot_check(void){
    const esp_partition_t *running=esp_ota_get_running_partition();
    esp_ota_img_states_t state;
    bool trial=esp_ota_get_state_partition(running,&state)==ESP_OK && state==ESP_OTA_IMG_PENDING_VERIFY;
    printf("MobileRF %s %s trial=%u\n",esp_app_get_description()->version,running->label,trial);
    if(!trial)return;
    for(int i=0;i<100 && !ble_started;i++)vTaskDelay(pdMS_TO_TICKS(100));
    if(!ble_started || bond_count()<=0 || esp_ota_mark_app_valid_cancel_rollback()!=ESP_OK){
        esp_ota_mark_app_invalid_rollback_and_reboot();
        esp_restart();
    }
    puts("OTA self-test passed");
}
