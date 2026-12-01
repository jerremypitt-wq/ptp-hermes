"""Reversible, pinned LovyanGFX 1.2.28 RGB cache-off interrupt fix.

Only safe with the Bus_RGB instance in internal RAM (GermesRgbAllocation.h).
Does not supply an internal bounce framebuffer or promise zero visual noise.
"""
from pathlib import Path
SOURCE_HASH = 'e9148b9bab4887ac8260217fc36fc674add8346532202955d991456a99f5e846'
RELATIVE = 'src/lgfx/v1/platforms/esp32s3/Bus_RGB.cpp'
PATCHES = (
    (b'    auto dev = getDev(me->config().port);',
     b'    auto dev = &LCD_CAM; // Germes: no flash-resident calls in cache-off ISR', 1),
    (b'    int isr_flags = ESP_INTR_FLAG_INTRDISABLED | ESP_INTR_FLAG_SHARED;',
     b'    int isr_flags = ESP_INTR_FLAG_INTRDISABLED | ESP_INTR_FLAG_SHARED | ESP_INTR_FLAG_IRAM;', 1),
)

def installed(libdeps):
    return sorted(p.parents[5] for p in Path(libdeps).glob('*/' + RELATIVE))

def prepare(root, manager, revert=False):
    return [manager.prepare_managed(str(Path(root)/RELATIVE), SOURCE_HASH, PATCHES, revert=revert)]
