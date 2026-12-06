# StickerTV-S31 开发与验证总路线图（PLAN）

> **核心策略**：**官方 `ESP32-S31-Function-CoreBoard-1` 真机软件验证先行 → 用实测数据反向指导后期硬件方案微调（软定硬）**
> **适用基线**：ESP-IDF v6.1.1 + 自研双缓冲 2D 像素引擎（`ui_engine`）+ 机载 Web 工作台（`lan_portal` + `web_portal`）+ PC 端 SDL2 模拟器（`sim_pc`）
> **红线约定**：硬件禁区、API 约束与 AI 协作纪律统一以 [AGENTS.md](./AGENTS.md) 为准，本文件专注开发路线、基线现状与阶段验收。

---

## 1. 文档定位与策略调整说明

原规划以“围绕 Divoom MiniToo 48×64 mm 4 层板 PCBA 倒推”为主轴；现结合实际采购节奏调整为 **官方开发板验证优先**：

1. **先跑通，再定型**：优先利用 `ESP32-S31-Function-CoreBoard-1`（搭载 `ESP32-S31-WROOM-3`，16 MB Flash + 16 MB PSRAM）的板载与 J2 外设，在真机上跑通全套核心软件链路（双核绑核、60 fps 2D 渲染、蓝牙 A2DP/AVRCP 推歌歌词、本地故事机、离线语音唤醒、Web 工作台/OTA 与 512 KB 内部 SRAM 四态互斥）。
2. **用实测数据决定硬件微调**：等开发板实测出真实的 **内部 SRAM 最低水位、各模式功耗（J5 电流跳线）、单麦语音体验、屏幕观感** 后，再拍板最终量产/DIY 硬件的屏幕尺寸、Codec（沿用 ES8311 或升级 ES8388 硬件 AEC）、存储组合（Flash 兜底 / TF 卡）、按键形态与外壳方案。
3. **保持软件架构弹性**：所有与具体外设型号强绑定的细节严格收敛在 `components/bsp/` 与可配置开关中，确保后期硬件微调时业务与 UI 代码零重写。

---

## 2. 当前迁移基线盘点

### 2.1 已完成能力（可直接复用）

| 模块 / 产物 | 当前状态 | 关键事实与验证情况 |
| :--- | :--- | :--- |
| **固件编译链路** | 已通 | ESP-IDF v6.1.1（`esp32s31`）已编出 `build/StickerTV-S31.bin`（约 `1.45 MB` / `total_size=1,449,502 B`，`DIRAM used=251,736 B / free=252,008 B`），对照 `partitions.csv` 的双 4 MB OTA 分区（`ota_0` / `ota_1`）、`model`（4 MB）、`www`（3.8125 MB）与末尾 `coredump`（64 KB）分区裕量充足 |
| **PC 模拟器** | 已通 | `sim_pc/build/stickertv_sim.exe` 已跑通编译及无头截图冒烟（`smoke_home.png`） |
| **SIL 虚拟在环** | 已通 | 接入 `espressif/esp-emulator` v1.3.0（Windows 默认自动走 `WSL2 Ubuntu-24.04` 原生 `esp-emu` `--emu-backend wsl`，支持 `--gdb`/`--i2s-wav`/`--trace`，无 WSL 时回退 `tools/esp_emu_wasm.mjs`）；`python tools/hil_smoke.py --emu --idle-secs 5 --stress-modes 5` 已在 `build/merged-binary.bin`（16 MB Flash + 16 MB PSRAM）全项 PASS |
| **双目标 BSP 隔离** | 已搭建 | `components/bsp/Kconfig.projbuild` 已隔离 `STICKERTV_TARGET_S31_COREBOARD` / `STICKERTV_TARGET_S31_MINITOO_V1` 与 `ES8311` / `ES8388` 选择 |
| **S31 基础外设驱动** | 已落地 | ADC1 `0 dB` + `adc_cali_create_scheme_line_fitting()` + `adc_cali_chan_raw_to_voltage()`、4-bit SDMMC Slot 0（`GPIO20~25`）、ST7735S `esp_lcd` SPI DMA、64B 对齐 `2×40 KB` Ping-Pong 双缓冲 |
| **资源与机载 Web** | 已成型 | `sticker_core`（NVS 进度 + TF 卡 JSON/资产索引 + 内置兜底资源）、`lan_portal`（14 个 REST API + 流式 OTA）与 `web_portal`（`index.html.gz` 约 36 KB）均已就位 |
| **Phase 0.1 裸板交互** | 已落地 | 默认关闭 CoreBoard 悬空 `GPIO43` ADKEY/摇杆采样；已接通 BOOT 键（`GPIO61`）、`GPIO60` RGB LED、`main/dev_cli.c`、内部 SRAM 最低水位监控及开机 `Firmware`/`ResetReason` 打印 |
| **AI 门禁与排错基建** | 已落地 | `tools/pre_check.py`（S31 静态红线 + `size_baseline.json` 体积门禁）、`tools/hil_smoke.py`（串口自动化冒烟）、Flash CoreDump + `TASK_WDT_PANIC`、三级排错技能 `stickertv-debug-triage`，以及 `DEVLOG.md` / `STEP.md` 上下文契约。规则只在 `AGENTS.md`，技能只在 `.agents/skills/`；MCP 只编辑 `.agents/mcp_config.json`（硬链接到 Cursor 与 Antigravity） |

