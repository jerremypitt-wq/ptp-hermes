#!/usr/bin/env bash
# Syntax-check changed radio/view code against the actual pinned headers and
# run selected harnesses with both NodeStores. Downloads into a temporary
# directory; controller, Arduino, FS and FreeRTOS are small test doubles.
# This does NOT build firmware or exercise hardware.
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
CXX="${CXX:-g++}"
work="$(mktemp -d "${TMPDIR:-/tmp}/horizon-radio-headers.XXXXXXXX")"
trap 'rm -rf -- "$work"' EXIT

fetch() {
    local repository="$1" ref="$2" dest="$3"
    shift 3
    mkdir -p "$dest"
    curl --fail --silent --show-error --location --retry 3 --retry-delay 2 \
        "https://codeload.github.com/${repository}/tar.gz/${ref}" | \
        tar -xz -C "$dest" --strip-components=1 --wildcards "$@"
}

# Pins match fw/overlay.py, platformio.ini and the current firmware build.
fetch meshtastic/device-ui f77bb709cd83449467520d14344308c63690b624 "$work/upstream" \
    '*/include/*' '*/generated/ui_320x240/*' '*/source/graphics/common/ViewController.cpp'
fetch jerremypitt-wq/device-ui 9ec70c8aedbf23e5ef8accb4246bd4cbcac82c77 "$work/fork" \
    '*/include/*' '*/generated/ui_320x240/*' '*/source/graphics/common/NodeStore.cpp' '*/source/graphics/common/ViewController.cpp'
# Apply the same checked receive/journal patch required by production View.
python3 "$ROOT/fw/deviceui_text.py" "$work/upstream"
python3 "$ROOT/fw/deviceui_text.py" "$work/fork"
fetch meshtastic/firmware 8e6a88d06f44cad26f1e8d7cd402939ccacb9b4c "$work/firmware" \
    '*/src/mesh/generated/meshtastic/*.h' '*/src/mesh/mesh-pb-constants.h' '*/src/memory/*.h'
fetch lvgl/lvgl refs/tags/v9.3.0 "$work/lvgl" '*/lvgl.h' '*/lv_version.h' '*/src/*.h'
fetch nanopb/nanopb refs/tags/nanopb-0.4.9.2 "$work/nanopb" '*/pb.h'
fetch jgromes/RadioLib 510e00cfb05bbc3c2b7b524262785454944adb6e "$work/radiolib" \
    '*/src/modules/SX126x/SX126x.cpp'
python3 "$ROOT/tools/tests/check_airtime_radiolib.py" "$work/radiolib/src/modules/SX126x/SX126x.cpp"

mkdir -p "$work/stubs"
cat > "$work/stubs/Arduino.h" <<'EOF'
#pragma once
#include <cstddef>
#include <cstdint>
#define IRAM_ATTR
inline uint32_t millis() { return 0; }
inline void delay(unsigned long) {}
struct ESPClass {
    void restart() {}
    uint64_t getEfuseMac() { return 0; }
    uint32_t getFlashChipSize() { return 0; }
    uint32_t getPsramSize() { return 0; }
};
extern ESPClass ESP;
EOF
cat > "$work/stubs/esp_random.h" <<'EOF'
#pragma once
#include <cstddef>
void esp_fill_random(void *buffer, size_t length);
EOF
cat > "$work/stubs/esp_mac.h" <<'EOF'
#pragma once
#include <cstdint>
constexpr int ESP_OK = 0;
int esp_efuse_mac_get_default(uint8_t *mac);
EOF
cat > "$work/stubs/FS.h" <<'EOF'
#pragma once
#include <cstddef>
#include <cstdint>
namespace fs { class FS {}; }
class File {
public:
    explicit operator bool() const { return false; }
    size_t size() const { return 0; }
    size_t read(uint8_t *, size_t) { return 0; }
    size_t write(const uint8_t *, size_t) { return 0; }
    void flush() {}
    void close() {}
};
class String {};
EOF
cat > "$work/stubs/LittleFS.h" <<'EOF'
#pragma once
#include "FS.h"
class LittleFSDouble {
public:
    File open(const char *, const char *) { return File{}; }
    bool exists(const char *) const { return false; }
    size_t totalBytes() const { return 64 * 1024; }
    size_t usedBytes() const { return 0; }
    bool remove(const char *) { return true; }
    bool rename(const char *, const char *) { return true; }
};
extern LittleFSDouble LittleFS;
EOF
cat > "$work/stubs/FreeRTOS.h" <<'EOF'
#pragma once
typedef int BaseType_t;
typedef void *TaskHandle_t;
typedef void *SemaphoreHandle_t;
EOF
printf '#pragma once\n#include "FreeRTOS.h"\n' > "$work/stubs/task.h"
printf '#pragma once\n#include "FreeRTOS.h"\n' > "$work/stubs/semphr.h"

