---
name: stickertv-pc-sim
description: >-
  StickerTV-S31 PC SDL2 simulator (sim_pc/) build, headless smoke testing, screenshot inspection,
  virtual SD card, NVS JSON persistence, and keyboard-to-BSP mapping guide.
  Use when building or running sim_pc/, debugging UI/fonts/stickers/apps on Windows before flashing hardware,
  capturing headless BMP/PNG screenshots, or updating sim_pc/idf_shim or bin2c.py.
  Triggers for "sim_pc", "SDL2", "模拟器", "无头", "headless", "smoke_home", "MinGW", "bin2c".
---

# StickerTV-S31 PC 端 SDL2 模拟器开发与验证技能

`StickerTV-S31` 已彻底放弃 Wokwi 仿真，UI 引擎、点阵字库、贴纸加载与离线互动 App 统一在 `sim_pc/` 下零侵入直编现役固件源码（`ui_engine`、`sticker_core`、`apps`），以 60fps 闭环开发。

---

## 1. Windows 工具链与编译命令（MinGW-w64 + Ninja）

- **编译器**：轻量 MinGW-w64（`winget install BrechtSanders.WinLibs.POSIX.UCRT`）或带 C++ 桌面工作负载的 VS2022。
- **注意事项**：调用 CMake 时需确保系统 `C:\Program Files\CMake\bin` 优先级高于 WinLibs 自带 `cmake.exe`（避免 FetchContent 下载 SDL2 时 GnuTLS 无 CA 证书报错），再把 MinGW `mingw64\bin` 加入 `PATH`：
  ```powershell
  # 配置并编译（首次会通过 FetchContent 拉取 SDL2-devel-2.30.11-mingw.zip）
  cmake -S sim_pc -B sim_pc/build -G Ninja -DCMAKE_C_COMPILER=gcc
  cmake --build sim_pc/build
  ```
- **产物**：`sim_pc/build/stickertv_sim.exe` 与同目录 `SDL2.dll`。

---

## 2. 无头冒烟截图与可视化验证

每次修改 `ui_engine`、`sticker_core` 或 `apps` 后，必须同时保证 `sim_pc` 与 ESP-IDF 编译通过，并执行无头冒烟截图检查渲染效果：
```powershell
.\sim_pc\build\stickertv_sim.exe --headless-frames 10 --dump-bmp sim_pc/build/smoke_home.bmp
```
- **检查日志**：确认 `pixel_font` 正确加载 12px/16px STVF 兜底字库（无 Magic/尺寸异常）、`sticker_core` 正确加载 `fallback_sticker.stv`。
- **检查截图**：可将 `.bmp` 转为 4× 最近邻放大的 `.png` 后用图像查看工具核验 128×160 布局、中文点阵字形、带声调拼音与 `0xF81F` 透明抠图是否正常。

---

## 3. 虚拟外设、Shim 层与资产嵌入

- **虚拟存储**：
  - 虚拟 TF 卡目录：`sim_pc/sdcard/`（按 `F5` 模拟热插拔，自动重扫 `stickers/`、`puzzles/`、`system/`）。
  - 虚拟 NVS 持久化：`sim_pc/build/sim_nvs.json`（通过 `sim_pc/idf_shim/nvs.h` + `cJSON` 模拟）。
- **固件资产嵌入（`sim_pc/tools/bin2c.py`）**：
  - 将 `fallback_font_12.bin`、`fallback_font_16.bin`、`fallback_sticker.stv` 生成为导出 `_binary_<sym>_start` / `_binary_<sym>_end` 符号的 C 源码，与 ESP-IDF `EMBED_FILES` 符号命名完全一致。
- **键盘到 BSP 映射**：
  - `W/S/A/D` 或方向键：`AD1_UP` / `AD2_DOWN` / `AD3_LEFT` / `AD4_RIGHT`
  - `Shift + 方向键`：摇杆方向（`JOY_DIR`）
  - `M`：`AD5_MENU`；`Esc`/`Backspace`：`AD6_BACK`
  - `Enter`/`Space`：`KEY_WAKE_OK`（短按切换，长按 ≥1.2s 进入 `app_selftest`）
  - `J`：`JOY_SEL`；`B`：切换模拟电量/充电状态；`F12`：保存当前帧 BMP
