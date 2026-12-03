#include "dev_cli.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_psram.h"
#include "esp_system.h"

#include "audio_engine.h"
#include "bsp_board.h"
#include "bsp_input.h"
#include "bsp_led.h"
#include "bsp_sdcard.h"
#include "lan_portal.h"
#include "scene_mgr.h"
#include "sticker_core.h"

#if CONFIG_STICKERTV_DEV_CLI_ENABLE

#if CONFIG_ESP_CONSOLE_UART
#include "driver/uart.h"
#include "driver/uart_vfs.h"
#elif CONFIG_ESP_CONSOLE_USB_SERIAL_JTAG
#include "driver/usb_serial_jtag.h"
#include "driver/usb_serial_jtag_vfs.h"
#endif

static const char *TAG = "dev_cli";

static const char *audio_mode_str(audio_engine_mode_t m)
{
    switch (m) {
    case AUDIO_MODE_IDLE:               return "IDLE";
    case AUDIO_MODE_BT_SPEAKER:         return "BT_SPEAKER";
    case AUDIO_MODE_LOCAL_STORY:        return "LOCAL_STORY";
    case AUDIO_MODE_VOICE_INTERACT:     return "VOICE_INTERACT";
    case AUDIO_MODE_SUSPENDED_FOR_WIFI: return "SUSPENDED_WIFI";
    default:                            return "UNKNOWN";
    }
}

static const char *lan_state_str(lan_portal_state_t st)
{
    switch (st) {
    case LAN_PORTAL_OFFLINE:      return "OFFLINE";
    case LAN_PORTAL_CONNECTING:   return "CONNECTING";
    case LAN_PORTAL_STA_READY:    return "STA_READY";
    case LAN_PORTAL_SOFTAP_READY: return "SOFTAP_READY";
    case LAN_PORTAL_ERROR:        return "ERROR";
    default:                      return "UNKNOWN";
    }
}

static void print_help(void)
{
    printf("\r\nStickerTV-S31 Dev CLI Commands:\r\n");
    printf("  help                           Show this help\r\n");
    printf("  status                         Show board, scene, audio, Web, SD, stickers\r\n");
    printf("  mem                            Show Internal SRAM & PSRAM free/min/largest\r\n");
    printf("  tasks                          Show FreeRTOS task list & stack watermarks\r\n");
    printf("  key <up|down|left|right|menu|back|ok|ok_long|sel>  Inject virtual key\r\n");
    printf("  joy <u|d|l|r|c>                Inject virtual joystick direction\r\n");
    printf("  scene <home|selftest|web|pop>  Switch UI scene\r\n");
    printf("  mode <idle|bt|story|voice|wifi>Switch audio_engine arbiter mode\r\n");
    printf("  web <start|stop|selftest>      Control Web Portal or trigger API selftest\r\n");
    printf("  telemetry <on [ms]|off>        Toggle periodic TELEMETRY log (default off)\r\n");
    printf("  log <tag|*> <none|error|warn|info|debug>  Set runtime log level\r\n");
    printf("  led <auto|off|r g b>           Override onboard RGB LED (0..255)\r\n");
    printf("  reboot                         Restart chip\r\n\r\n");
}

static void cmd_mem(void)
{
    size_t sram_free = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
    size_t sram_min  = heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL);
    size_t sram_max  = heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL);

    size_t ps_free = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
    size_t ps_min  = heap_caps_get_minimum_free_size(MALLOC_CAP_SPIRAM);
    size_t ps_max  = heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM);

    printf("Internal SRAM: free=%u B (%.1f KB) | min=%u B (%.1f KB) | largest=%u B\r\n",
           (unsigned)sram_free, (double)sram_free / 1024.0,
           (unsigned)sram_min,  (double)sram_min / 1024.0,
           (unsigned)sram_max);
    printf("PSRAM        : free=%u B (%.2f MB) | min=%u B (%.2f MB) | largest=%u B\r\n",
           (unsigned)ps_free, (double)ps_free / (1024.0 * 1024.0),
           (unsigned)ps_min,  (double)ps_min / (1024.0 * 1024.0),
           (unsigned)ps_max);
}

