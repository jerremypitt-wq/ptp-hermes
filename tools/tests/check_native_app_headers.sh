#!/usr/bin/env bash
# Actual pinned RadioLib Arduino API + actual sketch logic. Platform/display
# remain host stubs: NOT an ESP build or a hardware test.
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
work="$(mktemp -d)"
trap 'rm -rf "$work"' EXIT
curl --fail --silent --show-error --location --retry 3 \
  'https://codeload.github.com/jgromes/RadioLib/tar.gz/510e00cfb05bbc3c2b7b524262785454944adb6e' \
  | tar -xz -C "$work" --strip-components=1
python3 - "$ROOT" "$work/app.cpp" <<'PY'
from pathlib import Path
import sys
root, out = map(Path, sys.argv[1:])
s = (root / 'native-app/src/main.cpp').read_text()
old = '#include "../../variants/elecrow-adv-70/config.h"'
assert s.count(old) == 1
out.write_text(s.replace(old, '#include "Panel.h"'))
PY
"${CXX:-g++}" -std=c++17 -fsyntax-only -DARDUINO=10819 -DARDUINO_ARCH_ESP32 \
  -DRADIOLIB_STATIC_ONLY=1 -DRADIOLIB_SPI_PARANOID=1 \
  -I "$work/src" -I "$ROOT/tools/tests/fixtures/native_app" "$work/app.cpp"
echo 'Native app / actual RadioLib Arduino API: PASS; board/display stubs, not ESP compilation'
