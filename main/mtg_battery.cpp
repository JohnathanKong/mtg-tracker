// GPIO1 senses the board supply. Report an approximate battery percentage
// only in the plausible cell-voltage range; USB supply is not state of charge.
#include "mtg_battery.h"
#include "esp_adc/adc_oneshot.h"
#include "esp_adc/adc_cali.h"
#include "esp_adc/adc_cali_scheme.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

namespace {
constexpr char kTag[]="mtg_battery";
constexpr adc_channel_t kChannel=ADC_CHANNEL_0; // ESP32-S3 ADC1_CH0 = GPIO1
constexpr adc_atten_t kAttenuation=ADC_ATTEN_DB_12;
constexpr int kSamples=32;
// Spread each burst across different display/CPU load phases instead of
// reading all 32 conversions back-to-back in a few milliseconds.
constexpr unsigned kSampleSpacingMs=20;
mtg_battery::History<mtg_battery::kCapacity> gHistory;
int gStatus=mtg_battery::kUnknown;
portMUX_TYPE gLock=portMUX_INITIALIZER_UNLOCKED;

void sampleTask(void *) {
    adc_oneshot_unit_handle_t unit=nullptr;
    adc_oneshot_unit_init_cfg_t unitConfig{};
    unitConfig.unit_id=ADC_UNIT_1;
    esp_err_t err=adc_oneshot_new_unit(&unitConfig,&unit);
    if(err!=ESP_OK) {
        ESP_LOGW(kTag,"ADC1 unavailable: %s",esp_err_to_name(err));
        vTaskDelete(nullptr);
        return;
    }
    adc_oneshot_chan_cfg_t channel{};
    channel.atten=kAttenuation;
    channel.bitwidth=ADC_BITWIDTH_12;
    err=adc_oneshot_config_channel(unit,kChannel,&channel);
    if(err!=ESP_OK) {
        ESP_LOGW(kTag,"GPIO1 setup failed: %s",esp_err_to_name(err));
        adc_oneshot_del_unit(unit);
        vTaskDelete(nullptr);
        return;
    }
    adc_cali_handle_t calibration=nullptr;
    adc_cali_curve_fitting_config_t config{};
    config.unit_id=ADC_UNIT_1;
    config.chan=kChannel;
    config.atten=kAttenuation;
    config.bitwidth=ADC_BITWIDTH_12;
    err=adc_cali_create_scheme_curve_fitting(&config,&calibration);
    if(err!=ESP_OK) {
        calibration=nullptr;
        ESP_LOGW(kTag,"Calibration unavailable: %s; recording raw ADC only",esp_err_to_name(err));
    }
    ESP_LOGI(kTag,"GPIO1 diagnostic started; divider input is not yet verified as VBAT");
    mtg_battery::DischargeFilter filter;
    TickType_t lastWake=xTaskGetTickCount();
    for(;;) {
        int rawSum=0,rawCount=0,mvSum=0,mvCount=0;
        for(int i=0;i<kSamples;++i) {
            if(i) vTaskDelay(pdMS_TO_TICKS(kSampleSpacingMs));
            int raw=0;
            if(adc_oneshot_read(unit,kChannel,&raw)!=ESP_OK) continue;
            rawSum+=raw;
            ++rawCount;
            int mv=0;
            if(calibration && adc_cali_raw_to_voltage(calibration,raw,&mv)==ESP_OK) {
                mvSum+=mv;
                ++mvCount;
            }
        }
        mtg_battery::Sample sample{};
        sample.uptimeSec=static_cast<uint32_t>(esp_timer_get_time()/1000000);
        if(rawCount) sample.raw=(rawSum+rawCount/2)/rawCount;
        if(mvCount==kSamples) {
            sample.pinMv=(mvSum+mvCount/2)/mvCount;
            sample.senseMv=mtg_battery::dividerInputMv(sample.pinMv);
        }
        const int status=filter.observe(sample.senseMv);
        taskENTER_CRITICAL(&gLock);
        gHistory.push(sample);
        gStatus=status;
        taskEXIT_CRITICAL(&gLock);
        ESP_LOGI(kTag,"uptime=%lu s raw=%d pin=%d mV divider_input=%d mV shown=%d",
                 static_cast<unsigned long>(sample.uptimeSec),sample.raw,sample.pinMv,sample.senseMv,status);
        vTaskDelayUntil(&lastWake,pdMS_TO_TICKS(mtg_battery::kIntervalMs));
    }
}
}
void mtg_battery_start() {
    if(xTaskCreate(sampleTask,"mtg_battery",4096,nullptr,tskIDLE_PRIORITY+1,nullptr)!=pdPASS)
        ESP_LOGW(kTag,"Could not start battery diagnostic");
}
std::size_t mtg_battery_snapshot(mtg_battery::Sample *out,std::size_t limit) {
    if(!out || !limit) return 0;
    taskENTER_CRITICAL(&gLock);
    const auto count=gHistory.snapshot(out,limit);
    taskEXIT_CRITICAL(&gLock);
    return count;
}

int mtg_battery_status() {
    taskENTER_CRITICAL(&gLock);
    const int status=gStatus;
    taskEXIT_CRITICAL(&gLock);
    return status;
}
