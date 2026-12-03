# StickerTV-S31 工程演进与架构决策日志（DEVLOG）

> **文档定位**：按**时间倒序（最新在最前）**沉淀每次里程碑的「背景/动因（Why）→ 核心变更（What）→ 关键架构取舍与否决项（Decisions / Rejected）→ 基线数据与后续计划」。
> **续开发约定**：新会话或跨天续开发时，优先读取本文件顶部 **当前状态快照 + 最近 1~2 条记录** 与 [STEP.md](./STEP.md)，即可无损恢复上下文；每完成一个 `STEP.md` 或调整路线图，必须同步更新本文件与 [PLAN.md](./PLAN.md)。

---

## 当前状态快照（2026-12-03）

| 维度 | 当前状态 |
| :--- | :--- |
| **当前阶段** | `Phase 0.1` 软件与工程门禁已完结 ✅；`Phase 0.2` CoreBoard-1 真机首刷冒烟就绪（见 [STEP.md](./STEP.md)） |
| **最新基线 Commit** | `35235f4`（`chore(p0): add Flash CoreDump, boot diagnostics, S31 pre_check size gate, and triage skill`） |
| **工具链与目标** | `ESP-IDF v6.1.1` / `esp32s31`（CoreBoard-1 默认开启板载 ES8311 + BOOT 键 + RGB LED） |
| **固件体积基线** | `total_size = 1,449,502 B`（`Flash used = 1,244,566 B`），`DIRAM used = 251,736 B / free = 252,008 B`（见 [tools/size_baseline.json](./tools/size_baseline.json)） |
| **真机实测基线** | 待真机首刷实测（将在 `Phase 0.2` 完成后填入本表与 `STEP.md`） |

---

## 历史变更与架构决策记录（倒序）

### `[2026-12-03] 文档体系收敛（SSOT）与 DEVLOG 建立`

- **背景（Why）**：根目录此前存在 7 个 `.md` 文件，其中 Web 文档残留旧 `StickerTV-S3` 代号且与 `stickertv-web-portal/SKILL.md` 完全重复，Phase 3 PCBA/拆机文档与 `AGENTS.md` / `PLAN` 重叠，且缺乏持久化演进记录，长期迭代易造成上下文割裂。
- **核心变更（What）**：
  - 根目录收敛为 4 份职责互斥文档：[AGENTS.md](./AGENTS.md)（规则/红线）、[PLAN.md](./PLAN.md)（原 `stickertv_s31_dev_plan.md` 精简去重并纳入 P1/P2 计划）、[STEP.md](./STEP.md)（当前单步契约）、[DEVLOG.md](./DEVLOG.md)（历史与决策总账）。
  - 合并 `stickertv_s31_a_pcba.md`（仅留裸片 PCBA 工艺）与 `divoom_minitoo_pcb.md`（无损拆机与测绘表）为 [docs/hardware_minitoo_v1.md](./docs/hardware_minitoo_v1.md)，清除 S3 笔误与 `1-bit SDMMC` 过时描述。
  - 删除完全冗余的 `stickertv_s3_web_spa_pwa.md`（单一事实来源收口至 [stickertv-web-portal](./.agents/skills/stickertv-web-portal/SKILL.md)）。
  - 在 `AGENTS.md` / `STEP.md` 固化“里程碑必同步 `DEVLOG.md` + `PLAN.md`”纪律。

---

### `[2026-12-03] 35235f4` — 阶段 P0 工程护栏与挂测取证落地

- **背景（Why）**：结合垂直消费电子方案（杰理/炬芯风格）全周期工程方法论，梳理出 `esp32_s31_vibe_coding.md` 讨论稿，决定按 P0（研发护栏）→ P1（在线热调/回归）→ P2（量产封口）分批嫁接到现有架构中，并在提炼完成后删除临时讨论稿。
- **核心变更（What）**：
  - [partitions.csv](./partitions.csv)：从 `www` 分区（`0x3E0000 → 0x3D0000`）腾出末尾 `64 KB`，新增 `coredump`（`0xFF0000, 0x10000`）。
  - [sdkconfig.defaults](./sdkconfig.defaults)：启用 `CONFIG_ESP_TASK_WDT_PANIC=y` 与 `CONFIG_ESP_COREDUMP_ENABLE_TO_FLASH=y`（注：ESP-IDF v6.1.1 已移除旧 `ESP_COREDUMP_DATA_FORMAT_ELF` 选项，默认即 ELF 格式）。
  - [main/app_main.c](./main/app_main.c) & [main/CMakeLists.txt](./main/CMakeLists.txt)：开机首行打印 `Firmware`（`esp_app_get_description()` 版本/时间/IDF）与可读 `ResetReason`（`esp_reset_reason()`）。
  - [tools/pre_check.py](./tools/pre_check.py) & [tools/size_baseline.json](./tools/size_baseline.json)：落地 S31 静态体检（GPIO 禁区/GbE/Strapping/ADC1、废弃驱动 API、NVS 键名 ≤15 字符、64B Cache 对齐、分区表校验）与 `esp_idf_size --format json2` 体积门禁。
  - [.agents/skills/stickertv-debug-triage/SKILL.md](./.agents/skills/stickertv-debug-triage/SKILL.md)：沉淀 L1（`dev_cli` + `hil_smoke.py`）→ L2（Flash CoreDump + USB-JTAG 无复位 OpenOCD/GDB）→ L3（`riscv32-esp-elf-addr2line` / `objdump`）三级排错 SOP 及“连续 2~3 轮不收敛果断回滚”纪律。
