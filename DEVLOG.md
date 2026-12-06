# StickerTV-S31 工程演进与架构决策日志（DEVLOG）

> **文档定位**：按**时间倒序（最新在最前）**沉淀每次里程碑的「背景/动因（Why）→ 核心变更（What）→ 关键架构取舍与否决项（Decisions / Rejected）→ 基线数据与后续计划」。
> **续开发约定**：新会话或跨天续开发时，优先读取本文件顶部 **当前状态快照 + 最近 1~2 条记录** 与 [STEP.md](./STEP.md)，即可无损恢复上下文；每完成一个 `STEP.md` 或调整路线图，必须同步更新本文件与 [PLAN.md](./PLAN.md)。

---

## 当前状态快照（2026-12-04）

| 维度 | 当前状态 |
| :--- | :--- |
| **当前阶段** | `Phase 0.1` 软件与工程门禁已完结 ✅；`esp-emu` v1.3.0 L1 SIL 虚拟在环流水线已接入并通过验证 ✅；`Phase 0.2` 待接 CoreBoard-1 真机首刷（见 [STEP.md](./STEP.md)） |
| **最新基线 Commit** | `feat(tools): add WSL2 native esp-emu backend and cross-boundary GDB triage`（基于 `cb5e4ca`） |
| **工具链与目标** | `ESP-IDF v6.1.1` / `esp32s31`（宿主机已清理旧版 `v5.4.0`/`v6.0.3`，EIM / 环境变量 / VS Code / `esp-idf` MCP 已统一至 `v6.1.1`；CoreBoard-1 默认开启板载 ES8311 + BOOT 键 + RGB LED） |
| **固件体积基线** | `total_size = 1,449,502 B`（`Flash used = 1,244,566 B`），`DIRAM used = 251,736 B / free = 252,008 B`（见 [tools/size_baseline.json](./tools/size_baseline.json)） |
| **SIL 虚拟实测基线** | `esp-emu` v1.3.0（WSL2 `Ubuntu-24.04` 原生 + WASM 兜底）：`Flash=16 MB`, `PSRAM=16 MB (16,772,528 B free)`；空闲 `sram_free=254,151 B / sram_min=185,208 B`；5 轮模式切换 `delta=0 B`；SoftAP 开启时 `sram_min=107,396 B`；Windows `riscv32-esp-elf-gdb` ↔ WSL2 `--gdb 3333` 已通 |
| **真机实测基线** | 待真机首刷实测（将在 `Phase 0.2` 完成后填入本表与 `STEP.md`） |

---

## 历史变更与架构决策记录（倒序）

### `[2026-12-06] Cursor 与 Antigravity 共用同一套规则、技能与 MCP`

- **背景（Why）**：同一工程会在 Grok（Cursor）与 Gemini（Antigravity）之间切换。若把规则、技能或 MCP 各抄一份，后改的一边会对不上。
- **核心变更（What）**：
  - 规则继续只维护根目录 [AGENTS.md](./AGENTS.md)，技能继续只维护 `.agents/skills/`。两边都会直接发现这两处，没有复制到 `.cursor/rules` 或 `.cursor/skills`。
  - 本机 MCP 收成一份 [.agents/mcp_config.json](./.agents/mcp_config.json)（`espressif-docs`、`esp-idf`、`wokwi`、`easyeda-pro`，含本机绝对路径与密钥，已加入 `.gitignore`）。`.cursor/mcp.json` 与 `.agents/plugins/stickertv-mcp/mcp_config.json` 是指向它的硬链接。Antigravity 通过工作区插件 `stickertv-mcp` 加载。
  - 用户级 `~/.gemini/config/mcp_config.json` 已清空，避免全局再启动一套、也避免其他工程误用本仓库的 `esp-idf` 路径。
- **架构取舍与否决项**：否决把 `AGENTS.md` 拆进 `.cursor/rules`，也否决把技能再复制到 `.cursor/skills`。否决把带密钥的 MCP 提交进 Git。
- **实测指标**：`fsutil hardlink list` 确认上述三个路径为同一文件；服务器名为 `espressif-docs`、`esp-idf`、`wokwi`、`easyeda-pro`。Cursor 需在 MCP 设置里重载后才会连上。

