#include "lan_portal.h"
#include "audio_engine.h"
#include "bsp_board.h"
#include "bsp_power.h"
#include "bsp_sdcard.h"
#include "sticker_core.h"
#include "stv_paths.h"

#include <ctype.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "cJSON.h"
#include "esp_app_desc.h"
#include "esp_event.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_ota_ops.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "mdns.h"

static const char *TAG = "lan_portal";

extern const uint8_t _binary_index_html_gz_start[];
extern const uint8_t _binary_index_html_gz_end[];

#define IO_CHUNK_BYTES       4096U
#define IDLE_TIMEOUT_SEC     600U
#define STA_CONNECT_WAIT_US  (15LL * 1000000LL)

/* Single fixed 4KB streaming buffer used sequentially inside httpd context (zero RAM bloat) */
static uint8_t s_io_buf[IO_CHUNK_BYTES];

static lan_portal_status_t s_status = { .state = LAN_PORTAL_OFFLINE };
static esp_netif_t *s_sta_netif = NULL;
static esp_netif_t *s_ap_netif = NULL;
static httpd_handle_t s_httpd = NULL;
static bool s_netif_inited = false;
static bool s_wifi_active = false;
static bool s_mdns_active = false;
static int64_t s_start_us = 0;
static int64_t s_last_req_us = 0;

typedef struct __attribute__((packed)) {
    uint32_t magic;
    uint16_t version;
    uint16_t width;
    uint16_t height;
    uint16_t frames;
    uint16_t fps;
    uint16_t colorkey;
} stvs_hdr_t;

static void mark_activity(void)
{
    s_status.req_count++;
    s_last_req_us = esp_timer_get_time();
}

static bool is_safe_name(const char *s)
{
    if (s == NULL || s[0] == '\0') return false;
    if (strstr(s, "..") != NULL) return false;
    for (const char *p = s; *p; p++) {
        if (*p == '/' || *p == '\\' || (unsigned char)*p < 0x20U) {
            return false;
        }
    }
    return true;
}

static void url_decode_inplace(char *s)
{
    char *dst = s;
    for (char *src = s; *src; src++) {
        if (*src == '+') {
            *dst++ = ' ';
        } else if (*src == '%' && isxdigit((unsigned char)src[1]) && isxdigit((unsigned char)src[2])) {
            char hex[3] = { src[1], src[2], '\0' };
            *dst++ = (char)strtol(hex, NULL, 16);
            src += 2;
        } else {
            *dst++ = *src;
        }
    }
    *dst = '\0';
}

static bool get_query_param(httpd_req_t *req, const char *key, char *out, size_t out_len)
{
    size_t qlen = httpd_req_get_url_query_len(req);
    if (qlen == 0 || qlen > 511) return false;
    char qbuf[512];
    if (httpd_req_get_url_query_str(req, qbuf, sizeof(qbuf)) != ESP_OK) return false;
    if (httpd_query_key_value(qbuf, key, out, out_len) != ESP_OK) return false;
    url_decode_inplace(out);
    return true;
}

static esp_err_t send_json_obj(httpd_req_t *req, cJSON *obj)
{
    char *txt = cJSON_PrintUnformatted(obj);
    cJSON_Delete(obj);
    if (txt == NULL) {
        return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "oom");
    }
    httpd_resp_set_type(req, "application/json; charset=utf-8");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    esp_err_t err = httpd_resp_sendstr(req, txt);
    free(txt);
    return err;
}

static char *read_req_body_small(httpd_req_t *req, size_t max_len)
{
    if (req->content_len <= 0 || (size_t)req->content_len > max_len) {
        return NULL;
    }
    char *buf = malloc((size_t)req->content_len + 1);
    if (buf == NULL) return NULL;
    size_t received = 0;
    while (received < (size_t)req->content_len) {
        int r = httpd_req_recv(req, buf + received, (size_t)req->content_len - received);
        if (r <= 0) {
            if (r == HTTPD_SOCK_ERR_TIMEOUT) continue;
            free(buf);
            return NULL;
        }
        received += (size_t)r;
    }
    buf[received] = '\0';
    return buf;
}

