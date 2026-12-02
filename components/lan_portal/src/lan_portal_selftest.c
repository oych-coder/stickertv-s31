#include "lan_portal.h"

#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lwip/inet.h"
#include "lwip/sockets.h"

static const char *TAG = "lan_portal_e2e";

extern const uint8_t _binary_index_html_gz_start[];
extern const uint8_t _binary_index_html_gz_end[];

typedef size_t (*body_chunk_fn_t)(size_t offset, uint8_t *buf, size_t max_len);

typedef struct {
    int status_code;
    char headers[768];
    char body_preview[1024];
    size_t body_len;
    uint8_t first_bytes[4];
} http_resp_t;

static volatile bool s_running = false;
static uint8_t s_tx_buf[1024];
static uint8_t s_rx_buf[1024];
static char s_hdr_accum[1024];
static http_resp_t s_resp;

static const char *find_icase(const char *haystack, const char *needle)
{
    size_t nlen = strlen(needle);
    if (nlen == 0) return haystack;
    for (const char *p = haystack; *p; p++) {
        size_t i = 0;
        while (i < nlen && p[i] != '\0' &&
               tolower((unsigned char)p[i]) == tolower((unsigned char)needle[i])) {
            i++;
        }
        if (i == nlen) return p;
    }
    return NULL;
}

static bool contains_icase(const char *haystack, const char *needle)
{
    return find_icase(haystack, needle) != NULL;
}

static bool parse_content_length(const char *headers, size_t *out_len)
{
    const char *p = find_icase(headers, "content-length:");
    if (p == NULL) return false;
    p += strlen("content-length:");
    while (*p == ' ' || *p == '\t') p++;
    if (!isdigit((unsigned char)*p)) return false;
    *out_len = (size_t)strtoul(p, NULL, 10);
    return true;
}

static size_t gen_sticker_chunk(size_t offset, uint8_t *buf, size_t max_len)
{
    const size_t total = 9216U; /* 48 * 48 * 2 frames * 2 B */
    size_t n = (offset + max_len <= total) ? max_len : (total - offset);
    for (size_t i = 0; i < n; i++) {
        size_t pos = offset + i;
        size_t px_idx = pos >> 1;
        size_t frame = px_idx / (48U * 48U);
        size_t in_frame = px_idx % (48U * 48U);
        size_t y = in_frame / 48U;
        size_t x = in_frame % 48U;
        uint16_t color = (x >= 12U && x < 36U && y >= 12U && y < 36U)
                             ? (frame == 0 ? 0x07E0U : 0x001FU)
                             : 0xF81FU;
        buf[i] = ((pos & 1U) == 0U) ? (uint8_t)(color & 0xFFU) : (uint8_t)(color >> 8);
    }
    return n;
}

static size_t gen_audio_chunk(size_t offset, uint8_t *buf, size_t max_len)
{
    const size_t total = 6000U;
    size_t n = (offset + max_len <= total) ? max_len : (total - offset);
    static const uint8_t hdr[4] = { 'R', 'I', 'F', 'F' };
    for (size_t i = 0; i < n; i++) {
        size_t pos = offset + i;
        buf[i] = (pos < 4U) ? hdr[pos] : 0x55U;
    }
    return n;
}

static size_t gen_bad_ota_chunk(size_t offset, uint8_t *buf, size_t max_len)
{
    const size_t total = 5000U;
    size_t n = (offset + max_len <= total) ? max_len : (total - offset);
    memset(buf, 0x00, n);
    return n;
}