- **关键架构取舍与否决项（Decisions / Rejected）**：
  - **否决** ESP-GSP 声明式 JSON UI：保留已跑通的自研 60fps 双缓冲 `ui_engine` + `sim_pc` SDL2 模拟器，避免推倒重来。
  - **否决** `board_config.json` 引脚代码生成器：当前仅 CoreBoard-1 / MiniToo V1 两套目标，沿用 `Kconfig.projbuild` + `bsp_pins_s31_*.h` + `pre_check.py` 静态拦截更轻量。
  - **否决** 另起 `AT+FTM` 协议与根目录重复 `SKILL.md`：统一收口在 `dev_cli` 与 `.agents/skills/`。
  - **规划至 Phase 1（P1）**：`dev_cli param list/set/save` 在线热调协议 + 单文件 Chrome Web Serial 调参台 `tools/web_tuner.html`；`dev_cli ftm check` + `hil_smoke.py --ftm-check`。
  - **规划至 Phase 3/量产（P2，研发期禁碰）**：`sdkconfig.prod`（eFuse、Flash 加密、Secure Boot、禁用 JTAG）与 `tools/factory_provision.py`，避免研发期锁死 USB-JTAG L2 调试口。
- **验证**：ESP-IDF v6.1.1 全量/增量 `idf.py build` 通过；`python tools/pre_check.py --check-size` 40 文件 0 违规；`python tools/pre_check.py --self-test` 6 项全过。

---

### `[2026-12-03] 9c673f5` — 对齐乐鑫官方 AI Agent / Spec-Driven 工作流

- **背景（Why）**：对照乐鑫官方《AI Agent Coding for ESP-IDF Workshop》与 MCP 工作流，发现本地 `.vscode/settings.json` 仍指向旧 `esp-idf-v5.4`，且缺少单步上下文契约（`STEP.md`）与自动化串口证据采集脚本。
- **核心变更（What）**：
  - 修正 `.vscode/settings.json`（被 `.gitignore` 忽略，本地生效）指向 `v6.1.1`。
  - [AGENTS.md](./AGENTS.md) 新增第 6 节 MCP 事实优先、Spec-Driven 与证据驱动调试条款。
  - 新增根目录 [STEP.md](./STEP.md)（锁定当前 `Phase-0.2` 范围、白名单、禁区与验收标准）。
  - 新增 [tools/hil_smoke.py](./tools/hil_smoke.py)（支持 `dev_cli` 静置幽灵按键/Panic 监测、`--web-selftest`、`--stress-modes` 内存防泄漏压测与 `--dry-run`）。
- **验证**：`python tools/hil_smoke.py --dry-run` 4 组合成验收测试全过。

---

### `[2026-12-03] 6aab907` — Phase 0.1 CoreBoard-1 裸板友好化与“软定硬”开发计划

- **背景（Why）**：原规划以“围绕 Divoom MiniToo 48×64mm 4 层板倒推”为主轴；结合采购节奏调整为 **CoreBoard-1 官方开发板真机软件验证先行 → 用实测数据反向指导后期硬件微调（软定硬）**。同时发现 CoreBoard-1 裸板未接外置分压电阻梯时，`GPIO43` 悬空会连续误触 ADKEY 幽灵按键。
- **核心变更（What）**：
  - [components/bsp/Kconfig.projbuild](./components/bsp/Kconfig.projbuild) & [components/bsp/src/bsp_input.c](./components/bsp/src/bsp_input.c)：新增 `STICKERTV_INPUT_ADKEY_ENABLE` / `STICKERTV_INPUT_JOY_ENABLE`，CoreBoard 默认关闭悬空 ADC 采样。
  - [components/bsp/src/bsp_led.c](./components/bsp/src/bsp_led.c) & [main/app_main.c](./main/app_main.c)：复用板载 BOOT 键（`GPIO61`）与 WS2812 RGB LED（`GPIO60`）实现无屏零飞线模式切换与状态指示。
  - [main/dev_cli.c](./main/dev_cli.c)：新增 Core 0 串口交互调试 CLI（`status` / `mem` / `tasks` / `key` / `joy` / `scene` / `mode` / `web` / `telemetry` / `log` / `led`）。
  - 新增 `stickertv_s31_dev_plan.md`（后精简更名为 [PLAN.md](./PLAN.md)）确立 Phase 0 ~ Phase 3 路线图与 4 条软件解耦防线。

---

### `[2026-12-03] 275f4a6` — 仓库基线初始化

- **背景（Why）**：启动 StickerTV-S31 项目，从 S3 架构迁移至 ESP32-S31（双核 320MHz RISC-V + 片内 16MB 250MHz DDR PSRAM + 16MB QSPI Flash）。
- **核心变更（What）**：
  - 搭建 6 组件固件架构（`bsp` / `audio_engine` / `ui_engine` / `sticker_core` / `apps` / `lan_portal`），隔离 `S31_COREBOARD` 与 `S31_MINITOO_V1` 双目标硬件差异。
  - 跑通 `sim_pc` Windows SDL2 60fps 模拟器（含无头截图冒烟 `smoke_home.png`）与 `web_portal` Vue3 SPA/PWA（`index.html.gz` 约 36 KB）。
  - 固化 [AGENTS.md](./AGENTS.md)、[eim_config.toml](./eim_config.toml)（开启 `mcp`）及 5 个领域 `.agents/skills/*`。
