#include "audio_sfx.h"
#include "board_pins.h"
#include <math.h>
#include <string.h>
#include "driver/gpio.h"
#include "driver/i2s_std.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"

static const char *TAG = "audio_sfx";

#define SFX_SAMPLE_RATE  16000
#define SFX_BUF_SAMPLES  256

static i2c_master_dev_handle_t s_es8311 = NULL;
static i2c_master_dev_handle_t s_es7210 = NULL;
static i2s_chan_handle_t s_tx_chan = NULL;
static i2s_chan_handle_t s_rx_chan = NULL;
static QueueHandle_t s_queue = NULL;
static bool s_ready = false;
static volatile bool s_enabled = true;
static volatile bool s_tx_busy = false;
static portMUX_TYPE s_mic_mux = portMUX_INITIALIZER_UNLOCKED;
static audio_mic_state_t s_mic_state = { 0 };

static esp_err_t es_wr(uint8_t reg, uint8_t val) {
    uint8_t buf[2] = { reg, val };
    return i2c_master_transmit(s_es8311, buf, 2, 50);
}

static esp_err_t es7210_wr(uint8_t reg, uint8_t val) {
    uint8_t buf[2] = { reg, val };
    return i2c_master_transmit(s_es7210, buf, 2, 50);
}

static bool es7210_setup_16k(void) {
    /*
     * Minimal ES7210 dual-mic (MIC1=L, MIC2=R) init for 16 kHz 16-bit I2S slave,
     * MCLK = 256 * Fs = 4.096 MHz, +24 dB analog mic gain.
     */
    static const uint8_t seq[][2] = {
        { 0x00, 0xFF }, /* Reset */
        { 0x00, 0x41 }, /* Power on */
        { 0x01, 0x3F }, /* Enable clocks */
        { 0x02, 0x01 }, /* ADC div = 1 (256 Fs) */
        { 0x03, 0x04 }, /* MCLK/LRCK ratio */
        { 0x04, 0x01 }, /* LRCK div H */
        { 0x05, 0x00 }, /* LRCK div L (256) */
        { 0x06, 0x00 }, /* Power down off */
        { 0x07, 0x20 }, /* OSR */
        { 0x08, 0x10 }, /* Slave mode */
        { 0x11, 0x60 }, /* SDP: I2S 16-bit */
        { 0x12, 0x00 }, /* Normal stereo (MIC1/MIC2) */
        { 0x40, 0x42 }, /* Analog power */
        { 0x41, 0x70 }, /* MIC12 bias */
        { 0x42, 0x70 }, /* MIC34 bias */
        { 0x43, 0x1A }, /* MIC1 gain +24dB */
        { 0x44, 0x1A }, /* MIC2 gain +24dB */
        { 0x47, 0x08 }, /* MIC1 power on */
        { 0x48, 0x08 }, /* MIC2 power on */
        { 0x4B, 0x00 }, /* Enable ADC12 */
        { 0x00, 0x71 }, /* Start state machine */
    };
    for (size_t i = 0; i < sizeof(seq) / sizeof(seq[0]); i++) {
        if (es7210_wr(seq[i][0], seq[i][1]) != ESP_OK) {
            return false;
        }
        if (i == 0) vTaskDelay(pdMS_TO_TICKS(10));
    }
    return true;
}

static bool es8311_setup_16k(void) {
    /*
     * Minimal ES8311 DAC-only register sequence for I2S slave, 16-bit, 16 kHz,
     * MCLK = 256 * Fs = 4.096 MHz (standard ESP32-S3 I2S_MCLK_MULTIPLE_256).
     */
    static const uint8_t seq[][2] = {
        { 0x00, 0x1F }, /* Reset */
        { 0x00, 0x80 }, /* Power on, slave mode */
        { 0x01, 0x3F }, /* Enable MCLK/BCLK/DAC clocks */
        { 0x02, 0x00 }, /* MCLK pre-div = 1, mult = 1 */
        { 0x03, 0x10 }, /* FS mode */
        { 0x04, 0x10 }, /* DAC OSR */
        { 0x05, 0x00 }, /* Clock div = 1 */
        { 0x06, 0x03 }, /* BCLK div */
        { 0x07, 0x00 }, /* LRCK div H */
        { 0x08, 0xFF }, /* LRCK div L (256) */
        { 0x09, 0x0C }, /* SDP IN: I2S 16-bit */
        { 0x0A, 0x0C }, /* SDP OUT: I2S 16-bit */
        { 0x0D, 0x01 }, /* System power up */
        { 0x0E, 0x02 }, /* Analog power up */
        { 0x12, 0x00 }, /* Enable DAC */
        { 0x13, 0x10 }, /* Enable HP/line output drive */
        { 0x1C, 0x6A }, /* DAC equalizer / soft ramp */
        { 0x37, 0x08 }, /* DAC automute off */
        { 0x32, 0xB8 }, /* DAC volume (~-6 dB, pleasant desktop level) */
    };
    for (size_t i = 0; i < sizeof(seq) / sizeof(seq[0]); i++) {
        if (es_wr(seq[i][0], seq[i][1]) != ESP_OK) {
            return false;
        }
        if (i == 0) vTaskDelay(pdMS_TO_TICKS(10));
    }
    return true;
}