/* ---- HTTP Handlers ---- */

static esp_err_t h_index_gz(httpd_req_t *req)
{
    mark_activity();
    size_t len = (size_t)(_binary_index_html_gz_end - _binary_index_html_gz_start);
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    httpd_resp_set_hdr(req, "Content-Encoding", "gzip");
    httpd_resp_set_hdr(req, "Cache-Control", "max-age=86400");
    return httpd_resp_send(req, (const char *)_binary_index_html_gz_start, (ssize_t)len);
}

static esp_err_t h_status(httpd_req_t *req)
{
    mark_activity();
    bsp_power_status_t pwr = {0};
    bsp_power_read(&pwr);
    const esp_app_desc_t *app = esp_app_get_description();

    cJSON *root = cJSON_CreateObject();
    cJSON_AddNumberToObject(root, "bat_pct", pwr.bat_pct);
    cJSON_AddBoolToObject(root, "charging", pwr.charging);
    cJSON_AddNumberToObject(root, "tf_free_mb", bsp_sdcard_get_free_mb());
    cJSON_AddStringToObject(root, "fw_ver", app ? app->version : "1.0.0");
    cJSON_AddNumberToObject(root, "sticker_cnt", sticker_core_get_count());
    cJSON_AddStringToObject(root, "ip", s_status.ip_str);
    return send_json_obj(req, root);
}

static esp_err_t h_settings_get(httpd_req_t *req)
{
    mark_activity();
    stv_settings_t cfg;
    sticker_core_load_settings(&cfg);
    cJSON *root = cJSON_CreateObject();
    cJSON_AddNumberToObject(root, "max_vol", cfg.max_vol);
    cJSON_AddNumberToObject(root, "night_bl", cfg.night_bl);
    cJSON_AddStringToObject(root, "wifi_ssid", cfg.wifi_ssid);
    cJSON_AddStringToObject(root, "wifi_pass", "");
    return send_json_obj(req, root);
}

static esp_err_t h_settings_post(httpd_req_t *req)
{
    mark_activity();
    char *body = read_req_body_small(req, 2048);
    if (body == NULL) {
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad body");
    }
    cJSON *root = cJSON_Parse(body);
    free(body);
    if (root == NULL) {
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad json");
    }

    stv_settings_t cfg;
    sticker_core_load_settings(&cfg);
    const cJSON *mv = cJSON_GetObjectItem(root, "max_vol");
    const cJSON *nb = cJSON_GetObjectItem(root, "night_bl");
    const cJSON *ss = cJSON_GetObjectItem(root, "wifi_ssid");
    const cJSON *pw = cJSON_GetObjectItem(root, "wifi_pass");
    if (cJSON_IsNumber(mv)) cfg.max_vol = (uint8_t)mv->valueint;
    if (cJSON_IsNumber(nb)) cfg.night_bl = (uint8_t)nb->valueint;
    if (cJSON_IsString(ss)) snprintf(cfg.wifi_ssid, sizeof(cfg.wifi_ssid), "%s", ss->valuestring);
    if (cJSON_IsString(pw) && pw->valuestring[0] != '\0') {
        snprintf(cfg.wifi_pass, sizeof(cfg.wifi_pass), "%s", pw->valuestring);
    }
    cJSON_Delete(root);

    sticker_core_save_settings(&cfg);
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, "{\"ok\":true}");
}

static esp_err_t h_stickers_get(httpd_req_t *req)
{
    mark_activity();
    cJSON *arr = cJSON_CreateArray();
    uint8_t cnt = sticker_core_get_count();
    for (uint8_t i = 0; i < cnt; i++) {
        const stv_sticker_meta_t *m = sticker_core_get_meta(i);
        if (m == NULL) continue;
        cJSON *obj = cJSON_CreateObject();
        cJSON_AddStringToObject(obj, "id", m->id);
        cJSON_AddStringToObject(obj, "name", m->name);
        cJSON_AddStringToObject(obj, "pinyin", m->pinyin);
        cJSON_AddStringToObject(obj, "file", m->file);
        cJSON_AddBoolToObject(obj, "unlocked", m->unlocked);
        cJSON_AddItemToArray(arr, obj);
    }
    return send_json_obj(req, arr);
}

