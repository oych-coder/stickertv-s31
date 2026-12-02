#include "lan_portal.h"
#include "esp_log.h"
#include "esp_timer.h"

#include <stdio.h>
#include <string.h>

static const char *TAG = "sim_portal";
static lan_portal_status_t s_st = {
    .state = LAN_PORTAL_OFFLINE,
    .ip_str = "0.0.0.0",
    .ssid = "",
};
static int64_t s_start_us = 0;

esp_err_t lan_portal_init(void)
{
    s_st.state = LAN_PORTAL_OFFLINE;
    snprintf(s_st.ip_str, sizeof(s_st.ip_str), "0.0.0.0");
    return ESP_OK;
}

esp_err_t lan_portal_start(void)
{
    s_start_us = esp_timer_get_time();
    s_st.state = LAN_PORTAL_CONNECTING;
    snprintf(s_st.ssid, sizeof(s_st.ssid), "HomeWiFi-Sim");
    snprintf(s_st.ip_str, sizeof(s_st.ip_str), "0.0.0.0");
    s_st.req_count = 0;
    s_st.idle_sec = 0;
    ESP_LOGI(TAG, "Simulated lan_portal started (connecting...)");
    return ESP_OK;
}

void lan_portal_stop(void)
{
    s_st.state = LAN_PORTAL_OFFLINE;
    snprintf(s_st.ip_str, sizeof(s_st.ip_str), "0.0.0.0");
    ESP_LOGI(TAG, "Simulated lan_portal stopped");
}

void lan_portal_get_status(lan_portal_status_t *out)
{
    if (s_st.state == LAN_PORTAL_CONNECTING &&
        (esp_timer_get_time() - s_start_us) > 600000LL) {
        s_st.state = LAN_PORTAL_STA_READY;
        snprintf(s_st.ip_str, sizeof(s_st.ip_str), "192.168.1.100");
    }
    if (out != NULL) {
        if (s_st.state != LAN_PORTAL_OFFLINE) {
            s_st.idle_sec = (uint32_t)((esp_timer_get_time() - s_start_us) / 1000000ULL);
        } else {
            s_st.idle_sec = 0;
        }
        *out = s_st;
    }
}

bool lan_portal_check_idle_timeout(void)
{
    return false;
}

esp_err_t lan_portal_start_selftest(void)
{
    s_st.req_count += 7U;
    ESP_LOGI(TAG, "Simulated HTTP E2E self-test (+7 requests)");
    return ESP_OK;
}