static int connect_target_ip(const char *ip_str)
{
    int sock = lwip_socket(AF_INET, SOCK_STREAM, IPPROTO_IP);
    if (sock < 0) return -1;

    struct timeval tv = { .tv_sec = 3, .tv_usec = 0 };
    lwip_setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    lwip_setsockopt(sock, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));

    int flags = lwip_fcntl(sock, F_GETFL, 0);
    lwip_fcntl(sock, F_SETFL, flags | O_NONBLOCK);

    struct sockaddr_in addr = {
        .sin_family = AF_INET,
        .sin_port = lwip_htons(80),
    };
    addr.sin_addr.s_addr = ipaddr_addr(ip_str);

    int rc = lwip_connect(sock, (struct sockaddr *)&addr, sizeof(addr));
    if (rc < 0 && errno != EINPROGRESS) {
        lwip_close(sock);
        return -1;
    }
    if (rc != 0) {
        fd_set wfds;
        FD_ZERO(&wfds);
        FD_SET(sock, &wfds);
        struct timeval ctv = { .tv_sec = 2, .tv_usec = 0 };
        int sel = lwip_select(sock + 1, NULL, &wfds, NULL, &ctv);
        int so_err = 0;
        socklen_t len = sizeof(so_err);
        lwip_getsockopt(sock, SOL_SOCKET, SO_ERROR, &so_err, &len);
        if (sel <= 0 || so_err != 0) {
            lwip_close(sock);
            return -1;
        }
    }
    lwip_fcntl(sock, F_SETFL, flags);
    return sock;
}

static bool send_all(int sock, const uint8_t *data, size_t len)
{
    size_t sent = 0;
    while (sent < len) {
        int w = lwip_send(sock, data + sent, len - sent, 0);
        if (w <= 0) {
            return false;
        }
        sent += (size_t)w;
    }
    return true;
}

static bool http_roundtrip(const char *method, const char *path,
                           const char *content_type, const char *static_body,
                           body_chunk_fn_t body_fn, size_t body_total,
                           bool tolerate_early_close, http_resp_t *out)
{
    memset(out, 0, sizeof(*out));
    if (static_body != NULL) {
        body_total = strlen(static_body);
    }

    int sock = -1;
    lan_portal_status_t st;
    lan_portal_get_status(&st);
    if (st.ip_str[0] != '\0' && strcmp(st.ip_str, "0.0.0.0") != 0) {
        sock = connect_target_ip(st.ip_str);
    }
    if (sock < 0) {
        sock = connect_target_ip("127.0.0.1");
    }
    if (sock < 0) {
        ESP_LOGE(TAG, "TCP connect failed for %s %s (ip=%s errno=%d)", method, path, st.ip_str, errno);
        return false;
    }

    char req_hdr[384];
    int hlen = snprintf(req_hdr, sizeof(req_hdr),
                        "%s %s HTTP/1.1\r\n"
                        "Host: 127.0.0.1\r\n"
                        "Connection: close\r\n"
                        "%s%s%s"
                        "Content-Length: %u\r\n\r\n",
                        method, path,
                        content_type ? "Content-Type: " : "",
                        content_type ? content_type : "",
                        content_type ? "\r\n" : "",
                        (unsigned)body_total);
    if (hlen <= 0 || hlen >= (int)sizeof(req_hdr) ||
        !send_all(sock, (const uint8_t *)req_hdr, (size_t)hlen)) {
        lwip_close(sock);
        return false;
    }

    if (static_body != NULL && body_total > 0) {
        if (!send_all(sock, (const uint8_t *)static_body, body_total) && !tolerate_early_close) {
            lwip_close(sock);
            return false;
        }
    } else if (body_fn != NULL && body_total > 0) {
        size_t offset = 0;
        while (offset < body_total) {
            size_t n = body_fn(offset, s_tx_buf, sizeof(s_tx_buf));
            if (n == 0) break;
            if (!send_all(sock, s_tx_buf, n)) {
                if (!tolerate_early_close) {
                    lwip_close(sock);
                    return false;
                }
                break;
            }
            offset += n;
        }
    }

    size_t hdr_len = 0;
    bool hdr_done = false;
    bool has_cl = false;
    size_t content_len = 0;

    while (1) {
        int r = lwip_recv(sock, s_rx_buf, sizeof(s_rx_buf), 0);
        if (r <= 0) {
            break;
        }

        size_t pos = 0;
        if (!hdr_done) {
            while (pos < (size_t)r && !hdr_done) {
                if (hdr_len + 1 < sizeof(s_hdr_accum)) {
                    s_hdr_accum[hdr_len++] = (char)s_rx_buf[pos];
                    s_hdr_accum[hdr_len] = '\0';
                }
                pos++;
                if (hdr_len >= 4 && memcmp(s_hdr_accum + hdr_len - 4, "\r\n\r\n", 4) == 0) {
                    hdr_done = true;
                    size_t copy_hdr = hdr_len < sizeof(out->headers) - 1 ? hdr_len : sizeof(out->headers) - 1;
                    memcpy(out->headers, s_hdr_accum, copy_hdr);
                    out->headers[copy_hdr] = '\0';
                    const char *sp = strchr(out->headers, ' ');
                    if (sp != NULL) {
                        out->status_code = atoi(sp + 1);
                    }
                    has_cl = parse_content_length(out->headers, &content_len);
                }
            }
        }

        for (; pos < (size_t)r; pos++) {
            if (out->body_len < sizeof(out->first_bytes)) {
                out->first_bytes[out->body_len] = s_rx_buf[pos];
            }
            if (out->body_len < sizeof(out->body_preview) - 1) {
                out->body_preview[out->body_len] = (char)s_rx_buf[pos];
                out->body_preview[out->body_len + 1] = '\0';
            }
            out->body_len++;
        }

        if (hdr_done && has_cl && out->body_len >= content_len) {
            break;
        }
    }

    lwip_close(sock);
    return hdr_done;
}

