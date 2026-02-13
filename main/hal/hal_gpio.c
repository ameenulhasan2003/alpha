#include "hal_gpio.h"
#include "config/system_config.h"
#include "driver/gpio.h"
#include "common/error_defs.h"

static const char *TAG = "HAL_GPIO";

esp_err_t hal_gpio_init(void)
{
    // Switch Input: Pull-up enabled
    gpio_config_t sw_conf = {
        .pin_bit_mask = (1ULL << SWITCH_INPUT_PIN),
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE
    };
    CHECK_ESP(gpio_config(&sw_conf), TAG, "Switch GPIO config failed");

    // Amp Output
    gpio_config_t amp_conf = {
        .pin_bit_mask = (1ULL << AMP_SD_PIN),
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE
    };
    CHECK_ESP(gpio_config(&amp_conf), TAG, "Amp GPIO config failed");

    return ESP_OK;
}

bool hal_gpio_read_switch(void)
{
    // Switch connects to GND, so 0 is ON (Active), 1 is OFF (Inactive)
    // We invert it here so "true" means "Switch ON"
    return (gpio_get_level(SWITCH_INPUT_PIN) == 0);
}

void hal_gpio_set_amp(bool enable)
{
    gpio_set_level(AMP_SD_PIN, enable ? 1 : 0);
}