### 2.2 当前缺口与已知隐患

1. **音频与无线子系统仍为空壳**：
   - `components/bsp/src/bsp_audio.c` 与 `components/audio_engine/src/audio_engine.c` 当前仅为占位骨架。
   - `sdkconfig.defaults` 中的 Bluedroid Classic A2DP 配置（`CONFIG_BT_ENABLED` 等）以及 `main/idf_component.yml` 中的 `espressif/esp-sr` 仍处于注释未启用状态。
2. **应用层与离线玩法偏薄**：
   - `components/apps/` 仅包含 `app_home_clock.c`、`app_selftest.c`、`app_web_portal.c` 三个基础场景，缺少统一的 **App Launcher** 与核心玩法（蓝牙歌词屏、故事机/白噪音、贴纸册、离线互动游戏）。
3. **电源与休眠尚未补齐**：
   - `components/bsp/src/bsp_power.c` 仅实现 `VBAT_ADC` 分压采样（无硬件时回退模拟值），尚未接 BQ25601 I2C 与 `LP_GPIO2` Deep-sleep。
4. **裸板实机首刷待验收（见 [STEP.md](./STEP.md)）**：
   - 软件侧已通过 `CONFIG_STICKERTV_INPUT_ADKEY_ENABLE=n` 隔离悬空 `GPIO43` 幽灵按键隐患（`6aab907`）；当前待接上 CoreBoard-1 完成 **Phase 0.2** 真机首次刷机与 `hil_smoke.py` 实测。

---

## 3. CoreBoard-1 硬件资源分级与外设准备清单

> 硬件引脚依据官方文档（`esp32-s31-function-coreboard-1/user_guide.html`）与本地手册 `../spec_doc/esp-dev-kits-zh_CN-master-esp32s31.pdf`（Chapter 1）核对。

