// The patched saveToDisk body is copied verbatim into this host-only harness.
// Power, retries, filesystem readability, time and format are doubles. This
// does not compile the whole Meshtastic NodeDB or exercise a real filesystem.
#include "horizon/HorizonStorageFault.h"
#include <cassert>
#include <cstddef>
#include <cstring>
#include <thread>

static bool powerValues[8];
static bool saveValues[4];
static size_t powerLength = 0, saveLength = 0, powerIndex = 0, saveIndex = 0;
static int delays = 0, probes = 0, formats = 0;
static bool readable = false;
static bool powerHAL_isPowerLevelSafe() { assert(powerIndex < powerLength); return powerValues[powerIndex++]; }
static bool filesystemStillReadable() { ++probes; return readable; }
static void delay(int milliseconds) { assert(milliseconds == 150); ++delays; }
[[maybe_unused]] static bool fsFormat() { ++formats; return true; }
#define LOG_DEBUG(...) ((void)0)
#define LOG_WARN(...) ((void)0)
#define LOG_ERROR(...) ((void)0)

class NodeDB {
  public:
    bool saveToDisk(int saveWhat);
    bool saveToDiskNoRetry(int saveWhat)
    {
        assert(saveWhat == 5 || saveWhat == 0);
        assert(saveIndex < saveLength);
        return saveValues[saveIndex++];
    }
};

// @PATCHED_SAVE_TO_DISK@

// Exercise the actual patched node-save call, independently of saveToDisk:
// upstream also calls this directly during self-care and deliberate reset.
static const char *nodeDatabaseFileName = "nodes.proto";
static int meshtastic_NodeDatabase_msg = 0;
static const int *meshtastic_NodeDatabase_fields = &meshtastic_NodeDatabase_msg;
static bool pretendWriteResult = true, pretendSizeResult = true, pretendWarmResult = true, sawAtomic = false;
static int warmCalls = 0;
static bool pb_get_encoded_size(size_t *size, const int *, const int *)
{
    *size = 4;
    return pretendSizeResult;
}
namespace HorizonNodeDBSave {
static bool save(const char *, size_t, const int *, const int *)
{
    sawAtomic = true;
    return pretendWriteResult;
}
}
static struct {
    bool saveIfDirty() { ++warmCalls; return pretendWarmResult; }
} warmStore;
static bool directNodeSave(bool result, bool sizing = true, bool warm = true)
{
    pretendWriteResult = result; pretendSizeResult = sizing; pretendWarmResult = warm;
    int nodeDatabase = 0;
    // @PATCHED_NODE_SAVE_SNIPPET@
    // @PATCHED_WARM_COMMIT@
    return ok;
}
static bool directNodePower(bool safe)
{
    if (!safe) {
        // @PATCHED_NODE_POWER_SNIPPET@
    }
    return true;
}

static void configure(const char *powers, const char *saves, bool canRead)
{
    powerLength = std::strlen(powers);
    saveLength = std::strlen(saves);
    assert(powerLength <= 8 && saveLength <= 4);
    for (size_t i = 0; i < powerLength; ++i) powerValues[i] = powers[i] == '1';
    for (size_t i = 0; i < saveLength; ++i) saveValues[i] = saves[i] == '1';
    readable = canRead;
}

int main(int argc, char **argv)
{
    assert(argc == 2);
    assert(!HorizonStorageFault::radioSaveFailed());
    const char *test = argv[1];
    NodeDB db;
    if (std::strcmp(test, "direct-failure") == 0) {
        assert(!directNodeSave(false) && sawAtomic && warmCalls == 0);
        assert(HorizonStorageFault::radioSaveFailed());
        assert(directNodeSave(true) && warmCalls == 1); // a later success does not clear the warning
        assert(HorizonStorageFault::radioSaveFailed());
        return 0;
    }
    if (std::strcmp(test, "direct-success") == 0) {
        assert(directNodeSave(true) && sawAtomic && warmCalls == 1);
        assert(!HorizonStorageFault::radioSaveFailed());
        return 0;
    }
    if (std::strcmp(test, "direct-size-failure") == 0) {
        assert(!directNodeSave(true, false) && !sawAtomic && warmCalls == 0);
        assert(HorizonStorageFault::radioSaveFailed());
        return 0;
    }
    if (std::strcmp(test, "direct-warm-failure") == 0) {
        assert(!directNodeSave(true, true, false) && sawAtomic && warmCalls == 1);
        assert(HorizonStorageFault::radioSaveFailed());
        return 0;
    }
    if (std::strcmp(test, "direct-power") == 0) {
        assert(!directNodePower(false));
        assert(HorizonStorageFault::radioSaveFailed());
        assert(directNodePower(true));
        return 0;
    }
    bool result = false, wantResult = false, wantFlag = false;
    size_t wantSaves = 0, wantPowers = 0;
    int wantDelays = 0, wantProbes = 0, mask = 5;
    if (std::strcmp(test, "success") == 0) {
        configure("1", "1", false);
        wantResult = true; wantSaves = 1; wantPowers = 1;
    } else if (std::strcmp(test, "retry1") == 0) {
        configure("11", "01", false);
        wantResult = true; wantSaves = 2; wantPowers = 2; wantDelays = 1;
    } else if (std::strcmp(test, "retry2") == 0) {
        configure("111", "001", false);
        wantResult = true; wantSaves = 3; wantPowers = 3; wantDelays = 2;
    } else if (std::strcmp(test, "readable") == 0 || std::strcmp(test, "unreadable") == 0) {
        configure("1111", "000", std::strcmp(test, "readable") == 0);
        wantFlag = true; wantSaves = 3; wantPowers = 4; wantDelays = 2; wantProbes = 1;
    } else if (std::strcmp(test, "power-start") == 0 || std::strcmp(test, "power-zero-mask") == 0) {
        configure("0", "", false);
        mask = std::strcmp(test, "power-zero-mask") == 0 ? 0 : 5;
        wantFlag = mask != 0; wantPowers = 1;
    } else if (std::strcmp(test, "power-retry1") == 0) {
        configure("10", "0", false);
        wantFlag = true; wantSaves = 1; wantPowers = 2; wantDelays = 1;
    } else if (std::strcmp(test, "power-retry2") == 0) {
        configure("110", "00", false);
        wantFlag = true; wantSaves = 2; wantPowers = 3; wantDelays = 2;
    } else if (std::strcmp(test, "power-final") == 0) {
        configure("1110", "000", false);
        wantFlag = true; wantSaves = 3; wantPowers = 4; wantDelays = 2;
    } else if (std::strcmp(test, "atomic-flag") == 0) {
        // No clear/reset API: once reported, even later calls cannot clear it.
        std::thread first([] { for (int i = 0; i < 10000; ++i) HorizonStorageFault::noteRadioSaveFailure(); });
        std::thread second([] { for (int i = 0; i < 10000; ++i) (void)HorizonStorageFault::radioSaveFailed(); });
        first.join(); second.join();
        assert(HorizonStorageFault::radioSaveFailed());
        configure("1", "1", false);
        assert(db.saveToDisk(5));
        assert(HorizonStorageFault::radioSaveFailed());
        return 0;
    } else {
        assert(false && "unknown case");
    }
    result = db.saveToDisk(mask);
    assert(result == wantResult);
    assert(HorizonStorageFault::radioSaveFailed() == wantFlag);
    assert(saveIndex == wantSaves && powerIndex == wantPowers);
    assert(delays == wantDelays && probes == wantProbes && formats == 0);
}
