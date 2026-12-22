#!/usr/bin/env python3
"""Run the native control and microphone tests, then render V5 sheets and GIFs."""
import os
import subprocess
from pathlib import Path
from PIL import Image, ImageDraw

ROOT = Path(__file__).resolve().parent.parent
OUT = ROOT / "tools" / "sim_out"
OUT.mkdir(parents=True, exist_ok=True)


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
    rows = (len(tiles) + 1) // 2
    sheet = Image.new("RGB", (980, 12 + rows * 504), (12, 16, 24))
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


def run_native(name, sources, *args):
    runner = ["wsl", "-d", "Ubuntu", "--"] if os.name == "nt" else []
    exe = f"tools/sim_out/{name}"
    cmd = [
        "env", "TMPDIR=tools/sim_out", "gcc", "-O2", "-Wall", "-Wextra", "-Werror",
        "-Itools/sim_stubs", "-Ifirmware/main/board_hal", "-Ifirmware/main/settings_nvs",
        "-Ifirmware/main/prism_player", f"tools/{name}.c", "firmware/main/prism_player/gfx.c",
        *(f"firmware/main/{source}.c" for source in sources), "-lm", "-o", exe,
    ]
    subprocess.run(runner + cmd, cwd=ROOT, check=True)
    subprocess.run(runner + [exe, *args], cwd=ROOT, check=True)


def main():
    run_native("test_controls", ["prism_player/ondevice_ui"])
    run_native("test_blow", ["board_hal/mic_analysis", "prism_player/flame"])
    run_native("sim_v5", ["prism_player/jellyfish", "prism_player/flame", "prism_player/ondevice_ui"],
               "tools/sim_out")

    build_sheet([
        ("1. Abyssal Jellyfish (Serene Drift)", OUT / "jelly_1_calm.raw"),
        ("2. Desk Tap Startle + Spore Burst",   OUT / "jelly_2_startle.raw"),
        ("3. Golden Aurelia (Music Curious)",   OUT / "jelly_3_gold.raw"),
        ("4. Sakura Bioluminescence + Breeze",  OUT / "jelly_4_sakura.raw"),
    ], OUT / "jellyfish_sheet.png")
    build_gif(OUT / "jelly_frames.bin", OUT / "jellyfish_demo.gif")

    build_sheet([
        ("1. Amber 3D Helical Fire Vortex",        OUT / "flame_1_amber.raw"),
        ("2. Wind-Bent 3D Draft + Spark Shear",    OUT / "flame_2_draft.raw"),
        ("3. Blown-Out 3D Smoke + Fresnel Ember",  OUT / "flame_3_smoke.raw"),
        ("4. Spirit Cyan 3D Vortex",               OUT / "flame_4_cyan.raw"),
        ("5. Amethyst 3D Vortex",                  OUT / "flame_5_amethyst.raw"),
        ("6. Converging 3D Spark Re-Ignition",     OUT / "flame_6_ignite.raw"),
    ], OUT / "flame_sheet.png")
    build_gif(OUT / "flame_frames.bin", OUT / "flame_demo.gif")

    build_sheet([
        ("1. KEY3: Jellyfish",                  OUT / "ui_1_jelly.raw"),
        ("2. KEY3: Sealed Flame",               OUT / "ui_2_flame.raw"),
        ("3. Quick Settings (Zero-Web Menu)",   OUT / "ui_3_settings.raw"),
        ("4. Upgraded Smooth Vector Clock",     OUT / "ui_4_clock.raw"),
    ], OUT / "ui_sheet.png")


if __name__ == "__main__":
    main()