| 分级 | 开发板资源 / 外设 | 物理引脚 / 接口 | 可验证的软件能力 | 备注与约束 |
| :--- | :--- | :--- | :--- | :--- |
| **Tier 0**<br>（开箱零飞线） | `ESP32-S31-WROOM-3`（16 MB Flash + 16 MB PSRAM） | 板载模组 + PCB 天线 | Wi-Fi 6 Web 工作台、流式 OTA、双核任务、PSRAM 缓存、四态内存水位 | 千兆以太网 PHY 占用 `GPIO5~19` 未引出 J2 |
| **Tier 0**<br>（开箱零飞线） | 双 Type-C（USB Serial/JTAG + USB-UART）、BOOT 键、RESET 键、RGB LED、J5 跳线、USB-A Host | USB Serial/JTAG：`GPIO33/34`<br>UART0：`GPIO58/59`<br>BOOT：`GPIO61`<br>RGB：`GPIO60` | 一线烧录/JTAG/日志、单键模式切换、无屏状态灯指示、J5 串表实测功耗 | `GPIO60/61` 为 Strapping 脚，复位后可安全用作 RGB LED 与按键 |
| **Tier 1**<br>（插上即测音视频） | **4 Ω 3 W 小喇叭**（MX1.25 1.25 mm 2-pin 端子） | 直插板载扬声器座；内部接 **ES8311 + 板载麦 + NS4150B**（`GPIO50~57`） | 蓝牙 A2DP/AVRCP 推歌、本地故事机、单麦录音、静音/按键触发 ESP-SR | `GPIO50=SCL, 51=SDA, 52=MCLK, 53=SCLK, 54=RX, 55=LRCK, 56=TX, 57=PA_EN`；ES8311 为单通道 ADC，无硬件 AEC |
| **Tier 1**<br>（插上即测音视频） | **SPI 液晶屏**（当前默认 1.77" ST7735S 128×160，后期可评估升级） | 接 J2：`CS=GPIO35, MOSI=38, SCK=39, DC=40, RST=0, BL=1` | 60 fps 2D 引擎、点阵字库、蓝牙歌词屏、App UI 完整真机交互 | 与 `bsp_pins_s31_coreboard.h` 完全匹配，也可通过 `disp_drv` 适配 ST7789 |
| **Tier 2**<br>（按需后接 J2） | **TF 卡转接板** | 接 J2：`D0~D3=GPIO20~23, CLK=24, CMD=25` | 4-bit SDMMC Slot 0 大音频/全量字库/用户上传存储 | 内部 `VDDPST_SD` 托管供电；未接卡时软件应支持 Flash 兜底 |
| **Tier 2**<br>（按需后接 J2） | **简易按键 / ADKEY 电阻梯 / 模拟摇杆** | 接 J2：`KEY_WAKE=GPIO2, JOY_SEL=GPIO3`；`ADC1=GPIO42~49` | 实体按键手感与 ADKEY 0 dB 分压阈值的真机标定 | 前期无外设时可用 **串口 CLI + BOOT 键 + Web 遥控** 替代 |
| **Tier 2**<br>（按需后接 J2） | **外部 ES8388 模块**（仅在需要硬件 AEC 时接入） | 接 J2：`SDA=4, SCL=44, MCLK=45, SCLK=46, LRCK=47, TX=48, RX=49, PA_EN=1` | 双差分硬件 AEC（`MR` 模式）+ 大音量放歌时语音打断唤醒 | 仅当 Phase 3 评估确认需要远场放歌打断时再接线验证 |

---

## 4. 分阶段执行计划（Phase 0 ~ Phase 3）

```text
Phase 0 (2~3天)          Phase 1 (1~2周)              Phase 2 (1~2周)               Phase 3 (决策窗口)
裸板友好化 + 首刷冒烟 ──▶ ES8311 音频全链路 + 互斥压测 ──▶ J2 接屏 + 核心 UI/玩法闭环 ──▶ 实测复盘 + 硬件微调拍板
（零飞线可启动可交互）    （插喇叭跑通 BT/本地/单麦SR）    （sim_pc 与真机双轨对齐）      （软定硬：定屏幕/Codec/外壳）
```

### Phase 0：开发板裸板友好化改造与零外设冒烟（Phase 0.1 已完成 ✅ / Phase 0.2 待真机）

**阶段目标**：消除裸板悬空引脚误触，让 CoreBoard-1 仅插一根 Type-C 线就能启动、交互、观测和 OTA。

- **Phase 0.1 软件与工程门禁（已完成 ✅，见 `6aab907` / `9c673f5` / `35235f4`）**：
  - [x] 输入通道可配置化：CoreBoard 默认关闭 `GPIO43` ADKEY 与摇杆采样，消除悬空幽灵按键隐患。
  - [x] 零外设交互与开机诊断：接通 BOOT 键（`GPIO61`）、`GPIO60` RGB LED、`dev_cli.c`、内部 SRAM 最低水位监控、`Firmware` / `ResetReason` 打印与 Flash CoreDump。
  - [x] 自动化门禁：`tools/pre_check.py --check-size` 与 `tools/hil_smoke.py --dry-run` 已通过。
