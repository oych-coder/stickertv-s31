---
name: stickertv-web-portal
description: >-
  StickerTV-S31 onboard web workbench (SPA + PWA) and firmware lan_portal HTTP/mDNS/OTA guide.
  Use when developing web_portal/ (Vite + Vue3 + Tailwind + Canvas RGB565 converter),
  building gzip single-file assets into index.html.gz, implementing components/lan_portal/* REST APIs,
  or tuning Wi-Fi STA/mDNS/SoftAP fallback, audio_engine_suspend_for_wifi mutex, and 4KB streaming OTA.
  Triggers for "web_portal", "lan_portal", "PWA", "SPA", "Canvas", "RGB565", "mDNS", "SoftAP", "OTA", "index.html.gz".
---

# StickerTV-S31 机载 Web 工作台（SPA + PWA）与固件托管技能

本技能用于开发与联调 `web_portal/` 前端工程及固件侧 `components/lan_portal/`，实现免 App 安装的局域网内容推送与无线 OTA。

---

## 1. 前端单文件打包与 PWA 规范（`web_portal/`）

> **红线**：严禁在 C 代码中拼接 HTML 字符串；所有前端资源通过 `Vite + Vue3 + Tailwind` + `vite-plugin-singlefile` + `scripts/gzip_dist.mjs` 压缩为单一 `components/lan_portal/assets/index.html.gz` 并以 `EMBED_FILES` 嵌入固件。

- **HTTP 响应头**：`GET /` 必须返回 `Content-Type: text/html; charset=utf-8`、`Content-Encoding: gzip` 与 `Cache-Control: max-age=86400`。
- **PWA 能力**：在 `index.html` 内联 `manifest.json`（`standalone`、`portrait`）与 `apple-mobile-web-app-capable`，支持 iOS/Android 添加到主屏幕。
- **4 个控制台标签页**：贴纸工坊（Canvas 像素画板/抖动缩放转小端 RGB565 + `0xF81F` 透明色）、暗号与题库、故事音频库、设备状态与 OTA。

---

## 2. 按需联网与射频/音频硬互斥（`lan_portal`）

日常离线与蓝牙模式下**彻底关闭 Wi-Fi**：

1. **进入工作台**：调用 `lan_portal_start()` 时，必须先执行 **`audio_engine_suspend_for_wifi()`** 暂停 Bluedroid A2DP 与 ESP-SR 语音任务，释放内部 HP SRAM 并规避 2.4GHz 同频干扰。
2. **STA + mDNS 优先**：尝试连接 NVS 保存的路由器，启动 `espressif/mdns`（`http://stickertv.local`）与 `esp_http_server`。
3. **SoftAP 应急兜底**：若未配置 Wi-Fi 或连接超时（15 秒），自动切入 `SoftAP`（`StickerTV-Setup`）引导配网。
4. **空闲自动退出**：连续无 HTTP 请求超时或用户手动退出工作台时，调用 `lan_portal_stop()` 彻底关闭 Wi-Fi，并触发 **`audio_engine_resume_after_wifi()`** 恢复先前音频模式。

---

## 3. RESTful HTTP API 契约与 4KB 流式 IO 铁律

| 接口路径 | 方法 | 契约摘要 |
| :--- | :--- | :--- |
| `/api/status` | `GET` | 返回电量、充电状态、TF 剩余空间、固件版本、贴纸数量等 JSON |
| `/api/settings` | `GET/POST` | 读写音量上限、夜间亮度、Wi-Fi 凭证（持久化至 NVS `stv_cfg`） |
| `/api/stickers` | `GET` | 返回贴纸元数据与解锁状态列表 |
| `/api/sticker/upload` | `POST` | Query: `?id=...&w=...&h=...&frames=...&fps=...`；Body: 原生 RGB565 二进制流 |
| `/api/sticker/delete` | `POST` | JSON: `{"id": "..."}` |
| `/api/config/riddle` | `GET/POST` | 读写每日盲盒/抓错 JSON 并热重载 `sticker_core` |
| `/api/config/commands` | `GET/POST` | 更新 MultiNet 自定义离线命令词表 JSON |
| `/api/audio/list` / `upload` | `GET/POST` | 浏览并流式上传音频到 TF 卡 |
| `/api/ota` | `POST` | 流式写入 `ota_0`/`ota_1`，校验通过后返回 `200 OK` 并延时重启 |

- **防 OOM 铁律**：`/api/sticker/upload`、`/api/audio/upload` 与 `/api/ota` 必须采用固定 **4KB 静态/栈缓冲** 分块循环 `httpd_req_recv()` 流式落盘或写入 `esp_ota_write()`，严禁按 `Content-Length` 整包分配内存。
