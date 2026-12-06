# StickerTV-S31 工程开发总则（AI 协作红线）

> 适用仓库：`StickerTV_S31`（ESP32-S31 双核 320MHz RISC-V + 借壳 Divoom MiniToo 48×64mm 4 层板）
> 核心路线：原生 ESP-IDF v6.1.1 + 自研双缓冲 2D 像素引擎 + ES8388 双差分硬件 AEC + 无电感电荷泵 5W 功放 + 机载 Web (SPA+PWA) + PC 端 SDL2 模拟器

---

## 1. 工程分层与目录边界

固件采用多组件 CMake 架构，禁止跨层直接耦合硬件寄存器或外设细节：

```text
StickerTV_S31/
├── CMakeLists.txt / partitions.csv / sdkconfig.defaults / eim_config.toml / PLAN.md / DEVLOG.md / STEP.md
├── docs/                   # 低频归档手册（hardware_minitoo_v1.md：Phase 3 正式板 PCBA 与拆机测绘）
├── main/                   # idf_component.yml 与 app_main.c（外设初始化与 Core 0/1 任务拉起）
├── components/
│   ├── bsp/                # 硬件抽象层（唯一允许出现 S31_COREBOARD / S31_MINITOO_V1 与 ES8311 / ES8388 分支）
│   ├── audio_engine/       # 4 模式互斥仲裁器 + 全双工 I2S + 硬件 ASRC + Bluedroid A2DP/AVRCP + ESP-SR AFE(MR)
│   ├── ui_engine/          # 自研 2D 引擎（disp_drv / gfx_2d / pixel_font / scene_mgr）
│   ├── sticker_core/       # NVS 解锁进度 + TF 卡 JSON/资产索引 + 无卡兜底
│   ├── apps/               # 纯离线互动插件（时钟/蓝牙歌词屏/贴纸册/抓错/盲盒/积木/番茄钟/故事机）
│   └── lan_portal/         # 按需 Wi-Fi STA/SoftAP + mDNS + 静态 Web 托管 + 本地 OTA
├── tools/                  # 离线打包脚本、静态体检门禁（pre_check.py）与真机串口验收脚本（hil_smoke.py）
├── web_portal/             # 独立前端工程（Vite + Vue3 + Tailwind -> index.html.gz）
└── sim_pc/                 # PC 端 SDL2 模拟器（零侵入直编 ui_engine + sticker_core + apps）
```

---

## 2. ESP32-S31 硬件与 GPIO 绝对禁区

- **芯片与存储**：
  - 正式板：`ESP32-S31NRV16` 裸片（QFN-80, 0.35mm 间距, 片内 16MB 250MHz DDR PSRAM）+ 外挂 **16MB QSPI Flash**。
  - 开发板：`ESP32-S31-Function-CoreBoard-1`（`ESP32-S31-WROOM-3`，16MB Flash + 16MB PSRAM）。
- **严禁占用的 GPIO**：
  - `GPIO 26~28 / 30~32`：QSPI Flash 专用引脚，严禁复用。
  - `GPIO 29 / 41`：ESP32-S31 物理不存在该编号引脚。
  - `GPIO 36 / 37 / 60 / 61`：Strapping 引脚（`GPIO 61` 为 BOOT 下载脚，不再是 GPIO0），上电复位期间严禁外部强拉冲突电平。
  - `GPIO 54~57`：JTAG 调试口；`GPIO 58 / 59`：UART0 物理调试口。
  - **CoreBoard-1 J2 排针约束**：`GPIO 5~19` 被板载千兆以太网 PHY 占用未引出 J2；板载 `ES8311 + NS4150B` 固定占用 `GPIO 50~57`。
- **ADC1 量程与 API 铁律（极其重要）**：
  - ESP32-S31 ADC1 硬绑定 **`GPIO 42~49`**（不支持 GPIO Matrix），且**仅支持 `ADC_ATTEN_DB_0`（单端可测范围 `0 ~ 2.0V`）**。
  - 原始读数为 **17-bit 比较器向量**且奇偶通道极性相反，必须使用 `adc_cali_create_scheme_line_fitting()` + `adc_cali_chan_raw_to_voltage()`，严禁使用旧版 `adc_cali_raw_to_voltage()` 或 `ADC_ATTEN_DB_12`。
  - 硬件分压必须限幅在 2.0V 以内：`VBAT_ADC` 采用 **`150kΩ / 100kΩ`（0.4×）**分压；`ADKEY_6` 对地并联 **`12kΩ (1%)`** 将梯形分压压入 `0 ~ 1.8V`；`VREF_ADC`（Pin 63）就近接 `0.1µF` 去耦电容。
- **TF 卡固定 IO MUX（SDMMC Slot 0）**：
  - 锁死 Slot 0：`GPIO 20 (D0)` / `GPIO 21 (D1)` / `GPIO 22 (D2)` / `GPIO 23 (D3)` / `GPIO 24 (CLK)` / `GPIO 25 (CMD)`，直接跑 **4-bit SDMMC**（内部 `VDDPST_SD` 供电，免外置上拉）；未使用引脚严禁复用。
