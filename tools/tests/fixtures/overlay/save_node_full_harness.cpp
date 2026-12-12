// Runs the complete patched saveNodeDatabaseToDisk() with host doubles. It
// verifies early returns and hot-before-warm order, not actual ESP filesystem
// durability. The separate nanopb/CheckedTemp tests exercise the writer.
#include "horizon/HorizonStorageFault.h"
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#define MESHTASTIC_EXCLUDE_PKI_KEYGEN 0
#define MESHTASTIC_EXCLUDE_PKI 0
#define MESHTASTIC_EXCLUDE_POSITIONDB 1
#define MESHTASTIC_EXCLUDE_TELEMETRYDB 1
#define MESHTASTIC_EXCLUDE_ENVIRONMENTDB 1
#define MESHTASTIC_EXCLUDE_STATUSDB 1
#define WARM_NODE_COUNT 4
#define FSCom filesystem
#define LOG_ERROR(...) ((void)0)
#define LOG_DEBUG(...) ((void)0)

static bool powerSafe = true, busy = false, sizing = true, hotResult = true, warmResult = true;
static int mkdirs = 0, hotCalls = 0, warmCalls = 0;
static std::string trace;

// The real BootGate is exercised separately; its decisions are injected here.
namespace HorizonNodeDBGuard {
enum class Write { Allowed, Deferred, Denied };
struct Gate {
    Write decision = Write::Allowed;
    Write beforeWrite() { return decision; }
};
}
static HorizonNodeDBGuard::Gate horizonNodeDBGate;
static struct Owner {
    struct Key { size_t size = 32; } public_key;
    bool is_licensed = false;
} owner;
static bool powerHAL_isPowerLevelSafe() { return powerSafe; }
static struct XModem { bool isBusy() { return busy; } } xModem;
static struct Filesystem { bool mkdir(const char *) { ++mkdirs; return true; } } filesystem;
struct Lock { void lock() {} void unlock() {} };
static Lock filesystemLock, *spiLock = &filesystemLock;
namespace concurrency {
struct LockGuard { explicit LockGuard(Lock *) {} };
}
struct Database { std::vector<int> positions, telemetry, environment, status; } nodeDatabase;
static constexpr char nodeDatabaseFileName[] = "/prefs/nodes.proto";
static int meshtastic_NodeDatabase_msg = 0;
static const int *meshtastic_NodeDatabase_fields = &meshtastic_NodeDatabase_msg;
static bool pb_get_encoded_size(size_t *size, const int *, const Database *)
{
    *size = 8;
    return sizing;
}
namespace HorizonNodeDBSave {
static bool save(const char *, size_t, const int *, const Database *)
{
    ++hotCalls;
    trace += 'H';
    return hotResult;
}
}
class NodeDB {
  public:
    Lock satelliteMutex;
    struct Warm {
        bool saveIfDirty() { ++warmCalls; trace += 'W'; return warmResult; }
    } warmStore;
    bool saveNodeDatabaseToDisk();
};

// @PATCHED_FULL_NODE_SAVE@

int main(int argc, char **argv)
{
    assert(argc == 2);
    const std::string test = argv[1];
    NodeDB db;
    if (test == "no-key") owner.public_key.size = 0;
    if (test == "licensed") { owner.public_key.size = 0; owner.is_licensed = true; }
    if (test == "xmodem") busy = true;
    if (test == "deferred") horizonNodeDBGate.decision = HorizonNodeDBGuard::Write::Deferred;
    if (test == "denied") horizonNodeDBGate.decision = HorizonNodeDBGuard::Write::Denied;
    if (test == "power") powerSafe = false;
    if (test == "size") sizing = false;
    if (test == "hot-failure") hotResult = false;
    if (test == "warm-failure") warmResult = false;

    const bool ok = db.saveNodeDatabaseToDisk();
    const bool fault = HorizonStorageFault::radioSaveFailed();
    if (test == "success" || test == "licensed") {
        assert(ok && !fault && mkdirs == 1 && hotCalls == 1 && warmCalls == 1 && trace == "HW");
    } else if (test == "no-key" || test == "xmodem" || test == "deferred") {
        // These return true, but neither file was saved.
        assert(ok && !fault && mkdirs == 0 && hotCalls == 0 && warmCalls == 0 && trace.empty());
    } else if (test == "denied" || test == "power") {
        assert(!ok && fault && mkdirs == 0 && hotCalls == 0 && warmCalls == 0 && trace.empty());
    } else if (test == "size") {
        assert(!ok && fault && mkdirs == 1 && hotCalls == 0 && warmCalls == 0 && trace.empty());
    } else if (test == "hot-failure") {
        assert(!ok && fault && mkdirs == 1 && hotCalls == 1 && warmCalls == 0 && trace == "H");
    } else if (test == "warm-failure") {
        assert(!ok && fault && mkdirs == 1 && hotCalls == 1 && warmCalls == 1 && trace == "HW");
    } else {
        assert(false && "unknown test case");
    }
}
