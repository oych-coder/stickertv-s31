---
name: stickertv-hw-bsp
description: >-
  StickerTV-S31 hardware, BSP driver, ESP32-S31 GPIO/ADC1/SDMMC/LP_GPIO constraints,
  power management, EasyEDA Pro 4-layer PCBA layout (ESP32-S31NRV16), and CoreBoard-1 dual-gate bring-up.
  Use when writing components/bsp/* drivers, checking GPIO assignments, configuring ADC1 0dB dividers,
  implementing BQ25601/SY8089/SGM2019/CS5230E, reviewing EasyEDA Pro 48x64mm schematics/layouts,
  or building sleep/factory self-test modes.
  Triggers for "BSP", "GPIO", "ADKEY", "ADC1", "BQ25601", "立创EDA", "原理图", "4层板", "拆机测绘", "自检菜单", "CoreBoard".
---

# StickerTV-S31 硬件与 BSP 开发技能

本技能沉淀 `StickerTV-S31`（**ESP32-S31 双核 320MHz RISC-V** + 16MB 250MHz DDR PSRAM + 16MB QSPI Flash）的硬件红线、`components/bsp/` 驱动规范、现货开发板（`ESP32-S31-Function-CoreBoard-1`）映射及 `ESP32-S31NRV16`（48×64mm 借壳 Divoom MiniToo）4 层 PCBA 规范。

---

## 1. ESP32-S31 绝对禁区与关键硬约束

- **绝对禁用的 GPIO**：
  - `GPIO 26~28 / 30~32`：外挂 16MB QSPI Flash 专用引脚，严禁复用。
  - `GPIO 29 / 41`：ESP32-S31 物理不存在该编号引脚。
  - `GPIO 36 / 37 / 60 / 61`：Strapping 引脚（**`GPIO 61` 为 BOOT 下载脚，不再是 GPIO 0**），上电复位期间严禁外部强拉冲突电平。
  - `GPIO 54~57`：JTAG 调试口；`GPIO 58 / 59`：UART0 物理调试口。
  - **CoreBoard-1 J2 排针约束**：`GPIO 5~19` 被板载千兆以太网 PHY 占用未引出 J2；板载 `ES8311 + NS4150B` 固定占用 `GPIO 50~57`。
- **ADC1 量程与 API 铁律**：
  - ADC1 硬绑定 **`GPIO 42~49`**（不支持 GPIO Matrix），且**仅支持 `ADC_ATTEN_DB_0`（`0 ~ 2000 mV`）**。
  - 原始读数为 **17-bit 比较器向量** 且奇偶通道极性相反，必须调用 `adc_cali_create_scheme_line_fitting()` + `adc_cali_chan_raw_to_voltage()`，严禁使用 `driver/adc.h`、`ADC_ATTEN_DB_12` 或 `adc_cali_raw_to_voltage()`。
  - `VBAT_ADC`（`GPIO 42 / ADC1_CH0`）：`150kΩ / 100kΩ`（0.4× 分压，4.35V 对应 1.74V）。
  - `ADKEY_6`（`GPIO 43 / ADC1_CH1`）：原 `10kΩ` 上拉梯形网络入口对地并联 **`12kΩ (1%)`** 压入 `0 ~ 1.80V`（理论阶梯：`0 / 517 / 870 / 1164 / 1414 / 1613 mV`）。
  - `VREF_ADC`（Pin 63）必须就近接 `0.1µF` 对地电容。
- **TF 卡固定 IO MUX（SDMMC Slot 0，4-bit）**：
  - 锁死 Slot 0：`GPIO 20 (D0) / 21 (D1) / 22 (D2) / 23 (D3) / 24 (CLK) / 25 (CMD)`，内部 `VDDPST_SD` 托管供电（免外置上拉），未使用引脚严禁复用。
- **Deep-sleep 唤醒脚（`LP_GPIO`）**：
  - 仅 **`GPIO 0~7`** 支持 Deep-sleep 控制与唤醒；正式板 `KEY_WAKE` 固定 **`GPIO 2`**（`GPIO 0/1` 留空给可选 32.768kHz 晶振）。
- **双 USB 物理分离**：
  - `GPIO 33 (D-) / GPIO 34 (D+)`（Pin 46/47）为 **USB Serial/JTAG**；物理 Pin 44 (`USB_DP`) / Pin 45 (`USB_DM`) 为 **USB 2.0 HS OTG** 专用模拟脚，切勿与 `GPIO 44/45` 混淆。
- **功放使能脚**：`PA_EN` 必须外接 `10kΩ` 下拉电阻（正式板 `GPIO 17`，CoreBoard-1 ES8311 板载 `GPIO 57`）。

---

## 2. 双目标 GPIO 引脚对齐表（`components/bsp/include/`）

目标差异严格隔离在 `components/bsp/`（通过 `Kconfig.projbuild` 选择）：

| 功能信号 | CoreBoard-1 (`bsp_pins_s31_coreboard.h`) | MiniToo V1 正式板 (`bsp_pins_s31_minitoo.h`) | 约束说明 |
| :--- | :--- | :--- | :--- |
| **USB Serial/JTAG** | `GPIO 33 / 34` | `GPIO 33 / 34` | 免串口芯片一线烧录/调试 |
| **ST7735S LCD (SPI2)** | `CS=35, MOSI=38, SCK=39, DC=40, RST=0, BL=1 (ES8388模式NC)` | `CS=10, MOSI=11, SCK=12, DC=13, RST=14, BL=15` | 40MHz DMA 刷屏 |
| **TF 卡 (SDMMC Slot 0)** | `GPIO 20~25` (4-bit) | `GPIO 20~25` (4-bit, `CD=19`) | 固定 IO MUX |
| **共享 I2C (`driver/i2c_master.h`)** | ES8311: `SDA=51, SCL=50`<br>ES8388: `SDA=4, SCL=44` | `SDA=4, SCL=5` | `4.7kΩ` 上拉，挂载 Audio Codec + BQ25601 (`0x6B`) |
| **音频 I2S (`driver/i2s_std.h`)** | ES8311: `MCLK=52, SCLK=53, RX=54, LRCK=55, TX=56`<br>ES8388: `MCLK=45, SCLK=46, LRCK=47, TX=48, RX=49` | `MCLK=6, SCLK=7, LRCK=8, TX=9, RX=16` | 全双工同步时钟 |
| **功放使能 `PA_EN`** | ES8311: `GPIO 57` / ES8388: `GPIO 1` | `GPIO 17` | 外接 `10kΩ` 下拉 |
| **按键/摇杆/电量** | `VBAT=42 (CH0)`, `ADKEY=43 (CH1)`, `WAKE=2`, `JOY_SEL=3` | `VBAT=42 (CH0)`, `ADKEY=43 (CH1)`, `JOY_X=44 (CH2)`, `JOY_Y=45 (CH3)`, `WAKE=2`, `JOY_SEL=18` | ADC1 仅用 `0dB` |

---

## 3. 电源、功放与 S31NRV16 4 层 PCBA 红线

### 3.1 电源路径与双轨供电
- **BQ25601**（NVDC 路径管理，I2C `0x6B`，使用 `driver/i2c_master.h`）：`1.0µH`（$I_{\text{sat}} \ge 4\text{A}$）电感；限流 `500mA ~ 720mA`，配置 `VSYS` 稳态 `3.5V ~ 4.35V`。
- **SY8089AAAC (`3V3_DIG`)**：`2.2µH`（$I_{\text{sat}} \ge 2.5\text{A}$），保证 $\ge 600\text{mA}$ 裕量，主干走线 $\ge 30\text{mil}$、VDDA3/4 $\ge 20\text{mil}$。
- **SGM2019-3.3YN5G (`3V3_ANA`)**：专供 ES8388 `AVDD` 与咪头偏置，隔离无线射频与 40MHz SPI 刷屏噪声。
- **无电感电荷泵 5W 功放（CS5230E / LTK5313）**：`CPOUT/PVDD` 与 `VSYS` 入口配 `100µF/10V` 低 ESR 钽电容 + `22µF/16V` MLCC；飞跨电容 `2.2~4.7µF/16V`；严格执行静音初始化 → `≥50ms` → 拉高 `PA_EN`。

### 3.2 ESP32-S31NRV16 裸片 PCBA 5 条布板 norm
1. **单面主 IC 贴装**：QFN-80（$8 \times 8\text{mm}$，0.35mm 间距，0201 射频/时钟器件），主控、Flash、ES8388、BQ25601 与功放集中同面贴片，模拟区与 5W 功放区物理拉开。
2. **40MHz 晶振串联电感**：`XTAL_P` 紧靠芯片串接 **24 nH（0201）电感**；晶振距芯片引脚 $\ge 1.7\text{mm}$，时钟线禁打过孔且周围密排地孔包地。
3. **$50\ \Omega$ 射频与参考层挖空**：ANT 端（Pin 1）放 **CLCCL**（0201），近 IPEX 座加 **CLC**；4 层板 RF 走线正下方 **L2 铜皮挖空，改以 L3 作为参考地平面**。
4. **PSRAM & VREF 去耦**：严格放置片内 1.8V PSRAM `VDD_LDO_1P8` / `VDD_PSRAM_1P8` 去耦；`VREF_ADC`（Pin 63）就近 `0.1µF` 对地电容。
5. **出厂自检与假板试装**：投板前用 1:1 假板验证 MiniToo 壳体零干涉；回板后用内置工程自检场景（长按 `KEY_WAKE_OK >= 1.2s` 进入 `app_selftest`）核验 6 键 ADKEY 窗口、VBAT 电压、`I2S_RX` Ref 峰值与屏幕背光。