static esp_err_t h_sticker_upload(httpd_req_t *req)
{
    mark_activity();
    if (!bsp_sdcard_is_mounted()) {
        return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "no sdcard");
    }

    char id[24] = {0};
    char name[32] = "新贴纸";
    char pinyin[48] = "";
    char num_buf[16] = {0};
    uint16_t w = 48, h = 48, frames = 1, fps = 6;

    if (!get_query_param(req, "id", id, sizeof(id)) || !is_safe_name(id)) {
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "invalid id");
    }
    (void)get_query_param(req, "name", name, sizeof(name));
    (void)get_query_param(req, "pinyin", pinyin, sizeof(pinyin));
    if (get_query_param(req, "w", num_buf, sizeof(num_buf))) w = (uint16_t)atoi(num_buf);
    if (get_query_param(req, "h", num_buf, sizeof(num_buf))) h = (uint16_t)atoi(num_buf);
    if (get_query_param(req, "frames", num_buf, sizeof(num_buf))) frames = (uint16_t)atoi(num_buf);
    if (get_query_param(req, "fps", num_buf, sizeof(num_buf))) fps = (uint16_t)atoi(num_buf);

    size_t expected = (size_t)w * h * frames * 2U;
    if (w == 0 || h == 0 || frames == 0 || req->content_len <= 0 || (size_t)req->content_len != expected) {
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "size mismatch");
    }

    char file_only[32];
    snprintf(file_only, sizeof(file_only), "%s.stv", id);
    char full_path[96];
    snprintf(full_path, sizeof(full_path), "%s/%s", STV_PATH_STICKERS_DIR, file_only);

    FILE *f = fopen(full_path, "wb");
    if (f == NULL) {
        return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "open failed");
    }

    stvs_hdr_t hdr = {
        .magic = 0x53565453U,
        .version = 1,
        .width = w,
        .height = h,
        .frames = frames,
        .fps = fps > 0 ? fps : 6,
        .colorkey = 0xF81F,
    };
    fwrite(&hdr, 1, sizeof(hdr), f);

    size_t remaining = (size_t)req->content_len;
    while (remaining > 0) {
        size_t chunk = (remaining > IO_CHUNK_BYTES) ? IO_CHUNK_BYTES : remaining;
        int r = httpd_req_recv(req, (char *)s_io_buf, chunk);
        if (r <= 0) {
            if (r == HTTPD_SOCK_ERR_TIMEOUT) continue;
            fclose(f);
            remove(full_path);
            return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "recv failed");
        }
        if (fwrite(s_io_buf, 1, (size_t)r, f) != (size_t)r) {
            fclose(f);
            remove(full_path);
            return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "write failed");
        }
        remaining -= (size_t)r;
    }
    fclose(f);

    sticker_core_upsert_sticker(id, name, pinyin, file_only);
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, "{\"ok\":true}");
}

static esp_err_t h_sticker_delete(httpd_req_t *req)
{
    mark_activity();
    char *body = read_req_body_small(req, 512);
    if (body == NULL) return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad body");
    cJSON *root = cJSON_Parse(body);
    free(body);
    if (root == NULL) return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad json");

    const cJSON *id = cJSON_GetObjectItem(root, "id");
    esp_err_t err = cJSON_IsString(id) ? sticker_core_delete_sticker(id->valuestring) : ESP_ERR_INVALID_ARG;
    cJSON_Delete(root);
    if (err != ESP_OK) return httpd_resp_send_err(req, HTTPD_404_NOT_FOUND, "not found");

    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, "{\"ok\":true}");
}

