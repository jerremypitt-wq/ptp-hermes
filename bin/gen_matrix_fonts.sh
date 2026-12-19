#!/usr/bin/env bash
# Reproducible Matrix UI fonts, including Cyrillic, for 3.5/5/7 inch panels.
set -eu
REPO="$(cd "$(dirname "$0")/.." && pwd)"
cd "$REPO"
TTF="assets/fonts/DejaVuSansMono.ttf"
OUT="src/horizon/fonts"
CONV="${CONV:-/tmp/lvfont/node_modules/.bin/lv_font_conv}"
if [ ! -x "$CONV" ]; then
    mkdir -p /tmp/lvfont
    npm install --prefix /tmp/lvfont --silent lv_font_conv@1.5.2
fi
for sz in 12 14 16 20 26 32; do
    "$CONV" --font "$TTF" --range 0x20-0x7F --range 0xA0-0xFF --range 0x400-0x45F \
        --symbols '§±°²³«»–—№…←→↑↓•·✓' --size "$sz" --bpp 4 --format lvgl \
        --lv-include lvgl.h --no-compress --force-fast-kern-format \
        -o "$OUT/ui_font_matrix_$sz.c"
done
sed -i 's/^lv_font_t ui_font_matrix_\([0-9]*\) = {/const lv_font_t ui_font_matrix_\1 = {/' "$OUT"/ui_font_matrix_*.c
