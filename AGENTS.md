# LumiCube Agent Guide

Target hardware: Waveshare `ESP32-S3-Touch-AMOLED-2.16` (480×480 AMOLED + 40×40×40mm NPBS beam-splitter glass prism), ESP-IDF v5.4.1.

## Context Pointers (Read Before Editing Matching Areas)

Read the matching section of [`docs/LESSONS_LEARNED.md`](docs/LESSONS_LEARNED.md) before changing code in any of these branches:

- **I2C/I2S sensors, audio codecs, mic DSP, PMU** → §一 硬件与传感器驱动; verify pins in [`firmware/main/board_hal/board_pins.h`](firmware/main/board_hal/board_pins.h).
- **Per-pixel C renderers, fluid/particle physics, memory layout** → §二 ESP32-S3 实时渲染与性能.
- **New exhibits, visual overlays, or prism physical interactions** → §三 40mm NPBS 棱镜光学与产品边界.
- **Physical button handling, on-device menus, or input state machines** → §四 物理按键与无网页交互.
- **Improv Serial, NVS/JSON settings, Web UI packaging, or CI installer** → §五 协议、配置与发布链路; keep settings JSON codec unified in [`firmware/main/settings_nvs/settings_nvs.c`](firmware/main/settings_nvs/settings_nvs.c).
- **Converting real-world videos/images into `.prism` clips** → §六 实拍视频制作 `.prism` 素材经验; match [`firmware/main/prism_player/prism_format.h`](firmware/main/prism_player/prism_format.h).

## Core Invariants

- **Pure-black glass optics**: Render `#000000` outer backgrounds with smooth anti-aliased vector text so real desk scenery passes cleanly through the NPBS prism; keep all prism-mode gestures flat-on-desk safe.
- **Tight ESP32-S3 hot loops**: Precompute nonlinear math into L1 lookup tables or per-frame 1D tables; place large framebuffers and fluid grids in PSRAM (`MALLOC_CAP_SPIRAM`).
- **Decoupled deterministic controls**: Sample buttons independently into a queue with immediate short/long semantics; keep Wi-Fi association outside the render loop.
- **Single source of truth**: Link authoritative code or headers from docs instead of duplicating pin maps, register tables, or volatile thresholds.

## Verification & Lesson Loop

1. **Web UI**: After any change to `web/index.html`, run `python tools\build_webui.py` to regenerate `firmware/main/wifi_web/web_ui_gz.h`.
2. **Host C tests & visual gate**: Before pushing firmware changes, run `python tools\render_v5.py` (WSL GCC `-O2 -Wall -Wextra -Werror`, covering `test_controls`, `test_blow`, and rendered contact sheets) and visually inspect every affected PNG in `tools\sim_out\`.
3. **CI gate**: Push to `main` and confirm both ESP-IDF v5.4.1 `build` and GitHub Pages `deploy` pass in [`.github/workflows/build.yml`](.github/workflows/build.yml).
4. **Distill new lessons**: Whenever a task uncovers a real-hardware quirk, performance bottleneck, optical artifact, or UX regression, record the durable root cause and invariant in [`docs/LESSONS_LEARNED.md`](docs/LESSONS_LEARNED.md) with a link to the authoritative code before completing the task.
