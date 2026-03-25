idf_component_register(
    SRCS "main.c"
         "hal/hal_gpio.c"
         "hal/hal_i2s.c"
         "hal/hal_motor.c"
         "hal/hal_led.c"
         "modules/sys_controller.c"
         "modules/ota_manager.c"
         "modules/switch_driver.c"
         "modules/audio_manager.c"
         "modules/motor_controller.c"
         "modules/ble_service.c"
    INCLUDE_DIRS "."
    REQUIRES bt nvs_flash driver joltwallet__littlefs led_strip esp_timer app_update
)

littlefs_create_partition_image(littlefs ../littlefs FLASH_IN_PROJECT)
