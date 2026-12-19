#!/usr/bin/env python3
"""Regenerate the Horizon boot logo's LVGL alpha mask from its transparent PNG."""
from pathlib import Path

from PIL import Image

ROOT = Path(__file__).resolve().parents[1]
with Image.open(ROOT / "assets/horizon-logo.png") as image:
    width, height = image.size
    pixels = image.getchannel("A").tobytes()

source = ROOT / "src/horizon/HorizonLogo.c"
header, tail = source.read_text(encoding="utf-8").split("hzLogo_map[] = {\n", 1)
_, descriptor = tail.split("};\n", 1)
if f".header.w = {width}," not in descriptor or f".header.h = {height}," not in descriptor:
    raise ValueError("The boot logo must retain its 113 × 132 pixel canvas")
rows = ("    " + ", ".join(f"0x{value:02X}" for value in pixels[i:i + 12]) + ",\n"
        for i in range(0, len(pixels), 12))
source.write_text(header + "hzLogo_map[] = {\n" + "".join(rows) + "};\n" + descriptor, encoding="utf-8")
