#!/usr/bin/env python3
"""Compile & run V5 Jellyfish + Sealed Flame native C simulator; build PNG sheets + GIFs."""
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


def build_sheet(tiles, out_path: Path):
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
    sheet.save(out_path)
    print(f"Saved sheet: {out_path}")


def build_gif(bin_path: Path, gif_path: Path):
    data = bin_path.read_bytes()
    fb = 480 * 480 * 2
    n = len(data) // fb
    frames = [rgb565_to_img(data[i * fb : (i + 1) * fb]).resize((240, 240), Image.Resampling.BILINEAR)
              for i in range(n)]
    frames[0].save(gif_path, save_all=True, append_images=frames[1:], duration=80, loop=0, optimize=True)
    bin_path.unlink(missing_ok=True)
    print(f"Saved GIF ({n} frames): {gif_path}")


def main():
    wsl_root = win_to_wsl(ROOT)
    bin_path = f"{wsl_root}/tools/sim_out/sim_v5"
    cmd = (
        f"gcc -O2 -Wall -Wextra -Werror "
        f"-I{wsl_root}/tools/sim_stubs "
        f"-I{wsl_root}/firmware/main/board_hal "
        f"-I{wsl_root}/firmware/main/settings_nvs "
        f"-I{wsl_root}/firmware/main/prism_player "
        f"{wsl_root}/tools/sim_v5.c "
        f"{wsl_root}/firmware/main/prism_player/jellyfish.c "
        f"{wsl_root}/firmware/main/prism_player/flame.c "
        f"{wsl_root}/firmware/main/prism_player/ondevice_ui.c "
        f"{wsl_root}/firmware/main/prism_player/gfx.c "
        f"-lm -o {bin_path} && {bin_path} {wsl_root}/tools/sim_out"
    )
    print("Compiling & running V5 Jellyfish + Flame simulator via WSL gcc...")
    subprocess.run(["wsl", "-d", "Ubuntu", "--", "bash", "-lc", cmd], check=True)

    build_sheet([
        ("1. Abyssal Jellyfish (Serene Drift)", OUT / "jelly_1_calm.raw"),
        ("2. Desk Tap Startle + Spore Burst",   OUT / "jelly_2_startle.raw"),
        ("3. Golden Aurelia (Music Curious)",   OUT / "jelly_3_gold.raw"),
        ("4. Sakura Bioluminescence + Breeze",  OUT / "jelly_4_sakura.raw"),
    ], OUT / "jellyfish_sheet.png")
    build_gif(OUT / "jelly_frames.bin", OUT / "jellyfish_demo.gif")

    build_sheet([
        ("1. Sealed Amber Fire (Floating)",     OUT / "flame_1_burn.raw"),
        ("2. Gentle Blow (Wind-Bent + Sparks)", OUT / "flame_2_blow.raw"),
        ("3. Blown Out (Curling Smoke + Ember)",OUT / "flame_3_smoke.raw"),
        ("4. Spirit Cyan Mystical Flame",       OUT / "flame_4_cyan.raw"),
    ], OUT / "flame_sheet.png")
    build_gif(OUT / "flame_frames.bin", OUT / "flame_demo.gif")

    build_sheet([
        ("1. Exhibit Picker (Live Jellyfish)",  OUT / "ui_1_picker_jelly.raw"),
        ("2. Exhibit Picker (Live Flame)",      OUT / "ui_2_picker_flame.raw"),
        ("3. Quick Settings (Zero-Web Menu)",   OUT / "ui_3_settings.raw"),
        ("4. Upgraded Smooth Vector Clock",     OUT / "ui_4_clock.raw"),
    ], OUT / "ui_sheet.png")


if __name__ == "__main__":
    main()
