#include "button_state.h"
#include "board_pins.h"
#include "driver/gpio.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"

static QueueHandle_t s_events;

/* Sampling must continue during frame rendering, QSPI transfers and flash writes. */
static void button_task(void *arg) {
    (void)arg;
    const int pins[] = { [KEY3] = PIN_BTN_KEY3, [BOOT] = PIN_BTN_BOOT };
    button_state_t keys[2] = {0};
    while (true) {
        int64_t now = esp_timer_get_time();
        for (int key = KEY3; key <= BOOT; ++key) {
            button_event_t ev = button_sample(&keys[key], key, !gpio_get_level(pins[key]), now);
            if (ev != BTN_EV_NONE) xQueueSend(s_events, &ev, portMAX_DELAY);
        }
        vTaskDelay(pdMS_TO_TICKS(5));
    }
}

void buttons_init(void) {
    gpio_config_t cfg = {
        .pin_bit_mask = (1ULL << PIN_BTN_KEY3) | (1ULL << PIN_BTN_BOOT),
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
    };
    ESP_ERROR_CHECK(gpio_config(&cfg));
    s_events = xQueueCreate(32, sizeof(button_event_t));
    ESP_ERROR_CHECK(s_events && xTaskCreate(button_task, "buttons", 2048, NULL, 5, NULL) == pdPASS
                    ? ESP_OK : ESP_ERR_NO_MEM);
}

button_event_t buttons_poll(void) {
    button_event_t ev;
    return xQueueReceive(s_events, &ev, 0) == pdTRUE ? ev : BTN_EV_NONE;
}
