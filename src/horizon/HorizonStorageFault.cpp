#include "horizon/HorizonStorageFault.h"
#include <atomic>

namespace {
// NodeDB и интерфейс могут вызываться из разных задач. Флаг не переносит
// других данных, поэтому для него достаточно relaxed ordering.
std::atomic<bool> radioSaveFailure{false};
std::atomic<bool> warmLoadFailure{false};
std::atomic<bool> radioAdmissionFailure{false};
} // namespace

namespace HorizonStorageFault {
void noteRadioSaveFailure()
{
    radioSaveFailure.store(true, std::memory_order_relaxed);
}

bool radioSaveFailed()
{
    return radioSaveFailure.load(std::memory_order_relaxed);
}

void noteWarmLoadFailure()
{
    warmLoadFailure.store(true, std::memory_order_relaxed);
    noteRadioSaveFailure();
}

bool warmLoadFailed()
{
    return warmLoadFailure.load(std::memory_order_relaxed);
}

void noteRadioAdmissionBlocked()
{
    radioAdmissionFailure.store(true, std::memory_order_relaxed);
}

bool radioAdmissionBlocked()
{
    return radioAdmissionFailure.load(std::memory_order_relaxed);
}
} // namespace HorizonStorageFault
