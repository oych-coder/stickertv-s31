---
name: stickertv-ui-assets
description: >-
  StickerTV-S31 custom 60fps double-buffered 2D pixel engine (ui_engine), 64B L1 D-Cache alignment,
  16MB 250MHz DDR PSRAM asset cache, offline font/sprite asset pipeline, TF card JSON schema (sticker_core),
  and cross-platform sim_pc/firmware offline apps.
  Use when implementing disp_drv/gfx_2d/pixel_font/scene_mgr, packing STVF fonts or STVS RGB565 sprites,
  updating sticker_core, or building app_bt_speaker and offline mini-apps.
  Triggers for "ui_engine", "2D引擎", "disp_drv", "gfx_2d", "pixel_font", "scene_mgr", "0xF81F", "sticker_core", "apps", "点阵字库".
---

# StickerTV-S31 自研 2D 像素引擎、资产管线与离线应用技能

本技能规范 `components/ui_engine/`、`components/sticker_core/`、`components/apps/` 与 `tools/` Python 离线打包脚本。

---

## 1. 自研双缓冲 2D 像素引擎（`ui_engine`）

> **红线**：严禁引入 LVGL；128×160 RGB565（ST7735S，40MHz SPI2 DMA），Core 0 稳锁 **60fps 零撕裂**。

- **L1 D-Cache 64B 对齐双缓冲（`disp_drv.c`）**：
  - ESP32-S31 配备 64B 行宽 Write-Back L1 Data Cache。`s_fb[2][DISP_W * DISP_H]`（`2 × 40KB`）必须在内部 DMA-capable SRAM 中显式声明为：
    `DMA_ATTR __attribute__((aligned(64))) static uint16_t s_fb[2][DISP_W * DISP_H];`
  - 渲染主循环严禁动态 `malloc/free`。
- **PSRAM 资产区**：16MB 250MHz DDR PSRAM 统一承载 `STVF` 1-bit 点阵字库（12px/16px）与 `STVS` 多帧贴纸序列缓存，渲染时直接读取并 `blit` 至当前后台 40KB SRAM 帧缓冲。
- **跨平台可编译红线**：
  - `ui_engine`（除 `disp_drv.c`）、`sticker_core`、`apps` 必须同时能在 ESP-IDF RISC-V GCC 与 PC 端 `sim_pc`（MinGW GCC / MSVC）零修改编译通过。
  - 结构体字节对齐必须使用 `#if defined(_MSC_VER) #pragma pack(...) #else __attribute__((packed)) #endif` 跨编译器宏，严禁裸写 GCC 专有属性或依赖 ESP-IDF 私有头文件。

---

## 2. 离线点阵字库与贴纸资产格式

- **1-bit 点阵字库（`tools/pack_ark_font.py` -> `.stvf` / `.bin`）**：
  - Header Magic `0x46565453` (`STVF`)，覆盖 ASCII + 带声调拼音（`āáǎà...ǖǘǚǜ`）+ 常用汉字；内嵌 `fallback_font_12.bin` / `fallback_font_16.bin` 至固件 `.rodata`，TF 卡缺失时自动兜底。
- **动态像素贴纸包（`tools/pack_stickers.py` -> `.stv`）**：
  - Header Magic `0x53565453` (`STVS`)，RGB565 小端像素 + **`0xF81F`（纯洋红）ColorKey 透明色**，支持多帧序列与帧率元信息，与 `web_portal` Canvas 直出二进制流格式一致。

---

## 3. TF 卡目录树、NVS 状态与兜底（`sticker_core`）

路径常量统一收口在 `components/sticker_core/include/stv_paths.h`（通过 `BSP_SDCARD_MOUNT_POINT` 自动兼容真机 `/sdcard` 与 `sim_pc/sdcard`）：
```text
<mount>/
├── stickers/        # .stv 动态贴纸包 + stickers.json
├── stories/         # 睡前故事 / 磨耳朵 MP3/WAV + .lrc
├── puzzles/         # riddle.json（每日盲盒与抓错题库）
├── recordings/      # 按贴纸 ID 绑定的专属 WAV 配音
└── system/          # font_12.bin, font_16.bin, commands.json
```
- NVS (`stv_state` / `stv_cfg`) 持久化解锁掩码 `unlock_mask`、当前贴纸索引、夜间亮度与音量上限；无 TF 卡时无缝回退至固件内嵌 `fallback_sticker.stv` 与内置字库。

---

## 4. 无触摸盲操规范与 App 清单（`components/apps/`）

所有核心玩法通过统一事件总线（`STV_EVT_KEY_DOWN` / `KEY_UP` / `KEY_LONG` / `JOY_DIR`）驱动，保证 **6 键 + 摇杆 100% 独立可玩**：
- **已有骨架**：`app_home_clock`（主页时钟与贴纸壁纸）、`app_selftest`（长按 OK ≥1.2s 进入工程自检）、`app_web_portal`（AD1 触发家长工作台）。
- **待开发核心 App**：
  - `app_bt_speaker`：经典蓝牙音箱像素歌词屏（A2DP/AVRCP 歌名 + 1-bit 汉字/拼音跑马灯 + 频谱/贴纸动效）。
  - 其余 6 个离线互动 App：`sticker_album`（九宫格图鉴+长按配音）、`goofy_teacher`（抓错）、`blind_box`（每日拼音密码盲盒）、`block_flip`（积木 180° Tween 翻转）、`rocket_timer`（火箭番茄钟）、`story_radio`（离线故事机）。