### `[2026-12-04] 落地 WSL2 (E:\WSL\Ubuntu) + 原生 esp-emu v1.3.0 并打通跨边界 GDB`

- **背景（Why）**：在评估 WSL / Docker / Cargo 安装方案后（`C:` 仅余空间有限、`E:` 余 280+ GB、Windows 侧已配齐 `ESP-IDF v6.1.1`），按“方案 1”在 `E:\WSL\Ubuntu` 部署 WSL2 `Ubuntu-24.04` 与原生 Linux `esp-emu` v1.3.0，解锁比 WASM 快 2~5× 的执行速度及 `--gdb` / `--i2s-wav` / `--trace` 能力。
- **核心变更（What）**：
  - 宿主机 `wsl_update_x64.msi`（内核 `5.10.16`）就位后，直接从 `E:\WSL\tmp\ubuntu-noble-wsl-amd64-24.04lts.rootfs.tar.gz` 导入 `Ubuntu-24.04` 至 `E:\WSL\Ubuntu\ext4.vhdx`（`VERSION 2`，`C:` 零膨胀），并将 `esp-emu` v1.3.0 安装至 `/usr/local/bin/esp-emu`。
  - 更新 [tools/hil_smoke.py](./tools/hil_smoke.py)：新增 `wsl` 后端（`--emu-backend {auto,native,wsl,wasm}`，Windows 下 `auto` 优先走 WSL 原生 `esp-emu`）、`_win_to_wsl_path()`、兼容 32 位 Python WOW64 的 `_find_wsl_exe()`（`Sysnative\wsl.exe`）及基于 `python3` pidfile 的精确进程退出清理（零残留进程）。
  - 同步更新 [AGENTS.md](./AGENTS.md)、[.agents/skills/stickertv-debug-triage/SKILL.md](./.agents/skills/stickertv-debug-triage/SKILL.md) 与 [PLAN.md](./PLAN.md)。
- **关键坑点记录（Notes）**：
  - Windows `wsl.exe -- sh -c 'pidf="$1"; ...'` 会剥离引号并吞掉 `$1`；改用 `wsl.exe -- python3 -c ...`（无引号空格冲突）+ `os.execvp()` 写入 pidfile，保证 `SubprocessSerialTransport.close()` 彻底终止 Linux 侧 `esp-emu`。
  - `esp-emu --gdb 3333` 为单次 accept 调试桩且仅支持软件断点（`break`）；连接前不可先做端口 TCP 探测，否则会消耗监听连接。
  - **Web 图形调试面板用法**：`python tools/cache/esp-emu-wasm/www/serve.py 8080` 后手动打开 `http://127.0.0.1:8080`，选 `ESP32-S31` 并拖入 `build/merged-binary.bin` 点 Run（详见 [stickertv-debug-triage/SKILL.md](./.agents/skills/stickertv-debug-triage/SKILL.md)）。官方 `serve.py` 原写死 `directory='.'`，在仓库根目录启动会只看到根目录文件而非 ESP-EMU 页面；本地缓存副本已改为锚定自身 `www/` 目录 + `ThreadingHTTPServer`（缓存目录不入库，重装需重打补丁）。
- **验证结果（Verified）**：
  - Windows `riscv32-esp-elf-gdb` 直连 `127.0.0.1:3333`：`info registers pc sp`、`info threads`（识别双核 `CPU#0`/`CPU#1`）、`break app_main` + `continue` + `bt 5`（源码级栈回溯到 `main/app_main.c:345`）全部 PASS。
  - `python tools/hil_smoke.py --dry-run`（5/5 PASS）、`python tools/hil_smoke.py --emu --emu-backend wsl --idle-secs 5 --stress-modes 5`（**PASS**，`delta=0 B`，退出后 `pgrep esp-emu` 零残留）、`python tools/hil_smoke.py --emu --idle-secs 2 --stress-modes 2`（自动选中 `wsl` **PASS**）以及 `python tools/pre_check.py --check-size`（0 违规，DIRAM/Flash `delta=+0 B`）全部通过。

---

### `[2026-12-04] 清理宿主机旧版 ESP-IDF（v5.4.0 / v6.0.3）并统一 v6.1.1 环境与 MCP 配置`

