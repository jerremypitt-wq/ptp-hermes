#pragma once
// Bus_RGB's IRAM VSYNC interrupt reads members of the panel object while
// the flash/PSRAM cache is disabled. Keep the object (not the framebuffer)
// in internal RAM. An ordinary new can otherwise use PSRAM on ESP32-S3.
#include <esp_heap_caps.h>
#include <cstddef>
#include <cstdlib>

class GermesRgbAllocation {
  public:
    static void *operator new(std::size_t size)
    {
        void *memory = heap_caps_malloc(size, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
        if (!memory) std::abort(); // same fail-stop contract as other driver allocations
        return memory;
    }
    static void operator delete(void *memory) noexcept { heap_caps_free(memory); }
};
