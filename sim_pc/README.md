# StickerTV-S31 PC SDL2 模拟器 (`sim_pc`)

零侵入直接编译固件现役源码（`ui_engine`、`sticker_core`、`apps`），用于在无开发板阶段 60fps 调试 UI 动效、字库、贴纸与按键状态机。

## 编译与运行（任选一种 Windows C 编译器）

### 方案 A：使用轻量 MinGW-w64 + Ninja（推荐，体积小）

1. 若本机未装 `gcc`，可用 `winget` 安装：
   ```powershell
   winget install BrechtSanders.WinLibs.POSIX.UCRT
   ```
2. 重新打开终端后编译运行：
   ```powershell
   cmake -S sim_pc -B sim_pc/build -G Ninja
   cmake --build sim_pc/build
   .\sim_pc\build\stickertv_sim.exe
   ```

### 方案 B：使用 Visual Studio 2022（需勾选“使用 C++ 的桌面开发”工作负载）

```powershell
cmake -S sim_pc -B sim_pc/build -G "Visual Studio 17 2022" -A x64
cmake --build sim_pc/build --config Release
.\sim_pc\build\Release\stickertv_sim.exe
```

### 无头冒烟截图模式

```powershell
.\sim_pc\build\stickertv_sim.exe --headless-frames 10 --dump-bmp sim_pc/build/smoke_home.bmp
```

## 键盘映射

| 按键 | 映射硬件输入 |
| :--- | :--- |
| `W / S / A / D` 或方向键 | `AD1_UP` / `AD2_DOWN` / `AD3_LEFT` / `AD4_RIGHT` |
| `Shift + 方向键` | 摇杆方向（`JOY_DIR`） |
| `M` | `AD5_MENU`（如进入家长工作台） |
| `Esc` / `Backspace` | `AD6_BACK`（返回） |
| `Enter` / `Space` | `KEY_WAKE_OK`（短按切换，长按 ≥ 1.2s 进入工程自检） |
| `J` | `JOY_SEL`（摇杆中键） |
| `F5` | 模拟 TF 卡插拔（读取 `sim_pc/sdcard/`） |
| `B` | 循环切换模拟电池电压/充电状态 |
| `F12` | 保存当前帧为 BMP 截图 |
