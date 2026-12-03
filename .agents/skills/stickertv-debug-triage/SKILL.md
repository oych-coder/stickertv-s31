---
name: stickertv-debug-triage
description: >-
  StickerTV-S31 L1/L2/L3 evidence-driven debugging, crash forensics, Flash CoreDump
  inspection, non-reset USB-JTAG OpenOCD/GDB attach, and RISC-V closed-source static
  library (.a) disassembly triage on ESP32-S31 (ESP-IDF v6.1.1).
  Triggers for "debug", "crash", "panic", "CoreDump", "看门狗", "WDT", "假死",
  "死锁", "JTAG", "OpenOCD", "addr2line", "objdump", "Backtrace", "排错".
---

# StickerTV-S31 三级排错与挂测取证技能

排查异常严禁凭猜测反复改码；按 **L1 → L2 → L3** 顺序采集客观现场后再做最小修复。

## L1：日常迭代取证层（串口日志 + `dev_cli`）
1. 核对开机首行：`Firmware` 版本/编译时间与 `ResetReason`（`POWERON` / `TASK_WDT` / `PANIC` / `BROWNOUT`）。
2. 通过 `dev_cli` 或脚本采集基线：
   - `status` / `mem` / `tasks` / `log <tag> debug`
   - `python tools/hil_smoke.py --port <COMx> --log-file build/hil.log`

## L2：挂测假死 / 死锁 / 看门狗复位取证层
- **已看门狗/Panic 复位**（`partitions.csv` 末尾已预留 64 KB `coredump` 分区，`sdkconfig.defaults` 已开启 ELF CoreDump + `TASK_WDT_PANIC`）：
  ```powershell
  idf.py -p <COMx> coredump-info
  ```
- **串口停吐 / 彻底卡死**（需接 CoreBoard-1 的 USB-JTAG `GPIO33/34` 口，OpenOCD **无复位 attach**）：
  ```text
  openocd -f board/esp32s31-builtin.cfg -c "init; halt"
  # 另开终端用 riscv32-esp-elf-gdb build/StickerTV-S31.elf -ex "target extended-remote :3333":
  info registers
  thread apply all bt
  ```
- **运行态不停机观测**（不打断 Wi-Fi/BT 时序）：通过 OpenOCD RISC-V System Bus Access 执行 `mdw <addr> <count>` 直读 RAM/寄存器。

## 无硬件 SIL 快速取证（`esp-emu`）
1. **ELF 符号化异常拦截（Windows / Linux / macOS 通用）**：加载 `build/StickerTV-S31.elf` 后，`esp-emu` 会在 `esp_panic_handler` / `abort` / `esp_system_abort` 入口自动停机并输出完整寄存器与符号化调用栈（`fault_report()`）：
   ```powershell
   node tools/esp_emu_wasm.mjs --chip esp32s31 --firmware build/merged-binary.bin --elf build/StickerTV-S31.elf --timeout 20
   python tools/hil_smoke.py --emu --idle-secs 5 --stress-modes 5 --log-file build/sil.log --json-report build/sil.json
   ```
2. **无物理 USB-JTAG 的 GDB 调试（Linux / macOS / WSL / CI 原生 `esp-emu`）**：当手头无开发板或需复现早期启动/死锁时，使用原生 `esp-emu` 拉起 GDB Server（替代 OpenOCD）：
   ```bash
   esp-emu --chip esp32s31 --firmware build/merged-binary.bin --elf build/StickerTV-S31.elf --gdb 3333 --gdb-halt
   # 另开终端用 riscv32-esp-elf-gdb build/StickerTV-S31.elf -ex "target extended-remote :3333"
   ```

## L3：闭源 `.a` 静态库黑盒破译层
1. **L3a（零额外工具，默认优先）**：用工具链自带符号与反汇编定位崩溃上下文（区分应用层传入空指针/越界/ISR 阻塞误用 vs SDK 内部缺陷）：
   ```powershell
   riscv32-esp-elf-addr2line -pfiaC -e build/StickerTV-S31.elf <PC_ADDR>
   riscv32-esp-elf-objdump -dS build/StickerTV-S31.elf > build/disasm.txt
   riscv32-esp-elf-nm -n build/StickerTV-S31.elf | Select-String <symbol>
   ```
2. **L3b（复杂协议栈按需）**：若确认为原厂闭源库逻辑缺陷，结合反编译输出整理「精确函数名 + 指令偏移 + 寄存器快照 + 最小复现路径」提交问题单。

## 防失控止损纪律
- 同一复杂 Bug 连续 **2~3 轮** 修改仍不收敛或开始波及无关文件时，立即停止堆叠补丁，先回到上一个稳定 Git checkpoint 并补充 L1/L2/L3 证据后再重新方案设计。
