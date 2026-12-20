#pragma once

/*
 * Waveshare ESP32-S3-Touch-AMOLED-2.16 hardware pinout & I2C addresses.
 */

/* Display: 2.16" 480x480 AMOLED, CO5300 over QSPI (SPI2_HOST) */
#define PANEL_WIDTH          480
#define PANEL_HEIGHT         480
#define PIN_LCD_CS           12
#define PIN_LCD_PCLK         38
#define PIN_LCD_SIO0         4
#define PIN_LCD_SIO1         5
#define PIN_LCD_SIO2         6
#define PIN_LCD_SIO3         7
#define PIN_LCD_RST          39

/* Shared I2C Bus (I2C_NUM_0, 400 kHz) */
#define PIN_I2C_SCL          14
#define PIN_I2C_SDA          15
#define I2C_BUS_FREQ_HZ      400000

/* Touch: CST9220 */
#define PIN_TP_INT           11
#define PIN_TP_RST           40
#define I2C_ADDR_CST9220     0x5A

/* IMU: QMI8658A/C */
#define PIN_IMU_INT1         17
#define PIN_IMU_INT2         21
#define I2C_ADDR_QMI8658     0x6B
#define I2C_ADDR_QMI8658_ALT 0x6A

/* PMU: AXP2101 */
#define I2C_ADDR_AXP2101     0x34

/* RTC: PCF85063ATL */
#define PIN_RTC_INT          13
#define I2C_ADDR_PCF85063    0x51

/* Audio Codec: ES8311 (DAC) + ES7210 (Dual-Mic ADC) over shared I2C + I2S0 */
#define I2C_ADDR_ES8311      0x18
#define I2C_ADDR_ES7210      0x40
#define PIN_I2S_MCLK         42
#define PIN_I2S_BCLK         9
#define PIN_I2S_LRCK         45
#define PIN_I2S_DOUT         8
#define PIN_I2S_DIN          10
#define PIN_AUDIO_PA         46

/* microSD Card Slot (1-bit SDMMC) */
#define PIN_SD_CMD           1
#define PIN_SD_CLK           2
#define PIN_SD_D0            3
#define PIN_SD_CS            41

/* Physical Buttons */
#define PIN_BTN_BOOT         0
#define PIN_BTN_KEY3         18
#define PIN_PWR_SENSE        16

/*
 * CO5300 MADCTL (DCS 0x36) values for 40x40x40mm NPBS beam-splitter prism:
 *   Key-side prism (default): 0x20 (MY=0, MX=0, MV=1)
 *   USB-side prism:           0xE0 (MY=1, MX=1, MV=1)
 *   Direct view (no prism):   0xA0 (MY=1, MX=0, MV=1)
 */
typedef enum {
    PRISM_MODE_KEY_SIDE = 0,
    PRISM_MODE_USB_SIDE = 1,
    PRISM_MODE_DIRECT   = 2,
    PRISM_MODE_COUNT    = 3
} prism_mode_t;

#define MADCTL_KEY_SIDE      0x20
#define MADCTL_USB_SIDE      0xE0
#define MADCTL_DIRECT        0xA0
