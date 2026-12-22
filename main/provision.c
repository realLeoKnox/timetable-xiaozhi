#include "provision.h"
#include "credentials.h"
#include "esp_wifi.h"
#include "esp_event.h"
#include "esp_netif.h"
#include "esp_http_server.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/queue.h"
#include "nvs.h"
#include "cJSON.h"
#include "lwip/sockets.h"

#define IP_READY BIT0
#define RETRY BIT1
#define AP_SECONDS 300
static const char *TAG="setup";
static network_t saved,trial;
static esp_netif_t *sta;
static QueueHandle_t incoming;
static EventGroupHandle_t events;
static httpd_handle_t server;
static char *names;
static char hotspot[24],pin[13];
static net_phase_t phase;
static int64_t deadline, retry_at, first_try;
static bool boot_check, running;
extern const char setup_html[] asm("_binary_setup_html_start");

static int64_t ms(void){return esp_timer_get_time()/1000;}
net_phase_t net_phase(void){return phase;}
const char *net_name(void){return hotspot;}
const char *net_pin(void){return pin;}
int net_remaining(void){
    int64_t left=deadline-ms();
    return left>0?(int)((left+999)/1000):0;
}
bool net_online(void){
    return (phase==NET_NORMAL || phase==NET_SAVED) &&
           (xEventGroupGetBits(events)&IP_READY);
}
static void event(void *arg,esp_event_base_t base,int32_t id,void *data){
    if(base==WIFI_EVENT && id==WIFI_EVENT_STA_DISCONNECTED){
        xEventGroupClearBits(events,IP_READY);
        xEventGroupSetBits(events,RETRY);
    }else if(base==IP_EVENT && id==IP_EVENT_STA_GOT_IP){
        xEventGroupClearBits(events,RETRY);
        xEventGroupSetBits(events,IP_READY);
    }
}
static void stop_radio(void){
    if(running) esp_wifi_stop();
    running=false;
    retry_at=0;
    xEventGroupClearBits(events,IP_READY|RETRY);
}
static bool start_sta(const network_t *net){
    stop_radio();
    wifi_config_t c={0};
    memcpy(c.sta.ssid,net->ssid,32);
    memcpy(c.sta.password,net->password,64);
    c.sta.threshold.authmode=WIFI_AUTH_WPA2_PSK;
    c.sta.sae_pwe_h2e=WPA3_SAE_PWE_BOTH;
    if(esp_wifi_set_mode(WIFI_MODE_STA)!=ESP_OK ||
       esp_wifi_set_config(WIFI_IF_STA,&c)!=ESP_OK ||
       esp_wifi_start()!=ESP_OK) return false;
    running=true;
    if(esp_wifi_connect()!=ESP_OK) retry_at=ms()+1500;
    return true;
}
static bool persist(void){
    nvs_handle_t h;
    if(nvs_open("timetable",NVS_READWRITE,&h)!=ESP_OK) return false;
    esp_err_t e=nvs_set_blob(h,"network",&trial,sizeof trial);
    if(e==ESP_OK) e=nvs_commit(h);
    nvs_close(h);
    return e==ESP_OK;
}
static void load_saved(void){
    nvs_handle_t h;
    if(nvs_open("timetable",NVS_READONLY,&h)==ESP_OK){
        size_t n=sizeof saved;
        esp_err_t e=nvs_get_blob(h,"network",&saved,&n);
        nvs_close(h);
        if(e==ESP_OK && n==sizeof saved && saved.ssid[0]) return;
    }
    // The preceding firmware stored the STA config using the IDF WiFi driver.
    wifi_config_t old={0};
    if(esp_wifi_get_config(WIFI_IF_STA,&old)==ESP_OK &&
       strncmp((char*)old.sta.ssid,"YOUR_WIFI_SSID",32)!=0){
        memcpy(saved.ssid,old.sta.ssid,32);
        memcpy(saved.password,old.sta.password,64);
    }
}
static void scan(void){
    wifi_ap_record_t *list=calloc(24,sizeof(*list));
    cJSON *array=cJSON_CreateArray();
    uint16_t count=24;
    wifi_scan_config_t cfg={.scan_time.active={.min=55,.max=120}};
    if(esp_wifi_set_mode(WIFI_MODE_STA)==ESP_OK && esp_wifi_start()==ESP_OK){
        running=true;
        static const char chars[]="ABCDEFGHJKLMNPQRSTUVWXYZ23456789";
        for(int i=0;i<12;i++) pin[i]=chars[esp_random()%32];

        if(array && list && esp_wifi_scan_start(&cfg,true)==ESP_OK &&
           esp_wifi_scan_get_ap_records(&count,list)==ESP_OK){
            for(int i=0;i<count;i++){
                const char *s=(char*)list[i].ssid;
                int a=list[i].authmode;
                if(*s && (a==WIFI_AUTH_WPA2_PSK || a==WIFI_AUTH_WPA_WPA2_PSK ||
                          a==WIFI_AUTH_WPA3_PSK || a==WIFI_AUTH_WPA2_WPA3_PSK))
                    cJSON_AddItemToArray(array,cJSON_CreateString(s));
            }
        }
        stop_radio();
    }
    free(list);
    names=array?cJSON_PrintUnformatted(array):NULL;
    cJSON_Delete(array);
}
static esp_err_t serve(httpd_req_t *r){
    char host[32];
    if(httpd_req_get_hdr_value_str(r,"Host",host,sizeof host)!=ESP_OK ||
       (strcmp(host,"192.168.4.1") && strcmp(host,"192.168.4.1:80")))
        return httpd_resp_send_err(r,HTTPD_403_FORBIDDEN,"Invalid host");
    httpd_resp_set_hdr(r,"Cache-Control","no-store");
    httpd_resp_set_hdr(r,"X-Frame-Options","DENY");
    httpd_resp_set_hdr(r,"X-Content-Type-Options","nosniff");
    if(r->method==HTTP_GET){
        if(strcmp(r->uri,"/networks")==0){
            httpd_resp_set_type(r,"application/json");
            return httpd_resp_sendstr(r,names?names:"[]");
        }
        httpd_resp_set_type(r,"text/html; charset=utf-8");
        return httpd_resp_sendstr(r,setup_html);
    }
    char marker[10];
    if(httpd_req_get_hdr_value_str(r,"X-Timetable",marker,sizeof marker)!=ESP_OK ||
       strcmp(marker,"setup") || r->content_len<10 || r->content_len>96)
        return httpd_resp_send_err(r,HTTPD_400_BAD_REQUEST,"Invalid request");
    char buf[96];
    int done=0;
    int64_t end=ms()+4000;
    while(done<r->content_len){
        int n=httpd_req_recv(r,buf+done,r->content_len-done);
        if(n<=0 || ms()>end) return ESP_FAIL;
        done+=n;
    }
    network_t candidate;
    if(!parse_network(buf,done,&candidate))
        return httpd_resp_send_err(r,HTTPD_400_BAD_REQUEST,"Invalid network");
    if(xQueueSend(incoming,&candidate,0)!=pdTRUE)
        return httpd_resp_send_err(r,HTTPD_400_BAD_REQUEST,"Busy");
    return httpd_resp_sendstr(r,"OK");
}
static void close_portal(void){
    if(server){httpd_stop(server);server=NULL;}
    if(names){cJSON_free(names);names=NULL;}
    xQueueReset(incoming);
    memset(pin,0,sizeof pin);
    stop_radio();
}
static void restore(bool error){
    close_portal();
    memset(&trial,0,sizeof trial);
    phase=error?NET_ERROR:NET_NORMAL;
    if(saved.ssid[0] && !start_sta(&saved)) phase=NET_ERROR;
    deadline=ms()+4500;
    ESP_LOGI(TAG,"portal closed; previous network retained");
}
void net_cancel(void){restore(false);}
void net_open(void){
    boot_check=false;
    stop_radio();
    scan();
    if(!pin[0]){restore(true);return;}
    wifi_config_t c={0};
    uint8_t mac[6]={0};
    esp_wifi_get_mac(WIFI_IF_AP,mac);
    snprintf(hotspot,sizeof hotspot,"Timetable-%02X%02X",mac[4],mac[5]);
    strlcpy((char*)c.ap.ssid,hotspot,sizeof c.ap.ssid);
    strlcpy((char*)c.ap.password,pin,sizeof c.ap.password);
    c.ap.authmode=WIFI_AUTH_WPA2_PSK;
    c.ap.max_connection=1;
    c.ap.channel=6;
    if(esp_wifi_set_mode(WIFI_MODE_AP)!=ESP_OK ||
       esp_wifi_set_config(WIFI_IF_AP,&c)!=ESP_OK ||
       esp_wifi_start()!=ESP_OK){restore(true);return;}
    running=true;
    httpd_config_t cfg=HTTPD_DEFAULT_CONFIG();
    cfg.max_open_sockets=4; cfg.lru_purge_enable=true; cfg.stack_size=6144;
    cfg.recv_wait_timeout=3;cfg.send_wait_timeout=3;
    httpd_uri_t routes[]={
        {.uri="/",.method=HTTP_GET,.handler=serve},
        {.uri="/networks",.method=HTTP_GET,.handler=serve},
        {.uri="/join",.method=HTTP_POST,.handler=serve}
    };
    if(httpd_start(&server,&cfg)!=ESP_OK){server=NULL;restore(true);return;}
    for(int i=0;i<3;i++) if(httpd_register_uri_handler(server,&routes[i])!=ESP_OK){
        restore(true);return;
    }
    phase=NET_PORTAL;
    deadline=ms()+AP_SECONDS*1000;
    ESP_LOGI(TAG,"portal ready");
}
void net_init(void){
    events=xEventGroupCreate();
    incoming=xQueueCreate(1,sizeof(network_t));
    ESP_ERROR_CHECK(events && incoming?ESP_OK:ESP_ERR_NO_MEM);
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    sta=esp_netif_create_default_wifi_sta();
    esp_netif_create_default_wifi_ap();
    wifi_init_config_t cfg=WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));
    esp_log_level_set("wifi",ESP_LOG_WARN);
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    load_saved();
    ESP_ERROR_CHECK(esp_wifi_set_storage(WIFI_STORAGE_RAM));
    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT,WIFI_EVENT_STA_DISCONNECTED,event,NULL));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT,IP_EVENT_STA_GOT_IP,event,NULL));
    if(!saved.ssid[0] || !start_sta(&saved)){net_open();return;}
    boot_check=true;first_try=ms();
}
bool net_poll(void){
    EventBits_t bits=xEventGroupGetBits(events);
    int64_t now=ms();
    if(phase==NET_PORTAL){
        if(xQueueReceive(incoming,&trial,0)){
            phase=NET_SUBMIT; deadline=now+1000;return true;
        }
        if(now>=deadline){net_cancel();return true;}
        return false;
    }
    if(phase==NET_SUBMIT){
        if(now>=deadline){
            close_portal();
            phase=NET_VERIFY;deadline=ms()+25000;
            if(!start_sta(&trial)) restore(true);
            ESP_LOGI(TAG,"testing network");
            return true;
        }
        return false;
    }
    if(phase==NET_VERIFY){
        wifi_ap_record_t ap;
        esp_netif_ip_info_t info;
        if((bits&IP_READY) && esp_wifi_sta_get_ap_info(&ap)==ESP_OK &&
           !strncmp((char*)ap.ssid,(char*)trial.ssid,32) && esp_netif_get_ip_info(sta,&info)==ESP_OK && info.ip.addr){
            if(!persist()){restore(true);return true;}
            saved=trial;memset(&trial,0,sizeof trial);
            phase=NET_SAVED;deadline=now+3000;
            ESP_LOGI(TAG,"new network saved after DHCP");
            return true;
        }
        if(now>=deadline){restore(true);return true;}
    }else if((phase==NET_ERROR || phase==NET_SAVED) && now>=deadline){
        phase=NET_NORMAL;return true;
    }
    if(bits&IP_READY){boot_check=false;retry_at=0;}
    else if(boot_check && now-first_try>=30000){net_open();return true;}
    else if(running){
        if(bits&RETRY){
            xEventGroupClearBits(events,RETRY);
            if(!retry_at) retry_at=now+1500;
        }
        if(retry_at && now>=retry_at){
            retry_at=0;
            if(esp_wifi_connect()!=ESP_OK) retry_at=now+2000;
        }
    }
    return false;
}
