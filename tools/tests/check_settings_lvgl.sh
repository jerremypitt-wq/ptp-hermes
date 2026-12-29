#!/usr/bin/env bash
# Real LVGL 9.3.0 lifecycle regression. UI builders/platform are test doubles.
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
HORIZON_DISPLAY_SANITIZE=1 python3 "$ROOT/tools/tests/test_display35_runtime.py"
python3 "$ROOT/tools/tests/test_display35_data.py"
work="$(mktemp -d)"
trap 'rm -rf "$work"' EXIT
mkdir "$work/lvgl"
curl --fail --silent --show-error --location --retry 3 \
  https://codeload.github.com/lvgl/lvgl/tar.gz/refs/tags/v9.3.0 | tar -xz -C "$work/lvgl" --strip-components=1
python3 "$ROOT/tools/tests/make_settings_lvgl_harness.py" "$work/settings.cpp"
cmake -S "$work/lvgl" -B "$work/cmake" \
  -DLV_BUILD_CONF_PATH="$ROOT/tools/tests/fixtures/ui_layout/lv_conf.h" \
  -DCONFIG_LV_BUILD_DEMOS=OFF -DCONFIG_LV_BUILD_EXAMPLES=OFF \
  -DCMAKE_C_FLAGS='-O1 -g -fno-omit-frame-pointer -fsanitize=address,undefined' >/dev/null
cmake --build "$work/cmake" --target lvgl -j 4 >/dev/null
# Replay tap, drift, swipe and inertial stopping through the real LVGL input path.
"${CXX:-g++}" -std=c++17 -O1 -g -fno-pie -no-pie -fsanitize=address,undefined \
  -DLV_CONF_PATH=\"$ROOT/tools/tests/fixtures/ui_layout/lv_conf.h\" -I "$work/lvgl" -I "$ROOT/src" \
  "$ROOT/tools/tests/fixtures/ui_layout/touch_tap.cpp" "$work/cmake/lib/liblvgl.a" -lm -o "$work/touch-tap"
ASAN_OPTIONS=detect_leaks=0:halt_on_error=1 UBSAN_OPTIONS=halt_on_error=1 "$work/touch-tap"
python3 "$ROOT/tools/tests/make_amount_lvgl.py" "$work/amount.cpp"
"${CXX:-g++}" -std=c++17 -O1 -g -fno-pie -no-pie -fsanitize=address,undefined \
  -DLV_CONF_PATH=\"$ROOT/tools/tests/fixtures/ui_layout/lv_conf.h\" -I "$work/lvgl" -I "$ROOT/src" \
  "$work/amount.cpp" "$work/cmake/lib/liblvgl.a" -lm -o "$work/amount"
ASAN_OPTIONS=detect_leaks=0:halt_on_error=1 UBSAN_OPTIONS=halt_on_error=1 "$work/amount"
python3 "$ROOT/tools/tests/make_archive_lvgl.py" "$work/archive.cpp"
"${CXX:-g++}" -std=c++17 -O1 -g -fno-pie -no-pie -fsanitize=address,undefined \
  -DARCH_PORTDUINO -DARDUINO_ARCH_ESP32 -DHORIZON_PANEL_35 \
  -DLV_CONF_PATH=\"$ROOT/tools/tests/fixtures/ui_layout/lv_conf.h\" -I "$work/lvgl" -I "$ROOT/src" \
  -I "$ROOT/tools/tests/fixtures/radio_boundary/persistence" \
  "$ROOT/src/horizon/HorizonStore.cpp" "$ROOT/src/horizon/HorizonStrings.cpp" \
  "$work/archive.cpp" "$work/cmake/lib/liblvgl.a" -lm -o "$work/archive"
