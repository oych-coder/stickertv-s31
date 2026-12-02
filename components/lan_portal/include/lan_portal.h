#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    LAN_PORTAL_OFFLINE = 0,
    LAN_PORTAL_CONNECTING,
    LAN_PORTAL_STA_READY,
    LAN_PORTAL_SOFTAP_READY,
    LAN_PORTAL_ERROR,
} lan_portal_state_t;

typedef struct {
    lan_portal_state_t state;
    char ip_str[20];
    char ssid[33];
    uint32_t req_count;
    uint32_t idle_sec;
} lan_portal_status_t;

esp_err_t lan_portal_init(void);
esp_err_t lan_portal_start(void);
void lan_portal_stop(void);
void lan_portal_get_status(lan_portal_status_t *out);
bool lan_portal_check_idle_timeout(void);
esp_err_t lan_portal_start_selftest(void);

#ifdef __cplusplus
}
#endif
