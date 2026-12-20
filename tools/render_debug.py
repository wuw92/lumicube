#!/usr/bin/env python3
"""
Compile firmware/main/prism_player/gfx.c natively (via gcc or WSL Ubuntu gcc)
and render a 3x3 visual debug contact sheet of all LumiCube scenes & overlays.
"""
import os
import pathlib
import shutil
import subprocess
import sys
from PIL import Image

ROOT = pathlib.Path(__file__).resolve().parent.parent
OUT_DIR = ROOT / "tools" / "sim_out"
OUT_DIR.mkdir(parents=True, exist_ok=True)


def to_wsl_path(p: pathlib.Path) -> str:
    s = str(p.resolve())
    if len(s) >= 2 and s[1] == ":":
        return f"/mnt/{s[0].lower()}{s[2:].replace(os.sep, '/')}"
    return s.replace(os.sep, "/")


def main() -> None:
    src_sim = ROOT / "tools" / "sim_render.c"
    src_gfx = ROOT / "firmware" / "main" / "prism_player" / "gfx.c"
    inc_stubs = ROOT / "tools" / "sim_stubs"
    inc_hal = ROOT / "firmware" / "main" / "board_hal"
    inc_gfx = ROOT / "firmware" / "main" / "prism_player"

    gcc = shutil.which("gcc")
    if gcc:
        bin_path = OUT_DIR / ("sim_render.exe" if os.name == "nt" else "sim_render")
        cmd = [
            gcc, "-O2", "-Wall", "-Wextra", "-Werror",
            f"-I{inc_stubs}", f"-I{inc_hal}", f"-I{inc_gfx}",
            str(src_sim), str(src_gfx), "-lm", "-o", str(bin_path),
        ]
        subprocess.run(cmd, check=True)
        subprocess.run([str(bin_path), str(OUT_DIR)], check=True)
    else:
        bin_wsl = "/tmp/lumicube_sim_render"
        out_wsl = to_wsl_path(OUT_DIR)
        sh_cmd = (
            f"gcc -O2 -Wall -Wextra -Werror "
            f"-I'{to_wsl_path(inc_stubs)}' -I'{to_wsl_path(inc_hal)}' -I'{to_wsl_path(inc_gfx)}' "
            f"'{to_wsl_path(src_sim)}' '{to_wsl_path(src_gfx)}' -lm -o '{bin_wsl}' && "
            f"'{bin_wsl}' '{out_wsl}'"
        )
        subprocess.run(["wsl", "-d", "Ubuntu", "--", "bash", "-c", sh_cmd], check=True)

    ppms = sorted(OUT_DIR.glob("*.ppm"))
    if not ppms:
        sys.exit("No rendered frames found")

    imgs = []
    for p in ppms:
        im = Image.open(p)
        png = p.with_suffix(".png")
        im.save(png)
        p.unlink()
        imgs.append(im)

    cols = 3
    rows = (len(imgs) + cols - 1) // cols
    cell = 480
    pad = 12
    sheet = Image.new("RGB", (cols * cell + (cols + 1) * pad, rows * cell + (rows + 1) * pad), (28, 32, 42))
    for i, im in enumerate(imgs):
        r, c = divmod(i, cols)
        sheet.paste(im, (pad + c * (cell + pad), pad + r * (cell + pad)))

    sheet_path = OUT_DIR / "contact_sheet.png"
    sheet.save(sheet_path)
    print(f"Rendered {len(imgs)} scenes -> {sheet_path}")


if __name__ == "__main__":
    main()