static void cmd_tasks(void)
{
#if CONFIG_FREERTOS_USE_TRACE_FACILITY && CONFIG_FREERTOS_USE_STATS_FORMATTING_FUNCTIONS
    char *buf = (char *)malloc(2048);
    if (buf == NULL) {
        printf("ERR: no memory for task list\r\n");
        return;
    }
    vTaskList(buf);
    printf("Name            State   Prio    Stack   Num\r\n");
    printf("---------------------------------------------\r\n");
    printf("%s\r\n", buf);
    free(buf);
#else
    printf("FreeRTOS trace/stats not enabled in sdkconfig\r\n");
#endif
}

static void cmd_status(void)
{
    lan_portal_status_t lst;
    lan_portal_get_status(&lst);

    bool tel_en = false;
    uint32_t tel_ms = 1000;
    app_ctrl_get_telemetry(&tel_en, &tel_ms);

    printf("Target    : %s\r\n", bsp_board_target_name());
    printf("Scene     : %s (depth=%d)\r\n", scene_mgr_get_active_name(), scene_mgr_get_depth());
    printf("AudioMode : %s\r\n", audio_mode_str(audio_engine_get_mode()));
    printf("WebPortal : %s (ssid=%s ip=%s req=%lu)\r\n",
           lan_state_str(lst.state),
           lst.ssid[0] ? lst.ssid : "-",
           lst.ip_str,
           (unsigned long)lst.req_count);
    printf("SDCard    : %s | Stickers: %u/%u (active=%u)\r\n",
           bsp_sdcard_is_mounted() ? "MOUNTED" : "NONE",
           sticker_core_get_unlocked_count(),
           sticker_core_get_count(),
           sticker_core_get_active_index());
    printf("Telemetry : %s (%lu ms) | RGB_LED: %s\r\n",
           tel_en ? "ON" : "OFF",
           (unsigned long)tel_ms,
           bsp_led_is_available() ? "OK" : "OFF");
}

static void cmd_key(const char *arg)
{
    if (arg == NULL) {
        printf("Usage: key <up|down|left|right|menu|back|ok|ok_long|sel>\r\n");
        return;
    }
    if (strcmp(arg, "up") == 0) {
        sticker_core_post_event(STV_EVT_KEY_DOWN, BSP_KEY_AD1_UP, 0);
    } else if (strcmp(arg, "down") == 0) {
        sticker_core_post_event(STV_EVT_KEY_DOWN, BSP_KEY_AD2_DOWN, 517);
    } else if (strcmp(arg, "left") == 0) {
        sticker_core_post_event(STV_EVT_KEY_DOWN, BSP_KEY_AD3_LEFT, 870);
    } else if (strcmp(arg, "right") == 0) {
        sticker_core_post_event(STV_EVT_KEY_DOWN, BSP_KEY_AD4_RIGHT, 1164);
    } else if (strcmp(arg, "menu") == 0) {
        sticker_core_post_event(STV_EVT_KEY_DOWN, BSP_KEY_AD5_MENU, 1414);
    } else if (strcmp(arg, "back") == 0) {
        sticker_core_post_event(STV_EVT_KEY_DOWN, BSP_KEY_AD6_BACK, 1613);
    } else if (strcmp(arg, "ok") == 0) {
        sticker_core_post_event(STV_EVT_KEY_DOWN, BSP_KEY_WAKE_OK, 0);
    } else if (strcmp(arg, "ok_long") == 0) {
        sticker_core_post_event(STV_EVT_KEY_LONG, BSP_KEY_WAKE_OK, 0);
    } else if (strcmp(arg, "sel") == 0) {
        sticker_core_post_event(STV_EVT_KEY_DOWN, BSP_KEY_JOY_SEL, 0);
    } else {
        printf("Unknown key '%s'\r\n", arg);
        return;
    }
    ESP_LOGI(TAG, "KEY_EVENT: cli=%s", arg);
}

