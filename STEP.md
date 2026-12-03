# STEP.md — 当前单步执行契约

- **Step ID**: `Phase-0.2`
- **Parent Plan**: [PLAN.md](./PLAN.md)（Phase 0：开发板裸板友好化改造与零外设冒烟）
- **Target**: `ESP32-S31-Function-CoreBoard-1`（`esp32s31`, `ESP-IDF v6.1.1`）
- **Status**: `READY_FOR_HW`

## 1. 本步目标（Outcome）

仅接一根 Type-C 线完成 CoreBoard-1 固件编译、首刷、零外设交互（BOOT 键 + `GPIO60` RGB LED + 串口 `dev_cli` + SoftAP Web 工作台），并采集内部 SRAM/PSRAM 水位基线与无幽灵按键稳定性证据。

## 2. 范围边界（Scope & Guardrails）

- **允许读取/记录**：`STEP.md`、`main/dev_cli.c`、`sdkconfig.defaults`、`tools/hil_smoke.py`。
- **允许修改（仅真机冒烟暴露 Bug 时最小修复）**：`components/bsp/src/bsp_input.c`、`components/bsp/src/bsp_led.c`、`main/dev_cli.c`、`main/app_main.c`。
- **明确不做（Out of Scope）**：不开启 Bluedroid / `espressif/esp-sr`、不编写 `bsp_es8311.c`、不改动 `ui_engine` 与 `apps` 新玩法。

## 3. 执行与验证命令

1. **静态体检与编译烧录**：通过 `esp-idf` MCP 构建，运行 `python tools/pre_check.py --check-size` 全部 PASS 后烧录至 CoreBoard-1（核对开机首行 `Firmware` 与 `ResetReason`）。
2. **自动化串口冒烟**（替换 `<COMx>`；长稳压测改用 `--idle-secs 1800`）：
   ```powershell
   python tools/hil_smoke.py --port <COMx> --idle-secs 30 --web-selftest --log-file build/hil_phase0.log --json-report build/hil_phase0.json
   ```
3. **物理人工核对**：短按/长按板载 BOOT 键（`GPIO61`）确认 `GPIO60` RGB LED 颜色随模式变化；手机连 SoftAP 验证 Web 贴纸上传（无 TF 卡兜底反馈）与 4 KB 流式 OTA 升级/回滚。

## 4. 停止条件与 Go / No-Go 验收清单

- [x] `python tools/pre_check.py --check-size` 通过（0 静态违规，DIRAM / Flash 在阈值内；2026-12-03 已完成无板卡前置全量验证 9/9 PASS，含 `idf.py build`、`hil_smoke.py --dry-run`、OpenOCD/GDB 离线校验及 `sim_pc` 无头冒烟，详见 [DEVLOG.md](./DEVLOG.md)）。
- [ ] 连续静置运行期间零 `KEY_EVENT` / `JOY_EVENT` 幽灵按键、零 Watchdog / Panic / 异常复位；开机日志正常输出 `Firmware` 与 `ResetReason`。
- [ ] `tools/hil_smoke.py` 全部检查 PASS，含 `[HTTP_E2E] ALL 7 CHECKS PASSED!`。
- [ ] 实测 `free_sram`、`min_free_sram` 满足 `>= 64 KB` 内部保留水位并记录下表。
- [ ] 物理 BOOT 键 + `GPIO60` RGB LED + 手机 Web OTA 实测通过；遇到硬阻塞立即停止改码并先保留完整串口日志。

## 5. 实测证据记录表（真机填写）

| 指标 | 实测值 | 备注 / 证据来源 |
| :--- | :--- | :--- |
| Flash / PSRAM 识别 | 待测 | 启动日志 |
| 空闲 `free_sram` / `min_free_sram` | 待测 | `hil_smoke.py` / `dev_cli mem` |
| Web 开启时 `min_free_sram` | 待测 | `web selftest` 后 `mem` |
| 完整串口日志路径 | `build/hil_phase0.log` | `--log-file` 留档 |

> **VS Code UI 上板前提示**：工作区 `.vscode/settings.json` 的 `idf.currentSetup`（反斜杠路径）与 `esp-idf` MCP（`v6.1.1` / `StickerTV_S31`）已完成统一修复；若使用 `espressif.esp-idf-extension@2.3.0` UI 按钮进行烧录/调试，按需补齐 `idf.flashType`（`"UART"`）、`idf.openOcdConfigs`（`["board/esp32s31-builtin.cfg"]`）以及包含 `gdbtarget` 的 `launch.json`。

> **轮转说明**：本步全部勾选并通过后，先同步更新 [DEVLOG.md](./DEVLOG.md)（记入实测数据与结论）与 [PLAN.md](./PLAN.md)（勾选 Phase 0.2 验收项），再打 Git checkpoint commit，随后覆写本文件进入下一子步：`Phase-1.1: bsp_audio 接口与 bsp_es8311.c 防爆音驱动`。
