/* Xiaozhi WebSocket v1, one secure session per wake. Only the audio task
 * owns the transport and Opus handles. Local wake samples are never queued. */
#include "esp_transport.h"
#include "esp_transport_ssl.h"
#include "esp_transport_ws.h"
#include "esp_http_client.h"
#include "lwip/sockets.h"

static bool send_ws(esp_transport_handle_t w,int op,void *p,int n){
    return enabled && !abort_chat &&
      esp_transport_ws_send_raw(w,0x80|op,p,n,2000)==n;
}
static bool text_ws(esp_transport_handle_t w,char *p){
    return send_ws(w,1,p,strlen(p));
}
static bool listen_ws(esp_transport_handle_t w,const char *sid,bool start){
    char cmd[256];
    snprintf(cmd,sizeof cmd,"{\"type\":\"listen\",\"state\":\"%s\",\"mode\":\"auto\",\"session_id\":\"%s\"}",start?"start":"stop",sid);
    return text_ws(w,cmd);
}
static int frame_ws(esp_transport_handle_t w,char *data,int *op,int timeout){
    int r=esp_transport_poll_read(w,timeout);
    if(r<=0) return r;
    int n=esp_transport_read(w,data,8192,1500);
    if(n<0) return -1;
    *op=esp_transport_ws_get_read_opcode(w);
    if(*op==WS_TRANSPORT_OPCODES_NONE) return 0;
    if(*op==8) return -1;
    int want=esp_transport_ws_get_read_payload_len(w);
    if(want<0 || want>8192 || !esp_transport_ws_get_fin_flag(w)) return -1;
    while(n<want){
        int part=esp_transport_read(w,data+n,want-n,1500);
        if(part<=0) return -1;
        n+=part;
    }
    if(*op==9) return send_ws(w,10,data,n)?0:-1;
    if(*op==10) return 0;
    data[n]=0;
    return n;
}
static void handle_mcp(esp_transport_handle_t w,const char *sid,cJSON *root){
    cJSON *payload=cJSON_GetObjectItemCaseSensitive(root,"payload");
    if(!cJSON_IsObject(payload)) return;
    cJSON *req_id=cJSON_GetObjectItemCaseSensitive(payload,"id");
    const char *method=field(payload,"method");
    if(!req_id || !method[0] || !strncmp(method,"notifications/",14)) return;
    cJSON *rpc=cJSON_CreateObject();
    if(!rpc) return;
    cJSON_AddStringToObject(rpc,"jsonrpc","2.0");
    cJSON_AddItemToObject(rpc,"id",cJSON_Duplicate(req_id,true));
    if(!strcmp(method,"initialize")){
        cJSON *res=cJSON_AddObjectToObject(rpc,"result");
        cJSON_AddStringToObject(res,"protocolVersion","2024-11-05");
        cJSON *caps=cJSON_AddObjectToObject(res,"capabilities");
        cJSON_AddObjectToObject(caps,"tools");
        cJSON *info=cJSON_AddObjectToObject(res,"serverInfo");
        cJSON_AddStringToObject(info,"name","esp32_timetable");
        cJSON_AddStringToObject(info,"version","2.6.0-timetable");
    }else if(!strcmp(method,"tools/list")){
        cJSON *res=cJSON_AddObjectToObject(rpc,"result");
        cJSON *tools=cJSON_AddArrayToObject(res,"tools");
        cJSON *tool=cJSON_CreateObject();
        cJSON_AddStringToObject(tool,"name","timetable.get_schedule");
        cJSON_AddStringToObject(tool,"description",
            "查询用户的大学课程表（含课程名称、上课时间、实际教室、任课教师及当前教学周）。询问今天、明天、某天或整周有什么课、下一节课是什么、几点在哪上课时调用。");
        cJSON *schema=cJSON_AddObjectToObject(tool,"inputSchema");
        cJSON_AddStringToObject(schema,"type","object");
        cJSON *props=cJSON_AddObjectToObject(schema,"properties");
        cJSON *p_off=cJSON_AddObjectToObject(props,"day_offset");
        cJSON_AddStringToObject(p_off,"type","integer");
        cJSON_AddStringToObject(p_off,"description","相对今天的天数偏移：0=今天，1=明天，2=后天，-1=昨天");
        cJSON_AddNumberToObject(p_off,"default",0);
        cJSON *p_wk=cJSON_AddObjectToObject(props,"full_week");
        cJSON_AddStringToObject(p_wk,"type","boolean");
        cJSON_AddStringToObject(p_wk,"description","true 返回目标日期所在整周（周一至周日）的全部课程，false 只返回单日");
        cJSON_AddBoolToObject(p_wk,"default",false);
        cJSON_AddItemToArray(tools,tool);
    }else if(!strcmp(method,"tools/call")){
        cJSON *params=cJSON_GetObjectItemCaseSensitive(payload,"params");
        const char *tname=field(params,"name");
        cJSON *args=cJSON_GetObjectItemCaseSensitive(params,"arguments");
        if(!strcmp(tname,"timetable.get_schedule")){
            cJSON *doff=cJSON_GetObjectItemCaseSensitive(args,"day_offset");
            cJSON *fwk=cJSON_GetObjectItemCaseSensitive(args,"full_week");
            int day_off=cJSON_IsNumber(doff)?doff->valueint:0;
            bool full_wk=cJSON_IsTrue(fwk);
            ESP_LOGI(TAGV,"mcp get_schedule offset=%d week=%d",day_off,full_wk);
            char *text=heap_caps_calloc(1,3072,MALLOC_CAP_SPIRAM);
            if(text) timetable_mcp_query(day_off,full_wk,text,3072);
            cJSON *res=cJSON_AddObjectToObject(rpc,"result");
            cJSON *content=cJSON_AddArrayToObject(res,"content");
            cJSON *item=cJSON_CreateObject();
            cJSON_AddStringToObject(item,"type","text");
            cJSON_AddStringToObject(item,"text",text?text:"内存不足");
            cJSON_AddItemToArray(content,item);
            cJSON_AddBoolToObject(res,"isError",false);
            free(text);
        }else{
            cJSON *err=cJSON_AddObjectToObject(rpc,"error");
            cJSON_AddNumberToObject(err,"code",-32602);
            cJSON_AddStringToObject(err,"message","Unknown tool");
        }
    }else{
        cJSON *err=cJSON_AddObjectToObject(rpc,"error");
        cJSON_AddNumberToObject(err,"code",-32601);
        cJSON_AddStringToObject(err,"message","Method not found");
    }
    cJSON *env=cJSON_CreateObject();
    if(env){
        cJSON_AddStringToObject(env,"session_id",sid);
        cJSON_AddStringToObject(env,"type","mcp");
        cJSON_AddItemToObject(env,"payload",rpc);
        char *raw=cJSON_PrintUnformatted(env);
        if(raw){
            text_ws(w,raw);
            cJSON_free(raw);
        }
        cJSON_Delete(env);
    }else{
        cJSON_Delete(rpc);
    }
}
static bool play_pcm(int samples){
    if(samples>2048) return false;
    for(int i=0;i<samples;i++) stereo[2*i]=stereo[2*i+1]=mono[i];
    size_t written=0;
    return i2s_channel_write(tx,stereo,samples*4,&written,450)==ESP_OK && written==samples*4;
}
static void cue(void){
    /* Two-tone chime (800Hz -> 1000Hz) after PA wake-up delay so class-D amp unmutes first. */
    static const int16_t w800[20]={0,2781,5290,7281,8560,9000,8560,7281,5290,2781,0,-2781,-5290,-7281,-8560,-9000,-8560,-7281,-5290,-2781};
    static const int16_t w1000[16]={0,3444,6364,8315,9000,8315,6364,3444,0,-3444,-6364,-8315,-9000,-8315,-6364,-3444};
    speaker(true);
    memset(mono,0,1280*2);
    play_pcm(1280); /* 80ms silence while speaker amplifier powers on */
    for(int i=0;i<1120;i++){
        int env=i<160?i:(i>960?1120-i:160);
        mono[i]=(int16_t)(w800[i%20]*env/160);
    }
    play_pcm(1120); /* 70ms first note */
    for(int i=0;i<1440;i++){
        int env=i<160?i:(i>1120?(1440-i)/2:160);
        mono[i]=(int16_t)(w1000[i%16]*env/160);
    }
    play_pcm(1440); /* 90ms second note */
    memset(mono,0,1120*2);
    play_pcm(1120); /* flush DMA FIFO before disabling PA */
    DELAY(70);
    speaker(false);
}
static void converse(void){
    display(V_OPEN,NULL);
    const char *url=field(broker,"url"), *token=field(broker,"token");
    char host[128],sid[100]={0};
    char *buf=heap_caps_malloc(8193,MALLOC_CAP_SPIRAM);
    char *headers=heap_caps_malloc(1536,MALLOC_CAP_SPIRAM);
    void *enc=NULL,*dec=NULL;
    esp_transport_handle_t tls=NULL,ws=NULL;
    bool session_ok=false,listening=false,playing=false,connected=false;
    int sent=0,played=0,op=0,rounds=0;
    if(!headers || !buf || strncmp(url,"wss://",6) || strpbrk(url,"\r\n") || strpbrk(token,"\r\n")) goto done;
    const char *path=strchr(url+6,'/');
    if(!path || path-url-6>=sizeof host) goto done;
    memcpy(host,url+6,path-url-6);host[path-url-6]=0;
    int port=443;
    char *colon=strchr(host,':');
    if(colon){*colon=0;port=atoi(colon+1);}
    if(!host[0] || port<1 || port>65535) goto done;
    int len=snprintf(headers,1536,"Device-Id: %s\r\nClient-Id: %s\r\nProtocol-Version: 1\r\n%s%s%s%s",
        mac,id,*token?"Authorization: ":"",*token&&!strchr(token,' ')?"Bearer ":"",token,*token?"\r\n":"");
    if(len>=1536) goto done;
    tls=esp_transport_ssl_init();
    if(!tls) goto done;
    esp_transport_ssl_crt_bundle_attach(tls,esp_crt_bundle_attach);
    ws=esp_transport_ws_init(tls);
    esp_transport_ws_config_t config={.ws_path=path,.headers=headers,.propagate_control_frames=true};
    if(!ws || esp_transport_ws_set_config(ws,&config)!=ESP_OK) goto done;
    if(esp_transport_connect(ws,host,port,10000)<0){
        ESP_LOGW(TAGV,"WSS upgrade failed status=%d",esp_transport_ws_get_upgrade_request_status(ws));
        goto done;
    }
    connected=true;
    char hello[]="{\"type\":\"hello\",\"version\":1,\"transport\":\"websocket\",\"features\":{\"mcp\":true},\"audio_params\":{\"format\":\"opus\",\"sample_rate\":16000,\"channels\":1,\"frame_duration\":60}}";
    if(!text_ws(ws,hello)) goto done;
    int64_t deadline=clock_ms()+7500;
    while(!abort_chat && enabled && clock_ms()<deadline){
        int n=frame_ws(ws,buf,&op,100);
        if(n<0) goto done;
        if(n==0 || op!=1) continue;
        cJSON *j=cJSON_Parse(buf);
        if(!strcmp(field(j,"type"),"hello") && !strcmp(field(j,"transport"),"websocket")){
            const char *s=field(j,"session_id");
            if(strlen(s)<sizeof sid && !strpbrk(s,"\"\\\n\r")) strlcpy(sid,s,sizeof sid);
            cJSON_Delete(j);break;
        }
        cJSON_Delete(j);
    }
    if(!sid[0]){ESP_LOGW(TAGV,"missing server hello");goto done;}
    ESP_LOGI(TAGV,"WSS session ready");
    esp_opus_enc_config_t ec=ESP_OPUS_ENC_CONFIG_DEFAULT();
    ec.sample_rate=16000;ec.channel=1;ec.bitrate=24000;ec.complexity=3;
    ec.frame_duration=ESP_OPUS_ENC_FRAME_DURATION_60_MS;
    esp_opus_dec_cfg_t dc=ESP_OPUS_DEC_CONFIG_DEFAULT();
    dc.sample_rate=16000;dc.channel=1;
    dc.frame_duration=ESP_OPUS_DEC_FRAME_DURATION_120_MS;
    if(esp_opus_enc_open(&ec,sizeof ec,&enc) || esp_opus_dec_open(&dc,sizeof dc,&dec)){
        ESP_LOGE(TAGV,"Opus init failed");goto done;
    }
    session_ok=true;
    cue();
    int64_t limit=clock_ms()+120000;
begin_listen:
    if(abort_chat || !enabled || ++rounds>6 || clock_ms()>=limit) goto done;
    int round_played=0;
    // Discard I2S DMA backlog from before the prompt and speaker tail.
    if(!capture(1920) || !listen_ws(ws,sid,true)) goto done;
    listening=true;playing=false;
    display(V_LISTEN,NULL);
    int64_t begin=clock_ms();
    deadline=begin+18000;
    while(!abort_chat && enabled && clock_ms()<limit){
        int n=frame_ws(ws,buf,&op,listening?0:80);
        if(n<0) break;
        if(n>0 && op==1){
            cJSON *j=cJSON_Parse(buf);
            const char *type=field(j,"type"),*state=field(j,"state");
            if(!strcmp(type,"mcp")){
                handle_mcp(ws,sid,j);
                if(!listening && !playing) deadline=clock_ms()+18000;
                cJSON_Delete(j);
                continue;
            }
            bool finish=!strcmp(type,"goodbye");
            bool again=false;
            if(!strcmp(type,"stt")){
                ESP_LOGI(TAGV,"speech recognized=%d",*field(j,"text")!=0);
                listening=false;display(V_THINK,NULL);deadline=clock_ms()+18000;
            }else if(!strcmp(type,"tts")){
                listening=false;
                if(!strcmp(state,"start")){
                    esp_opus_dec_reset(dec);
                    playing=true;speaker(true);display(V_SPEAK,NULL);deadline=clock_ms()+16000;
                }else if(!strcmp(state,"stop")){
                    DELAY(90);speaker(false);playing=false;
                    again=round_played>0;
                    if(!again) finish=true;
                }
            }
            cJSON_Delete(j);
            if(finish) break;
            if(again) goto begin_listen;
            continue;
        }else if(n>0 && op==2){
            listening=false;
            if(!playing){playing=true;speaker(true);display(V_SPEAK,NULL);}
            esp_audio_dec_in_raw_t raw={.buffer=(uint8_t*)buf,.len=n};
            esp_audio_dec_out_frame_t out={.buffer=(uint8_t*)mono,.len=4096};
            esp_audio_dec_info_t info={0};
            int err=esp_opus_dec_decode(dec,&raw,&out,&info);
            if(err || !out.decoded_size || !play_pcm(out.decoded_size/2)){
                ESP_LOGW(TAGV,"playback error %d",err);break;
            }
            played++;
            if(++round_played==1) ESP_LOGI(TAGV,"reply playback round=%d",rounds);
            deadline=clock_ms()+10000;
        }
        if(clock_ms()>deadline){
            if(!listening) break;
            listen_ws(ws,sid,false);listening=false;
            display(V_THINK,NULL);deadline=clock_ms()+6000;
        }
        if(listening){
            if(!capture(960) || abort_chat || !enabled) break;
            esp_audio_enc_in_frame_t in={.buffer=(uint8_t*)mono,.len=1920};
            esp_audio_enc_out_frame_t out={.buffer=(uint8_t*)buf,.len=1400};
            if(esp_opus_enc_process(enc,&in,&out) || !out.encoded_bytes ||
               !send_ws(ws,2,buf,out.encoded_bytes)) break;
            sent++;
        }
    }
done:
    speaker(false);
    ESP_LOGI(TAGV,"dialogue end sent=%d played=%d stack_free=%u",sent,played,(unsigned)uxTaskGetStackHighWaterMark(NULL));
    if(enc) esp_opus_enc_close(enc);
    if(dec) esp_opus_dec_close(dec);
    if(connected) esp_transport_close(ws);
    if(ws) esp_transport_destroy(ws);
    if(tls) esp_transport_destroy(tls);
    free(buf);free(headers);
    if(!abort_chat && !session_ok){display(V_ERROR,NULL);DELAY(1800);}
    display(V_IDLE,NULL);
}
