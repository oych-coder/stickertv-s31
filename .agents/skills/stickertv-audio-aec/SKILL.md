---
name: stickertv-audio-aec
description: >-
  StickerTV-S31 asymmetric dual-core audio architecture, 4-mode mutex arbiter,
  Bluedroid A2DP/AVRCP lyrics speaker (Gate 1 on CoreBoard-1 ES8311),
  ES8388 dual-differential hardware AEC + ESP-SR AFE MR mode (Gate 2),
  hardware ASRC, and anti-pop PA_EN sequencing.
  Use when implementing components/audio_engine/*, bsp_audio.c / bsp_es8388.c,
  Bluedroid A2DP/AVRCP UTF-8 metadata, or ESP-SR WakeNet/MultiNet.
  Triggers for "audio_engine", "ES8311", "ES8388", "AEC", "ASRC", "A2DP", "AVRCP", "ESP-SR", "闸口1", "闸口2", "爆音".
---

# StickerTV-S31 非对称双核音频、蓝牙歌词与硬件 AEC 技能

本技能规范 `components/audio_engine/` 与 `components/bsp/src/bsp_audio.c` / `bsp_es8388.c` 的设计与双闸口真机验收。

---

## 1. 非对称双核硬绑核与四态互斥仲裁器

- **Core 1 硬绑核红线**：ESP32-S31 仅 **Core 1** 具备 **128-bit PIE/SIMD** 向量加速单元。`audio_task`（高优先级音频解码、硬件 ASRC、全双工 I2S、ESP-SR AFE `MR` / WakeNet / MultiNet）必须通过 `xTaskCreatePinnedToCore(..., 1)` 锁定 **Core 1**，与 Core 0 的 60fps 渲染、SDMMC 和 HTTP 完全隔离。
- **四态单活硬互斥**（保护 512KB 内部 HP SRAM 与 2.4GHz 射频吞吐，`components/audio_engine/include/audio_engine.h`）：
  1. `AUDIO_MODE_IDLE`：静音并拉低 `PA_EN`。
  2. `AUDIO_MODE_BT_SPEAKER`：开启 Bluedroid **A2DP Sink (SBC/AAC) + AVRCP** + 硬件 ASRC；**关闭 ESP-SR 与 Wi-Fi**。接取歌名与 UTF-8 蓝牙歌词送入 `ui_engine` 跑马灯渲染。
  3. `AUDIO_MODE_LOCAL_STORY`：关闭蓝牙与 Wi-Fi；解码内置 Flash / TF 卡 MP3 + `.lrc` 字幕，支持断点续播与硬件 ASRC。
  4. `AUDIO_MODE_VOICE_INTERACT`：关闭蓝牙与 Wi-Fi；锁定 16kHz 全双工 I2S + ES8388 硬件 AEC + ESP-SR AFE (`MR`) + 本地 WAV 录音；施加软件 DRC/限幅防止电荷泵功放削波破坏 AEC 收敛。
  5. `AUDIO_MODE_SUSPENDED_FOR_WIFI`：`lan_portal` 开启家长工作台 / OTA 时调用 `audio_engine_suspend_for_wifi()` 暂停所有蓝牙与语音，退出时调用 `audio_engine_resume_after_wifi()` 恢复。

---

## 2. 双闸口推进规范

### 闸口 1：`ESP32-S31-Function-CoreBoard-1` 板载 ES8311 + NS4150B（零飞线）
- 启用 `CONFIG_STICKERTV_TARGET_S31_COREBOARD=y` + `CONFIG_STICKERTV_AUDIO_CODEC_ES8311=y`（`GPIO 50~57`）。
- 使用新版 `driver/i2c_master.h` 与 `driver/i2s_std.h` 驱动 ES8311，严禁使用废弃的 `driver/i2c.h`、`driver/i2s.h` 或 ESP-ADF。
- 验证 Bluedroid A2DP Sink 音频流经 **硬件 ASRC** 自适应 44.1/48kHz 同步输出无卡顿，AVRCP 元数据/歌词稳定回调 UTF-8 中文文本并渲染至 `app_bt_speaker`。

### 闸口 2：外接 / 正式板 ES8388 双差分硬件 AEC + 硬件 ASRC
- 切换到 `CONFIG_STICKERTV_AUDIO_CODEC_ES8388=y`。
- **禁用 `espressif/esp_codec_dev` 黑盒**：必须使用自研精简寄存器驱动 `bsp_es8388.c`（基于 `driver/i2c_master.h`）：
  - `ADCCONTROL2 (0x0A) = 0xFC`（左路 `LIN1/RIN1` 接 Mic，右路 `LIN2/RIN2` 接功放差分回采 Ref）
  - `ADCCONTROL3 (0x0B) = 0x02`
  - **显式关闭内部 ADC ALC**，防止动态增益破坏 ESP-SR AFE 声学路径线性度。
- **防爆音上下电时序**：静音初始化 DAC → `vTaskDelay(>=50ms)` → 拉高 `PA_EN`；切采样率/休眠前先静音并拉低 `PA_EN`。
- **ESP-SR v2.6.x (`MR` 模式)**：左声道喂 Mic，右声道喂 Ref；满载播放下录制 `I2S_RX` 原始立体声 WAV，确认右声道 Ref 无平顶削波（稳压 `-3 dBFS ~ -6 dBFS`），并压测 `BT_SPEAKER <-> VOICE_INTERACT <-> SUSPENDED_FOR_WIFI` 反复切换无 SRAM 泄漏与重启。