ASAN_OPTIONS=detect_leaks=0:halt_on_error=1 UBSAN_OPTIONS=halt_on_error=1 "$work/archive"
# Generated Matrix fonts must match the real LVGL ABI, not a fake struct.
for font in "$ROOT"/src/horizon/fonts/ui_font_matrix_*.c "$ROOT"/src/horizon/fonts/ui_font_gm_*.c; do
  "${CC:-gcc}" -std=c99 -Werror -fsyntax-only \
    -DLV_CONF_PATH=\"$ROOT/tools/tests/fixtures/ui_layout/lv_conf.h\" -I "$work/lvgl" "$font"
done
"${CXX:-g++}" -std=c++17 -O1 -g -fno-pie -no-pie -fsanitize=address,undefined \
  -DLV_CONF_PATH=\"$ROOT/tools/tests/fixtures/ui_layout/lv_conf.h\" -I "$work/lvgl" -I "$ROOT/src" \
  "$work/settings.cpp" "$work/cmake/lib/liblvgl.a" -lm -o "$work/test"
ASAN_OPTIONS=detect_leaks=1:halt_on_error=1 UBSAN_OPTIONS=halt_on_error=1 "$work/test"
echo 'Real LVGL settings lifecycle: PASS (5000 transitions, ASan/UBSan); not device testing'
# Exercise actual production styles and icon masks, not builder doubles.
font_objects=()
for font in "$ROOT"/src/horizon/fonts/ui_font_matrix_*.c "$ROOT"/src/horizon/fonts/ui_font_gm_*.c; do
  object="$work/$(basename "$font").o"
  "${CC:-gcc}" -std=c99 -O1 -g -fno-pie -fsanitize=address,undefined -c \
    -DLV_CONF_PATH=\"$ROOT/tools/tests/fixtures/ui_layout/lv_conf.h\" -I "$work/lvgl" "$font" -o "$object"
  font_objects+=("$object")
done
"${CXX:-g++}" -std=c++17 -O1 -g -fno-pie -no-pie -fsanitize=address,undefined \
  -DHORIZON_PANEL_50 -DHORIZON_ICON_HOST_TOOL \
  -DLV_CONF_PATH=\"$ROOT/tools/tests/fixtures/ui_layout/lv_conf.h\" -I "$work/lvgl" -I "$ROOT/src" \
  "$ROOT/tools/tests/fixtures/ui_layout/theme_icons.cpp" "$ROOT/src/horizon/HorizonTheme.cpp" \
  "$ROOT/src/horizon/HorizonIcon.cpp" "${font_objects[@]}" "$work/cmake/lib/liblvgl.a" -lm -o "$work/theme-icons"
args=()
if [ -n "${HORIZON_ICON_DUMP_DIR:-}" ]; then
  mkdir -p "$HORIZON_ICON_DUMP_DIR"
  args+=("$HORIZON_ICON_DUMP_DIR")
fi
ASAN_OPTIONS=detect_leaks=1:halt_on_error=1 UBSAN_OPTIONS=halt_on_error=1 "$work/theme-icons" "${args[@]}"
echo 'Real LVGL theme/button/icon checks: PASS (2 families x 5 colors, 100 palette pairs, 4 sizes, ASan/UBSan)'
python3 "$ROOT/tools/tests/make_contacts_lvgl.py" "$work/contacts.cpp"
"${CXX:-g++}" -std=c++17 -O1 -g -fno-pie -no-pie -fsanitize=address,undefined \
  -DHORIZON_PANEL_50 -DHORIZON_ICON_HOST_TOOL \
  -DLV_CONF_PATH=\"$ROOT/tools/tests/fixtures/ui_layout/lv_conf.h\" -I "$work/lvgl" -I "$ROOT/src" \
  "$work/contacts.cpp" "$ROOT/src/horizon/HorizonTheme.cpp" \
  "$ROOT/src/horizon/HorizonIcon.cpp" "${font_objects[@]}" "$work/cmake/lib/liblvgl.a" -lm -o "$work/contacts"
ASAN_OPTIONS=detect_leaks=1:halt_on_error=1 UBSAN_OPTIONS=halt_on_error=1 "$work/contacts"
