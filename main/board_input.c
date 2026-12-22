#include "board_input.h"
#include "sense.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static i2c_master_dev_handle_t ap,keys;
static bool active;
static uint32_t sample_time;
static Button button;
static bool read8(i2c_master_dev_handle_t dev,uint8_t reg,uint8_t *value){
    return i2c_master_transmit_receive(dev,&reg,1,value,1,40)==ESP_OK;
}
static bool enable(void){
    uint8_t data[]={0,4};
    if(i2c_master_transmit(ap,data,2,40)!=ESP_OK) return false;
    vTaskDelay(pdMS_TO_TICKS(30));
    data[1]=3;
    uint8_t mode=0;
    return i2c_master_transmit(ap,data,2,40)==ESP_OK && read8(ap,0,&mode) && (mode&7)==3;
}
void board_input_init(i2c_master_bus_handle_t bus,i2c_master_dev_handle_t expander){
    keys=expander;
    i2c_device_config_t cfg={.dev_addr_length=I2C_ADDR_BIT_LEN_7,.device_address=0x1e,.scl_speed_hz=100000};
    if(i2c_master_bus_add_device(bus,&cfg,&ap)==ESP_OK) active=enable();
    ESP_LOGI("sense","AP3216C %s",active?"ready":"offline");
}
int board_button(uint32_t now){
    uint8_t value;
    if(!read8(keys,1,&value)) return 0;
    int bits=(value>>4)^15;
    int key=bits==8?1:bits==4?2:bits==2?3:bits==1?4:0;
    int event=key_sample(&button,key,now);
    if(event) ESP_LOGI("sense","KEY%d %s",(event-1)%4,event>4?"long":"short");
    return event;
}
bool board_light(uint32_t now,LightSample *v){
    static int errors;
    if(!ap || now-sample_time<(active?125:15000)) return false;
    sample_time=now;
    if(!active){active=enable();return false;}
    uint8_t b[4];
    for(int i=0;i<4;i++) if(!read8(ap,0x0c+i,b+i)){
        if(++errors<3) return false;
        errors=0;active=false;*v=(LightSample){0};return true;
    }
    errors=0;
    v->available=true;
    v->als=(b[1]<<8)|b[0];
    v->ps=(b[2]&64)?-1:((b[3]&63)<<4)|(b[2]&15);
    return true;
}