static esp_err_t serve_json_file(httpd_req_t *req, const char *path, const char *fallback_json)
{
    FILE *f = fopen(path, "rb");
    if (f != NULL) {
        fseek(f, 0, SEEK_END);
        long sz = ftell(f);
        fseek(f, 0, SEEK_SET);
        if (sz > 0 && sz < 16384) {
            char *buf = malloc((size_t)sz + 1);
            if (buf != NULL) {
                size_t n = fread(buf, 1, (size_t)sz, f);
                fclose(f);
                buf[n] = '\0';
                httpd_resp_set_type(req, "application/json; charset=utf-8");
                esp_err_t e = httpd_resp_sendstr(req, buf);
                free(buf);
                return e;
            }
        }
        fclose(f);
    }
    httpd_resp_set_type(req, "application/json; charset=utf-8");
    return httpd_resp_sendstr(req, fallback_json);
}

static esp_err_t h_riddle_get(httpd_req_t *req)
{
    mark_activity();
    return serve_json_file(req, STV_PATH_RIDDLE_JSON, "{\"version\":1,\"daily_riddle\":{}}");
}

static esp_err_t h_riddle_post(httpd_req_t *req)
{
    mark_activity();
    if (!bsp_sdcard_is_mounted()) {
        return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "no sdcard");
    }
    char *body = read_req_body_small(req, 8192);
    if (body == NULL) return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad body");
    cJSON *chk = cJSON_Parse(body);
    if (chk == NULL) {
        free(body);
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad json");
    }
    cJSON_Delete(chk);

    mkdir(BSP_SDCARD_MOUNT_POINT "/puzzles", 0755);
    FILE *f = fopen(STV_PATH_RIDDLE_JSON, "wb");
    if (f == NULL) {
        free(body);
        return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "write err");
    }
    fwrite(body, 1, strlen(body), f);
    fclose(f);
    free(body);

    sticker_core_reload_riddle();
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, "{\"ok\":true}");
}

static esp_err_t h_commands_get(httpd_req_t *req)
{
    mark_activity();
    return serve_json_file(req, STV_PATH_COMMANDS_JSON, "{\"version\":1,\"commands\":[]}");
}

static esp_err_t h_commands_post(httpd_req_t *req)
{
    mark_activity();
    if (!bsp_sdcard_is_mounted()) {
        return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "no sdcard");
    }
    char *body = read_req_body_small(req, 8192);
    if (body == NULL) return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad body");
    cJSON *chk = cJSON_Parse(body);
    if (chk == NULL) {
        free(body);
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad json");
    }
    cJSON_Delete(chk);

    mkdir(BSP_SDCARD_MOUNT_POINT "/system", 0755);
    FILE *f = fopen(STV_PATH_COMMANDS_JSON, "wb");
    if (f == NULL) {
        free(body);
        return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "write err");
    }
    fwrite(body, 1, strlen(body), f);
    fclose(f);
    free(body);

    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, "{\"ok\":true}");
}

static bool resolve_audio_dir(httpd_req_t *req, char *dir_out, size_t out_len)
{
    char sub[24] = "stories";
    (void)get_query_param(req, "dir", sub, sizeof(sub));
    if (strcmp(sub, "stories") != 0 && strcmp(sub, "recordings") != 0) {
        return false;
    }
    snprintf(dir_out, out_len, "%s/%s", BSP_SDCARD_MOUNT_POINT, sub);
    mkdir(dir_out, 0755);
    return true;
}

static esp_err_t h_audio_list(httpd_req_t *req)
{
    mark_activity();
    cJSON *arr = cJSON_CreateArray();
    if (!bsp_sdcard_is_mounted()) {
        return send_json_obj(req, arr);
    }
    char dir_path[64];
    if (!resolve_audio_dir(req, dir_path, sizeof(dir_path))) {
        cJSON_Delete(arr);
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "invalid dir");
    }

    DIR *d = opendir(dir_path);
    if (d != NULL) {
        struct dirent *ent;
        while ((ent = readdir(d)) != NULL) {
            if (ent->d_name[0] == '.') continue;
            char fpath[320];
            snprintf(fpath, sizeof(fpath), "%s/%s", dir_path, ent->d_name);
            struct stat st;
            if (stat(fpath, &st) == 0 && S_ISREG(st.st_mode)) {
                cJSON *item = cJSON_CreateObject();
                cJSON_AddStringToObject(item, "name", ent->d_name);
                cJSON_AddNumberToObject(item, "size", (double)st.st_size);
                cJSON_AddItemToArray(arr, item);
            }
        }
        closedir(d);
    }
    return send_json_obj(req, arr);
}