cat > "$work/stubs/Wire.h" <<'EOF'
#pragma once
#include <cstddef>
#include <cstdint>
struct WireDouble {
    void beginTransmission(uint8_t) {}
    size_t write(uint8_t) { return 1; }
    uint8_t endTransmission(bool = true) { return 0; }
    int requestFrom(int, int n) { return n; }
    int read() { return 0; }
};
extern WireDouble Wire;
EOF

common=(
    -std=c++17 -fno-exceptions -fno-rtti -fsyntax-only
    -Wall -Wno-unused-parameter -Wno-missing-field-initializers
    -D ARDUINO_ARCH_ESP32 -D USE_ILOG -D VIEW_320x240
    -D LV_CONF_INCLUDE_SIMPLE -D LV_LVGL_H_INCLUDE_SIMPLE
    -I "$ROOT/src" -I "$work/lvgl" -I "$work/nanopb" -I "$work/stubs"
)
for panel in 35 50; do
    for unit in HorizonView HorizonSetupUI HorizonMeshtasticRadio HorizonMeshtasticRx HzMemoryNodeCache HzNodeRetentionAdvisor HzPeerJournal HzMeshRelay HzLoRaAirtime HzTxAirtimeBudget HzNativeProbe HzSx1262Rx HzSx1262ResourceGuard HzSx1262RadioLibRx HzNativeRxCompileProbe HorizonChatUI HorizonToolsUI HorizonUI HorizonRtc; do
        src="$ROOT/src/horizon/$unit.cpp"
        # Forked device-ui used by the standalone (external UART radio) build.
        "$CXX" "${common[@]}" -D ARCH_ESP32 -D "HORIZON_PANEL_$panel" \
            -I "$ROOT/lib" -I "$ROOT/lib/mesh" -I "$ROOT/lib/mesh/generated" \
            -I "$work/fork/include" -I "$work/fork/generated/ui_320x240" "$src"
        # Actual pinned firmware protocol headers and upstream device-ui.
        "$CXX" "${common[@]}" -D HORIZON_PACKET_LINK -D "HORIZON_PANEL_$panel" \
            -I "$ROOT/fw/vendor" -I "$work/firmware/src" -I "$work/firmware/src/mesh" \
            -I "$work/firmware/src/mesh/generated" -I "$work/upstream/include" \
            -I "$work/upstream/generated/ui_320x240" "$src"
        echo "OK: $unit, profile $panel, both current build flavors"
    done
done

# HorizonView.h must compile without ever including the concrete NodeStore.
# Poison that header ahead of the pinned include directories. This only
# asserts the header dependency boundary; HorizonView still derives from the
# Meshtastic view, and the production .cpp still constructs its adapter.
mkdir -p "$work/header-poison/graphics/common"
printf '#error "HorizonView.h must not include NodeStore.h"\n' > "$work/header-poison/graphics/common/NodeStore.h"
printf '#include "horizon/HorizonView.h"\n' > "$work/view-header.cpp"
for panel in 35 50; do
    "$CXX" "${common[@]}" -D ARCH_ESP32 -D "HORIZON_PANEL_$panel" -I "$work/header-poison" \
        -I "$ROOT/lib" -I "$ROOT/lib/mesh" -I "$ROOT/lib/mesh/generated" \
        -I "$work/fork/include" -I "$work/fork/generated/ui_320x240" "$work/view-header.cpp"
    "$CXX" "${common[@]}" -D HORIZON_PACKET_LINK -D "HORIZON_PANEL_$panel" -I "$work/header-poison" \
        -I "$ROOT/fw/vendor" -I "$work/firmware/src" -I "$work/firmware/src/mesh" \
        -I "$work/firmware/src/mesh/generated" -I "$work/upstream/include" \
        -I "$work/upstream/generated/ui_320x240" "$work/view-header.cpp"
    echo "OK: view header without NodeStore, profile $panel, both current build flavors"