- **背景（Why）**：解决 `2026-12-03` 环境核查中发现的宿主机多版本残留问题——包括旧版 `v5.4.0`（`C:\Espressif`）、`v6.0.3`（EIM）、用户环境变量 `IDF_TOOLS_PATH=c:\Espressif`、VS Code 用户/工作区配置残留的 `v5.4` 路径及正斜杠 `idf.currentSetup`，以及 `esp-idf` MCP 仍指向 `v6.0.3` / `StickerTV_S3` 的配置漂移。
- **核心变更（What）**：
  - **清理 `v6.0.3`**：通过 `eim remove v6.0.3` 移除注册与快捷方式，结束占用旧虚拟环境的 `v6.0.3` `idf.py mcp-server` 进程后，彻底删除 `v6.0.3` 专属目录与旧工具版本（`v6.0.3/`、`tools/python/v6.0.3/`、`espidf.constraints.v6.0.txt`、`esp-clang/esp-20.1.1_20250829`、`esp-clang-libs/esp-20.1.1_20250829`、`openocd-esp32/v0.12.0-esp32-20260703`）。
  - **卸载 `v5.4.0`**：先备份 `C:\Espressif\tools\` 中的 3 个 EIM/`v6.1.1` 核心文件（`eim_idf.json`、`Microsoft.v6.1.1.PowerShell_profile.ps1`、`Microsoft.v6.1.1.PowerShell_deactivate.ps1`），随后静默执行 `C:\Espressif\unins000.exe /VERYSILENT` 卸载 `ESP-IDF Tools Offline 5.4`（同步清除注册表卸载项与开始菜单快捷方式），并将仅有的上述 3 个文件恢复保留至 `C:\Espressif\tools\`。
  - **统一环境与 IDE / MCP 配置**：将 Windows 用户环境变量 `IDF_TOOLS_PATH` 更新为 `D:\Project\DIY_Project\09_esp32\espressif\tools`；清理 VS Code 用户配置 `Code\User\settings.json` 中的 4 个 `v5.4` 旧键并设置 `idf.currentSetup` 为 `v6.1.1`；将工作区 `.vscode/settings.json` 的 `idf.currentSetup` 修正为反斜杠路径以严格匹配 `eim_idf.json`；将 `C:\Users\ChadOu\.gemini\config\mcp_config.json` 的 `mcpServers.esp-idf` 更新为 `v6.1.1` 工具链与当前工程目录 `StickerTV_S31`。
- **关键架构取舍与注意事项（Decisions / Notes）**：
  - 保留最小化的 `C:\Espressif\tools\`（仅保留上述 3 个 EIM/`v6.1.1` 元数据与激活脚本），因为 `eim.exe`、`eim_config.toml`、`tools/pre_check.py` 与 VS Code 扩展 `v2.3.0` 在 Windows 下默认从该路径读取 `eim_idf.json`；累计释放约 `10.8 GB` 磁盘空间且对 `v6.1.1` 零破坏。
- **验证结果（Verified）**：
  - `eim list` 仅输出 `v6.1.1 (selected) [ok]`；`eim_idf.json`、VS Code 用户/工作区 `settings.json` 与 `mcp_config.json` 全部通过 JSON 校验。
  - 激活 `Microsoft.v6.1.1.PowerShell_profile.ps1` 后 `idf.py --version` 输出 `ESP-IDF v6.1.1`，`idf.py mcp-server --help` 正常；`python tools/pre_check.py --check-size` 通过（40 文件 0 违规，DIRAM/Flash `delta = +0 B`）。

---

### `[2026-12-03] 接入 esp-emulator (v1.3.0) 构建 L1 虚拟在环（SIL）流水线`

- **背景（Why）**：此前项目仅有 `sim_pc`（L0 应用层 Windows 原生模拟）与 CoreBoard-1（L2 真机 HIL）两层，导致启动链、16 MB 分区表、250 MHz PSRAM 初始化、双核 FreeRTOS 调度及模式切换 SRAM 泄漏必须等真机才能验证。引入官方 `espressif/esp-emulator`（`esp-emu` v1.3.0，原生支持 `esp32s31` RV32IMAFC ×2 与 PIE 指令集）可将系统级软件回归与 Crash 取证前移至无硬件阶段。
- **核心变更（What）**：
  - 新增 [tools/esp_emu_wasm.mjs](./tools/esp_emu_wasm.mjs)：零第三方 npm 依赖的 Node.js ESM 无头运行器，直接加载 `tools/cache/esp-emu-wasm/www/pkg/{esp_emu.js,esp_emu_bg.wasm}`（位于 `.gitignore` 忽略目录），支持 `--chip esp32s31`、`--firmware`、`--elf`（符号化 `fault_report()`）、`--sd`、`--timeout`、`--exit-on` 及无缓冲 `fs.writeSync(1, ...)` 实时 UART0 透传。
  - 更新 [tools/hil_smoke.py](./tools/hil_smoke.py)：新增 `SubprocessSerialTransport`、`ensure_merged_firmware()`（按 `build/flasher_args.json` 合并 16 MB 镜像）与 `--emu` / `--emu-backend {auto,native,wasm}` / `--boot-timeout` 参数；新增 `boot_banner` 校验并将 `--dry-run` 扩展至 5 组自测。
  - 升级 [AGENTS.md](./AGENTS.md)（L0 `sim_pc` → L1 `esp-emu` SIL → L2 真机 HIL 三层验证）、[.agents/skills/stickertv-debug-triage/SKILL.md](./.agents/skills/stickertv-debug-triage/SKILL.md)（补充 SIL 符号化崩溃捕获与原生 `esp-emu --gdb` 通道）与 [PLAN.md](./PLAN.md)。
- **关键架构取舍与否决项（Decisions / Rejected）**：
  - **Windows 运行后端选型**：`esp-emulator` v1.3.0 仅发布 Linux/macOS 原生二进制，且本机未装 WSL/Docker/Cargo，但具备 Node.js `v22.14.0`；因此在 Windows 采用 Node.js + 官方 `wasm` 包零依赖跑通 `esp-emu` 核心，同时 `hil_smoke.py --emu` 保留 `--emu-backend auto` 以在 Linux/macOS/CI 无缝切换原生 `esp-emu` CLI（启用 `--gdb` / `--trace` / `--i2s-wav`）。
  - **零固件侵入原则**：未对 `main/` 或 `components/` 做任何模拟器兼容魔改（`pre_check.py --check-size` 验证 DIRAM/Flash 增量 `+0 B`）。
- **实测指标（Verified SIL Metrics）**：
  - `python tools/hil_smoke.py --dry-run`：5/5 合成自测 PASS。
  - `python tools/hil_smoke.py --emu --idle-secs 5 --stress-modes 5 --log-file build/sil_phase0.log --json-report build/sil_phase0.json`：**ALL PASS**（识别 `16 MB Flash` + `16 MB PSRAM`；`sram_free = 254,151 B`, `sram_min = 185,208 B`；5 轮 `bt/story/voice/wifi/idle` 切换 `delta = 0 B`, `post_min = 185,024 B`；5s 静置零幽灵按键/Panic）。
  - `python tools/hil_smoke.py --emu --idle-secs 0 --skip-io-check --web-selftest`：成功拉起 `esp_wifi` SoftAP（`192.168.4.1`，此时 `sram_min = 107,396 B`）并跑通 HTTP E2E 回环，其中 `1/7 GET /`、`2/7 /api/status`、`7/7 /api/ota(bad magic)` PASS，而 `3~6/7` 因未挂载虚拟 SD 卡按预期返回 `500 no sdcard`（可后续配合 `--sd` 镜像扩展覆盖）。
  - `python tools/pre_check.py --check-size`：40 文件 0 违规，DIRAM/Flash `delta = +0 B`。

---

### `[2026-12-03] VS Code UI 插件（编译/调试/烧录）环境核查与无板卡前置全量验证`

- **背景（Why）**：在 CoreBoard-1 实机接线前，确认当前 VS Code UI 插件（`espressif.esp-idf-extension@2.3.0`）是否支持常规人工编译、OpenOCD/GDB 调试与串口烧录，并完成全部不依赖硬件板卡的前置验证工作。
- **VS Code UI 环境核查结论（Audit）**：
  - 底层工具链（`ESP-IDF v6.1.1`、`esptool v5.7.0`、`openocd-esp32 v0.12.0-esp32-20260831`、`riscv32-esp-elf-gdb 17.1`）全部原生支持 `esp32s31`；扩展 `v2.3.0` 动态解析 IDF 目标列表并自动映射 `riscv32-esp-elf-*`。
  - 本地 `.vscode/`（被 `.gitignore` 忽略，当前仅有 3 行 `settings.json`）存在 4 处待补齐问题：
    1. [.vscode/settings.json](./.vscode/settings.json) 的 `"idf.currentSetup"` 使用正斜杠（`D:/.../v6.1.1/esp-idf`），与 `C:\Espressif\tools\eim_idf.json` 中的反斜杠路径在扩展 `v2.3.0` 严格全等比较（`e.idfPath === t`）下不匹配，会导致 UI 编译/烧录报 `No ESP-IDF setup is selected`。
    2. 未配置 `"idf.flashType"`（如 `"UART"`）与 `"idf.port"`（如 `"detect"`），点 UI 烧录会被 `Flash blocked` 弹窗拦截。
    3. 缺少 `.vscode/launch.json`（无 `gdbtarget` 硬件调试与 `sim_pc` MinGW GDB 配置）；且扩展 `v2.3.0` 内置板级列表未收录 `esp32s31`（默认回落 `target/esp32.cfg`），需手动在 `.vscode/settings.json` 指定 `"idf.openOcdConfigs": ["board/esp32s31-builtin.cfg"]`。
    4. 缺少 `.vscode/c_cpp_properties.json`（关联 `build/compile_commands.json`）与 `.vscode/tasks.json`；未在工作区关闭 `ms-vscode.cmake-tools` 的 `cmake.configureOnOpen`（有污染 `build/` 风险）；用户级 `Code/User/settings.json` 仍残留旧版 `esp-idf-v5.4` 路径。
  - **附加说明**：`esp-idf` MCP Server 当前默认项目目录仍指向旧路径 `StickerTV_S3` 且本次调用 3 min 超时；直接加载 EIM 生成的 `C:\Espressif\tools\Microsoft.v6.1.1.PowerShell_profile.ps1` 运行 `idf.py build` 正常通过。
- **无板卡前置全量验证结果（9/9 PASS）**：
  - `idf.py build`（ESP-IDF v6.1.1 / `esp32s31`）：PASS（`App version: 258e8ae`；`bootloader.bin` `0x5520` B 余 11%；`StickerTV-S31.bin` `0x161fc0` B，App 分区余 65%）。
  - `python tools/pre_check.py --check-size` 与 `--self-test`：PASS（40 文件 0 违规；DIRAM `251,736 B` / free `252,008 B` / delta `+0 B`；Total image `1,449,502 B` / delta `+0 B`；6/6 自测全过）。
  - `python tools/hil_smoke.py --dry-run`：PASS（4/4 组合成验收用例全过）。
  - `build/flasher_args.json` 校验：PASS（`chip=esp32s31`, `16MB`, `dio`, `80m`，`0x2000`/`0x8000`/`0xf000`/`0x20000` 分区产物齐全）。
  - OpenOCD S31 脚本语法离线校验（`openocd -f board/esp32s31-builtin.cfg -c "echo CONFIG_OK; shutdown"`）：PASS（`v0.12.0-esp32-20260831` 正常加载 `esp_usb_jtag`、`esp32s31.hp.cpu0/1` 及 `stub_bins/esp32s31`）。
  - RISC-V GDB 离线符号与 `build/gdbinit/*` 校验：PASS（`esp-gdb 17.1` 解析 `app_main @ 0x40019632`，自动加载 `esp32s31_rev0_rom.elf`、`bootloader.elf` 与 `freertos_gdb`）。
  - `sim_pc` 构建与无头冒烟（`cmake --build sim_pc/build` + `--headless-frames 10 --dump-bmp sim_pc/build/smoke_verify.bmp`）：PASS（生成 `82,042 B` BMP，12px/16px STVF 字库与 `home_clock` 正常）。
  - 机载 Web 嵌入资源：`components/lan_portal` 嵌入 `index.html.gz`（`36,868 B`）就绪。
- **后续计划（Next）**：按需补齐本地 `.vscode/{settings.json,launch.json,c_cpp_properties.json,tasks.json}`；接上 CoreBoard-1 后按 [STEP.md](./STEP.md) 执行 `Phase-0.2` 真机首刷与 `hil_smoke.py` 验收。

---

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
