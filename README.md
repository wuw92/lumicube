# LumiCube

开源 40×40×40mm NPBS 分光棱镜全息放映机固件，基于 **ESP-IDF v5.4.1**，适配 **Waveshare ESP32-S3-Touch-AMOLED-2.16**（480×480 AMOLED + 8 MB PSRAM + 16 MB Flash）。

- **网页一键安装器**：https://wuw92.github.io/lumicube/（Chrome / Edge WebSerial，免装环境）
- **功能与使用指南**：[`docs/GUIDE.md`](docs/GUIDE.md)
- **工程经验与避坑指南**：[`docs/LESSONS_LEARNED.md`](docs/LESSONS_LEARNED.md)

---

## 核心特性

- **四款展品**：深海活水母（默认）、被封印的微火、`.prism` 片源放映、全息悬浮时钟。日常切换和设置无需联网。
- **16 MB Flash 大容量分区**：单 App 分区（3.0 MB）+ **~12.94 MB** 内部 FATFS 存储（`firmware/partitions.csv`），优先挂载 microSD 卡，未插卡自动使用内部大分区。
- **`.prism` v1 流畅播放引擎**：基于 `espressif/esp_new_jpeg` 与 PSRAM 双缓冲，稳跑 480×480 @ 15–20 fps，支持单段循环、自动轮播、平滑淡入与断电记忆；无片源时内置纯黑底 3D 全息待机动画。
- **零开销棱镜光学模式 & 防误触**：CO5300 硬件 MADCTL 切换 **棱镜·按键侧 / 棱镜·USB侧 / 直视模式**；棱镜模式自动锁定触控，直视模式支持左右滑换片与单击呼出状态浮层。
- **真电源管理（AXP2101 + PCF85063 RTC）**：长按 `PWR` 2 秒真软关机断电、低电量自动保护、定时息屏（支持 Wi-Fi 连接后 NTP 自动校时）。
- **Wi-Fi 网页一站式控制台（内置纯前端素材转换器）**：纯播放默认关闭 Wi-Fi 省电；开启后支持 STA + AP 回退（`LumiCube-XXXX` / `192.168.4.1` Captive Portal）与 `http://lumicube.local`，网页内可直接上传 `.prism` 或拖入 **PNG/JPG/MP4** 实时套用棱镜动效并编码上传播放。

---

## 按键与交互

| 操作 | 功能 |
| --- | --- |
| **KEY3（GPIO18）短按** | 循环切换展品，无需确认；设置中移到下一行 |
| **KEY3 长按 0.8 秒** | 打开或退出快捷设置：亮度、棱镜朝向、音效、敲击响应、Wi-Fi。退出或闲置 8 秒自动保存 |
| **BOOT（GPIO0）短按** | 水母换色并受惊、微火重燃或换色、放映下一段、时钟换色；设置中更改当前项 |
| **BOOT 长按 1.5 秒** | 开启 / 关闭 **Wi-Fi 管理模式** |
| **PWR 短按** | 显示 / 隐藏状态（3 秒自动消失）；设置中保存退出 |
| **PWR 长按 2 秒** | **AXP2101 真软关机**（屏幕提示后断电） |
| **QMI8658 轻敲底座** | 惊动水母、重新点火或播放下一段 |
| **ES7210 双麦** | 朝按键侧麦克风吹气，使火焰倾斜、熄灭并化作青烟 |
| **CST9220 触控（直视模式）** | 放映时左右滑动换片，单击呼出状态浮层 |

---

## 模块架构

源码入口见 [`firmware/main/`](firmware/main/)：

- `board_hal/`：CO5300 显示、AXP2101 电源、CST9220 触控、QMI8658 IMU、PCF85063 RTC、按键、ES7210 双麦与 ES8311 音效
- `storage_mgr/`：microSD / 内部 12.94 MB FATFS 统一存储抽象与流式上传校验
- `prism_player/`：`.prism` v1 解析、PSRAM 双缓冲解码、展品与[机身交互](firmware/main/prism_player/ondevice_ui.c)
- `wifi_web/`：STA+AP 回退配网、Captive Portal DNS、mDNS、SNTP 校时、REST API 与 gzip 内嵌 Web UI（源页面 [`web/index.html`](web/index.html)）
- `settings_nvs/`：全部配置、Wi-Fi 凭证、上次播放片源与轮播禁用列表的 NVS 持久化

## 本地验证

修改网页后运行 `python tools/build_webui.py` 重建嵌入资源。运行 `python tools/render_v5.py` 测试按键、快捷设置与合成音频，并在 `tools/sim_out/` 生成预览图。需 Python、Pillow 及 GCC（Windows 使用 WSL Ubuntu）。合成音频不能代替实机麦克风测试。