done

# Runtime against each actual NodeStore implementation and protocol headers.
# Only ViewController and the platform are doubles; this is still host code.
mkdir -p "$work/node-stubs/graphics/common"
printf '#pragma once\n' > "$work/node-stubs/lvgl.h"
cat > "$work/node-stubs/graphics/common/ViewController.h" <<'EOF'
#pragma once
#include <cstddef>
#include <cstdint>
#include "meshtastic/mesh.pb.h"
class ViewController {
  public:
    virtual ~ViewController() = default;
    virtual void sendTextMessage(uint32_t, uint8_t, uint8_t, uint32_t, uint32_t, bool, const char *) {}
    struct TestLog {
        unsigned clears = 0;
        bool failure = false;
        bool clear() { ++clears; return failure; }
    } log;
    virtual void removeTextMessages(uint32_t, uint32_t, uint8_t) {}
    virtual bool sendConfig(const meshtastic_User &, uint32_t) { return false; }
    virtual bool requestReset(bool, uint32_t) { return false; }
  protected:
    virtual bool send(uint32_t, uint8_t, uint8_t, uint32_t, meshtastic_PortNum, bool, bool,
                      const unsigned char *, size_t) { return false; }
};
EOF
node_common=(
    -std=c++17 -fno-exceptions -fno-rtti -Wall -Wextra -Werror
    -D UNIT_TEST -D ARDUINO_ARCH_ESP32 -D HORIZON_PANEL_50
    -I "$ROOT/src" -I "$work/node-stubs" -I "$work/stubs" -I "$work/nanopb"
    "$ROOT/src/horizon/HorizonMeshtasticRadio.cpp" "$ROOT/tools/tests/fixtures/radio_boundary/node_store_real.cpp"
)
# The pinned fork allocator unconditionally throws on OOM. Compile its actual
# source with exceptions; the firmware's patched vendored copy is tested below
# with -fno-exceptions. This host run does not establish standalone PIO flags.
"$CXX" "${node_common[@]}" -fexceptions -D ARCH_ESP32 \
    -I "$ROOT/lib" -I "$ROOT/lib/mesh" -I "$ROOT/lib/mesh/generated" -I "$work/fork/include" \
    "$work/fork/source/graphics/common/NodeStore.cpp" -o "$work/fork-node-test"
"$work/fork-node-test"
echo 'OK: runtime with the pinned standalone NodeStore and generated headers'
"$CXX" "${node_common[@]}" -D HORIZON_PACKET_LINK \
    -I "$ROOT/fw/vendor" -I "$work/firmware/src" -I "$work/firmware/src/mesh" \
    -I "$work/firmware/src/mesh/generated" -I "$work/upstream/include" \
    "$ROOT/fw/vendor/graphics/common/NodeStore.cpp" -o "$work/firmware-node-test"
"$work/firmware-node-test"
echo 'OK: runtime with the vendored firmware NodeStore and pinned generated headers'

# The same extracted View callbacks + real RX/TX/node adapter used by the
# offline suite, now executed against each real NodeStore. The controller and
# platform are still stubs: this is neither a firmware build nor a radio test.
python3 "$ROOT/tools/tests/test_radio_node_writer_runtime.py" --generate "$work/node-writer-view.cpp"
writer_common=(
    -std=c++17 -fno-exceptions -fno-rtti -Wall -Wextra -Werror
    -D UNIT_TEST -D ARDUINO_ARCH_ESP32 -D HORIZON_PANEL_50
    -I "$ROOT/src" -I "$work/node-stubs" -I "$work/stubs" -I "$work/nanopb"
    "$ROOT/src/horizon/HorizonMeshtasticRadio.cpp" "$ROOT/src/horizon/HorizonMeshtasticRx.cpp" \
    "$ROOT/src/horizon/HzMemoryNodeCache.cpp" "$ROOT/src/horizon/HzNodeRetentionAdvisor.cpp" "$work/node-writer-view.cpp"
)
"$CXX" "${writer_common[@]}" -fexceptions -D ARCH_ESP32 \
    -I "$ROOT/lib" -I "$ROOT/lib/mesh" -I "$ROOT/lib/mesh/generated" -I "$work/fork/include" \
    "$work/fork/source/graphics/common/NodeStore.cpp" -o "$work/fork-node-writer-test"