- **Deep-sleep 唤醒脚（LP_GPIO）**：
  - 仅 **`GPIO 0~7`** 支持 Deep-sleep 控制与唤醒，`KEY_WAKE` 固定使用 **`GPIO 2`**（留空 `GPIO 0/1` 给可选 32kHz 晶振）。
- **双 USB 物理分离**：
  - `GPIO 33 (D-) / GPIO 34 (D+)`（Pin 46/47）为 **USB Serial/JTAG**；Pin 44 (`USB_DP`) / Pin 45 (`USB_DM`) 为 **USB 2.0 HS OTG** 专用模拟脚（勿与 `GPIO 44/45` 混淆）。
- **功放使能脚**：`PA_EN` 必须配 `10kΩ` 外部下拉电阻（正式板 `GPIO 17`，CoreBoard-1 ES8311 板载 `GPIO 57`）。

---

## 3. SDK 与驱动 API 红线

- **工具链锁定**：原生 **ESP-IDF v6.1.1**（纯 C/C++）+ IDF Component Manager。
- **强制新版外设驱动**：
  - I2C：`driver/i2c_master.h`
  - I2S：`driver/i2s_std.h`
  - ADC：`esp_adc/adc_oneshot.h` + `esp_adc/adc_cali_scheme.h`
  - 屏幕：原生 `esp_lcd`（`esp_lcd_panel_io_spi`）
- **严禁调用已废弃旧接口**：禁止 `driver/i2c.h`、`driver/i2s.h`、`driver/adc.h` 与 `adc_cali_raw_to_voltage()`。
- **明确排除的框架与黑盒**：
  - **禁用 LVGL、ESP-ADF、Arduino-ESP32**。
  - **正式板 ES8388 禁用 `esp_codec_dev`**：必须使用自研精简寄存器驱动 `bsp_es8388.c`，显式关闭内部 ADC ALC（`0x0A = 0xFC`, `0x0B = 0x02`）并严格执行防爆音上下电时序（静音初始化 → 延时 ≥ 50ms → 拉高 `PA_EN`）。

---

## 4. 非对称双核绑核与内存/Cache 红线

- **双核硬隔离（`xTaskCreatePinnedToCore`）**：
  - `Core 1`（**唯一具备 128-bit PIE/SIMD 加速核**）：独占高优先级音频解码（SBC/AAC/MP3）、硬件 ASRC、全双工 I2S 与 ESP-SR AFE (`MR`) / WakeNet / MultiNet。
  - `Core 0`：运行自研 2D 像素渲染、4-bit SDMMC、事件分发、离线 `apps` 与 `lan_portal`。
- **L1 D-Cache 64B 行对齐**：
  - ESP32-S31 拥有 64B Cache Line（Write-Back）。`ui_engine` 内部 DMA-capable SRAM 中的 **2×40KB Ping-Pong 双缓冲** 必须显式声明 `DMA_ATTR __attribute__((aligned(64)))`，渲染主循环严禁动态 `malloc/free`。
- **512KB HP SRAM 射频与音频四态硬互斥**：
  - 尽管片内集成 16MB 250MHz DDR PSRAM，内部 HP SRAM 仍为 512KB。必须通过 `audio_engine` 模式仲裁器保证四态单活互斥：
    `MODE_BT_SPEAKER`（开 Bluedroid A2DP/AVRCP，关 ESP-SR 与 Wi-Fi） / `MODE_LOCAL_STORY` / `MODE_VOICE_INTERACT`（开 ES8388 AEC + ESP-SR，关 BT/Wi-Fi） / `MODE_LAN_PORTAL`（暂停所有蓝牙与语音，开 Wi-Fi + HTTP + OTA）。
- **流式 IO 与跨平台兼容**：
  - HTTP 上传与 OTA 固定 **4KB 分块流式读写**。
  - `ui_engine`（除 `disp_drv.c`）、`sticker_core`、`apps` 必须保持对 `sim_pc`（Windows MSVC + SDL2）的可编译性，结构体打包使用跨编译器宏而非裸 `__attribute__((packed))`。

---

## 5. 三层验证工作流（L0 `sim_pc` → L1 `esp-emu` SIL → L2 真机 HIL）

- **L0 UI 与核心离线玩法（`sim_pc`）**：在 `sim_pc/`（PC 端 SDL2 模拟器）60fps 闭环验证，要求 **6 键 + 摇杆 100% 独立可玩**，支持无头截图回归。
- **L1 固件系统级虚拟在环（`esp-emu` SIL）**：通过 `python tools/hil_smoke.py --emu` 运行原生编译的 `build/merged-binary.bin`（`esp32s31` Mask ROM → Bootloader → 16MB Flash/PSRAM → 双核调度），零硬件抢占完成启动自检、任务/内存水位趋势、4 态模式切换回归与 ELF 符号化异常捕获。Windows 宿主默认自动优先调用 WSL2 内原生 Linux `esp-emu` CLI（`--emu-backend wsl`，支持 `--gdb` / `--trace` / `--i2s-wav`），无 WSL 时自动回退至 Node.js + WASM 运行器（[tools/esp_emu_wasm.mjs](./tools/esp_emu_wasm.mjs)）；Linux/macOS/CI 直接调用原生 `esp-emu` CLI。**严禁为迁就模拟器而在 `main/` 或 `components/` 中植入 `#ifdef EMU` 魔改分支**。
- **L2 真机在环（`CoreBoard-1` HIL）**：蓝牙 Classic A2DP/AVRCP 推歌歌词、硬件 ASRC、ES8311/ES8388 真实声学与 AEC、ST7735S 60fps DMA 刷屏、ADC1 0dB 分压标定与 J5 功耗实测，在 `ESP32-S31-Function-CoreBoard-1` 上按 **闸口 1（板载 ES8311 跑 A2DP/AVRCP）→ 闸口 2（外接 ES8388 跑硬件 AEC + 模式切换压测）** 推进。

