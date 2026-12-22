#include "voice.h"
#include <string.h>
#include <stdatomic.h>
#include "esp_log.h"
#include "esp_wifi.h"
#include "esp_mac.h"
#include "esp_timer.h"
#include "esp_random.h"
#include "esp_http_client.h"
#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs.h"
#include "cJSON.h"
#include "driver/i2s_std.h"
#include "esp_codec_dev.h"
#include "esp_codec_dev_defaults.h"
#include "model_path.h"
#include "esp_wn_models.h"
#include "esp_opus_enc.h"
#include "esp_opus_dec.h"

#define TAGV "voice"
#define API "https://api.tenclass.net/xiaozhi/ota/"
#define DELAY(n) vTaskDelay(pdMS_TO_TICKS(n))
static int64_t clock_ms(void){return esp_timer_get_time()/1000;}
static i2c_master_bus_handle_t audio_bus;
static i2c_master_dev_handle_t expander;
static QueueHandle_t states;
static atomic_bool enabled,trigger,abort_chat,registered;
static VoiceUI current;
static const char *field(cJSON *o,const char *key){
    cJSON *v=cJSON_GetObjectItemCaseSensitive(o,key);
    return cJSON_IsString(v)?v->valuestring:"";
}
static void display(VoiceMode m,const char *code){
    VoiceUI u={.mode=m};
    if(code) strlcpy(u.code,code,sizeof u.code);
    xQueueOverwrite(states,&u);
    ESP_LOGI(TAGV,"state=%d",m);
}
VoiceUI voice_status(void){
    if(states) xQueueReceive(states,&current,0);
    return current;
}
void voice_enable(bool ok){
    enabled=ok;
    if(!ok) abort_chat=true;
}
void voice_click(void){trigger=true;}
void voice_cancel(void){abort_chat=true;trigger=false;}

