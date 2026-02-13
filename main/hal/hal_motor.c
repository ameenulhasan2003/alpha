#include "hal_motor.h"
#include "config/system_config.h"
#include "driver/ledc.h"
#include "common/error_defs.h"

static const char *TAG = "HAL_MOTOR";

esp_err_t hal_motor_init(void)
{
    ledc_timer_config_t t = {
        .speed_mode = LEDC_MODE,
        .timer_num = LEDC_TIMER,
        .duty_resolution = LEDC_DUTY_RES,
        .freq_hz = LEDC_FREQUENCY_HZ,
        .clk_cfg = LEDC_AUTO_CLK
    };
    CHECK_ESP(ledc_timer_config(&t), TAG, "LEDC Timer Init Failed");

    ledc_channel_config_t c = {
        .speed_mode = LEDC_MODE,
        .channel = LEDC_CHANNEL,
        .timer_sel = LEDC_TIMER,
        .gpio_num = MOTOR_PWM_PIN,
        .duty = 0,
        .hpoint = 0
    };
    CHECK_ESP(ledc_channel_config(&c), TAG, "LEDC Channel Init Failed");
    
    return ESP_OK;
}

void hal_motor_set_speed(uint32_t duty)
{
    ledc_set_duty(LEDC_MODE, LEDC_CHANNEL, duty);
    ledc_update_duty(LEDC_MODE, LEDC_CHANNEL);
}

void hal_motor_stop(void)
{
    hal_motor_set_speed(0);
}
