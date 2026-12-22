#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/rmt_rx.h"
#include "esp_log.h"

#include "remote.h"
static QueueHandle_t events;
static void send_key(int key)
{
    KeyEvent e={key,xTaskGetTickCount()};
    xQueueSend(events,&e,0);
}

static rmt_symbol_word_t pulses[64];
static TaskHandle_t reader;

static bool received(rmt_channel_handle_t ch, const rmt_rx_done_event_data_t *e, void *ctx)
{
    BaseType_t wake = pdFALSE;
    xTaskNotifyFromISR(reader, e->num_symbols, eSetValueWithOverwrite, &wake);
    return wake == pdTRUE;
}

static bool near_us(int t, int ref, int tol)
{
    return t >= ref-tol && t <= ref+tol;
}

static void report(unsigned n)
{
    if (!n || !near_us(pulses[0].duration0, 9000, 1200)) return;
    if (n == 2 && near_us(pulses[0].duration1, 2250, 450)) {
        send_key(REPEAT);
        return;
    }
    if (n != 34 || !near_us(pulses[0].duration1, 4500, 700)) {
        ESP_LOGW("ir_test", "incomplete frame %u", n);
        return;
    }
    unsigned raw = 0;
    for (int i=0; i<32; i++) {
        rmt_symbol_word_t s = pulses[i+1];
        if (!near_us(s.duration0, 560, 300)) return;
        if (near_us(s.duration1, 1690, 400)) raw |= 1u << i;
        else if (!near_us(s.duration1, 560, 300)) return;
    }
    unsigned cmd=(raw>>16)&255, inv=raw>>24;
    if ((cmd ^ inv) != 255) {
        ESP_LOGW("ir_test", "invalid command complement");
        return;
    }
    if ((raw&65535)!=0xff00) return;
    send_key(cmd);
    ESP_LOGI("ir_test", "NEC address=%04X cmd=%02X inv=%02X", raw&65535, cmd, inv);
}

static void listen_ir(void *arg)
{
    reader=xTaskGetCurrentTaskHandle();
    rmt_channel_handle_t channel=NULL;
    rmt_rx_channel_config_t config={
        .gpio_num=GPIO_NUM_2, .clk_src=RMT_CLK_SRC_DEFAULT,
        .resolution_hz=1000000, .mem_block_symbols=64
    };
    rmt_rx_event_callbacks_t cb={.on_recv_done=received};
    rmt_receive_config_t timing={.signal_range_min_ns=1250,.signal_range_max_ns=12000000};
    esp_err_t err=rmt_new_rx_channel(&config,&channel);
    if (err==ESP_OK) err=rmt_rx_register_event_callbacks(channel,&cb,NULL);
    if (err==ESP_OK) err=rmt_enable(channel);
    if (err==ESP_OK) ESP_LOGI("ir_test","GPIO2 ready");
    while (err==ESP_OK) {
        err=rmt_receive(channel,pulses,sizeof(pulses),&timing);
        if (err!=ESP_OK) break;
        uint32_t n=0;
        if (xTaskNotifyWait(0,UINT32_MAX,&n,portMAX_DELAY)) report(n);
    }
    ESP_LOGE("ir_test","stopped: %s",esp_err_to_name(err));
    if(channel) { rmt_disable(channel); rmt_del_channel(channel); }
    vTaskDelete(NULL);
}

void start_remote(QueueHandle_t target)
{
    events=target;
    if (xTaskCreate(listen_ir,"ir_test",4096,NULL,4,NULL)!=pdPASS)
        ESP_LOGE("ir_test","task allocation failed");
}