static esp_err_t h_audio_upload(httpd_req_t *req)
{
    mark_activity();
    if (!bsp_sdcard_is_mounted()) {
        return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "no sdcard");
    }
    char dir_path[64];
    if (!resolve_audio_dir(req, dir_path, sizeof(dir_path))) {
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "invalid dir");
    }
    char name[64] = {0};
    if (!get_query_param(req, "name", name, sizeof(name)) || !is_safe_name(name) || req->content_len <= 0) {
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "invalid name");
    }

    char fpath[160];
    snprintf(fpath, sizeof(fpath), "%s/%s", dir_path, name);
    FILE *f = fopen(fpath, "wb");
    if (f == NULL) {
        return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "open failed");
    }

    size_t remaining = (size_t)req->content_len;
    while (remaining > 0) {
        size_t chunk = (remaining > IO_CHUNK_BYTES) ? IO_CHUNK_BYTES : remaining;
        int r = httpd_req_recv(req, (char *)s_io_buf, chunk);
        if (r <= 0) {
            if (r == HTTPD_SOCK_ERR_TIMEOUT) continue;
            fclose(f);
            remove(fpath);
            return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "recv failed");
        }
        if (fwrite(s_io_buf, 1, (size_t)r, f) != (size_t)r) {
            fclose(f);
            remove(fpath);
            return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "write failed");
        }
        remaining -= (size_t)r;
    }
    fclose(f);
    ESP_LOGI(TAG, "Streamed audio '%s' (%d B)", fpath, req->content_len);
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, "{\"ok\":true}");
}

static void delayed_restart_cb(void *arg)
{
    (void)arg;
    esp_restart();
}

static esp_err_t h_ota_post(httpd_req_t *req)
{
    mark_activity();
    if (req->content_len < 4096) {
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "firmware too small");
    }

    const esp_partition_t *update_part = esp_ota_get_next_update_partition(NULL);
    if (update_part == NULL) {
        return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "no ota partition");
    }

    esp_ota_handle_t ota_handle = 0;
    bool ota_begun = false;
    size_t remaining = (size_t)req->content_len;

    while (remaining > 0) {
        size_t chunk = (remaining > IO_CHUNK_BYTES) ? IO_CHUNK_BYTES : remaining;
        int r = httpd_req_recv(req, (char *)s_io_buf, chunk);
        if (r <= 0) {
            if (r == HTTPD_SOCK_ERR_TIMEOUT) continue;
            if (ota_begun) esp_ota_abort(ota_handle);
            return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "ota recv err");
        }

        if (!ota_begun) {
            if (s_io_buf[0] != 0xE9U) {
                return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "invalid esp image magic");
            }
            if (esp_ota_begin(update_part, OTA_WITH_SEQUENTIAL_WRITES, &ota_handle) != ESP_OK) {
                return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "ota begin failed");
            }
            ota_begun = true;
        }

        if (esp_ota_write(ota_handle, s_io_buf, (size_t)r) != ESP_OK) {
            esp_ota_abort(ota_handle);
            return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "ota write failed");
        }
        remaining -= (size_t)r;
    }

    if (esp_ota_end(ota_handle) != ESP_OK || esp_ota_set_boot_partition(update_part) != ESP_OK) {
        return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "ota verify failed");
    }

    ESP_LOGI(TAG, "OTA verified on %s; restarting in 1s", update_part->label);
    httpd_resp_set_type(req, "application/json");
    httpd_resp_sendstr(req, "{\"ok\":true,\"restarting\":true}");

    esp_timer_handle_t tmr = NULL;
    esp_timer_create_args_t ta = { .callback = delayed_restart_cb, .name = "ota_rst" };
    if (esp_timer_create(&ta, &tmr) == ESP_OK) {
        esp_timer_start_once(tmr, 1000000ULL);
    }
    return ESP_OK;
}