static void pa_set(bool on) {
    gpio_set_level(PIN_AUDIO_PA, on ? 1 : 0);
}

static void play_tone(float f0_hz, float f1_hz, int ms, float amp) {
    int total = (SFX_SAMPLE_RATE * ms) / 1000;
    int16_t buf[SFX_BUF_SAMPLES * 2]; /* stereo interleaved */
    float phase = 0.0f;
    const float two_pi = 6.2831853f;
    int idx = 0;

    while (idx < total) {
        int chunk = total - idx;
        if (chunk > SFX_BUF_SAMPLES) chunk = SFX_BUF_SAMPLES;
        for (int i = 0; i < chunk; i++) {
            float u = (float)(idx + i) / (float)total;
            float freq = f0_hz + (f1_hz - f0_hz) * u;
            /* Smooth attack (first 10%) + exponential decay */
            float env = (u < 0.08f) ? (u / 0.08f) : expf(-4.5f * (u - 0.08f));
            phase += two_pi * freq / (float)SFX_SAMPLE_RATE;
            if (phase > two_pi) phase -= two_pi;
            int16_t s = (int16_t)(sinf(phase) * env * amp * 24000.0f);
            buf[i * 2] = s;
            buf[i * 2 + 1] = s;
        }
        size_t written = 0;
        i2s_channel_write(s_tx_chan, buf, (size_t)chunk * 4, &written, pdMS_TO_TICKS(100));
        idx += chunk;
    }
}

static void play_silence(int ms) {
    int total = (SFX_SAMPLE_RATE * ms) / 1000;
    int16_t zeros[SFX_BUF_SAMPLES * 2];
    memset(zeros, 0, sizeof(zeros));
    int idx = 0;
    while (idx < total) {
        int chunk = total - idx;
        if (chunk > SFX_BUF_SAMPLES) chunk = SFX_BUF_SAMPLES;
        size_t written = 0;
        i2s_channel_write(s_tx_chan, zeros, (size_t)chunk * 4, &written, pdMS_TO_TICKS(50));
        idx += chunk;
    }
}

static void sfx_task(void *arg) {
    (void)arg;
    audio_sfx_id_t id;
    while (xQueueReceive(s_queue, &id, portMAX_DELAY) == pdTRUE) {
        if (!s_enabled || !s_tx_chan) continue;

        s_tx_busy = true;
        pa_set(true);
        vTaskDelay(pdMS_TO_TICKS(6));

        switch (id) {
        case AUDIO_SFX_BOOT:
            play_tone(523.25f, 523.25f, 70, 0.55f); /* C5 */
            play_tone(783.99f, 783.99f, 110, 0.55f); /* G5 */
            break;
        case AUDIO_SFX_TAP:
            play_tone(980.0f, 1320.0f, 45, 0.45f);
            break;
        case AUDIO_SFX_MODE:
            play_tone(660.0f, 880.0f, 65, 0.50f);
            break;
        case AUDIO_SFX_BRIGHT:
            play_tone(1046.5f, 1046.5f, 35, 0.35f);
            break;
        case AUDIO_SFX_SHUTDOWN:
            play_tone(783.99f, 659.25f, 80, 0.50f);
            play_tone(523.25f, 392.00f, 140, 0.50f);
            break;
        }

        play_silence(15);
        pa_set(false);
        vTaskDelay(pdMS_TO_TICKS(40));
        s_tx_busy = false;
    }
}