static void cmd_joy(const char *arg)
{
    if (arg == NULL) {
        printf("Usage: joy <u|d|l|r|c>\r\n");
        return;
    }
    bsp_joy_dir_t dir = BSP_JOY_CENTER;
    if (strcmp(arg, "u") == 0 || strcmp(arg, "up") == 0) dir = BSP_JOY_UP;
    else if (strcmp(arg, "d") == 0 || strcmp(arg, "down") == 0) dir = BSP_JOY_DOWN;
    else if (strcmp(arg, "l") == 0 || strcmp(arg, "left") == 0) dir = BSP_JOY_LEFT;
    else if (strcmp(arg, "r") == 0 || strcmp(arg, "right") == 0) dir = BSP_JOY_RIGHT;
    else if (strcmp(arg, "c") == 0 || strcmp(arg, "center") == 0) dir = BSP_JOY_CENTER;
    else {
        printf("Unknown joy dir '%s'\r\n", arg);
        return;
    }
    sticker_core_post_event(STV_EVT_JOY_DIR, dir, 0);
    ESP_LOGI(TAG, "JOY_EVENT: cli=%s", bsp_joy_dir_name(dir));
}

static void cmd_scene(const char *arg)
{
    if (arg == NULL) {
        printf("Usage: scene <home|selftest|web|pop>\r\n");
        return;
    }
    if (strcmp(arg, "home") == 0) {
        app_ctrl_request_scene(APP_SCENE_REQ_HOME);
    } else if (strcmp(arg, "selftest") == 0) {
        app_ctrl_request_scene(APP_SCENE_REQ_SELFTEST);
    } else if (strcmp(arg, "web") == 0) {
        app_ctrl_request_scene(APP_SCENE_REQ_WEB_PORTAL);
    } else if (strcmp(arg, "pop") == 0) {
        app_ctrl_request_scene(APP_SCENE_REQ_POP);
    } else {
        printf("Unknown scene '%s'\r\n", arg);
    }
}

static void cmd_mode(const char *arg)
{
    if (arg == NULL) {
        printf("Usage: mode <idle|bt|story|voice|wifi>\r\n");
        return;
    }
    audio_engine_mode_t m = AUDIO_MODE_IDLE;
    if (strcmp(arg, "idle") == 0) m = AUDIO_MODE_IDLE;
    else if (strcmp(arg, "bt") == 0) m = AUDIO_MODE_BT_SPEAKER;
    else if (strcmp(arg, "story") == 0) m = AUDIO_MODE_LOCAL_STORY;
    else if (strcmp(arg, "voice") == 0) m = AUDIO_MODE_VOICE_INTERACT;
    else if (strcmp(arg, "wifi") == 0) m = AUDIO_MODE_SUSPENDED_FOR_WIFI;
    else {
        printf("Unknown mode '%s'\r\n", arg);
        return;
    }
    (void)audio_engine_set_mode(m);
}

static void cmd_web(const char *arg)
{
    if (arg == NULL) {
        printf("Usage: web <start|stop|selftest>\r\n");
        return;
    }
    if (strcmp(arg, "start") == 0) {
        app_ctrl_request_scene(APP_SCENE_REQ_WEB_PORTAL);
    } else if (strcmp(arg, "stop") == 0) {
        app_ctrl_request_scene(APP_SCENE_REQ_HOME);
    } else if (strcmp(arg, "selftest") == 0) {
        app_ctrl_request_scene(APP_SCENE_REQ_WEB_SELFTEST);
    } else {
        printf("Unknown web subcommand '%s'\r\n", arg);
    }
}

