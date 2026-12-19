#include "display_co5300.h"
#include "driver/spi_master.h"
#include "driver/gpio.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_sh8601.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include <string.h>

static const char *TAG = "co5300";

#define LCD_HOST        SPI2_HOST
#define STRIPE_ROWS     32
#define STRIPE_PIXELS   (PANEL_WIDTH * STRIPE_ROWS)
#define STRIPE_BYTES    (STRIPE_PIXELS * sizeof(uint16_t))

static esp_lcd_panel_handle_t s_panel;
static esp_lcd_panel_io_handle_t s_io;
static uint16_t *s_stripe[2];
static SemaphoreHandle_t s_stripe_free;
static uint8_t s_madctl = MADCTL_KEY_SIDE;
static uint8_t s_brightness = 0xE0;
static bool s_dark = true;
static bool s_asleep = false;

static uint8_t madctl_for_mode(prism_mode_t mode) {
    switch (mode) {
        case PRISM_MODE_USB_SIDE: return MADCTL_USB_SIDE;
        case PRISM_MODE_DIRECT:   return MADCTL_DIRECT;
        case PRISM_MODE_KEY_SIDE:
        default:                  return MADCTL_KEY_SIDE;
    }
}

static bool on_trans_done(esp_lcd_panel_io_handle_t io, esp_lcd_panel_io_event_data_t *ev, void *ctx) {
    (void)io;
    (void)ev;
    (void)ctx;
    BaseType_t hp = pdFALSE;
    xSemaphoreGiveFromISR(s_stripe_free, &hp);
    return hp == pdTRUE;
}

static void wait_all_stripes(void) {
    if (!s_stripe_free) return;
    xSemaphoreTake(s_stripe_free, portMAX_DELAY);
    xSemaphoreTake(s_stripe_free, portMAX_DELAY);
    xSemaphoreGive(s_stripe_free);
    xSemaphoreGive(s_stripe_free);
}

static void dcs_write(uint8_t cmd, const uint8_t *param, size_t len) {
    if (!s_io) return;
    esp_lcd_panel_io_tx_param(s_io, (0x02 << 24) | ((uint32_t)cmd << 8), param, len);
}

/* Waveshare ESP32-S3-Touch-AMOLED-2.16 CO5300 init sequence (starts at brightness 0) */
static const sh8601_lcd_init_cmd_t s_init_cmds[] = {
    {0x11, (uint8_t[]){0x00}, 0, 120},
    {0xFE, (uint8_t[]){0x20}, 1, 0},
    {0x19, (uint8_t[]){0x10}, 1, 0},
    {0x1C, (uint8_t[]){0xA0}, 1, 0},
    {0xFE, (uint8_t[]){0x00}, 1, 0},
    {0xC4, (uint8_t[]){0x80}, 1, 0},
    {0x3A, (uint8_t[]){0x55}, 1, 0},
    {0x35, (uint8_t[]){0x00}, 1, 0},
    {0x53, (uint8_t[]){0x20}, 1, 0},
    {0x51, (uint8_t[]){0x00}, 1, 0},
    {0x63, (uint8_t[]){0xFF}, 1, 0},
    {0x2A, (uint8_t[]){0x00, 0x00, 0x01, 0xDF}, 4, 0},
    {0x2B, (uint8_t[]){0x00, 0x00, 0x01, 0xDF}, 4, 0},
    {0x36, (uint8_t[]){MADCTL_KEY_SIDE}, 1, 0},
    {0x29, (uint8_t[]){0x00}, 0, 20},
};

