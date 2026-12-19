#!/usr/bin/env bash
# Host syntax-check ПТК «Горизонт» без PlatformIO/железа.
#
# Проверяет КАЖДУЮ единицу трансляции src/horizon/ настоящими заголовками
# LVGL v9.3, device-ui, nanopb и lib/mesh, против стабов Arduino/FS/LittleFS
# из .checkdeps/stubs. Это не замена сборке в дереве прошивки: LVGL, тач и
# реальная панель проверяются только на устройстве, но синтаксис, типы и
# контракты API ловятся здесь за секунды.
#
# Отдельно проверяется HorizonDisplay.cpp (единственный файл с LovyanGFX) -
# для него собираются заглушки ESP-IDF (esp_lcd, driver/spi_common, soc/*):
#   CHECK_TARGET=1 tools/build/check.sh Display     -> все три платы
# Реальные классы LovyanGFX (Bus_SPI, Bus_RGB, Panel_RGB, Touch_GT911,
# Light_PWM) при этом компилируются по-настоящему, подменён только слой ESP-IDF.
# Тайминги, PSRAM и DMA так НЕ проверяются - только типы и синтаксис.
#
# Зависимости (кладутся в .checkdeps, в git не едут):
#   .checkdeps/lvgl              git clone --branch v9.3.0 https://github.com/lvgl/lvgl
#   .checkdeps/device-ui-fork    git clone https://github.com/jerremypitt-wq/device-ui
#   .checkdeps/nanopb            git clone https://github.com/nanopb/nanopb
#   .checkdeps/lovyangfx         git clone --branch 1.2.28 https://github.com/lovyan03/LovyanGFX
#   .checkdeps/stubs             Ардуино/FS/FreeRTOS/ESP-IDF заглушки (в репозитории)
#
# Запуск: tools/build/check.sh            (все файлы)
#         tools/build/check.sh UI         (только совпадающие по имени)
#         CHECK_TARGET=1 tools/build/check.sh Display
set -u
REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
DEPS="$REPO/.checkdeps"
SRC="$REPO/${SRC_DIR:-src/horizon}"
CXX="${CXX:-g++}"
CC="${CC:-gcc}"

for d in lvgl device-ui-fork nanopb stubs; do
    if [ ! -d "$DEPS/$d" ]; then
        echo "ОШИБКА: нет $DEPS/$d (см. шапку этого скрипта)" >&2
        exit 2
    fi
done

INC=(
    -I "$REPO/src"
    -I "$REPO/lib"
    -I "$REPO/lib/mesh/generated"
    -I "$DEPS/device-ui-fork/include"
    -I "$DEPS/device-ui-fork/src"
    -I "$DEPS/device-ui-fork/generated/ui_320x240"
    -I "$DEPS/lvgl"
    -I "$DEPS/nanopb"
    -I "$DEPS/stubs" -I "$DEPS/stubs/freertos"
    -I "$REPO/variants"
)

FLAGS=(
    -fsyntax-only -std=gnu++17 -fno-exceptions -fno-rtti
    -D HORIZON_UI -D ARDUINO_ARCH_ESP32 -D ARCH_ESP32
    -D USE_ILOG -D VIEW_320x240 -D HAS_TFT=1 -D RAM_SIZE=6144
    -D LV_LVGL_H_INCLUDE_SIMPLE -D LV_CONF_INCLUDE_SIMPLE -D LV_COMP_CONF_INCLUDE_SIMPLE
    -D LV_BUILD_TEST=0 -D LV_USE_LOG=0
    -D HORIZON_BOARD_GENERIC_PC=1
    -Wall -Wno-unused-parameter -Wno-missing-field-initializers
)

# Проверка HorizonDisplay.cpp под одну плату: профиль + вариант + стабы ESP-IDF.
check_display_for() {
    local panel="$1" variant="$2" label="$3"
    if [ ! -d "$DEPS/lovyangfx" ]; then
        echo "  skip $label (нет .checkdeps/lovyangfx)"
        return 0
    fi
    local out
    if out=$("$CXX" "${FLAGS[@]}" -D "HORIZON_PANEL_$panel=1" \
        -include "$DEPS/stubs/esp32_stubs.h" \
        "${INC[@]}" -I "$DEPS/lovyangfx/src" -I "$REPO/variants/$variant" \
        "$SRC/HorizonDisplay.cpp" 2>&1); then
        echo "  ok   HorizonDisplay.cpp [$label]"
        return 0
    fi
    echo "  FAIL HorizonDisplay.cpp [$label]"
    echo "$out" | head -30
    return 1
}