static void mic_task(void *arg) {
    (void)arg;
    int16_t buf[SFX_BUF_SAMPLES * 2];
    float floor_rms = 180.0f;
    float smooth_energy = 0.0f;
    float smooth_bass = 0.0f;
    float smooth_pan = 0.0f;
    float pulse = 0.0f;
    float blow_acc = 0.0f;
    float lp_l = 0.0f, lp_r = 0.0f;

    while (1) {
        size_t bytes_read = 0;
        if (i2s_channel_read(s_rx_chan, buf, sizeof(buf), &bytes_read, pdMS_TO_TICKS(100)) != ESP_OK ||
            bytes_read < 64) {
            vTaskDelay(pdMS_TO_TICKS(10));
            continue;
        }
        if (s_tx_busy) {
            pulse *= 0.85f;
            continue;
        }

        int n = (int)(bytes_read / 4);
        double sum_l = 0.0, sum_r = 0.0, sum_bass = 0.0;
        for (int i = 0; i < n; i++) {
            float l = (float)buf[i * 2];
            float r = (float)buf[i * 2 + 1];
            sum_l += (double)(l * l);
            sum_r += (double)(r * r);
            /* Simple ~250 Hz 1-pole lowpass for bass/beat envelope */
            lp_l = lp_l * 0.90f + l * 0.10f;
            lp_r = lp_r * 0.90f + r * 0.10f;
            float bm = 0.5f * (lp_l + lp_r);
            sum_bass += (double)(bm * bm);
        }

        float rms_l = sqrtf((float)(sum_l / (double)n));
        float rms_r = sqrtf((float)(sum_r / (double)n));
        float rms = 0.5f * (rms_l + rms_r);
        float rms_b = sqrtf((float)(sum_bass / (double)n));

        /* Slowly adapt quiet room noise floor */
        if (rms < floor_rms * 1.4f) {
            floor_rms = floor_rms * 0.992f + rms * 0.008f;
        } else {
            floor_rms = floor_rms * 0.999f + rms * 0.001f;
        }
        if (floor_rms < 80.0f) floor_rms = 80.0f;

        float above = (rms - floor_rms * 1.15f) / 2600.0f;
        if (above < 0.0f) above = 0.0f;
        if (above > 1.0f) above = 1.0f;

        float bass_n = (rms_b - floor_rms * 0.6f) / 1800.0f;
        if (bass_n < 0.0f) bass_n = 0.0f;
        if (bass_n > 1.0f) bass_n = 1.0f;

        /* Transient clap / snap detector */
        if (above > smooth_energy + 0.24f && above > 0.28f) {
            pulse = 1.0f;
        } else {
            pulse *= 0.86f;
        }

        smooth_energy = smooth_energy * 0.72f + above * 0.28f;
        smooth_bass   = smooth_bass   * 0.75f + bass_n * 0.25f;

        /* Left/Right dual-mic energy pan (-1..+1) when sound is clearly present */
        if (above > 0.08f && (rms_l + rms_r) > 100.0f) {
            float raw_pan = (rms_r - rms_l) / (rms_l + rms_r) * 2.4f;
            if (raw_pan < -1.0f) raw_pan = -1.0f;
            if (raw_pan > 1.0f)  raw_pan = 1.0f;
            smooth_pan = smooth_pan * 0.80f + raw_pan * 0.20f;
        } else {
            smooth_pan *= 0.95f;
        }

        /* Sustained wind/blow detector (continuous low+broadband energy; rejects brief claps) */
        if (above > 0.26f && bass_n > 0.20f) {
            blow_acc += 0.085f;
            if (blow_acc > 1.0f) blow_acc = 1.0f;
        } else if (above > 0.16f && bass_n > 0.14f) {
            blow_acc *= 0.96f;
        } else {
            blow_acc *= 0.78f;
        }

        int64_t now = esp_timer_get_time();
        portENTER_CRITICAL(&s_mic_mux);
        s_mic_state.valid = true;
        s_mic_state.energy = smooth_energy;
        s_mic_state.bass = smooth_bass;
        s_mic_state.pan = smooth_pan;
        s_mic_state.peak_pulse = pulse;
        s_mic_state.blow = blow_acc;
        if (above > 0.07f) {
            s_mic_state.last_active_us = now;
        }
        portEXIT_CRITICAL(&s_mic_mux);
    }
}

