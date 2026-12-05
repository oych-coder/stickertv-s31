# StickerTV-S31

> 基于 **ESP32-S31** 双核 320 MHz RISC-V 的桌面贴纸电视 / 蓝牙歌词屏 / 故事机。
> 原生 **ESP-IDF v6.1.1** · 自研 60 fps 双缓冲 2D 像素引擎 · ES8311 / ES8388 音频 · 机载 Web 工作台 · PC 端 SDL2 模拟器

[![ESP-IDF](https://img.shields.io/badge/ESP--IDF-v6.1.1-red)](https://github.com/espressif/esp-idf)
[![Target](https://img.shields.io/badge/target-esp32s31-blue)](#)
[![Status](https://img.shields.io/badge/status-Phase%200.2%20(awaiting%20HW)-orange)](./STEP.md)

---

## ✨ 特性

- **自研 2D 引擎 `ui_engine`**：2×40 KB 64B 对齐 Ping-Pong 双缓冲 + ST7735S SPI DMA，60 fps；不依赖 LVGL。
- **非对称双核**：Core 1（PIE/SIMD）独占音频解码 / ASRC / 全双工 I2S / ESP-SR；Core 0 负责渲染、SDMMC、离线 Apps 与 Web。
- **四态互斥仲裁**：`MODE_BT_SPEAKER` / `MODE_LOCAL_STORY` / `MODE_VOICE_INTERACT` / `MODE_LAN_PORTAL`，在 512 KB 内部 SRAM 下保证蓝牙、语音、Wi-Fi 单活。
- **音频**：CoreBoard-1 板载 ES8311（A2DP/AVRCP 蓝牙歌词屏），正式板 ES8388 双差分硬件 AEC + ESP-SR AFE(MR)。
- **机载 Web 工作台**：Vue3 + Tailwind SPA/PWA（gzip 单文件约 36 KB），SoftAP/STA + mDNS + 4 KB 流式 OTA。
- **三层验证**：L0 `sim_pc`（SDL2）→ L1 `esp-emu` SIL（零硬件虚拟在环）→ L2 CoreBoard-1 真机 HIL。
- **AI 协作工程化**：`pre_check.py` 静态门禁（引脚禁区 / 废弃 API / NVS 键长 / 64B 对齐 / 体积基线）+ 证据驱动三级排错。

## 🧱 硬件目标

| 阶段 | 硬件 |
| :--- | :--- |
| 先行验证 | `ESP32-S31-Function-CoreBoard-1`（`ESP32-S31-WROOM-3`，16 MB Flash + 16 MB PSRAM，板载 ES8311 + NS4150B） |
| 正式板 | `ESP32-S31NRV16`（片内 16 MB DDR PSRAM）+ 16 MB QSPI Flash，借壳 Divoom MiniToo 48×64 mm 4 层板 |

> GPIO 禁区、ADC1 0 dB 量程、TF 卡 Slot 0 固定引脚等硬约束详见 [AGENTS.md](./AGENTS.md)。

## 📁 目录结构

```text
StickerTV_S31/
├── main/            # app_main、dev_cli（串口命令）
├── components/
│   ├── bsp/         # 硬件抽象层（CoreBoard / MiniToo、ES8311 / ES8388）
│   ├── audio_engine/# 四态仲裁 + I2S + ASRC + A2DP/AVRCP + ESP-SR
│   ├── ui_engine/   # 2D 引擎（disp_drv / gfx_2d / pixel_font / scene_mgr）
│   ├── sticker_core/# NVS 进度 + TF 卡资产索引 + 无卡兜底
│   ├── apps/        # 离线应用（时钟 / 歌词屏 / 贴纸册 / 故事机 …）
│   └── lan_portal/  # Wi-Fi + mDNS + HTTP + OTA
├── web_portal/      # Vite + Vue3 + Tailwind → index.html.gz
├── sim_pc/          # PC SDL2 模拟器
├── tools/           # pre_check.py / hil_smoke.py / esp_emu_wasm.mjs
├── docs/            # 硬件与 PCBA 归档
└── partitions.csv   # 16 MB 分区表（双 4 MB OTA）
```

## 🚀 快速开始

### 环境

- ESP-IDF **v6.1.1**，通过 [EIM](https://github.com/espressif/idf-im-ui) 安装，配置见 [eim_config.toml](./eim_config.toml)
- Python 3、Node.js（SIL / Web）、MinGW + SDL2（`sim_pc`）

### 编译与烧录

```powershell
# 激活 EIM 生成的环境（路径以本机为准）
. C:\Espressif\tools\Microsoft.v6.1.1.PowerShell_profile.ps1

idf.py set-target esp32s31
idf.py build
idf.py -p <COMx> flash monitor
```

### 验证流水线

```powershell
# 静态体检 + 体积门禁
python tools/pre_check.py --check-size

# L1：零硬件 SIL 回归（esp-emu）
python tools/hil_smoke.py --emu --idle-secs 5 --stress-modes 5

# L2：真机冒烟
python tools/hil_smoke.py --port <COMx> --idle-secs 30 --web-selftest
```

### PC 模拟器

```powershell
cmake -S sim_pc -B sim_pc/build
cmake --build sim_pc/build
sim_pc/build/stickertv_sim.exe
```

## 📊 当前基线

- 固件 `1,449,502 B`；`DIRAM used 251,736 B / free 252,008 B`
- SIL：`Flash 16 MB`、`PSRAM 16 MB`，5 轮模式切换内存 `delta = 0 B`
- 路线：Phase 0.1 ✅ → **Phase 0.2 真机首刷** → Phase 1 音频全链路 → Phase 2 UI/玩法 → Phase 3 硬件定型

## 📚 文档索引

| 文档 | 说明 |
| :--- | :--- |
| [AGENTS.md](./AGENTS.md) | 工程总则、硬件/SDK 红线、AI 协作规范 |
| [PLAN.md](./PLAN.md) | 开发与验证总路线图 |
| [STEP.md](./STEP.md) | 当前单步执行契约 |
| [DEVLOG.md](./DEVLOG.md) | 演进与架构决策日志 |
| [docs/hardware_minitoo_v1.md](./docs/hardware_minitoo_v1.md) | 正式板 PCBA 与拆机测绘 |

## 🤝 约定

- 禁用 LVGL / ESP-ADF / Arduino；使用新版 `i2c_master` / `i2s_std` / `adc_oneshot` 驱动。
- 提交前运行 `pre_check.py --check-size` 与 `hil_smoke.py --emu`；小步语义化提交（`feat` / `fix` / `refactor` / `chore` / `docs`）。

## 📄 License

尚未指定许可证，发布前请补充 `LICENSE`。