---

## 6. AI Agent 协作与证据驱动调试规范（对齐乐鑫官方工作流）

- **MCP 事实优先**：查 ESP32-S31 / ESP-IDF v6.1.1 API、芯片外设限制或版本迁移差异时，优先调用 `espressif-docs` MCP 核验官方实时文档；编译、设置目标、清理与烧录优先调用 `esp-idf` MCP（EIM 配置见 [eim_config.toml](./eim_config.toml)）。本机 MCP 只编辑 [.agents/mcp_config.json](./.agents/mcp_config.json)（绝对路径与密钥，已 gitignore）；[.cursor/mcp.json](./.cursor/mcp.json) 与 [.agents/plugins/stickertv-mcp/mcp_config.json](./.agents/plugins/stickertv-mcp/mcp_config.json) 是它的硬链接，分别给 Cursor 与 Antigravity 读。规则只维护本文件，技能只维护 `.agents/skills/`。
- **规范驱动与最小上下文（Spec-Driven + Token 控制）**：总路线图见 [PLAN.md](./PLAN.md)，当前单步任务统一以根目录 [STEP.md](./STEP.md) 为执行契约（锁定本步目标、允许修改的文件白名单、禁止边界、验收命令与停止条件）；优先阅读 `STEP.md` 与对应 `.agents/skills/*/SKILL.md`，避免无边界全仓扫描。
- **构建前体检、体积门禁与无硬件 SIL 门禁**：每次修改固件代码或提交前，运行 `python tools/pre_check.py --check-size`，自动拦截 S31 引脚禁区、废弃旧 API、NVS 键名超 15 字符、64B Cache 对齐缺失，以及内部 DIRAM / Flash 体积相对 [size_baseline.json](./tools/size_baseline.json) 的异常膨胀；随后运行 `python tools/hil_smoke.py --emu` 完成零硬件 SIL 回归门禁。
- **证据驱动三级排错（L1 → L2 → L3）**：排查软硬件异常禁止凭猜测反复改码；按 [stickertv-debug-triage](./.agents/skills/stickertv-debug-triage/SKILL.md) 采集客观证据（L1：`dev_cli` 的 `status`/`mem`/`tasks`、开机 `ResetReason`、`hil_smoke.py` 或 `sim_pc` 截图；L2：Flash CoreDump `idf.py coredump-info` 与 USB-JTAG 无复位 OpenOCD/GDB；L3：`riscv32-esp-elf-addr2line` / `objdump`），形成可验证假设后做最小修改并复跑验收。
- **小步 Git Checkpoint 与防发散回滚**：每完成一个 `STEP.md` 并通过对应验证（`pre_check.py --check-size` + 固件编译 / `sim_pc` 冒烟 / 真机 `hil_smoke.py`）后打一个小粒度语义化提交（`feat(...)` / `fix(...)` / `refactor(...)` / `chore(...)`），跨模块改动使用特性分支（`feat/`、`fix/`、`refactor/`）。同一复杂 Bug 连续 2~3 轮修改仍不收敛时，立即回退至上一个稳定 Git checkpoint 补充证据再出发，禁止在失控补丁上继续堆叠。
- **历史记录与计划同步（防上下文断层）**：任何跨模块改动、设计方案调整、否决决定或阶段验收完成后，必须在同一次里程碑提交中同步更新 [DEVLOG.md](./DEVLOG.md)（按时间倒序写清“背景 Why / 变更 What / 架构取舍与否决项 / 实测指标”）与 [PLAN.md](./PLAN.md)（勾选完成项并刷新后续计划），确保新会话只读 `DEVLOG.md` + `STEP.md` 即可完整接续上下文。

---

## 7. 基线文档索引

- 历史演进与架构决策日志（新会话必读）：[DEVLOG.md](./DEVLOG.md)
- CoreBoard-1 先行开发与验证总路线图：[PLAN.md](./PLAN.md)
- 当前单步执行契约：[STEP.md](./STEP.md)
- Phase 3 正式板 PCBA 工艺与 MiniToo 拆机测绘档案：[docs/hardware_minitoo_v1.md](./docs/hardware_minitoo_v1.md)
- 机载 Web (SPA+PWA) 与 REST API 契约：[.agents/skills/stickertv-web-portal/SKILL.md](./.agents/skills/stickertv-web-portal/SKILL.md)
- 16MB 分区表：[partitions.csv](./partitions.csv)
