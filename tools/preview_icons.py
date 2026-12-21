#!/usr/bin/env python3
"""Предпросмотр векторных значков ПТК «Горизонт» (src/horizon/HorizonIcon.cpp).

Значки рисуются кодом, поэтому единственный честный способ их проверить -
прогнать тот же код на хосте. Скрипт собирает HorizonIcon.cpp с
-DHORIZON_ICON_HOST_TOOL (там экспортируется germanesIconRasterDump - дамп
маски в память), печатает маски и складывает контактный лист в PNG.

Использование:
    python3 tools/preview_icons.py [выход.png] [--size 48]

Требуется Pillow для PNG (иначе пишется PGM рядом).
"""
import argparse
import os
import shutil
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SRC = os.path.join(ROOT, "src/horizon/HorizonIcon.cpp")
DEPS = os.path.join(ROOT, ".checkdeps")

NAMES = [
    "GeneralChat", "SquadChat", "Announce", "Contacts", "Chats", "Dossier",
    "Wallet", "Settings", "Maps", "Battery", "Radio", "Beacons", "Warning", "Lock",
    "Trash", "Clock", "Edit", "Home",
]

MAIN = r"""
#include <cstdio>
#include <cstdlib>
#include <vector>
bool horizonIconRasterDump(unsigned char id, unsigned char *buf, int size);
int main(int argc, char **argv)
{
    int size = argc > 1 ? atoi(argv[1]) : 48;
    int count = argc > 2 ? atoi(argv[2]) : 15;
    std::vector<unsigned char> buf((size_t)size * size);
    for (int i = 0; i < count; i++) {
        if (!horizonIconRasterDump((unsigned char)i, buf.data(), size))
            return 2;
        printf("ICON %d %d\n", i, size);
        fwrite(buf.data(), 1, buf.size(), stdout);
    }
    return 0;
}
"""


def build(tmp):
    cxx = shutil.which("g++") or shutil.which("c++")
    if not cxx:
        sys.exit("нет g++")
    main = os.path.join(tmp, "main.cpp")
    with open(main, "w") as f:
        f.write(MAIN)
    exe = os.path.join(tmp, "dump")
    cmd = [
        cxx, "-std=c++17", "-O1", "-DHORIZON_UI=1", "-DHORIZON_PANEL_70=1",
        "-DHORIZON_ICON_HOST_TOOL=1", "-ffunction-sections", "-fdata-sections",
        f"-I{DEPS}/stubs", f"-I{ROOT}", f"-I{ROOT}/src", f"-I{DEPS}/lvgl",
        f"-I{DEPS}/device-ui/include", f"-I{DEPS}/device-ui/include/graphics",
        main, SRC, "-Wl,--gc-sections", "-o", exe,
    ]
    r = subprocess.run(cmd, capture_output=True, text=True)
    if r.returncode != 0:
        sys.stderr.write(r.stdout + r.stderr)
        sys.exit("сборка дампа не удалась")
    return exe


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("out", nargs="?", default=os.path.join(ROOT, "icons_preview.png"))
    ap.add_argument("--size", type=int, default=48)
    args = ap.parse_args()

    with tempfile.TemporaryDirectory() as tmp:
        exe = build(tmp)
        r = subprocess.run([exe, str(args.size), str(len(NAMES))], capture_output=True)
        if r.returncode != 0:
            sys.exit("дамп не удался")
    data = r.stdout
    size = args.size
    masks = []
    pos = 0
    while pos < len(data):
        nl = data.index(b"\n", pos)
        head = data[pos:nl].decode()
        if not head.startswith("ICON "):
            break
        _, idx, sz = head.split()
        sz = int(sz)
        start = nl + 1
        masks.append(data[start:start + sz * sz])
        pos = start + sz * sz

    try:
        from PIL import Image, ImageDraw
    except ImportError:
        pgm = args.out.rsplit(".", 1)[0] + ".pgm"
        cols = 5
        cell = size
        w = cols * cell
        rows = (len(masks) + cols - 1) // cols
        with open(pgm, "wb") as f:
            f.write(b"P5\n%d %d\n255\n" % (w, rows * cell))
            img = bytearray([20]) * (w * rows * cell)
            for i, m in enumerate(masks):
                ox, oy = (i % cols) * cell, (i // cols) * cell
                for y in range(size):
                    for x in range(size):
                        img[(oy + y) * w + ox + x] = m[y * size + x]
            f.write(bytes(img))
        print("Pillow нет - записал", pgm)
        return

    cols = 5
    pad = 12
    cell = size + pad
    rows = (len(masks) + cols - 1) // cols
    img = Image.new("RGB", (cols * cell, rows * cell + 18), (13, 15, 12))
    d = ImageDraw.Draw(img)
    acc = (0xD7, 0xA0, 0x21)
    for i, m in enumerate(masks):
        ox = (i % cols) * cell + pad // 2
        oy = (i // cols) * cell + pad // 2
        for y in range(size):
            for x in range(size):
                a = m[y * size + x] / 255.0
                d.point((ox + x, oy + y), tuple(int(13 * (1 - a) + c * a) for c in acc))
        name = NAMES[i] if i < len(NAMES) else str(i)
        d.text((ox, oy + size + 1), name, fill=(180, 180, 170))
    img = img.resize((img.width * 3, img.height * 3), Image.NEAREST)
    img.save(args.out)
    print("записал", args.out, "(%d значков)" % len(masks))


if __name__ == "__main__":
    main()