static void cmd_telemetry(const char *arg1, const char *arg2)
{
    if (arg1 == NULL) {
        bool en = false;
        uint32_t ms = 1000;
        app_ctrl_get_telemetry(&en, &ms);
        printf("Telemetry: %s (%lu ms)\r\n", en ? "ON" : "OFF", (unsigned long)ms);
        return;
    }
    if (strcmp(arg1, "on") == 0) {
        uint32_t ms = 1000;
        if (arg2 != NULL) {
            long parsed = strtol(arg2, NULL, 10);
            if (parsed >= 200 && parsed <= 60000) {
                ms = (uint32_t)parsed;
            }
        }
        app_ctrl_set_telemetry(true, ms);
        printf("Telemetry ON (%lu ms)\r\n", (unsigned long)ms);
    } else if (strcmp(arg1, "off") == 0) {
        app_ctrl_set_telemetry(false, 1000);
        printf("Telemetry OFF\r\n");
    } else {
        printf("Usage: telemetry <on [ms]|off>\r\n");
    }
}

static void cmd_log(const char *tag, const char *lvl_str)
{
    if (tag == NULL || lvl_str == NULL) {
        printf("Usage: log <tag|*> <none|error|warn|info|debug>\r\n");
        return;
    }
    esp_log_level_t lvl = ESP_LOG_INFO;
    if (strcmp(lvl_str, "none") == 0) lvl = ESP_LOG_NONE;
    else if (strcmp(lvl_str, "error") == 0) lvl = ESP_LOG_ERROR;
    else if (strcmp(lvl_str, "warn") == 0) lvl = ESP_LOG_WARN;
    else if (strcmp(lvl_str, "info") == 0) lvl = ESP_LOG_INFO;
    else if (strcmp(lvl_str, "debug") == 0) lvl = ESP_LOG_DEBUG;
    else {
        printf("Unknown level '%s'\r\n", lvl_str);
        return;
    }
    esp_log_level_set(tag, lvl);
    printf("Log level set: tag=%s -> %s\r\n", tag, lvl_str);
}

static void cmd_led(const char *arg1, const char *arg2, const char *arg3)
{
    if (arg1 == NULL) {
        printf("Usage: led <auto|off|r g b>\r\n");
        return;
    }
    if (strcmp(arg1, "auto") == 0) {
        app_ctrl_set_led_override(false, 0, 0, 0);
        printf("RGB LED -> AUTO\r\n");
    } else if (strcmp(arg1, "off") == 0) {
        app_ctrl_set_led_override(true, 0, 0, 0);
        printf("RGB LED -> OFF\r\n");
    } else if (arg2 != NULL && arg3 != NULL) {
        int r = atoi(arg1);
        int g = atoi(arg2);
        int b = atoi(arg3);
        if (r < 0) r = 0;
        if (r > 255) r = 255;
        if (g < 0) g = 0;
        if (g > 255) g = 255;
        if (b < 0) b = 0;
        if (b > 255) b = 255;
        app_ctrl_set_led_override(true, (uint8_t)r, (uint8_t)g, (uint8_t)b);
        printf("RGB LED -> (%d, %d, %d)\r\n", r, g, b);
    } else {
        printf("Usage: led <auto|off|r g b>\r\n");
    }
}

