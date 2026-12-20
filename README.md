# LumiCube

开源 40×40×40mm NPBS 分光棱镜全息放映机固件，基于 **ESP-IDF v5.4.1**，适配 **Waveshare ESP32-S3-Touch-AMOLED-2.16**（480×480 AMOLED + 8 MB PSRAM + 16 MB Flash）。

- **网页一键安装器**：https://wuw92.github.io/lumicube/（Chrome / Edge WebSerial，免装环境）
- **功能与使用指南**：[`docs/GUIDE.md`](docs/GUIDE.md)

---

## 核心特性（V1）

- **16 MB Flash 大容量分区**：单 App 分区（3.0 MB）+ **~12.94 MB** 内部 FATFS 存储（`firmware/partitions.csv`），优先挂载 microSD 卡，未插卡自动使用内部大分区。
- **`.prism` v1 流畅播放引擎**：基于 `espressif/esp_new_jpeg` 与 PSRAM 双缓冲，稳跑 480×480 @ 15–20 fps，支持单段循环、自动轮播、平滑淡入与断电记忆；无片源时内置纯黑底 3D 全息待机动画。
- **零开销棱镜光学模式 & 防误触**：CO5300 硬件 MADCTL 切换 **棱镜·按键侧 / 棱镜·USB侧 / 直视模式**；棱镜模式自动锁定触控，直视模式支持左右滑换片与单击呼出状态浮层。
- **真电源管理（AXP2101 + PCF85063 RTC）**：长按 `PWR` 2 秒真软关机断电、低电量自动保护、定时息屏（支持 Wi-Fi 连接后 NTP 自动校时）。
- **Wi-Fi 网页一站式控制台（内置纯前端素材转换器）**：纯播放默认关闭 Wi-Fi 省电；开启后支持 STA + AP 回退（`LumiCube-XXXX` / `192.168.4.1` Captive Portal）与 `http://lumicube.local`，网页内可直接上传 `.prism` 或拖入 **PNG/JPG/MP4** 实时套用棱镜动效并编码上传播放。

---

## 按键与交互

| 操作 | 功能 |
| --- | --- |
| **KEY3（GPIO18）短按** | 切换下一段片源 |
| **KEY3 长按 1 秒** | 循环切换 **棱镜·按键侧 / 棱镜·USB侧 / 直视模式** |
| **BOOT（GPIO0）短按** | 循环切换亮度（夜间 / 低 / 中 / 高） |
| **BOOT 长按 1.5 秒** | 开启 / 关闭 **Wi-Fi 管理模式** |
| **PWR 短按** | 显示 / 隐藏状态浮层（电量、片名、IP、定时息屏，3 秒自动消失） |
| **PWR 长按 2 秒** | **AXP2101 真软关机**（屏幕提示后断电） |
| **QMI8658 轻敲桌面/顶部** | 单击切换下一段片源（可在网页调灵敏度或关闭） |
| **CST9220 触控（直视模式）** | 左/右滑切换片源，单击呼出状态浮层 |

---

## 模块架构

源码入口见 [`firmware/main/`](firmware/main/)：

- `board_hal/`：CO5300 QSPI 显示、AXP2101 电源、CST9220 触控、QMI8658 IMU、PCF85063 RTC、按键驱动
- `storage_mgr/`：microSD / 内部 12.94 MB FATFS 统一存储抽象与流式上传校验
- `prism_player/`：`.prism` v1 解析、PSRAM 双缓冲解码播放与程序化待机/HUD 渲染
- `wifi_web/`：STA+AP 回退配网、Captive Portal DNS、mDNS、SNTP 校时、REST API 与 gzip 内嵌 Web UI（源页面 [`web/index.html`](web/index.html)）
- `settings_nvs/`：全部配置、Wi-Fi 凭证、上次播放片源与轮播禁用列表的 NVS 持久化

---

## 路线图

- **V1（已完成）**：12.9 MB 大存储（预装 2 段 `.prism` 全息演示片源）、`.prism` v1 流畅播放、硬件棱镜模式、真软关机、按键/敲击交互、Wi-Fi 管理与浏览器内置素材转换器、GitHub Pages 网页安装器。
- **V1.1 / V2（已完成）**：**Improv Wi-Fi over Serial** 刷后免切热点配网、安装页 **WebSerial 一键写入初始配置**、**全息悬浮时钟**与**全息霓虹留言板**渲染源（4 套全息主题配色）。
- **V3（已完成）**：ES8311 + `GPIO46` 功放微音效引擎（开机/切片/切模式/亮度/关机合成提示音，空闲断功放零底噪，支持静音）与 3 种 25fps 板端实时程序化全息动态光效（极光星环 / 3D 星尘漩涡 / 悬浮黑胶声波）。
- **V4（已完成）**：**HoloCore（悬浮声光引力核心）**——基于全双工 ES7210 双麦克风声场定向与响度、QMI8658 三轴惯性力场与 64 粒子 3D 弹簧阻尼物理引擎，并内置 `POST /api/signal` Webhook 环境信号信标。
- **V5（已完成）**：**《深海活水母》**（实时菲涅尔半透明伞盖 + 22 节 Verlet 触须物理 + 敲桌受惊逃逸）、**《被封印的微火》**（120×124 实时双通道热流体 + ES7210 吹气熄灭化 S 形青烟 + 敲桌打火重燃）、抗锯齿光滑矢量细体字、平滑转场与 **两键去网页化机内 UI**（双击 `KEY3` 实时预览切展品、长按 `KEY3` 机内快捷设置，`KEY3` 选 / `BOOT` 定）。
