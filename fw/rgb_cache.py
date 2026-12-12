"""RETIRED 2.8.2 RGB patch: metadata for validated removal from libdeps only.

Reported boot failure on CrowPanel Advance 5 inch. Never enable this patch
in a build. Keep its exact signature so 2.8.3 can restore existing installs
without requiring deletion of dependencies or touching filesystem data.
"""
from pathlib import Path
SOURCE_HASH = 'e9148b9bab4887ac8260217fc36fc674add8346532202955d991456a99f5e846'
RELATIVE = 'src/lgfx/v1/platforms/esp32s3/Bus_RGB.cpp'
PATCHES = (
    (b'    auto dev = getDev(me->config().port);',
     b'    auto dev = &LCD_CAM; // Horizon: no flash-resident calls in cache-off ISR', 1),
    (b'    int isr_flags = ESP_INTR_FLAG_INTRDISABLED | ESP_INTR_FLAG_SHARED;',
     b'    int isr_flags = ESP_INTR_FLAG_INTRDISABLED | ESP_INTR_FLAG_SHARED | ESP_INTR_FLAG_IRAM;', 1),
)

def installed(libdeps):
    return sorted(p.parents[5] for p in Path(libdeps).glob('*/' + RELATIVE))

def prepare(root, manager, revert=True):
    if not revert:
        raise ValueError("2.8.2 RGB patch is retired after reported boot failure; restoration only")
    return [manager.prepare_managed(str(Path(root)/RELATIVE), SOURCE_HASH, PATCHES, revert=revert)]