static void process_line(char *line)
{
    char *argv[6] = {0};
    int argc = 0;
    char *p = line;

    while (*p != '\0' && argc < 6) {
        while (*p != '\0' && isspace((unsigned char)*p)) {
            p++;
        }
        if (*p == '\0') {
            break;
        }
        argv[argc++] = p;
        while (*p != '\0' && !isspace((unsigned char)*p)) {
            p++;
        }
        if (*p != '\0') {
            *p++ = '\0';
        }
    }

    if (argc == 0) {
        return;
    }

    const char *cmd = argv[0];
    if (strcmp(cmd, "help") == 0 || strcmp(cmd, "?") == 0) {
        print_help();
    } else if (strcmp(cmd, "status") == 0) {
        cmd_status();
    } else if (strcmp(cmd, "mem") == 0) {
        cmd_mem();
    } else if (strcmp(cmd, "tasks") == 0) {
        cmd_tasks();
    } else if (strcmp(cmd, "key") == 0) {
        cmd_key(argc > 1 ? argv[1] : NULL);
    } else if (strcmp(cmd, "joy") == 0) {
        cmd_joy(argc > 1 ? argv[1] : NULL);
    } else if (strcmp(cmd, "scene") == 0) {
        cmd_scene(argc > 1 ? argv[1] : NULL);
    } else if (strcmp(cmd, "mode") == 0) {
        cmd_mode(argc > 1 ? argv[1] : NULL);
    } else if (strcmp(cmd, "web") == 0) {
        cmd_web(argc > 1 ? argv[1] : NULL);
    } else if (strcmp(cmd, "telemetry") == 0) {
        cmd_telemetry(argc > 1 ? argv[1] : NULL, argc > 2 ? argv[2] : NULL);
    } else if (strcmp(cmd, "log") == 0) {
        cmd_log(argc > 1 ? argv[1] : NULL, argc > 2 ? argv[2] : NULL);
    } else if (strcmp(cmd, "led") == 0) {
        cmd_led(argc > 1 ? argv[1] : NULL, argc > 2 ? argv[2] : NULL, argc > 3 ? argv[3] : NULL);
    } else if (strcmp(cmd, "reboot") == 0) {
        printf("Rebooting...\r\n");
        vTaskDelay(pdMS_TO_TICKS(50));
        esp_restart();
    } else {
        printf("Unknown command '%s'. Type 'help'.\r\n", cmd);
    }
}

static void init_console_driver(void)
{
    setvbuf(stdin, NULL, _IONBF, 0);
    setvbuf(stdout, NULL, _IONBF, 0);

#if CONFIG_ESP_CONSOLE_UART
    const uart_port_t port = (uart_port_t)CONFIG_ESP_CONSOLE_UART_NUM;
    if (!uart_is_driver_installed(port)) {
        ESP_ERROR_CHECK(uart_driver_install(port, 512, 0, 0, NULL, 0));
    }
    uart_vfs_dev_use_driver(port);
    uart_vfs_dev_port_set_rx_line_endings(port, ESP_LINE_ENDINGS_LF);
#elif CONFIG_ESP_CONSOLE_USB_SERIAL_JTAG
    usb_serial_jtag_driver_config_t cfg = USB_SERIAL_JTAG_DRIVER_CONFIG_DEFAULT();
    (void)usb_serial_jtag_driver_install(&cfg);
    usb_serial_jtag_vfs_use_driver();
    usb_serial_jtag_vfs_set_rx_line_endings(ESP_LINE_ENDINGS_LF);
#endif
}

static void cli_task(void *arg)
{
    (void)arg;
    init_console_driver();

    ESP_LOGI(TAG, "Serial CLI ready on Core %d (type 'help' for commands)", xPortGetCoreID());
    printf("stv> ");

    char line[128];
    size_t len = 0;
    bool prev_cr = false;

    for (;;) {
        int ch = fgetc(stdin);
        if (ch == EOF) {
            vTaskDelay(pdMS_TO_TICKS(20));
            continue;
        }

        if (ch == '\n' && prev_cr) {
            prev_cr = false;
            continue;
        }
        prev_cr = (ch == '\r');

        if (ch == '\r' || ch == '\n') {
            printf("\r\n");
            line[len] = '\0';
            if (len > 0) {
                process_line(line);
                len = 0;
            }
            printf("stv> ");
        } else if (ch == '\b' || ch == 0x7f) {
            if (len > 0) {
                len--;
                printf("\b \b");
            }
        } else if (ch >= 0x20 && ch <= 0x7e) {
            if (len + 1 < sizeof(line)) {
                line[len++] = (char)ch;
                putchar(ch);
            }
        }
    }
}

esp_err_t dev_cli_start(void)
{
    BaseType_t ok = xTaskCreatePinnedToCore(
        cli_task,
        "cli_task",
        4096,
        NULL,
        2,
        NULL,
        0 /* Core 0 low-priority background CLI */
    );
    return (ok == pdPASS) ? ESP_OK : ESP_ERR_NO_MEM;
}

#else

esp_err_t dev_cli_start(void)
{
    return ESP_OK;
}

#endif