static void selftest_task(void *arg)
{
    (void)arg;
    http_resp_t *resp_p = &s_resp;
    int passed = 0;
    const size_t expected_gz_len = (size_t)(_binary_index_html_gz_end - _binary_index_html_gz_start);

    ESP_LOGI(TAG, "[HTTP_E2E] Starting 7 loopback checks against port 80...");

    /* 1. GET / (gzip SPA+PWA asset) */
    bool ok1 = http_roundtrip("GET", "/", NULL, NULL, NULL, 0, false, resp_p) &&
               resp_p->status_code == 200 &&
               contains_icase(resp_p->headers, "Content-Encoding: gzip") &&
               resp_p->body_len == expected_gz_len &&
               resp_p->first_bytes[0] == 0x1FU && resp_p->first_bytes[1] == 0x8BU;
    ESP_LOGI(TAG, "[HTTP_E2E] 1/7 GET / -> %s (code=%d len=%u/%u magic=%02X%02X)",
             ok1 ? "PASS" : "FAIL", resp_p->status_code, (unsigned)resp_p->body_len,
             (unsigned)expected_gz_len, resp_p->first_bytes[0], resp_p->first_bytes[1]);
    if (ok1) passed++;

    /* 2. GET /api/status */
    bool ok2 = http_roundtrip("GET", "/api/status", NULL, NULL, NULL, 0, false, resp_p) &&
               resp_p->status_code == 200 &&
               strstr(resp_p->body_preview, "\"ip\"") != NULL &&
               strstr(resp_p->body_preview, "\"tf_free_mb\"") != NULL &&
               strstr(resp_p->body_preview, "\"sticker_cnt\"") != NULL;
    ESP_LOGI(TAG, "[HTTP_E2E] 2/7 GET /api/status -> %s (code=%d body=%s)",
             ok2 ? "PASS" : "FAIL", resp_p->status_code, resp_p->body_preview);
    if (ok2) passed++;

    /* 3. GET /api/stickers */
    bool ok3 = http_roundtrip("GET", "/api/stickers", NULL, NULL, NULL, 0, false, resp_p) &&
               resp_p->status_code == 200 &&
               resp_p->body_preview[0] == '[' &&
               strstr(resp_p->body_preview, "\"tv_buddy\"") != NULL;
    ESP_LOGI(TAG, "[HTTP_E2E] 3/7 GET /api/stickers -> %s (code=%d len=%u)",
             ok3 ? "PASS" : "FAIL", resp_p->status_code, (unsigned)resp_p->body_len);
    if (ok3) passed++;

    /* 4. POST /api/sticker/upload (9216B > 2x4KB chunks) + GET /api/stickers */
    bool ok4a = http_roundtrip("POST",
                               "/api/sticker/upload?id=web_star&w=48&h=48&frames=2&fps=6&name=WebStar&pinyin=xing%20xing",
                               "application/octet-stream", NULL, gen_sticker_chunk, 9216U, false, resp_p) &&
                resp_p->status_code == 200;
    bool ok4b = ok4a &&
                http_roundtrip("GET", "/api/stickers", NULL, NULL, NULL, 0, false, resp_p) &&
                resp_p->status_code == 200 &&
                strstr(resp_p->body_preview, "\"web_star\"") != NULL;
    ESP_LOGI(TAG, "[HTTP_E2E] 4/7 POST /api/sticker/upload + verify -> %s (code=%d)",
             ok4b ? "PASS" : "FAIL", resp_p->status_code);
    if (ok4b) passed++;

    /* 5. POST /api/config/riddle */
    const char *riddle_json =
        "{\"version\":1,\"daily_riddle\":{\"prompt\":\"闪亮的星星\","
        "\"pinyin\":\"shan liang de xing xing\",\"answer\":\"星星\",\"reward_sticker\":\"web_star\"}}";
    bool ok5 = http_roundtrip("POST", "/api/config/riddle", "application/json",
                              riddle_json, NULL, 0, false, resp_p) &&
               resp_p->status_code == 200;
    ESP_LOGI(TAG, "[HTTP_E2E] 5/7 POST /api/config/riddle -> %s (code=%d)",
             ok5 ? "PASS" : "FAIL", resp_p->status_code);
    if (ok5) passed++;

    /* 6. POST /api/audio/upload (6000B > 4KB chunk) + GET /api/audio/list */
    bool ok6a = http_roundtrip("POST", "/api/audio/upload?dir=stories&name=demo.wav",
                               "application/octet-stream", NULL, gen_audio_chunk, 6000U, false, resp_p) &&
                resp_p->status_code == 200;
    bool ok6b = ok6a &&
                http_roundtrip("GET", "/api/audio/list?dir=stories", NULL, NULL, NULL, 0, false, resp_p) &&
                resp_p->status_code == 200 &&
                strstr(resp_p->body_preview, "\"demo.wav\"") != NULL &&
                strstr(resp_p->body_preview, "6000") != NULL;
    ESP_LOGI(TAG, "[HTTP_E2E] 6/7 POST /api/audio/upload + list -> %s (code=%d body=%s)",
             ok6b ? "PASS" : "FAIL", resp_p->status_code, resp_p->body_preview);
    if (ok6b) passed++;

    /* 7. POST /api/ota (5000B invalid magic -> 400) + GET /api/status health check */
    bool ok7a = http_roundtrip("POST", "/api/ota", "application/octet-stream",
                               NULL, gen_bad_ota_chunk, 5000U, true, resp_p) &&
                resp_p->status_code == 400 &&
                strstr(resp_p->body_preview, "invalid esp image magic") != NULL;
    int ota_code = resp_p->status_code;
    bool ok7b = ok7a &&
                http_roundtrip("GET", "/api/status", NULL, NULL, NULL, 0, false, resp_p) &&
                resp_p->status_code == 200;
    ESP_LOGI(TAG, "[HTTP_E2E] 7/7 POST /api/ota (bad magic=400) + health -> %s (ota=%d health=%d)",
             ok7b ? "PASS" : "FAIL", ota_code, resp_p->status_code);
    if (ok7b) passed++;

    if (passed == 7) {
        ESP_LOGI(TAG, "[HTTP_E2E] ALL 7 CHECKS PASSED!");
    } else {
        ESP_LOGE(TAG, "[HTTP_E2E] FAILED (%d/7 passed)", passed);
    }

    s_running = false;
    vTaskDelete(NULL);
}

esp_err_t lan_portal_start_selftest(void)
{
    if (s_running) {
        return ESP_OK;
    }
    s_running = true;
    BaseType_t rc = xTaskCreatePinnedToCore(selftest_task, "portal_e2e", 6144, NULL, 5, NULL, 0);
    if (rc != pdPASS) {
        s_running = false;
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}
