#!/usr/bin/env python3
"""Package ESP-IDF build outputs into an esp-web-tools static site (installer/dist)."""

from __future__ import annotations

import argparse
import json
import shutil
import subprocess
import sys
from pathlib import Path


def main() -> int:
    ap = argparse.ArgumentParser(description="Build esp-web-tools installer dist")
    ap.add_argument("--build-dir", default="firmware/build", help="ESP-IDF build directory")
    ap.add_argument("--out-dir", default="installer/dist", help="Output static site directory")
    ap.add_argument("--template", default="installer/index.html", help="HTML template path")
    ap.add_argument("--version", default="v1", help="Firmware version label")
    args = ap.parse_args()

    build_dir = Path(args.build_dir).resolve()
    out_dir = Path(args.out_dir).resolve()
    template = Path(args.template).resolve()

    flasher_args_path = build_dir / "flasher_args.json"
    if not flasher_args_path.is_file():
        print(f"ERROR: {flasher_args_path} not found. Run idf.py build first.", file=sys.stderr)
        return 1

    flasher_args = json.loads(flasher_args_path.read_text(encoding="utf-8"))
    flash_files: dict[str, str] = flasher_args.get("flash_files", {})
    if not flash_files:
        print("ERROR: flash_files empty in flasher_args.json", file=sys.stderr)
        return 1

    if out_dir.exists():
        shutil.rmtree(out_dir)
    bins_dir = out_dir / "bins"
    bins_dir.mkdir(parents=True, exist_ok=True)

    parts = []
    merge_cmd = [
        sys.executable,
        "-m",
        "esptool",
        "--chip",
        "esp32s3",
        "merge_bin",
        "-o",
        str(out_dir / "merged-firmware.bin"),
    ]
    flash_settings = flasher_args.get("flash_settings", {})
    if "flash_mode" in flash_settings:
        merge_cmd += ["--flash_mode", flash_settings["flash_mode"]]
    if "flash_freq" in flash_settings:
        merge_cmd += ["--flash_freq", flash_settings["flash_freq"]]
    if "flash_size" in flash_settings:
        merge_cmd += ["--flash_size", flash_settings["flash_size"]]

    for offset_str, rel_path in sorted(flash_files.items(), key=lambda kv: int(kv[0], 0)):
        src = build_dir / rel_path
        if not src.is_file():
            print(f"ERROR: missing flash image {src}", file=sys.stderr)
            return 1
        dst_name = src.name
        shutil.copy2(src, bins_dir / dst_name)
        offset = int(offset_str, 0)
        parts.append({"path": f"bins/{dst_name}", "offset": offset})
        merge_cmd += [offset_str, str(src)]

    print("Running:", " ".join(merge_cmd))
    subprocess.run(merge_cmd, check=True)

    manifest = {
        "name": "LumiCube V1",
        "version": args.version,
        "new_install_prompt_erase": True,
        "builds": [
            {
                "chipFamily": "ESP32-S3",
                "parts": parts,
            }
        ],
    }
    (out_dir / "manifest.json").write_text(
        json.dumps(manifest, ensure_ascii=False, indent=2) + "\n",
        encoding="utf-8",
    )

    html = template.read_text(encoding="utf-8").replace("__VERSION__", args.version)
    (out_dir / "index.html").write_text(html, encoding="utf-8")
    (out_dir / ".nojekyll").write_text("", encoding="utf-8")

    print(f"Packaged installer site to {out_dir}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
