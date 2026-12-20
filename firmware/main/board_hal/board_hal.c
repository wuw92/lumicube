#include "board_hal.h"
#include "driver/i2c_master.h"
#include "esp_log.h"

static const char *TAG = "board_hal";

board_caps_t board_hal_init(prism_mode_t initial_mode, uint8_t initial_brightness) {
    board_caps_t caps = { 0 };

    i2c_master_bus_handle_t i2c_bus = NULL;
    i2c_master_bus_config_t bus_cfg = {
        .i2c_port = I2C_NUM_0,
        .sda_io_num = PIN_I2C_SDA,
        .scl_io_num = PIN_I2C_SCL,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true,
    };
    if (i2c_new_master_bus(&bus_cfg, &i2c_bus) != ESP_OK) {
        ESP_LOGE(TAG, "I2C bus init failed");
    }

    caps.has_display = display_co5300_init(initial_mode);
    display_co5300_set_brightness(initial_brightness);

    if (i2c_bus) {
        caps.has_pmu   = pmu_axp2101_init(i2c_bus);
        caps.has_rtc   = rtc_pcf85063_init(i2c_bus);
        caps.has_imu   = imu_qmi8658_init(i2c_bus);
        caps.has_touch = touch_cst9220_init(i2c_bus);
        caps.has_audio = audio_sfx_init(i2c_bus);
    }

    buttons_init();

    ESP_LOGI(TAG, "HAL ready: disp=%d pmu=%d rtc=%d imu=%d touch=%d audio=%d",
             caps.has_display, caps.has_pmu, caps.has_rtc, caps.has_imu, caps.has_touch, caps.has_audio);
    return caps;
}