- **Phase 0.2 裸板首次刷机与冒烟验收（进行中，执行契约见 [STEP.md](./STEP.md)）**：
  - [ ] 使用 `tools/hil_smoke.py` 对 CoreBoard-1 执行裸板首刷与连续静置（≥ 30 分钟），验证零幽灵按键日志、无 Watchdog 复位。
  - [ ] BOOT 键 + 串口命令可完整控制场景与模式切换，`GPIO60` RGB 状态与当前模式一致。
  - [ ] 手机可通过 Web 工作台完成贴纸提交（无卡时给出明确兜底反馈）及至少一次完整 OTA 升级回滚测试，并把实测 `free_sram` / `min_free_sram` 基线填入 [DEVLOG.md](./DEVLOG.md)。

---

### Phase 1：板载 ES8311 音频全链路与四态互斥压测（1~2 周）

**阶段目标**：只需插上一个 4 Ω 3 W（1.25 mm 端子）小喇叭，在真机 Core 1 上跑通蓝牙推歌、本地解码、单麦离线语音与四态内存互斥。

- **核心任务**：
  1. **定型解耦的 `bsp_audio` 接口**：完善 `components/bsp/include/bsp_audio.h`，按“能力”而非“芯片型号”暴露接口（初始化/反初始化、动态采样率/位宽切换、播放/录音 I2S 流读写、软件/硬件音量控制、防爆音 `PA_EN` 时序、能力标志 `has_aec_ref`）。
  2. **实现 CoreBoard-1 板载音频驱动**：新建 `components/bsp/src/bsp_es8311.c`（并在 `bsp_audio.c` 路由），支持 16 kHz / 44.1 kHz / 48 kHz 全双工或半双工切换，严格遵循“先静音配置 → 延时 ≥ 50 ms → 拉高 `GPIO57 (PA_EN)`；切模式前先拉低 `PA_EN`”的防爆音时序。
  3. **Core 1 落地三大音频模式**（在 `components/audio_engine/` 实现）：
     - **`MODE_BT_SPEAKER`**：在 `sdkconfig.defaults` 打开 Bluedroid + A2DP Sink（SBC/AAC）+ AVRCP（开启 `CONFIG_BT_ALLOCATION_FROM_SPIRAM_FIRST`），跑通手机推歌、AVRCP 音量联动与歌名/歌手/网易云/QQ 音乐 UTF-8 蓝牙歌词元数据回调。
     - **`MODE_LOCAL_STORY`**：不强依赖 TF 卡，先在板载 16 MB Flash（`www` LittleFS 分区或测试音频目录）预置几段测试 MP3/WAV，打通本地解码（`esp_audio_codec`）与断点位置保存。
     - **`MODE_VOICE_INTERACT`（单麦先行）**：在 `main/idf_component.yml` 启用 `espressif/esp-sr`，在 Core 1 跑通单麦 AFE + WakeNet/MultiNet，实测唤醒率、命令识别延迟与内存占用。
  4. **四态互斥与抗泄漏压测**：完善 `audio_engine_set_mode()` 真正执行协议栈/解码器/AFE 启停与资源释放；通过 `tools/hil_smoke.py --stress-modes 50` 对 `BT_SPEAKER ↔ LOCAL_STORY ↔ VOICE_INTERACT ↔ LAN_PORTAL` 连续切换 ≥ 50 次。
  5. **工程效率与 HIL 回归工具补齐（P1）**：
     - 在 `main/dev_cli.c` 扩展 `param list / set <k> <v> / save` 在线热调参数通道（覆盖 `audio.vol`、`audio.mic_gain`、`led.brightness`、`input.adkey_tol_mv`、`lcd.bl_pct`），并配套单文件 Chrome Web Serial 调参台 `tools/web_tuner.html`（实时滑块调优 + 一键导出 JSON 回写默认配置）。
     - 在 `main/dev_cli.c` 扩展 `ftm check` 硬件综合自检命令并接入 `tools/hil_smoke.py --ftm-check`，作为每次迭代后的自动化硬件回归门禁。
