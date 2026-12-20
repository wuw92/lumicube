#!/usr/bin/env python3
"""Compile & run HoloCore native C simulator, build 2x2 contact sheet PNG + animated GIF."""
import os
import subprocess
from pathlib import Path
from PIL import Image, ImageDraw

ROOT = Path(__file__).resolve().parent.parent
OUT = ROOT / "tools" / "sim_out"
OUT.mkdir(parents=True, exist_ok=True)


def win_to_wsl(p: Path) -> str:
    s = str(p).replace("\\", "/")
    return f"/mnt/{s[0].lower()}{s[2:]}"


def rgb565_to_img(raw: bytes, w=480, h=480) -> Image.Image:
    rgb = bytearray(w * h * 3)
    j = 0
    for i in range(0, len(raw), 2):
        px = raw[i] | (raw[i + 1] << 8)
        rgb[j]     = ((px >> 11) & 0x1F) * 255 // 31
        rgb[j + 1] = ((px >> 5) & 0x3F) * 255 // 63
        rgb[j + 2] = (px & 0x1F) * 255 // 31
        j += 3
    return Image.frombytes("RGB", (w, h), bytes(rgb))


def main():
    wsl_root = win_to_wsl(ROOT)
    bin_path = f"{wsl_root}/tools/sim_out/sim_holocore"
    cmd = (
        f"gcc -O2 -Wall -Wextra -Werror "
        f"-I{wsl_root}/tools/sim_stubs "
        f"-I{wsl_root}/firmware/main/board_hal "
        f"-I{wsl_root}/firmware/main/settings_nvs "
        f"-I{wsl_root}/firmware/main/prism_player "
        f"{wsl_root}/tools/sim_holocore.c "
        f"{wsl_root}/firmware/main/prism_player/holocore.c "
        f"{wsl_root}/firmware/main/prism_player/gfx.c "
        f"-lm -o {bin_path} && {bin_path} {wsl_root}/tools/sim_out"
    )
    print("Compiling & running HoloCore simulator via WSL gcc...")
    subprocess.run(["wsl", "-d", "Ubuntu", "--", "bash", "-lc", cmd], check=True)

    # Build 2x2 contact sheet
    tiles = [
        ("1. Calm Breathing (Cyan)",      OUT / "holo_1_calm.raw"),
        ("2. Left Voice + Clap Ripple",   OUT / "holo_2_clap.raw"),
        ("3. IMU Shake Slosh (Violet)",   OUT / "holo_3_imu.raw"),
        ("4. Webhook Signal (Amber)",     OUT / "holo_4_signal.raw"),
    ]
    sheet = Image.new("RGB", (980, 1020), (12, 16, 24))
    draw = ImageDraw.Draw(sheet)
    for idx, (label, p) in enumerate(tiles):
        im = rgb565_to_img(p.read_bytes())
        r, c = divmod(idx, 2)
        x = 8 + c * 484
        y = 8 + r * 504
        sheet.paste(im, (x, y))
        draw.rectangle([x, y + 480, x + 480, y + 500], fill=(18, 24, 34))
        draw.text((x + 10, y + 484), label, fill=(210, 230, 255))
        p.unlink(missing_ok=True)
    sheet_path = OUT / "holocore_sheet.png"
    sheet.save(sheet_path)
    print(f"Saved contact sheet: {sheet_path}")

    # Build animated GIF (240x240 @ 12.5fps)
    fbin = OUT / "holocore_frames.bin"
    data = fbin.read_bytes()
    frame_bytes = 480 * 480 * 2
    n_frames = len(data) // frame_bytes
    gif_frames = []
    for i in range(n_frames):
        im = rgb565_to_img(data[i * frame_bytes : (i + 1) * frame_bytes])
        gif_frames.append(im.resize((240, 240), Image.Resampling.BILINEAR))
    gif_path = OUT / "holocore_demo.gif"
    gif_frames[0].save(
        gif_path,
        save_all=True,
        append_images=gif_frames[1:],
        duration=80,
        loop=0,
        optimize=True,
    )
    fbin.unlink(missing_ok=True)
    print(f"Saved animated GIF ({n_frames} frames): {gif_path}")


if __name__ == "__main__":
    main()
