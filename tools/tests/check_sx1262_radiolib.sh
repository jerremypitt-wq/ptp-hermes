#!/usr/bin/env bash
# Compile and exercise the experimental RX adapter with the actual pinned
# RadioLib and a partial synthetic SX1262 SPI/HAL. NOT a hardware test.
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
CXX="${CXX:-g++}"
work="$(mktemp -d "${TMPDIR:-/tmp}/horizon-sx1262-radio.XXXXXXXX")"
trap 'rm -rf -- "$work"' EXIT
if [[ $# -gt 1 ]]; then
    echo "Usage: $0 [path-to-pinned-RadioLib]" >&2
    exit 2
fi
if [[ $# -eq 1 ]]; then
    lib="$1"
else
    lib="$work/radiolib"
    mkdir -p "$lib"
    curl --fail --silent --show-error --location --retry 3 --retry-delay 2 \
        'https://codeload.github.com/jgromes/RadioLib/tar.gz/510e00cfb05bbc3c2b7b524262785454944adb6e' | \
        tar -xz -C "$lib" --strip-components=1
fi
# Validate important sources even for an explicitly supplied directory. The
# download URL pins the complete tree; these hashes are not a full-tree audit.
(cd "$lib" && sha256sum -c <<'EOF'
47bd7ed96b171446ae1d34983f491c7c0c9dddb34beaf42781cd091baeeb296c  src/Hal.cpp
79b17e9c63a564e6d5fc251e690e4d715063794f201877b3886cc61a32b89f10  src/Module.cpp
ebc96960588171a2c87a1cf7f193cc67402d824d9ccfe1276199716b6e89653b  src/protocols/PhysicalLayer/PhysicalLayer.cpp
c2899a897bb05a717873d2645cc3fa3e5e5f2db3a116c667263a00541cb7e3e6  src/modules/SX126x/SX1262.cpp
ce262173efb1f4a3de6cec4894f985c4ff99885645f7385592c367605fc26f85  src/modules/SX126x/SX126x.cpp
21fb7805ba40c090cb3cb08719acb12ce85bffdccac8596feb39d465631f2904  src/modules/SX126x/SX126x_commands.cpp
25406680f5972b69c0e16e4eaf2b98db27d559bd292a4192e6147a1165298ef4  src/modules/SX126x/SX126x_config.cpp
58035d1f4cd25f4738654e9bae1af963036a1859ccb649a44f2f7e068165260b  src/modules/SX126x/SX126x_LR_FHSS.cpp
EOF
)
python3 - "$lib/license.txt" "$ROOT/docs/licenses/RadioLib-MIT.txt" <<'PY'
from pathlib import Path
import sys
upstream, notice = (Path(name).read_bytes().replace(b'\r\n', b'\n') for name in sys.argv[1:])
if upstream != notice:
    raise SystemExit('ERROR: the RadioLib MIT notice differs from the pinned version')
PY
rl="$lib/src"
common=(-std=gnu++17 -O1 -g -fno-exceptions -fno-rtti -ffunction-sections -fdata-sections
        -DHORIZON_SX1262_RX_EXPERIMENT -DRADIOLIB_STATIC_ONLY=1 -DRADIOLIB_SPI_PARANOID=1
        -I "$ROOT/src" -I "$rl")
link=(-Wl,--gc-sections)
if [[ "${HORIZON_SX1262_SANITIZE:-0}" == 1 ]]; then
    common+=(-fno-pie -fno-omit-frame-pointer -fsanitize=address,undefined)
    link+=(-no-pie -fsanitize=address,undefined)
    export ASAN_OPTIONS=detect_leaks=1:halt_on_error=1
    export UBSAN_OPTIONS=halt_on_error=1
fi
objects=()
for file in "$rl"/Hal.cpp "$rl"/Module.cpp "$rl"/protocols/PhysicalLayer/PhysicalLayer.cpp \
            "$rl"/modules/SX126x/{SX1262.cpp,SX126x.cpp,SX126x_commands.cpp,SX126x_config.cpp,SX126x_LR_FHSS.cpp} \
            "$rl"/utils/{Utils.cpp,CRC.cpp,ConvCode.cpp}; do
    obj="$work/$(basename "$file" .cpp).o"
    # Pinned RadioLib passes nullptr to memcpy(..., 0) for its wake-up NOP.
    # Suppress only this UBSan annotation in third-party objects; all our own
    # code retains the full ASan/UBSan checks. This does not change RadioLib.
    "$CXX" "${common[@]}" -fno-sanitize=nonnull-attribute -c "$file" -o "$obj"
    objects+=("$obj")
done
for file in "$ROOT/src/horizon/HzSx1262Rx.cpp" "$ROOT/src/horizon/HzSx1262ResourceGuard.cpp" \
            "$ROOT/src/horizon/HzSx1262RadioLibRx.cpp" "$ROOT/tools/tests/fixtures/native_sx1262_rx/radiolib_harness.cpp"; do
    obj="$work/$(basename "$file" .cpp).o"
    "$CXX" "${common[@]}" -Wall -Wextra -Werror -Wno-unused-parameter -Wno-missing-field-initializers -c "$file" -o "$obj"
    objects+=("$obj")
done
"$CXX" "${link[@]}" "${objects[@]}" -o "$work/simulated-rx"
"$work/simulated-rx"

# The separate diagnostic entry point constructs no radio; exercise it with a
# tiny Arduino double and the real RadioLib headers (generic host build).
"$CXX" "${common[@]}" "${link[@]}" -DHORIZON_NATIVE_RX_COMPILE_ONLY \
    -I "$ROOT/tools/tests/fixtures/native_relay/probe" \
    "$ROOT/src/horizon/HzNativeRxCompileProbe.cpp" "$ROOT/src/horizon/HzSx1262ResourceGuard.cpp" \
    "$ROOT/tools/tests/fixtures/native_sx1262_rx/compile_probe_host.cpp" -o "$work/compile-probe"
"$work/compile-probe"

# Parse the actual RadioLib Arduino branches as well; these tiny Arduino/SPI
# headers are doubles, not an ESP core or a substitute for a target build.
for file in "$ROOT/src/horizon/HzSx1262RadioLibRx.cpp" "$ROOT/src/horizon/HzNativeRxCompileProbe.cpp"; do
    "$CXX" "${common[@]}" -DARDUINO=10819 -DARDUINO_ARCH_ESP32 -DHORIZON_NATIVE_RX_COMPILE_ONLY \
        -I "$ROOT/tools/tests/fixtures/native_sx1262_rx/arduino" -fsyntax-only "$file"
done

# Fail at compile time rather than silently running with undersized RadioLib
# SPI buffers or without its paranoid checks. Flags apply to the whole build.
for option in '-DRADIOLIB_STATIC_SPI_ARRAY_SIZE=257' '-URADIOLIB_SPI_PARANOID -DRADIOLIB_SPI_PARANOID=0' \
              '-URADIOLIB_STATIC_ONLY -DRADIOLIB_STATIC_ONLY=0'; do
    # Deliberate word splitting for the two -U/-D flag pairs.
    # shellcheck disable=SC2086
    if "$CXX" "${common[@]}" $option -fsyntax-only "$ROOT/src/horizon/HzSx1262RadioLibRx.cpp" >"$work/guard.log" 2>&1; then
        echo "ERROR: unsafe RadioLib configuration unexpectedly compiled: $option" >&2
        exit 1
    fi
    if ! grep -Eq 'static SPI buffer is too small|requires RadioLib' "$work/guard.log"; then
        cat "$work/guard.log" >&2
        exit 1
    fi
done
echo 'RadioLib build guards passed; this is a simulated SPI model, not a device or RF test.'
