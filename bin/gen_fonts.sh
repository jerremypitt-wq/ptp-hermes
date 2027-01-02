#!/usr/bin/env bash
# Генерация шрифтов планшета для ПТК «Горизонт» (5"/7", 800x480).
#
# Зачем: device-ui отдаёт только ui_font_montserrat_12/14/16/20 из генерации
# под 320x240. На 800x480 это мелко, а 16/20 там вообще без эмодзи. Свои
# шрифты генерируются из Montserrat-Medium (SIL OFL, лежит в репозитории
# LVGL) с кириллицей и типографикой.
#
# Требуется: node + npm (ставит lv_font_conv локально в /tmp).
# Запуск из корня репозитория: bin/gen_fonts.sh
set -eu
REPO="$(cd "$(dirname "$0")/.." && pwd)"
OUT="$REPO/src/horizon/fonts"
TTF="${TTF:-$REPO/.checkdeps/lvgl/scripts/built_in_font/Montserrat-Medium.ttf}"
CONV="${CONV:-/tmp/lvfont/node_modules/.bin/lv_font_conv}"

if [ ! -f "$TTF" ]; then
    echo "ОШИБКА: нет шрифта $TTF (нужен клон lvgl в .checkdeps/lvgl)" >&2
    exit 2
fi
if [ ! -x "$CONV" ]; then
    echo "Ставлю lv_font_conv в /tmp/lvfont ..."
    mkdir -p /tmp/lvfont && (cd /tmp/lvfont && npm install --silent lv_font_conv@1.5.2)
fi

RANGES="--range 0x20-0x7F --range 0xA0-0xFF --range 0x400-0x45F --symbols §±°²³«»–—№…←→↑↓•·✓"
for sz in 16 20 26 32 40; do
    echo "  ui_font_gm_$sz"
    "$CONV" --font "$TTF" $RANGES --size $sz --bpp 4 --format lvgl --lv-include lvgl.h \
        --no-compress --force-fast-kern-format -o "$OUT/ui_font_gm_$sz.c"
done
# В .c стоит "lv_font_t имя = ..." без const - приводим к объявлению в заголовке.
sed -i 's/^lv_font_t ui_font_gm_\([0-9]*\) = {/const lv_font_t ui_font_gm_\1 = {/' "$OUT"/ui_font_gm_*.c
echo "Готово: $OUT"