static char id[37],mac[18];
static bool identity(void){
    uint8_t addr[6],r[16];
    if(esp_read_mac(addr,ESP_MAC_WIFI_STA)!=ESP_OK) return false;
    snprintf(mac,sizeof mac,MACSTR,MAC2STR(addr));
    nvs_handle_t h;
    if(nvs_open("xz_voice",NVS_READWRITE,&h)!=ESP_OK) return false;
    size_t len=sizeof r;
    esp_err_t e=nvs_get_blob(h,"uuid",r,&len);
    if(e==ESP_ERR_NVS_NOT_FOUND){
        esp_fill_random(r,16);
        r[6]=(r[6]&15)|64;r[8]=(r[8]&63)|128;
        e=nvs_set_blob(h,"uuid",r,16);
        if(!e) e=nvs_commit(h);
    }
    nvs_close(h);
    if(e || len!=16) return false;
    for(int i=0,j=0;i<16;i++){
        if(i==4 || i==6 || i==8 || i==10) id[j++]='-';
        snprintf(id+j,3,"%02x",r[i]);j+=2;
    }
    return true;
}
typedef struct {char *data;int used;bool overflow;} Reply;
static esp_err_t incoming(esp_http_client_event_t *e){
    Reply *r=e->user_data;
    if(e->event_id==HTTP_EVENT_ON_DATA){
        if(r->used+e->data_len>=16384) r->overflow=true;
        else{memcpy(r->data+r->used,e->data,e->data_len);r->used+=e->data_len;}
    }
    return ESP_OK;
}
static int request(bool activate,cJSON **result){
    char payload[768];
    snprintf(payload,sizeof payload,"{\"version\":2,\"language\":\"zh-CN\",\"flash_size\":16777216,"
        "\"mac_address\":\"%s\",\"uuid\":\"%s\",\"chip_model_name\":\"esp32s3\","
        "\"application\":{\"name\":\"esp32_timetable\",\"version\":\"2.6.0-timetable\",\"idf_version\":\"%s\"},"
        "\"board\":{\"type\":\"atk-dnesp32s3\",\"name\":\"atk-dnesp32s3\",\"manufacturer\":\"alientek\",\"mac\":\"%s\"}}",
        mac,id,esp_get_idf_version(),mac);
    Reply reply={.data=heap_caps_calloc(1,16384,MALLOC_CAP_SPIRAM)};
    if(!reply.data) return 0;
    esp_http_client_config_t cfg={.url=activate?API "activate":API,.timeout_ms=14000,.disable_auto_redirect=true,
        .crt_bundle_attach=esp_crt_bundle_attach,.method=HTTP_METHOD_POST,.event_handler=incoming,.user_data=&reply};
    esp_http_client_handle_t h=esp_http_client_init(&cfg);
    if(!h){free(reply.data);return 0;}
    esp_http_client_set_header(h,"Content-Type","application/json");
    esp_http_client_set_header(h,"Activation-Version","1");
    esp_http_client_set_header(h,"Device-Id",mac);
    esp_http_client_set_header(h,"Client-Id",id);
    esp_http_client_set_header(h,"User-Agent","atk-dnesp32s3/2.6.0-timetable");
    esp_http_client_set_header(h,"Accept-Language","zh-CN");
    esp_http_client_set_post_field(h,activate?"{}":payload,activate?2:strlen(payload));
    esp_err_t err=esp_http_client_perform(h);
    int status=err?0:esp_http_client_get_status_code(h);
    esp_http_client_cleanup(h);
    ESP_LOGI(TAGV,"%s status=%d bytes=%d",activate?"binding":"cloud",status,reply.used);
    if(result && status==200 && !reply.overflow) *result=cJSON_Parse(reply.data);
    free(reply.data);
    return status;
}
static cJSON *broker;
static void cloud(void *arg){
    while(!enabled) DELAY(500);
    if(!identity()){ESP_LOGE(TAGV,"identity unavailable");vTaskDelete(NULL);return;}
    while(1){
        if(!enabled || registered){DELAY(500);continue;}
        cJSON *root=NULL;
        request(false,&root);
        cJSON *a=cJSON_GetObjectItem(root,"activation");
        cJSON *m=cJSON_GetObjectItem(root,"websocket");
        ESP_LOGI(TAGV,"activation=%d mqtt=%d websocket=%d",!!a,!!cJSON_GetObjectItem(root,"mqtt"),!!m);
        if(*field(a,"code")){
            display(V_BIND,field(a,"code"));
            bool challenge=*field(a,"challenge")!=0;
            cJSON_Delete(root);
            for(int i=0;i<(challenge?30:1) && enabled;i++){
                DELAY(challenge?4500:14000);
                if(!challenge || request(true,NULL)!=202) break;
            }
        }else if(!strncmp(field(m,"url"),"wss://",6)){
            broker=cJSON_DetachItemViaPointer(root,m);
            cJSON_Delete(root);
            display(V_IDLE,NULL);
            registered=true;
        }else{
            cJSON_Delete(root);DELAY(30000);
        }
    }
}
static i2s_chan_handle_t tx,rx;
static esp_codec_dev_handle_t codec;
static void speaker(bool on){
    uint8_t cmd[]={2,on?0xfb:0xff};
    i2c_master_transmit(expander,cmd,2,100);
}
static bool audio_init(void){
    speaker(false);
    uint8_t cmd[]={6,0xfb};
    if(i2c_master_transmit(expander,cmd,2,100)) return false;
    i2s_chan_config_t ch=I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0,I2S_ROLE_MASTER);
    ch.auto_clear=true;
    ch.dma_desc_num=6;ch.dma_frame_num=160;
    i2s_std_config_t fmt={
        .clk_cfg=I2S_STD_CLK_DEFAULT_CONFIG(16000),
        .slot_cfg=I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT,I2S_SLOT_MODE_STEREO),
        .gpio_cfg={.mclk=3,.bclk=46,.ws=9,.dout=10,.din=14}
    };
    if(i2s_new_channel(&ch,&tx,&rx)||i2s_channel_init_std_mode(tx,&fmt)||
       i2s_channel_init_std_mode(rx,&fmt)||i2s_channel_enable(tx)||i2s_channel_enable(rx)) return false;
    audio_codec_i2s_cfg_t data={.port=0,.rx_handle=rx,.tx_handle=tx};
    audio_codec_i2c_cfg_t ctrl={.port=0,.addr=ES8388_CODEC_DEFAULT_ADDR,.bus_handle=audio_bus};
    es8388_codec_cfg_t chip={
        .ctrl_if=audio_codec_new_i2c_ctrl(&ctrl),.gpio_if=audio_codec_new_gpio(),
        .codec_mode=ESP_CODEC_DEV_WORK_MODE_BOTH,.pa_pin=-1,
        .hw_gain={.pa_voltage=5,.codec_dac_voltage=3.3}
    };
    if(!chip.ctrl_if || !chip.gpio_if) return false;
    esp_codec_dev_cfg_t cfg={.dev_type=ESP_CODEC_DEV_TYPE_IN_OUT,.codec_if=es8388_codec_new(&chip),
                            .data_if=audio_codec_new_i2s_data(&data)};
    if(!cfg.codec_if || !cfg.data_if || !(codec=esp_codec_dev_new(&cfg))) return false;
    esp_codec_dev_sample_info_t sample={.bits_per_sample=16,.channel=2,.sample_rate=16000};
    if(esp_codec_dev_open(codec,&sample) || esp_codec_dev_set_in_gain(codec,24) ||
       esp_codec_dev_set_out_vol(codec,85) || esp_codec_dev_set_out_mute(codec,false)) return false;
    uint8_t vol=31;
    for(int reg=46;reg<=49;reg++) chip.ctrl_if->write_reg(chip.ctrl_if,reg,1,&vol,1);
    return true;
}
static int16_t *stereo,*mono;
static int mic_side;
static bool capture(int count){
    size_t n=0;
    if(i2s_channel_read(rx,stereo,count*4,&n,400)!=ESP_OK || n!=count*4) return false;
    for(int i=0;i<count;i++) mono[i]=stereo[i*2+mic_side];
    return true;
}
#include "dialogue.inc"
static void audio(void *arg){
    if(!audio_init()){ESP_LOGE(TAGV,"codec init failed");goto end;}
    ESP_LOGI(TAGV,"codec ready");
    srmodel_list_t *models=esp_srmodel_init("model");
    char *name=models?esp_srmodel_filter(models,ESP_WN_PREFIX,NULL):NULL;
    const esp_wn_iface_t *wn=name?esp_wn_handle_from_name(name):NULL;
    model_iface_data_t *model=wn?wn->create(name,DET_MODE_90):NULL;
    if(!model) goto end;
    int count=wn->get_samp_chunksize(model);
    ESP_LOGI(TAGV,"WakeNet ready, samples=%d channels=%d rate=%d",count,wn->get_channel_num(model),wn->get_samp_rate(model));
    if(count<1 || count>1920 || wn->get_channel_num(model)!=1 || wn->get_samp_rate(model)!=16000) goto end;
    mono=heap_caps_malloc(4096,MALLOC_CAP_SPIRAM);
    stereo=heap_caps_malloc(8192,MALLOC_CAP_SPIRAM);
    if(!mono||!stereo) goto end;
    int frames=0;unsigned peak[2]={0};
    while(1){
        if(!capture(count)){DELAY(50);continue;}
        if(frames<200){
            for(int i=0;i<count*2;i++){
                unsigned p=abs(stereo[i]);
                if(p>peak[i%2]) peak[i%2]=p;
            }
            if(++frames%50==0){
                ESP_LOGI(TAGV,"mic peak L=%u R=%u",peak[0],peak[1]);
                if(peak[0]<20 && peak[1]>100) mic_side=1;
                peak[0]=peak[1]=0;
            }
        }
        bool wake=wn->detect(model,mono)>0;
        bool button=atomic_exchange(&trigger,false);
        if(wake || button){
            ESP_LOGI(TAGV,"wake %s",wake?"local":"button");
            if(enabled && registered){
                abort_chat=false;
                converse();
                /* Note: esp-sr 2.2.0 wakenet9 model_clean has an off-by-one NULL deref bug.
                 * detect() already resets trigger state; just flush stale I2S RX DMA samples. */
                capture(count);
                capture(count);
            }
        }
    }
end:
    ESP_LOGE(TAGV,"audio unavailable");
    vTaskDelete(NULL);
}
void voice_start(i2c_master_bus_handle_t bus,i2c_master_dev_handle_t xl){
    audio_bus=bus;expander=xl;
    states=xQueueCreate(1,sizeof(VoiceUI));
    if(!states) return;
    ESP_LOGI(TAGV,"heap int=%u largest=%u",
        (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT),
        (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT));
    if(xTaskCreatePinnedToCore(audio,"audio",65536,NULL,5,NULL,1)!=pdPASS) ESP_LOGE(TAGV,"no audio task");
    if(xTaskCreate(cloud,"xz-cloud",9216,NULL,2,NULL)!=pdPASS) ESP_LOGE(TAGV,"no cloud task");
}