bool audio_sfx_init(i2c_master_bus_handle_t bus) {
    if (!bus) return false;

    gpio_config_t pa_cfg = {
        .pin_bit_mask = 1ULL << PIN_AUDIO_PA,
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_ENABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    gpio_config(&pa_cfg);
    pa_set(false);

    if (i2c_master_probe(bus, I2C_ADDR_ES8311, 50) != ESP_OK) {
        ESP_LOGW(TAG, "ES8311 not found at 0x%02X", I2C_ADDR_ES8311);
        return false;
    }

    i2c_device_config_t dev_cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = I2C_ADDR_ES8311,
        .scl_speed_hz = I2C_BUS_FREQ_HZ,
    };
    if (i2c_master_bus_add_device(bus, &dev_cfg, &s_es8311) != ESP_OK) {
        return false;
    }

    bool has_mic = (i2c_master_probe(bus, I2C_ADDR_ES7210, 50) == ESP_OK);
    if (has_mic) {
        i2c_device_config_t mic_cfg = {
            .dev_addr_length = I2C_ADDR_BIT_LEN_7,
            .device_address = I2C_ADDR_ES7210,
            .scl_speed_hz = I2C_BUS_FREQ_HZ,
        };
        if (i2c_master_bus_add_device(bus, &mic_cfg, &s_es7210) != ESP_OK) {
            has_mic = false;
        }
    }

    i2s_chan_config_t chan_cfg = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
    chan_cfg.auto_clear = true;
    if (i2s_new_channel(&chan_cfg, &s_tx_chan, has_mic ? &s_rx_chan : NULL) != ESP_OK) {
        ESP_LOGW(TAG, "I2S channel alloc failed");
        return false;
    }

    i2s_std_config_t std_cfg = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(SFX_SAMPLE_RATE),
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO),
        .gpio_cfg = {
            .mclk = PIN_I2S_MCLK,
            .bclk = PIN_I2S_BCLK,
            .ws   = PIN_I2S_LRCK,
            .dout = PIN_I2S_DOUT,
            .din  = has_mic ? PIN_I2S_DIN : I2S_GPIO_UNUSED,
            .invert_flags = { .mclk_inv = false, .bclk_inv = false, .ws_inv = false },
        },
    };
    std_cfg.clk_cfg.mclk_multiple = I2S_MCLK_MULTIPLE_256;

    if (i2s_channel_init_std_mode(s_tx_chan, &std_cfg) != ESP_OK ||
        i2s_channel_enable(s_tx_chan) != ESP_OK) {
        ESP_LOGW(TAG, "I2S TX std init/enable failed");
        return false;
    }

    if (!es8311_setup_16k()) {
        ESP_LOGW(TAG, "ES8311 register setup failed");
        return false;
    }

    if (has_mic && s_rx_chan) {
        if (i2s_channel_init_std_mode(s_rx_chan, &std_cfg) == ESP_OK &&
            i2s_channel_enable(s_rx_chan) == ESP_OK &&
            es7210_setup_16k()) {
            s_mic_state.last_active_us = esp_timer_get_time();
            xTaskCreate(mic_task, "audio_mic", 4096, NULL, 2, NULL);
            ESP_LOGI(TAG, "ES7210 dual-mic ready (DIN=GPIO%d)", PIN_I2S_DIN);
        } else {
            ESP_LOGW(TAG, "ES7210 init failed, continuing with SFX only");
        }
    }

    s_queue = xQueueCreate(4, sizeof(audio_sfx_id_t));
    if (!s_queue) return false;
    xTaskCreate(sfx_task, "audio_sfx", 3072, NULL, 3, NULL);

    s_ready = true;
    ESP_LOGI(TAG, "ES8311 micro-SFX ready (PA=GPIO%d)", PIN_AUDIO_PA);
    return true;
}

void audio_sfx_set_enabled(bool enabled) {
    s_enabled = enabled;
}

void audio_sfx_play(audio_sfx_id_t id) {
    if (!s_ready || !s_enabled || !s_queue) return;
    xQueueSend(s_queue, &id, 0);
}

void audio_mic_get_state(audio_mic_state_t *out) {
    if (!out) return;
    portENTER_CRITICAL(&s_mic_mux);
    *out = s_mic_state;
    portEXIT_CRITICAL(&s_mic_mux);
}
