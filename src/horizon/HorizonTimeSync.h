#pragma once

#include <stddef.h>
#include <stdint.h>
#include <string.h>

// Существующая полезная нагрузка синхронизации времени Горизонта, не сетевой
// протокол HzMesh. Сам формат GMT1 не обеспечивает аутентификацию отправителя;
// доверие и защита от повторов должны обеспечиваться транспортом.
namespace HzTimeSync {
// Same existing network window for master time, POSITION, rx_time and dossier.
constexpr uint32_t minEpoch = 1704067200u; // 2024-01-01 UTC
constexpr uint32_t maxEpoch = 2082758400u; // 2036-01-01 UTC, exclusive
constexpr bool inRange(uint64_t t) { return t >= minEpoch && t < maxEpoch; }

constexpr size_t kSize = 8;
constexpr char kMagic[] = "GMT1";

inline void encode(uint32_t epoch, uint8_t out[kSize])
{
    memcpy(out, kMagic, 4);
    out[4] = (uint8_t)(epoch & 0xFF);
    out[5] = (uint8_t)((epoch >> 8) & 0xFF);
    out[6] = (uint8_t)((epoch >> 16) & 0xFF);
    out[7] = (uint8_t)((epoch >> 24) & 0xFF);
}

// Как и прежний обработчик, принимает дополнительные байты после первых 8.
// При ошибке не меняет epoch. Проверка диапазона времени остаётся у вызывающего.
inline bool decode(const uint8_t *payload, size_t size, uint32_t &epoch)
{
    if (!payload || size < kSize || memcmp(payload, kMagic, 4) != 0)
        return false;
    epoch = (uint32_t)payload[4] | ((uint32_t)payload[5] << 8) | ((uint32_t)payload[6] << 16) |
            ((uint32_t)payload[7] << 24);
    return true;
}
} // namespace HzTimeSync
