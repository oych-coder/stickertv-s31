# StickerTV-S3 机载 Web（SPA + PWA）远端交互方案

> **当前锁定形态**：V1 主力方案 —— 机载单页 Web 应用（SPA）+ 渐进式网页应用（PWA）  
> **核心目标**：全平台（iOS / 安卓 / PC）零原生 App 安装维护、彻底规避 iOS 开发者账号与 7 天自签失效痛点、利用浏览器原生 Canvas 完成像素贴纸转码，固件侧仅暴露精简 RESTful HTTP API。

---

## 一、 为什么锁定“机载 Web（SPA + PWA）”？

1. **彻底绕开 iOS 签名地狱**：iPhone Safari 打开局域网地址后，通过“添加到主屏幕”即可伪装成全屏无地址栏的类原生 App（PWA），无需每年 $99 苹果开发者账号，也无需每 7 天重签。
2. **前后端版本天然同步**：静态前端页面直接打包压缩进 ESP32-S3 Flash 分区，网页端调用的 API 永远与当前固件版本严格一致，不存在“手机 App 升级了但设备固件不兼容”的错位问题。
3. **浏览器 Canvas 零成本算力**：手机端直接用 HTML5 Canvas 实现像素涂鸦、相册裁切、颜色抖动（Dithering），并在前端直接转换为设备原生的 **RGB565 + ColorKey（`0xF81F`）** 二进制流下发，ESP32-S3 端零图片解码压力。

---

## 二、 前端工程化打包与嵌入式托管链路

严禁在 C 代码中硬编码拼接 HTML 字符串，前端采用独立工程化构建并压缩嵌入固件：

```text
web_portal/ (Vite + Preact/Vue3 + TailwindCSS)
    │
    ├── 1. vite-plugin-singlefile
    │      将所有 JS、CSS、SVG 图标全部内联打包为单一 index.html
    │
    ├── 2. gzip -9 极限压缩
    │      生成 index.html.gz（目标体积：30KB ~ 80KB）
    │
    └── 3. 烧录进 Flash `www` 分区（或 EMBED_FILES）
           ESP32 响应头附带 `Content-Encoding: gzip` + `Cache-Control: max-age=86400`
```

### PWA 类原生体验配置要点
* 在 `index.html` 中通过 Data URL 内联 `manifest.json`（设置 `"display": "standalone"`、`"orientation": "portrait"`、像素风桌面图标及状态栏主题色）。
* 添加 `<meta name="apple-mobile-web-app-capable" content="yes">` 适配 iOS Safari 全屏沉浸模式。

---

## 三、 移动端 4 标签页控制台规划

手机打开 `http://stickertv.local` 后，底部常驻 4 个核心操作标签页：

1. **贴纸工坊（Canvas）**
   * 支持触屏像素画板（调色盘、橡皮擦、透明色 `0xF81F` 标记、多帧动画预览）。
   * 支持从手机相册选图，自动裁切缩放至 `64×64` 或 `128×160` 并执行抖动处理，点击“下发”直接 POST 原始 RGB565 二进制流写入 TF 卡。
2. **暗号与题库**
   * 卡片式表单编辑每日拼音密码盲盒、迷糊小电视抓错字库、积木翻转数字组及 MultiNet 自定义命令词表。
   * 点击保存即热更新 TF 卡 JSON 配置文件，设备端即时生效，无需重启。
3. **故事音频库**
   * 按文件夹（如睡前故事、英语磨耳朵）浏览 TF 卡现有音频列表。
   * 支持手机本地选择 MP3/WAV 文件，通过 HTTP 分块流式上传至 TF 卡或删除旧文件。
4. **设备与 OTA**
   * 实时显示电池电量百分比、充电状态、TF 卡剩余容量与当前固件版本号。
   * 支持调节夜间护眼亮度上限、配置家庭路由器 Wi-Fi，以及选择 `.bin` 固件包一键无线 OTA 升级。

---

## 四、 设备端按需联网生命周期