static void start_http_and_mdns(bool enable_mdns)
{
    if (enable_mdns && !s_mdns_active) {
        if (mdns_init() == ESP_OK) {
            mdns_hostname_set("stickertv");
            mdns_instance_name_set("StickerTV-S3 Portal");
            mdns_service_add(NULL, "_http", "_tcp", 80, NULL, 0);
            s_mdns_active = true;
            ESP_LOGI(TAG, "mDNS started: http://stickertv.local");
        }
    }

    if (s_httpd != NULL) {
        return;
    }

    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    cfg.stack_size = 8192;
    cfg.max_uri_handlers = 16;
    cfg.uri_match_fn = httpd_uri_match_wildcard;

    if (httpd_start(&s_httpd, &cfg) != ESP_OK) {
        ESP_LOGE(TAG, "httpd_start failed");
        s_status.state = LAN_PORTAL_ERROR;
        return;
    }

    static const httpd_uri_t routes[] = {
        { .uri = "/",                   .method = HTTP_GET,  .handler = h_index_gz },
        { .uri = "/api/status",         .method = HTTP_GET,  .handler = h_status },
        { .uri = "/api/settings",       .method = HTTP_GET,  .handler = h_settings_get },
        { .uri = "/api/settings",       .method = HTTP_POST, .handler = h_settings_post },
        { .uri = "/api/stickers",       .method = HTTP_GET,  .handler = h_stickers_get },
        { .uri = "/api/sticker/upload", .method = HTTP_POST, .handler = h_sticker_upload },
        { .uri = "/api/sticker/delete", .method = HTTP_POST, .handler = h_sticker_delete },
        { .uri = "/api/config/riddle",  .method = HTTP_GET,  .handler = h_riddle_get },
        { .uri = "/api/config/riddle",  .method = HTTP_POST, .handler = h_riddle_post },
        { .uri = "/api/config/commands",.method = HTTP_GET,  .handler = h_commands_get },
        { .uri = "/api/config/commands",.method = HTTP_POST, .handler = h_commands_post },
        { .uri = "/api/audio/list",     .method = HTTP_GET,  .handler = h_audio_list },
        { .uri = "/api/audio/upload",   .method = HTTP_POST, .handler = h_audio_upload },
        { .uri = "/api/ota",            .method = HTTP_POST, .handler = h_ota_post },
    };
    for (size_t i = 0; i < sizeof(routes) / sizeof(routes[0]); i++) {
        httpd_register_uri_handler(s_httpd, &routes[i]);
    }
    ESP_LOGI(TAG, "HTTP server listening on port 80 (14 routes)");
}

static void start_softap_fallback(void)
{
    if (!s_wifi_active) return;
    if (s_ap_netif == NULL) {
        s_ap_netif = esp_netif_create_default_wifi_ap();
    }
    wifi_config_t ap_cfg = {
        .ap = {
            .ssid = "StickerTV-Setup",
            .ssid_len = 15,
            .channel = 1,
            .max_connection = 4,
            .authmode = WIFI_AUTH_OPEN,
        },
    };
    esp_wifi_set_mode(WIFI_MODE_AP);
    esp_wifi_set_config(WIFI_IF_AP, &ap_cfg);
    esp_wifi_start();

    s_status.state = LAN_PORTAL_SOFTAP_READY;
    snprintf(s_status.ssid, sizeof(s_status.ssid), "StickerTV-Setup");
    snprintf(s_status.ip_str, sizeof(s_status.ip_str), "192.168.4.1");
    start_http_and_mdns(false);
    ESP_LOGW(TAG, "SoftAP fallback active: SSID=StickerTV-Setup IP=192.168.4.1");
}

static void wifi_event_handler(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    if (!s_wifi_active) return;

    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        esp_wifi_connect();
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        if (s_status.state == LAN_PORTAL_CONNECTING) {
            if ((esp_timer_get_time() - s_start_us) >= STA_CONNECT_WAIT_US) {
                start_softap_fallback();
                return;
            }
            esp_wifi_connect();
        }
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t *ev = (ip_event_got_ip_t *)data;
        snprintf(s_status.ip_str, sizeof(s_status.ip_str), IPSTR, IP2STR(&ev->ip_info.ip));
        s_status.state = LAN_PORTAL_STA_READY;
        ESP_LOGI(TAG, "Wi-Fi STA connected! IP=%s", s_status.ip_str);
        start_http_and_mdns(true);
    }
}