FILTER="${1:-}"
fail=0
pass=0
for f in "$SRC"/*.cpp; do
    base=$(basename "$f")
    [ -n "$FILTER" ] && case "$base" in *"$FILTER"*) ;; *) continue ;; esac
    # HorizonDisplay.cpp тянет LovyanGFX: на таргете - сборкой, здесь -
    # отдельным прогоном с заглушками ESP-IDF (CHECK_TARGET=1, см. ниже).
    case "$base" in
    *Display.cpp)
        if [ -z "${CHECK_TARGET:-}" ]; then
            echo "  skip $base (LovyanGFX; CHECK_TARGET=1 для проверки со стабами)"
        else
            # Один и тот же файл под три платы: класс панели берётся из варианта.
            ok=1
            check_display_for 35 elecrow-adv-35 '3.5" SPI' || ok=0
            check_display_for 50 elecrow-adv-50 '5.0" RGB' || ok=0
            check_display_for 70 elecrow-adv-70 '7.0" RGB' || ok=0
            [ "$ok" -eq 1 ] && pass=$((pass + 1)) || fail=$((fail + 1))
        fi
        continue
        ;;
    esac
    if out=$("$CXX" "${FLAGS[@]}" "${INC[@]}" "$f" 2>&1); then
        echo "  ok   $base"
        pass=$((pass + 1))
    else
        echo "  FAIL $base"
        echo "$out" | head -40
        fail=$((fail + 1))
    fi
done

for f in "$SRC"/*.c; do
    [ -e "$f" ] || continue
    base=$(basename "$f")
    [ -n "$FILTER" ] && case "$base" in *"$FILTER"*) ;; *) continue ;; esac
    if out=$("$CC" -fsyntax-only -std=gnu11 -I "$REPO/src" -I "$DEPS/lvgl" -I "$DEPS/stubs" -I "$DEPS/stubs/freertos" \
        -D HORIZON_UI -D LV_LVGL_H_INCLUDE_SIMPLE -I "$DEPS/device-ui-fork/include" "$f" 2>&1); then
        echo "  ok   $base"
        pass=$((pass + 1))
    else
        echo "  FAIL $base"
        echo "$out" | head -40
        fail=$((fail + 1))
    fi
done

# --- Профили плат: #if-ветки 3.5"/5"/7" не видны в общем прогоне ------------
# Обычный прогон выше идёт без -D HORIZON_PANEL_*, т.е. с профилем по умолчанию
# (7"). Плата-специфичные ветки (шина I2C, тач, звук через STC) так не
# проверяются вообще, а именно там живут реальные различия. Поэтому прогоняем
# все .cpp ещё раз под каждый профиль. CHECK_PROFILES=0 отключает этот блок.
if [ -z "${CHECK_PROFILES:-}" ] || [ "${CHECK_PROFILES}" != "0" ]; then
    for panel in 35 50 70; do
        case "$panel" in
        35) label='3.5" SPI' ;;
        50) label='5.0" RGB' ;;
        70) label='7.0" RGB' ;;
        esac
        ok=1
        for f in "$SRC"/*.cpp; do
            base=$(basename "$f")
            [ "$base" = "HorizonDisplay.cpp" ] && continue # у него свой прогон со стабами
            if ! out=$("$CXX" "${FLAGS[@]}" -D "HORIZON_PANEL_$panel=1" "${INC[@]}" "$f" 2>&1); then
                echo "  FAIL $base [профиль $label]"
                echo "$out" | head -20
                ok=0
                break
            fi
        done
        if [ "$ok" -eq 1 ]; then
            echo "  ok   все .cpp [$label]"
            pass=$((pass + 1))
        else
            fail=$((fail + 1))
        fi
    done
fi

echo
echo "PASS=$pass FAIL=$fail"
[ "$fail" -eq 0 ]
