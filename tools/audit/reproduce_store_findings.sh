#!/usr/bin/env bash
# Intentionally reproduces bugs; PASS here is NOT firmware acceptance.
set -euo pipefail
cd "$(dirname "$0")/../.."
work="$(mktemp -d)"
trap 'rm -rf "$work"' EXIT
"${CXX:-g++}" -std=c++17 -O1 -g -fno-pie -no-pie -fsanitize=address,undefined \
 -DARCH_PORTDUINO -DARDUINO_ARCH_ESP32 -DARCH_ESP32 -DHORIZON_PANEL_35 \
 -Itools/tests/fixtures/radio_boundary/persistence -Itools/tests/fixtures/radio_boundary -Isrc \
 src/horizon/HorizonStore.cpp src/horizon/HorizonStrings.cpp \
 tools/audit/reproduce_store_findings.cpp -o "$work/reproduce"
ASAN_OPTIONS=detect_leaks=1:halt_on_error=1 UBSAN_OPTIONS=halt_on_error=1 "$work/reproduce"