esp_err_t lan_portal_init(void)
{
    if (!s_netif_inited) {
        ESP_ERROR_CHECK(esp_netif_init());
        esp_err_t ev_err = esp_event_loop_create_default();
        if (ev_err != ESP_OK && ev_err != ESP_ERR_INVALID_STATE) {
            return ev_err;
        }
        ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, &wifi_event_handler, NULL));
        ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, &wifi_event_handler, NULL));
        s_netif_inited = true;
    }
    s_status.state = LAN_PORTAL_OFFLINE;
    ESP_LOGI(TAG, "lan_portal initialized (Wi-Fi offline)");
    return ESP_OK;
}

esp_err_t lan_portal_start(void)
{
    if (s_wifi_active) {
        return ESP_OK;
    }
    audio_engine_suspend_for_wifi();
    s_start_us = esp_timer_get_time();
    s_last_req_us = s_start_us;
    s_status.req_count = 0;
    s_status.idle_sec = 0;
    snprintf(s_status.ip_str, sizeof(s_status.ip_str), "0.0.0.0");

    if (s_sta_netif == NULL) {
        s_sta_netif = esp_netif_create_default_wifi_sta();
    }

    wifi_init_config_t wcfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&wcfg));
    s_wifi_active = true;

    wifi_config_t sta_cfg = {0};
    stv_settings_t cfg;
    sticker_core_load_settings(&cfg);
    if (cfg.wifi_ssid[0] == '\0') {
        start_softap_fallback();
        return ESP_OK;
    }
    memcpy(sta_cfg.sta.ssid, cfg.wifi_ssid, strnlen(cfg.wifi_ssid, sizeof(sta_cfg.sta.ssid) - 1));
    memcpy(sta_cfg.sta.password, cfg.wifi_pass, strnlen(cfg.wifi_pass, sizeof(sta_cfg.sta.password) - 1));

    snprintf(s_status.ssid, sizeof(s_status.ssid), "%s", (const char *)sta_cfg.sta.ssid);
    s_status.state = LAN_PORTAL_CONNECTING;

    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &sta_cfg));
    ESP_ERROR_CHECK(esp_wifi_start());

    ESP_LOGI(TAG, "Starting Wi-Fi STA -> %s", s_status.ssid);
    return ESP_OK;
}

void lan_portal_stop(void)
{
    if (!s_wifi_active) {
        return;
    }
    s_wifi_active = false;

    if (s_httpd != NULL) {
        httpd_stop(s_httpd);
        s_httpd = NULL;
    }
    if (s_mdns_active) {
        mdns_free();
        s_mdns_active = false;
    }
    esp_wifi_disconnect();
    esp_wifi_stop();
    esp_wifi_deinit();

    s_status.state = LAN_PORTAL_OFFLINE;
    snprintf(s_status.ip_str, sizeof(s_status.ip_str), "0.0.0.0");
    audio_engine_resume_after_wifi();
    ESP_LOGI(TAG, "lan_portal stopped (Wi-Fi completely OFF)");
}

void lan_portal_get_status(lan_portal_status_t *out)
{
    if (out != NULL) {
        s_status.idle_sec = s_wifi_active
            ? (uint32_t)((esp_timer_get_time() - s_last_req_us) / 1000000ULL)
            : 0;
        *out = s_status;
    }
}

bool lan_portal_check_idle_timeout(void)
{
    if (!s_wifi_active) return false;
    if (s_status.state == LAN_PORTAL_CONNECTING &&
        (esp_timer_get_time() - s_start_us) >= STA_CONNECT_WAIT_US) {
        start_softap_fallback();
    }
    uint32_t idle = (uint32_t)((esp_timer_get_time() - s_last_req_us) / 1000000ULL);
    if (idle >= IDLE_TIMEOUT_SEC) {
        ESP_LOGI(TAG, "Idle timeout (%lus), shutting down Wi-Fi", (unsigned long)idle);
        lan_portal_stop();
        return true;
    }
    return false;
}