- **验收标准（Go / No-Go）**：
  - [ ] 手机连接蓝牙播放音乐 ≥ 30 分钟不断连、无明显爆音/卡顿；AVRCP 稳定回调 UTF-8 歌名与歌词文本。
  - [ ] 本地测试音频可流畅播放、调音、暂停与断点续播。
  - [ ] 单麦唤醒与指令词识别稳定工作，且与蓝牙/Wi-Fi 不并发争抢内部 SRAM。
  - [ ] 四态连续切换 50 次后，`free_sram` 与 `min_free_sram` 无单调下降（无内存泄漏），系统无崩溃。

---

### Phase 2：J2 外接屏与完整 UI / 离线核心玩法闭环（1~2 周）

**阶段目标**：将 SPI 屏幕（及按需外接 TF 卡座/简易按键）接入 CoreBoard-1 的 J2 排针，同时保持 `sim_pc` 并行开发，打通视觉、交互与音频联动体验。

- **核心任务**：
  1. **建立统一 App 切换框架**：在 `components/apps/` 引入轻量的 **App Launcher / 模式切换栏**，规范各 App 的进入/退出资源清理与 `audio_engine` 模式绑定。
  2. **优先落地首批核心 App**（`sim_pc` 与固件同源编译）：
     - **`app_bt_speaker`**：蓝牙歌词屏（对接 Phase 1 AVRCP UTF-8 歌词跑马灯、歌名显示、像素律动频谱条；`sim_pc` 支持模拟歌词流调试）。
     - **`app_story_player`**：本地故事机 / 白噪音播放器（歌单选择、`.lrc` 同步字幕、定时休眠、断点续播）。
     - **`app_sticker_album` + 1~2 个核心离线互动玩法**（如抓错 / 盲盒扭蛋等）：串联 `sticker_core` 解锁图鉴与 `web_portal` 手机画图/上传推送闭环。
  3. **J2 外设真机联调**：
     - 接上 SPI 屏验证 ST7735S 60 fps 刷屏、DMA 撕裂检查与汉字点阵显示效果。
     - 视需要接入 TF 卡转接板（`GPIO20~25` 4-bit SDMMC）验证 `ark_12.bin` / `ark_16.bin` 大字库、批量贴纸与音频流读取。
- **验收标准（Go / No-Go）**：
  - [ ] `sim_pc` 与 CoreBoard-1 上均可完整操作所有已落地 App，6 键逻辑（含串口/Web/外接实体键）100% 可玩。
  - [ ] 蓝牙推歌场景下，LCD 稳定保持流畅帧率且中文歌词跑马灯不花屏、不掉帧、不抢占音频缓冲。
  - [ ] 手机通过 `web_portal` 现场绘制新贴纸上传后，屏幕实时可见并在贴纸册中正常展示。

---

### Phase 3：实测复盘与后期硬件方案微调决策（软定硬）

**阶段目标**：基于 Phase 0~2 的真机实测数据，对所有待定或可能微调的硬件选型拍板，再启动正式 PCB（或选定成品/3D 外壳）设计。

