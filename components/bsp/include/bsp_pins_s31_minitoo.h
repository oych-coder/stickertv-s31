#pragma once

/* ---- MiniToo V1 Production 48x64mm 4-Layer PCB (ESP32-S31NRV16) ---- */
/* Forbidden: GPIO26~28/30~32 (Flash), GPIO29/41 (N/A), GPIO36/37/60/61 (Strapping), GPIO58/59 (UART0) */

/* Native USB Serial/JTAG (GPIO33/34 = Pin 46/47) */
#define BSP_PIN_USB_DM          GPIO_NUM_33
#define BSP_PIN_USB_DP          GPIO_NUM_34

/* 1.77" ST7735S SPI LCD (SPI2_HOST) */
#define BSP_PIN_LCD_CS          GPIO_NUM_10
#define BSP_PIN_LCD_MOSI        GPIO_NUM_11
#define BSP_PIN_LCD_SCK         GPIO_NUM_12
#define BSP_PIN_LCD_DC          GPIO_NUM_13
#define BSP_PIN_LCD_RST         GPIO_NUM_14
#define BSP_PIN_LCD_BL          GPIO_NUM_15

/* Shared I2C (ES8388 0x10 + BQ25601 0x6B) */
#define BSP_PIN_I2C_SDA         GPIO_NUM_4
#define BSP_PIN_I2C_SCL         GPIO_NUM_5

/* Audio I2S & PA_EN (GPIO17 requires external 10k pulldown) */
#define BSP_PIN_I2S_MCLK        GPIO_NUM_6
#define BSP_PIN_I2S_SCLK        GPIO_NUM_7
#define BSP_PIN_I2S_LRCK        GPIO_NUM_8
#define BSP_PIN_I2S_TX          GPIO_NUM_9
#define BSP_PIN_I2S_RX          GPIO_NUM_16
#define BSP_PIN_PA_EN           GPIO_NUM_17

/* TF Card (Fixed IO MUX SDMMC_HOST_SLOT_0, 4-bit, internal VDDPST_SD) */
#define BSP_PIN_SD_D0           GPIO_NUM_20
#define BSP_PIN_SD_D1           GPIO_NUM_21
#define BSP_PIN_SD_D2           GPIO_NUM_22
#define BSP_PIN_SD_D3           GPIO_NUM_23
#define BSP_PIN_SD_CLK          GPIO_NUM_24
#define BSP_PIN_SD_CMD          GPIO_NUM_25
#define BSP_PIN_SD_CD           GPIO_NUM_19

/* LP_GPIO Wakeup & Digital Keys (LP_GPIO0~7 support Deep-sleep wakeup; GPIO0/1 reserved for optional 32kHz XTAL) */
#define BSP_PIN_KEY_WAKE        GPIO_NUM_2
#define BSP_PIN_JOY_SEL         GPIO_NUM_18

#define BSP_PIN_RGB_LED         GPIO_NUM_NC
#define BSP_PIN_KEY_BOOT        GPIO_NUM_NC

/* ADC1 Analog Inputs (Hard-bound GPIO42~49, 0dB atten, 0~2.0V range) */
#define BSP_PIN_VBAT_ADC        GPIO_NUM_42
#define BSP_ADC_VBAT_CH         ADC_CHANNEL_0   /* 150k/100k (0.4x) divider -> 1.74V @ 4.35V */

#define BSP_PIN_ADKEY_ADC       GPIO_NUM_43
#define BSP_ADC_ADKEY_CH        ADC_CHANNEL_1   /* 12k shunt-to-GND across 10k/3V3 ladder -> 0~1.8V */

#define BSP_HAS_ANALOG_JOY      1
#define BSP_PIN_JOY_HORZ        GPIO_NUM_44
#define BSP_ADC_JOY_HORZ_CH     ADC_CHANNEL_2
#define BSP_PIN_JOY_VERT        GPIO_NUM_45
#define BSP_ADC_JOY_VERT_CH     ADC_CHANNEL_3
