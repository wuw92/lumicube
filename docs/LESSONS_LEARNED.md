# LumiCube 工程经验与避坑指南

本文沉淀 LumiCube 从 V1 到 V5 在 **Waveshare ESP32-S3-Touch-AMOLED-2.16 + 40mm NPBS 棱镜** 真机开发与实测中踩过的典型坑位与稳定原则。具体寄存器表、引脚、参数阈值以链接的权威代码为单一事实来源，不在文档中重复抄写易变实现细节。

---

## 一、硬件与传感器驱动

1. **绝不凭记忆手写编解码芯片寄存器，必须核对官方 BSP / 原理图**
   - **踩坑**：ES7210 的 `REG 0x01` 是 `CLOCK_OFF`（写 `0x3F` 是**关闭**全部 ADC 时钟，写 `0x00` 才是开启）；且 4.096 MHz MCLK / 16 kHz 采样率需要同时打开 `doubler` 与 `dll_bypass`（`0x02 = 0xC1`）、快充 VMID（`0x40 = 0xC3`）与完整偏置电压（`0x41 = 0x77`）。漏开时钟会导致录音全为 0 且没有任何 I2C 报错。
   - **原则**：初始化序列以官方驱动为准，并在启动前若干帧打印一次 L/R 峰值用于快速确认链路有信号。
   - **权威代码**：[`firmware/main/board_hal/audio_sfx.c`](../firmware/main/board_hal/audio_sfx.c)

2. **信号检测算法必须匹配真实传感器的物理频响，并在“防误触”与“易触发”之间找到实机甜点**
   - **踩坑**：
     1. ES7210 开启硬件高通滤波（衰减 `< 120 Hz`）且 MEMS 麦低频自然滚降，用 66 Hz 纯正弦波调出的低频门限导致真机吹气完全无响应；
     2. 放开宽频门限后，门槛过低（~150 ms）易被日常谈话/底噪误触；
     3. 反手把门槛拉到“同时要求高 `hiss` 且高 `low` + `480 RMS` + 断气 3 倍速泄放”后，实机隔着 40mm 棱镜自然吹气又变得极难吹灭。
   - **原则**：接受**中距宽频气声 OR 近距风振**双通道进入积分，持续时间标定在 **~180–260 ms**（按吹气强度自适应加速，断气缓降容忍自然气流抖动），同时通过主机测试验证人声、风扇、拍手、短吹与高底噪零误触发。
   - **权威代码**：[`firmware/main/board_hal/mic_analysis.c`](../firmware/main/board_hal/mic_analysis.c) · [`tools/test_blow.c`](../tools/test_blow.c)

3. **电源管理与引脚定义统一查证**
   - AXP2101 长按软关机需使用硬件 IRQ 时序位域，而非粗糙轮询；ES8311 空闲必须拉低 `GPIO46` 关闭功放消除底噪。
   - **权威代码**：[`firmware/main/board_hal/board_pins.h`](../firmware/main/board_hal/board_pins.h) · [`firmware/main/board_hal/pmu_axp2101.c`](../firmware/main/board_hal/pmu_axp2101.c)

---

## 二、ESP32-S3 实时渲染与性能

1. **严禁在逐像素内循环调用软件浮点超越函数（`powf` / `expf` / `asinf` / `sinf` / `cosf` / `sqrtf`）**
   - **踩坑**：水母伞盖约 3 万像素 × 15 次 libm 超越函数，在 240 MHz ESP32-S3 上单帧飙到 **>500 ms（< 2 fps）**，连带把主循环里的按键轮询完全卡死。
   - **原则**：
     - 静态非线性函数（穹顶轮廓、菲涅尔曲线、径向肋条、`exp(-x)`、`sqrt`、`sin`）启动时预计算为 **256 项 L1 查表**；
     - 2D 网格涡流（如热流体火焰）每帧在循环外预计算 **1D 三角表**（数万次 `sinf/cosf` 降为百余次）；
     - 抗锯齿线段优先用**平方距离 `d2`** 避免 `sqrtf`，热路径 RGB565 累加直接内联到行指针。
   - **权威代码**：[`firmware/main/prism_player/jellyfish.c`](../firmware/main/prism_player/jellyfish.c) · [`firmware/main/prism_player/flame.c`](../firmware/main/prism_player/flame.c) · [`firmware/main/prism_player/gfx.c`](../firmware/main/prism_player/gfx.c)