"$work/fork-node-writer-test"
echo 'OK: view mutations with the pinned standalone NodeStore'
"$CXX" "${writer_common[@]}" -D HORIZON_PACKET_LINK \
    -I "$ROOT/fw/vendor" -I "$work/firmware/src" -I "$work/firmware/src/mesh" \
    -I "$work/firmware/src/mesh/generated" -I "$work/upstream/include" \
    "$ROOT/fw/vendor/graphics/common/NodeStore.cpp" -o "$work/firmware-node-writer-test"
"$work/firmware-node-writer-test"
echo 'OK: view mutations with the vendored firmware NodeStore'

# Run the actual extracted View constructor with a fake MeshtasticView and
# ViewController, but both real NodeStores. This verifies interface identity,
# separate instances and virtual destruction; it does not simulate init or
# client callbacks and does not establish that real runtime teardown is safe.
python3 "$ROOT/tools/tests/test_radio_node_ownership_runtime.py" --generate "$work/node-constructor.cpp"
constructor_common=(
    -std=c++17 -fno-exceptions -fno-rtti -Wall -Wextra -Werror
    -D UNIT_TEST -D ARDUINO_ARCH_ESP32 -D HORIZON_PANEL_50
    -I "$ROOT/src" -I "$work/node-stubs" -I "$work/stubs" -I "$work/nanopb"
    "$ROOT/src/horizon/HorizonMeshtasticRadio.cpp" "$work/node-constructor.cpp"
)
"$CXX" "${constructor_common[@]}" -fexceptions -D ARCH_ESP32 \
    -I "$ROOT/lib" -I "$ROOT/lib/mesh" -I "$ROOT/lib/mesh/generated" -I "$work/fork/include" \
    "$work/fork/source/graphics/common/NodeStore.cpp" -o "$work/fork-node-constructor-test"
"$work/fork-node-constructor-test"
echo 'OK: view constructor with the pinned standalone NodeStore (simulated base)'
"$CXX" "${constructor_common[@]}" -D HORIZON_PACKET_LINK \
    -I "$ROOT/fw/vendor" -I "$work/firmware/src" -I "$work/firmware/src/mesh" \
    -I "$work/firmware/src/mesh/generated" -I "$work/upstream/include" \
    "$ROOT/fw/vendor/graphics/common/NodeStore.cpp" -o "$work/firmware-node-constructor-test"
"$work/firmware-node-constructor-test"
echo 'OK: view constructor with the vendored firmware NodeStore (simulated base)'

# Compare selected node semantics between the separate experimental RAM
# cache and each real NodeStore. The harness explicitly checks known
# differences; no cache is connected to the actual application or radio.
comparison_common=(
    -std=c++17 -fno-exceptions -fno-rtti -Wall -Wextra -Werror
    -D UNIT_TEST -D ARDUINO_ARCH_ESP32 -D HORIZON_PANEL_50
    -I "$ROOT/src" -I "$work/node-stubs" -I "$work/stubs" -I "$work/nanopb"
    "$ROOT/src/horizon/HorizonMeshtasticRadio.cpp" "$ROOT/src/horizon/HzMemoryNodeCache.cpp" \
    "$ROOT/src/horizon/HzNodeRetentionAdvisor.cpp" "$ROOT/tools/tests/fixtures/radio_boundary/memory_node_comparison.cpp"
)
"$CXX" "${comparison_common[@]}" -fexceptions -D ARCH_ESP32 \
    -I "$ROOT/lib" -I "$ROOT/lib/mesh" -I "$ROOT/lib/mesh/generated" -I "$work/fork/include" \
    "$work/fork/source/graphics/common/NodeStore.cpp" -o "$work/fork-node-comparison-test"
"$work/fork-node-comparison-test"
echo 'OK: selected comparison with the pinned standalone NodeStore'
"$CXX" "${comparison_common[@]}" -D HORIZON_PACKET_LINK \
    -I "$ROOT/fw/vendor" -I "$work/firmware/src" -I "$work/firmware/src/mesh" \
    -I "$work/firmware/src/mesh/generated" -I "$work/upstream/include" \
    "$ROOT/fw/vendor/graphics/common/NodeStore.cpp" -o "$work/firmware-node-comparison-test"
