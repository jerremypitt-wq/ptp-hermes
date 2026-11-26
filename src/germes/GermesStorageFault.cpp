#include "germes/GermesStorageFault.h"
#include <atomic>

namespace {
// NodeDB и интерфейс могут вызываться из разных задач. Флаг не переносит
// других данных, поэтому для него достаточно relaxed ordering.
std::atomic<bool> radioSaveFailure{false};
} // namespace

namespace GermesStorageFault {
void noteRadioSaveFailure()
{
    radioSaveFailure.store(true, std::memory_order_relaxed);
}

bool radioSaveFailed()
{
    return radioSaveFailure.load(std::memory_order_relaxed);
}
} // namespace GermesStorageFault