2. **大状态缓冲放 PSRAM，保护内部 DRAM**
   - 流体模拟网格（数百 KB）与双缓冲帧缓存统一从 PSRAM（`MALLOC_CAP_SPIRAM`）分配，为 Wi-Fi / HTTP / I2S DMA / QSPI DMA 留足内部 SRAM。
   - **权威代码**：[`firmware/main/main.c`](../firmware/main/main.c)

3. **宿主机原生 C 渲染 + 视觉自检前置，不拿 CI 或真机当第一轮调试器**
   - 用宿主机 GCC（`-O2 -Wall -Wextra -Werror`）直接编译固件 C 渲染文件与纯逻辑单测，1 秒出图并肉眼检查边界裁切、色带、纯黑底与 UI 对齐，通过后再推 CI 编译 ESP-IDF。
   - **权威工具**：[`tools/render_v5.py`](../tools/render_v5.py)

---

## 三、40mm NPBS 棱镜光学与产品边界

1. **把棱镜当“透明标本盒”，不要当“缩小版电脑屏幕”**
   - NPBS 分光棱镜中 **纯黑 `#000000` 才是完全隐形的透明玻璃**；任何深灰/半透明矩形底板在玻璃里都会显出廉价的发光方框。
   - 放大 4–10 倍的 8×8 点阵字在 480×480 AMOLED 棱镜里极具“Demo 廉价感”；机内文字统一使用**抗锯齿光滑矢量细体**。
   - **真 3D 光学法则（避免“扁平 2D 贴纸感”）**：实机验证表明，在火焰等发光体正中贴 2D 卡通五官、或使用均匀实心亮色块/扁平水平大圆环，会让大脑瞬间判定为 2D 贴纸。真正能在 40mm 玻璃里立起来的三大光学抓手是：**① 暗心亮边菲涅尔半透（中心近黑透出真实桌面）；② 严格的前后景 3D 深度排序与遮挡（`z < 0` 降亮画在主体后、`z >= 0` 提亮画在主体前）；③ 3D 透视旋转轨道**。
   - **权威代码**：[`firmware/main/prism_player/jellyfish.c`](../firmware/main/prism_player/jellyfish.c) · [`firmware/main/prism_player/flame.c`](../firmware/main/prism_player/flame.c)
   - **片源默认手动切换**：不同风格的 `.prism` 片段强行定时轮播观感割裂，新设备默认单段循环（`carousel_enabled = false`），由用户通过按键或轻敲手动换片。

2. **交互设计必须服从棱镜的真实物理约束**
   - **踩坑**：曾设想“翻转 180° / 剧烈摇晃”切模式，但 40mm 实心玻璃块平放在水平 AMOLED 上，翻转或猛摇既会让玻璃滑落磕损，又立刻破坏 45° 观察几何。
   - **原则**：棱镜模式下只采用**底座平放桌面、无跌落风险**的自然互动（吹气、轻敲底座/桌面、实体键）。

---

## 四、物理按键与无网页交互

1. **不要在高频切项按键上叠加双击检测**
   - **踩坑**：在 `KEY3` 上加 320 ms 双击窗口后，每次单击都有 320 ms 迟滞，且连续快按切展品会被合并成双击，反而把菜单直接关闭，造成“切到最后卡住/设置不能操作”的体感。
   - **原则**：每个实体键只做**短按 / 长按**两种确定语义；短按立即响应，零延迟。