"$work/firmware-node-comparison-test"
echo 'OK: selected comparison with the vendored firmware NodeStore'

# Real HorizonStore with an in-memory FS and simulated controller replay, plus
# each actual NodeStore. The LittleFS header is a test double; this is not
# a LittleFS, LogRotate, firmware or radio test.
python3 "$ROOT/tools/tests/test_chat_retention_runtime.py" --generate "$work/chat-history.cpp"
history_common=(
    -std=c++17 -fno-exceptions -fno-rtti -Wall -Wextra -Werror
    -D UNIT_TEST -D ARDUINO_ARCH_ESP32 -D HORIZON_PANEL_50
    -I "$ROOT/tools/tests/fixtures/radio_boundary/persistence" -I "$ROOT/src"
    -I "$work/node-stubs" -I "$work/stubs" -I "$work/nanopb"
    "$ROOT/src/horizon/HorizonMeshtasticRadio.cpp" "$ROOT/src/horizon/HorizonMeshtasticRx.cpp"
    "$ROOT/src/horizon/HorizonStore.cpp" "$ROOT/src/horizon/HorizonStrings.cpp" "$work/chat-history.cpp"
)
"$CXX" "${history_common[@]}" -fexceptions -D ARCH_ESP32 \
    -I "$ROOT/lib" -I "$ROOT/lib/mesh" -I "$ROOT/lib/mesh/generated" -I "$work/fork/include" \
    "$work/fork/source/graphics/common/NodeStore.cpp" -o "$work/fork-chat-history-test"
"$work/fork-chat-history-test"
echo 'OK: real history store + simulated FS with the pinned standalone NodeStore'
"$CXX" "${history_common[@]}" -D HORIZON_PACKET_LINK \
    -I "$ROOT/fw/vendor" -I "$work/firmware/src" -I "$work/firmware/src/mesh" \
    -I "$work/firmware/src/mesh/generated" -I "$work/upstream/include" \
    "$ROOT/fw/vendor/graphics/common/NodeStore.cpp" -o "$work/firmware-chat-history-test"
"$work/firmware-chat-history-test"
echo 'OK: real history store + simulated FS with the vendored firmware NodeStore'

# Optional reproducible lifetime/mutation checks with both real NodeStores.
# Disabled by default so the syntax/runtime matrix does not require libasan.
if [[ "${HORIZON_RADIO_SANITIZE:-0}" == 1 ]]; then
    sanitize=(-O1 -g -fno-pie -no-pie -fno-omit-frame-pointer -fsanitize=address,undefined)
    for suite in constructor writer comparison history; do
        if [[ "$suite" == constructor ]]; then
            sources=("${constructor_common[@]}")
        elif [[ "$suite" == writer ]]; then
            sources=("${writer_common[@]}")
        elif [[ "$suite" == comparison ]]; then
            sources=("${comparison_common[@]}")
        else
            sources=("${history_common[@]}")
        fi
        "$CXX" "${sources[@]}" "${sanitize[@]}" -fexceptions -D ARCH_ESP32 \
            -I "$ROOT/lib" -I "$ROOT/lib/mesh" -I "$ROOT/lib/mesh/generated" -I "$work/fork/include" \
            "$work/fork/source/graphics/common/NodeStore.cpp" -o "$work/asan-fork-$suite"
        ASAN_OPTIONS=detect_leaks=1:halt_on_error=1 UBSAN_OPTIONS=halt_on_error=1 "$work/asan-fork-$suite"
        echo "OK: ASAN+UBSAN $suite with the pinned standalone NodeStore"
        "$CXX" "${sources[@]}" "${sanitize[@]}" -D HORIZON_PACKET_LINK \
            -I "$ROOT/fw/vendor" -I "$work/firmware/src" -I "$work/firmware/src/mesh" \
            -I "$work/firmware/src/mesh/generated" -I "$work/upstream/include" \
            "$ROOT/fw/vendor/graphics/common/NodeStore.cpp" -o "$work/asan-firmware-$suite"
        ASAN_OPTIONS=detect_leaks=1:halt_on_error=1 UBSAN_OPTIONS=halt_on_error=1 "$work/asan-firmware-$suite"
        echo "OK: ASAN+UBSAN $suite with the vendored firmware NodeStore"
    done
fi

echo 'Pinned-header checks passed. Firmware builds and hardware are NOT covered.'
