#include "hal_led.h"
#include "config/system_config.h"
#include "led_strip.h"
#include "common/error_defs.h"

static const char *TAG = "HAL_LED";
static led_strip_handle_t led_strip = NULL;

esp_err_t hal_led_init(void)
{
    led_strip_config_t cfg = {
        .strip_gpio_num = LED_STRIP_PIN,
        .max_leds = LED_COUNT,
    };
    led_strip_rmt_config_t rmt = {
        .resolution_hz = LED_RMT_RES_HZ
    };

    CHECK_ESP(led_strip_new_rmt_device(&cfg, &rmt, &led_strip), TAG, "LED Strip Init Failed");
    CHECK_ESP(led_strip_clear(led_strip), TAG, "LED Strip Clear Failed");
    
    return ESP_OK;
}

esp_err_t hal_led_set_pixel(uint32_t index, uint32_t r, uint32_t g, uint32_t b)
{
    if (!led_strip) return ESP_FAIL;
    return led_strip_set_pixel(led_strip, index, r, g, b);
}

esp_err_t hal_led_refresh(void)
{
    if (!led_strip) return ESP_FAIL;
    return led_strip_refresh(led_strip);
}

esp_err_t hal_led_clear(void)
{
    if (!led_strip) return ESP_FAIL;
    return led_strip_clear(led_strip);
}