2. **GPIO 按键采样必须与渲染/联网解耦**
   - **踩坑**：渲染帧或 Wi-Fi 阻塞主循环时直接丢按键事件。
   - **原则**：独立高频率采样任务 + 有界事件队列 + 纯逻辑状态机，Wi-Fi 关联移出渲染循环，并用主机端 C 单测覆盖快按、消抖、长按、展品与菜单回绕。
   - **权威代码**：[`firmware/main/board_hal/button_state.h`](../firmware/main/board_hal/button_state.h) · [`firmware/main/board_hal/buttons.c`](../firmware/main/board_hal/buttons.c) · [`firmware/main/prism_player/ondevice_ui.c`](../firmware/main/prism_player/ondevice_ui.c) · [`tools/test_controls.c`](../tools/test_controls.c)

3. **日常零网页依赖**
   - 高频动作（切展品、换色/切片段、调亮度、切棱镜方向、开关音效/敲击/Wi-Fi）全部收敛到机内两键闭环；网页只作为低频的素材上传/转码与配网入口。

---

## 五、协议、配置与发布链路

1. **优先修好标准协议，不叠重复表单**
   - `esp-web-tools` 原生支持 **Improv Wi-Fi Serial**（含扫描下拉与配完直达设备页）。串口发包必须加**前导 `\n`** 与 ESP-IDF 日志隔离，并在 `IMPROV_CMD_SCAN` 返回真实扫描结果，即可省去整套重复的自定义 WebSerial 配置表单。
   - 若未来确需自定义行协议，前端串口读取必须**严格按 `\n` 完整行缓冲后再解析**，避免 USB FS 64 字节分包触发截断 JSON。
   - **权威代码**：[`firmware/main/wifi_web/serial_prov.c`](../firmware/main/wifi_web/serial_prov.c)

2. **单一事实来源（Single Source of Truth）**
   - 设置的 NVS 字段与 JSON 编解码收敛到 `settings_nvs_to_json()` / `settings_nvs_apply_json()`；演进场景列表时保留已落盘枚举 ID 稳定并对越界旧值做安全回退；安装器版本号随主版本同步更新。
   - **权威代码**：[`firmware/main/settings_nvs/settings_nvs.c`](../firmware/main/settings_nvs/settings_nvs.c) · [`tools/make_installer.py`](../tools/make_installer.py) · [`.github/workflows/build.yml`](../.github/workflows/build.yml)

---

## 六、实拍视频制作 `.prism` 棱镜素材

1. **先检查 HDR / 色彩空间**：现代手机实拍常为 10-bit HLG / BT.2020 HDR，直接解码转 JPEG 会严重发灰偏色，必须先做色调映射（`zscale + tonemap=hable`）回 BT.709 SDR。
2. **高质量抠像 + 防闪烁 + 去色溢**：使用 `BiRefNet` 等毛发友好模型抠除杂乱现实背景，配合最大连通域去噪、运动感知 3 帧时序平滑与边缘去色溢（消除地板/墙面镶边）。
3. **真 3D 深度重制（避免剪纸感）**：
   - **踩坑**：高俯拍（60°）平躺镜头 + 室内均匀漫射平光 + 底部扁平发光大圆环，在棱镜里会产生严重透视冲突并显得扁平。
   - **原则**：优先挑选 **3/4 立体姿态且主体 100% 无裁切** 的片段；引入单目深度估计（`Depth Anything V2`）估计表面法线，做**棚拍级 3D 明暗塑形 + 菲涅尔逆光轮廓光**、**2.5D 深度视差椭圆微旋运镜**，并用**前后景真实遮挡的 3D 环绕光尘**替代扁平底座环；外圈按 16×16 JPEG MCU 对齐严格清零至纯 `#000000`。
4. **严格二进制与光学自检**：确认 34 字节头与 `<II` 索引表对齐 [`prism_format.h`](../firmware/main/prism_player/prism_format.h)，全部帧为基线 `SOF0` 4:2:0 JPEG，四角像素为纯 `0`，并抽帧拼 9 宫格肉眼验收后再上传。