bool display_co5300_init(prism_mode_t initial_mode) {
    s_madctl = madctl_for_mode(initial_mode);

    for (int i = 0; i < 2; i++) {
        s_stripe[i] = heap_caps_malloc(STRIPE_BYTES, MALLOC_CAP_DMA);
        if (!s_stripe[i]) {
            ESP_LOGE(TAG, "failed to allocate DMA stripe %d", i);
            return false;
        }
    }
    s_stripe_free = xSemaphoreCreateCounting(2, 2);

    const spi_bus_config_t bus_cfg = SH8601_PANEL_BUS_QSPI_CONFIG(
        PIN_LCD_PCLK, PIN_LCD_SIO0, PIN_LCD_SIO1, PIN_LCD_SIO2, PIN_LCD_SIO3, STRIPE_BYTES
    );
    ESP_ERROR_CHECK(spi_bus_initialize(LCD_HOST, &bus_cfg, SPI_DMA_CH_AUTO));

    esp_lcd_panel_io_spi_config_t io_cfg = SH8601_PANEL_IO_QSPI_CONFIG(PIN_LCD_CS, on_trans_done, NULL);
    io_cfg.pclk_hz = 80 * 1000 * 1000;
    ESP_ERROR_CHECK(esp_lcd_new_panel_io_spi((esp_lcd_spi_bus_handle_t)LCD_HOST, &io_cfg, &s_io));

    const sh8601_vendor_config_t vendor_cfg = {
        .init_cmds = s_init_cmds,
        .init_cmds_size = sizeof(s_init_cmds) / sizeof(s_init_cmds[0]),
        .flags.use_qspi_interface = 1,
    };
    const esp_lcd_panel_dev_config_t panel_cfg = {
        .reset_gpio_num = PIN_LCD_RST,
        .rgb_ele_order = LCD_RGB_ELEMENT_ORDER_RGB,
        .bits_per_pixel = 16,
        .vendor_config = (void *)&vendor_cfg,
    };
    ESP_ERROR_CHECK(esp_lcd_new_panel_sh8601(s_io, &panel_cfg, &s_panel));
    ESP_ERROR_CHECK(esp_lcd_panel_reset(s_panel));
    ESP_ERROR_CHECK(esp_lcd_panel_init(s_panel));
    ESP_ERROR_CHECK(esp_lcd_panel_set_gap(s_panel, 0, 0));
    dcs_write(0x36, &s_madctl, 1);
    ESP_ERROR_CHECK(esp_lcd_panel_disp_on_off(s_panel, true));

    s_dark = true;
    s_asleep = false;
    ESP_LOGI(TAG, "CO5300 480x480 ready (mode=%d, MADCTL=0x%02X)", (int)initial_mode, s_madctl);
    return true;
}

void display_co5300_set_prism_mode(prism_mode_t mode) {
    s_madctl = madctl_for_mode(mode);
    if (!s_io || s_asleep) return;
    wait_all_stripes();
    dcs_write(0x36, &s_madctl, 1);
    ESP_LOGI(TAG, "prism mode -> %d (MADCTL=0x%02X)", (int)mode, s_madctl);
}

void display_co5300_set_brightness(uint8_t level) {
    s_brightness = level;
    if (!s_io || s_asleep || s_dark) return;
    wait_all_stripes();
    dcs_write(0x51, &s_brightness, 1);
}

static inline void swap_rgb565_words(uint32_t *dst, const uint32_t *src, size_t words) {
    for (size_t i = 0; i < words; i++) {
        uint32_t v = src[i];
        dst[i] = ((v & 0x00FF00FFu) << 8) | ((v >> 8) & 0x00FF00FFu);
    }
}

void display_co5300_flush(const uint16_t *fb) {
    if (!s_panel || !fb || s_asleep) return;

    int buf_idx = 0;
    for (int y = 0; y < PANEL_HEIGHT; y += STRIPE_ROWS) {
        int rows = PANEL_HEIGHT - y;
        if (rows > STRIPE_ROWS) rows = STRIPE_ROWS;

        xSemaphoreTake(s_stripe_free, portMAX_DELAY);
        uint16_t *stripe = s_stripe[buf_idx];
        buf_idx ^= 1;

        const uint16_t *src = fb + (size_t)y * PANEL_WIDTH;
        size_t words = ((size_t)rows * PANEL_WIDTH) / 2;
        swap_rgb565_words((uint32_t *)stripe, (const uint32_t *)src, words);

        esp_lcd_panel_draw_bitmap(s_panel, 0, y, PANEL_WIDTH, y + rows, stripe);
    }

    if (s_dark) {
        wait_all_stripes();
        s_dark = false;
        dcs_write(0x51, &s_brightness, 1);
    }
}

void display_co5300_sleep(void) {
    if (!s_panel || s_asleep) return;
    wait_all_stripes();
    uint8_t zero = 0x00;
    dcs_write(0x51, &zero, 1);
    esp_lcd_panel_disp_on_off(s_panel, false);
    dcs_write(0x10, NULL, 0);
    s_asleep = true;
    s_dark = true;
    ESP_LOGI(TAG, "display sleep");
}

void display_co5300_wake(void) {
    if (!s_panel || !s_asleep) return;
    dcs_write(0x11, NULL, 0);
    vTaskDelay(pdMS_TO_TICKS(120));
    dcs_write(0x36, &s_madctl, 1);
    esp_lcd_panel_disp_on_off(s_panel, true);
    s_asleep = false;
    s_dark = true;
    ESP_LOGI(TAG, "display wake");
}

bool display_co5300_is_asleep(void) {
    return s_asleep;
}