日常离线游玩时彻底关闭 Wi-Fi（省电 + 消除射频突波对模拟音频的底噪干扰），仅在家长需要推送内容时按需唤醒：

```text
[日常纯离线模式] (Wi-Fi 关闭，零射频干扰)
      │
      ├─ 触发：机身长按组合键 (MODE + OK) 进入“家长工作台”
      ▼
[Wi-Fi STA 启动] ──► 连接已保存路由器 ──► 启动 mDNS (http://stickertv.local) + HTTP Server
      │                                     (屏幕显示局域网 IP 与二维码提示)
      ├─ 若 15 秒未连上路由器 ──► 自动切入 SoftAP (SSID: StickerTV-Setup) 兜底配网
      ▼
[自动超时退出] ──► 连续 10 分钟无 HTTP 请求，或手动按返回键 ──► 关闭 Wi-Fi 回归离线
```

---

## 五、 前后端解耦：RESTful HTTP API 契约

ESP32-S3 固件侧（`esp_http_server`）仅暴露以下标准接口，保持数据结构简洁明确：

| 模块 | 接口路径 | 方法 | 请求 / 响应契约说明 |
| :--- | :--- | :--- | :--- |
| **系统状态** | `/api/status` | `GET` | 返回 JSON：`{"bat_pct": 85, "charging": true, "tf_free_mb": 12400, "fw_ver": "1.0.0", "sticker_cnt": 24}` |
| **系统设置** | `/api/settings` | `GET/POST` | 读写最大音量限制、夜间护眼亮度、Wi-Fi 凭证，写入后持久化至 NVS |
| **贴纸列表** | `/api/stickers` | `GET` | 返回 TF 卡现有贴纸元信息与解锁状态 JSON 数组 |
| **贴纸上传** | `/api/sticker/upload` | `POST` | Query：`?id=cat_01&w=64&h=64&frames=4&fps=8`<br>Body：`application/octet-stream`（原始 RGB565 二进制流，固件端按 4KB 块直写 TF 卡 `/stickers/`） |
| **贴纸删除** | `/api/sticker/delete` | `POST` | Request JSON：`{"id": "cat_01"}` |
| **暗号题库** | `/api/config/riddle` | `GET/POST` | 读写每日拼音密码盲盒与抓错题库 JSON（直写 TF 卡 `/config/riddle.json` 并触发热重载） |
| **语音词表** | `/api/config/commands` | `GET/POST` | 更新 MultiNet 自定义离线命令词表 JSON，下发后通知音频引擎刷新词表 |
| **音频列表** | `/api/audio/list` | `GET` | Query：`?dir=stories`，返回指定目录下的音频文件名与大小列表 |
| **音频上传** | `/api/audio/upload` | `POST` | Query：`?dir=stories&name=01.mp3`<br>Body：裸二进制流，固件端固定 4KB 缓冲循环写入 SDMMC（严禁整包缓存在 RAM 防 OOM） |
| **无线 OTA** | `/api/ota` | `POST` | Body：编译生成的 `.bin` 固件二进制流，流式写入 `ota_0`/`ota_1` 分区，校验通过返回 `200 OK` 并延时 1 秒重启 |

---

## 六、 实施落地 Checklist

* [ ] **Step 1（固件托管跑通）**：在 `components/lan_portal/` 中基于 `esp_http_server` + `espressif/mdns` 跑通 `http://stickertv.local` 访问 `index.html.gz` 与 `/api/status`。
* [ ] **Step 2（Canvas 贴纸闭环）**：搭建 `web_portal/` 前端工程，实现 64×64 像素画板与相册转 RGB565 二进制流导出，联调 `/api/sticker/upload` 并在设备屏幕即时预览。
* [ ] **Step 3（流式传歌与 OTA）**：联调大体积 MP3 分块写 TF 卡（验证无内存泄漏）及 `/api/ota` 双分区安全升级。
* [ ] **Step 4（PWA 桌面化）**：完善内联 `manifest.json`、图标与 SoftAP 兜底配网页，在主力手机浏览器完成“添加到主屏幕”实机测试。