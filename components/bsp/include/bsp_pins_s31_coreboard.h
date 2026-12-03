#pragma once

/* ---- ESP32-S31-Function-CoreBoard-1 J2 Header Safe Pinout ---- */
/* Note: GPIO5~19 are occupied by onboard Gigabit Ethernet PHY and not broken out on J2. */
/* Note: GPIO26~28/30~32 = QSPI Flash, GPIO36/37/60/61 = Strapping, GPIO58/59 = UART0. */

/* Native USB Serial/JTAG (Type-C port on board) */
#define BSP_PIN_USB_DM          GPIO_NUM_33
#define BSP_PIN_USB_DP          GPIO_NUM_34

/* 1.77" ST7735S SPI LCD (SPI2_HOST) via J2 */
#define BSP_PIN_LCD_CS          GPIO_NUM_35
#define BSP_PIN_LCD_MOSI        GPIO_NUM_38
#define BSP_PIN_LCD_SCK         GPIO_NUM_39
#define BSP_PIN_LCD_DC          GPIO_NUM_40
#define BSP_PIN_LCD_RST         GPIO_NUM_0

/* TF Card (Fixed IO MUX SDMMC_HOST_SLOT_0, 4-bit, internal VDDPST_SD) */
#define BSP_PIN_SD_D0           GPIO_NUM_20
#define BSP_PIN_SD_D1           GPIO_NUM_21
#define BSP_PIN_SD_D2           GPIO_NUM_22
#define BSP_PIN_SD_D3           GPIO_NUM_23
#define BSP_PIN_SD_CLK          GPIO_NUM_24
#define BSP_PIN_SD_CMD          GPIO_NUM_25
#define BSP_PIN_SD_CD           GPIO_NUM_NC

/* ADC1 Analog Inputs (Hard-bound GPIO42~49, 0dB atten, 0~2.0V range) */
#define BSP_PIN_VBAT_ADC        GPIO_NUM_42
#define BSP_ADC_VBAT_CH         ADC_CHANNEL_0

#define BSP_PIN_ADKEY_ADC       GPIO_NUM_43
#define BSP_ADC_ADKEY_CH        ADC_CHANNEL_1

#define BSP_HAS_ANALOG_JOY      0

/* LP_GPIO Wakeup & Digital Keys on J2 */
#define BSP_PIN_KEY_WAKE        GPIO_NUM_2   /* LP_GPIO2: Deep-sleep wakeup */
#define BSP_PIN_JOY_SEL         GPIO_NUM_3   /* Digital center/select key */

/* Onboard CoreBoard-1 interactive peripherals (Strapping pins, safe after reset) */
#define BSP_PIN_RGB_LED         GPIO_NUM_60
#define BSP_PIN_KEY_BOOT        GPIO_NUM_61

/* Audio Codec Routing */
#if CONFIG_STICKERTV_AUDIO_CODEC_ES8311
/* Onboard ES8311 + NS4150B (Gate 1 BT Speaker & Lyrics zero-wire bring-up) */
#define BSP_PIN_LCD_BL          GPIO_NUM_1
#define BSP_PIN_I2C_SCL         GPIO_NUM_50
#define BSP_PIN_I2C_SDA         GPIO_NUM_51
#define BSP_PIN_I2S_MCLK        GPIO_NUM_52
#define BSP_PIN_I2S_SCLK        GPIO_NUM_53
#define BSP_PIN_I2S_RX          GPIO_NUM_54
#define BSP_PIN_I2S_LRCK        GPIO_NUM_55
#define BSP_PIN_I2S_TX          GPIO_NUM_56
#define BSP_PIN_PA_EN           GPIO_NUM_57
#else
/* External ES8388 Module via J2 (Gate 2 Hardware AEC; tie LCD_BL to 3V3 when GPIO1 is PA_EN) */
#define BSP_PIN_LCD_BL          GPIO_NUM_NC
#define BSP_PIN_I2C_SDA         GPIO_NUM_4
#define BSP_PIN_I2C_SCL         GPIO_NUM_44
#define BSP_PIN_I2S_MCLK        GPIO_NUM_45
#define BSP_PIN_I2S_SCLK        GPIO_NUM_46
#define BSP_PIN_I2S_LRCK        GPIO_NUM_47
#define BSP_PIN_I2S_TX          GPIO_NUM_48
#define BSP_PIN_I2S_RX          GPIO_NUM_49
#define BSP_PIN_PA_EN           GPIO_NUM_1
#endif