| 决策项 | 开发板实测依据 | 可选调整方向 |
| :--- | :--- | :--- |
| **1. 音频 Codec 选型** | 评估单麦按键/静音唤醒是否满足日常交互；验证大音量放歌下是否必须支持语音打断 | **路线 A**：沿用更低成本/更小封装的 **ES8311**（配物理触发或短距唤醒）<br>**路线 B**：若刚需边放歌边语音打断，再给 CoreBoard-1 接 **外置 ES8388 模块** 补测双差分硬件 AEC（`MR` 模式）后定型 |
| **2. 显示屏规格** | 真机实看 1.77" ST7735S（128×160）的像素颗粒度、字号可读性与歌词行数 | **保留 1.77" ST7735S**（贴合迷你小电视比例与低 SRAM 占用）vs **升级 2.0"/2.4" ST7789（240×320）**（需同步评估 PSRAM 双缓冲或局部刷新策略） |
| **3. 存储形态** | 统计固件（~1.5~2 MB）、语音模型与兜底资源占 Flash 比例 | **仅板载 16/32 MB QSPI Flash**（极简防脱落、省卡座成本）vs **保留 4-bit TF 卡槽**（海量故事音频与用户扩展） |
| **4. 机壳与结构** | 结合屏幕尺寸与实际拆机结果（填完 [docs/hardware_minitoo_v1.md](./docs/hardware_minitoo_v1.md)） | **借壳 Divoom MiniToo**（单板或主板+FPC副板）vs **定制 3D 打印外壳 + 成品音腔喇叭** |
| **5. Type-C 与电源** | 使用 CoreBoard-1 双 Type-C 与 J5 电流跳线实测各模式功耗、发热与充电管理需求 | **Type-C 推荐**：直连 `GPIO33/34`（免串口芯片一键烧录调试）+ 预留 0 Ω 跳线切 Pin 44/45 USB OTG + 留 `UART0`/`BOOT` 焊盘；正式板补齐 BQ25601 I2C 与 `LP_GPIO2` Deep-sleep |

> **量产安全封口清单（P2，研发期严格延后）**：正式板定型并准备小批量出货时，再补充独立量产配置 `sdkconfig.prod`（开启 Flash 加密、Secure Boot 与永久禁用 JTAG）及 `tools/factory_provision.py`（一机一密 NVS 凭证写入）。研发与联调阶段严禁烧写 eFuse，确保 L2 USB-JTAG 取证通道始终可用。

---

## 5. 为兼容“后期方案微调”的 4 条软件解耦防线

在 Phase 0~2 编码过程中，严格守住以下 4 条软件边界，保证后期怎么改硬件都不伤筋动骨：

1. **输入层只暴露逻辑事件**：上层 `apps` 仅消费 `STV_EVT_KEY_DOWN/UP/LONG` 与 `STV_EVT_JOY_DIR` 等逻辑事件；底层由 `bsp_input` 与调度层自由组合「串口虚拟键 / BOOT 单键 / Web 虚拟遥控 / 独立微动开关 / ADKEY 电阻梯 / 模拟摇杆」。
2. **音频层按“能力位”而非“芯片”抽象**：`audio_engine` 通过 `bsp_audio` 上报的能力位（如 `has_aec_ref`、支持的采样率集合）决定启用单通道 AFE 还是双路 MR 硬件 AEC，使 ES8311 与 ES8388 的切换对上层完全透明。
3. **显示层隔离面板驱动与分辨率**：面板初始化命令序列封装在 `disp_drv.c` 内部；上层布局尽量以 `DISP_W` / `DISP_H` 相对对齐，避免写死固定像素魔数，方便后续微调屏幕尺寸。
4. **存储层坚持“Flash 兜底 + TF 卡扩展”双后端**：`sticker_core` 与本地音频播放器支持在无 TF 卡时无缝读写板载 Flash（如 LittleFS `/www` 或内置资源区），既满足当前开发板无卡裸跑，也对齐量产“开箱即用”体验。

---

## 6. 关联文档索引

- 历史演进与架构决策日志（新会话必读）：[DEVLOG.md](./DEVLOG.md)
- 当前单步执行契约：[STEP.md](./STEP.md)
- 工程开发总则与红线：[AGENTS.md](./AGENTS.md)
- Phase 3 正式板 PCBA 工艺与 MiniToo 拆机测绘档案：[docs/hardware_minitoo_v1.md](./docs/hardware_minitoo_v1.md)
- 机载 Web (SPA+PWA) 与 REST API 契约：[.agents/skills/stickertv-web-portal/SKILL.md](./.agents/skills/stickertv-web-portal/SKILL.md)
- 16 MB 分区表：[partitions.csv](./partitions.csv)
- 官方 CoreBoard-1 本地参考手册：[esp-dev-kits-zh_CN-master-esp32s31.pdf](../spec_doc/esp-dev-kits-zh_CN-master-esp32s31.pdf)（英文版：[esp-dev-kits-en-master-esp32s31.pdf](../spec_doc/esp-dev-kits-en-master-esp32s31.pdf)）
