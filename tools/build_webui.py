#!/usr/bin/env python3
"""Compress web/index.html with gzip into firmware/main/wifi_web/web_ui_gz.h."""

from __future__ import annotations

import gzip
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
SRC = ROOT / "web" / "index.html"
DST = ROOT / "firmware" / "main" / "wifi_web" / "web_ui_gz.h"


def main() -> int:
    raw = SRC.read_bytes()
    gz = gzip.compress(raw, compresslevel=9, mtime=0)

    lines = [
        "#pragma once",
        "#include <stddef.h>",
        "#include <stdint.h>",
        "",
        f"/* Auto-generated from web/index.html ({len(raw)} B -> {len(gz)} B gzip) */",
        f"static const size_t WEB_UI_HTML_GZ_LEN = {len(gz)};",
        "static const uint8_t WEB_UI_HTML_GZ[] = {",
    ]
    for i in range(0, len(gz), 16):
        chunk = ", ".join(f"0x{b:02x}" for b in gz[i : i + 16])
        lines.append(f"    {chunk},")
    lines.append("};")
    lines.append("")

    DST.parent.mkdir(parents=True, exist_ok=True)
    DST.write_text("\n".join(lines), encoding="utf-8")
    print(f"Generated {DST} ({len(raw)} B -> {len(gz)} B gzip)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
