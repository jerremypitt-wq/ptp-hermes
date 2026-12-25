// Real pinned nanopb + generated descriptors and the actual patched NodeDB
// callback/load/migration snippets, driven by filesystem/power/NodeDB doubles.
// This is not the full firmware, ESP VFS, or a hardware/power-cut test.
#include "horizon/HorizonNodeDBGuard.h"
#include "meshtastic/deviceonly.pb.h"
#include "meshtastic/deviceonly_legacy.pb.h"
#include <pb_encode.h>
#include <algorithm>
#include <cassert>
#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <vector>

FakeFS fakeFS;
static const char *nodeDatabaseFileName = "/prefs/nodes.proto";
static const char *legacyPrefFileName = "/prefs/db.proto";
static constexpr size_t MAX_NUM_NODES = 4;
static constexpr size_t NODEDB_MIGRATION_LOAD_CEILING = 250;
#define DEVICESTATE_CUR_VER 25
#define DEVICESTATE_MIN_VER 24
#define MESHTASTIC_EXCLUDE_POSITIONDB 0
#define MESHTASTIC_EXCLUDE_TELEMETRYDB 0
#define MESHTASTIC_EXCLUDE_ENVIRONMENTDB 0
#define MESHTASTIC_EXCLUDE_STATUSDB 0
#define NODEINFO_BITFIELD_VIA_MQTT_MASK (1u << 2)
#define NODEINFO_BITFIELD_IS_FAVORITE_MASK (1u << 3)
#define NODEINFO_BITFIELD_IS_IGNORED_MASK (1u << 4)
#define NODEINFO_BITFIELD_HAS_USER_MASK (1u << 5)
#define NODEINFO_BITFIELD_IS_LICENSED_MASK (1u << 6)
#define NODEINFO_BITFIELD_IS_UNMESSAGABLE_MASK (1u << 7)
#define NODEINFO_BITFIELD_HAS_IS_UNMESSAGABLE_MASK (1u << 8)
#define NODEINFO_BITFIELD_HAS_SNR_MASK (1u << 10)
#define NODEINFO_BITFIELD_HAS_RF_HEAR_MASK (1u << 11)
template <typename... Args> static void logSink(const char *, Args &&...) {}
#define LOG_INFO(...) logSink(__VA_ARGS__)
#define LOG_DEBUG(...) logSink(__VA_ARGS__)
#define LOG_WARN(...) logSink(__VA_ARGS__)
#define LOG_ERROR(...) logSink(__VA_ARGS__)

size_t File::size() const
{
    if (!*this || isDirectory()) return 0;
    if (handle->fs->bogusZeroSize) return 0;
    return handle->fs->files.at(handle->path).size();
}
int File::available() const { return static_cast<int>(size() - handle->offset); }
size_t File::read(uint8_t *out, size_t count)
{
    if (!*this || isDirectory()) return 0;
    FakeFS &fs = *handle->fs;
    ++fs.readCalls;
    const auto &bytes = fs.files.at(handle->path);
    const size_t limit = std::min(bytes.size(), fs.failReadAfter);
    const size_t available = handle->offset < limit ? limit - handle->offset : 0;
    const size_t got = std::min(count, available);
    if (got) std::memcpy(out, bytes.data() + handle->offset, got);
    handle->offset += got;
    return got;
}
int File::read()
{
    uint8_t byte = 0;
    return read(&byte, 1) == 1 ? byte : EOF;
}
File FakeFS::open(const char *path, const char *mode)
{
    assert(std::strcmp(mode, FILE_O_READ) == 0);
    if (!mounted) return File{};
    if (std::strcmp(path, "/") == 0) {
        if (rootOpenFails) return File{};
        return File(std::make_shared<FakeHandle>(FakeHandle{this, path, 0, rootDirectory, false}));
    }
    if (std::strcmp(path, nodeDatabaseFileName) == 0) {
        ++nodeOpenCount;
        if (nodeOpenFails || nodeOpenCount == failNodeOpenNumber) return File{};
    }
    if (!files.count(path)) return File{};
    return File(std::make_shared<FakeHandle>(FakeHandle{this, path, 0, nodeIsDirectory, false}));
}

// --wrap=stat substitutes only the VFS probe; all parsing and gate logic is real.
extern "C" int __wrap_stat(const char *path, struct stat *info)
{
    constexpr const char prefix[] = "/horizon-test";
    assert(std::strncmp(path, prefix, sizeof(prefix) - 1) == 0);
    const std::string name(path + sizeof(prefix) - 1);
    int error = 0;
    if (name == legacyPrefFileName) error = fakeFS.legacyStatErr;
    if (name == nodeDatabaseFileName) {
        ++fakeFS.nodeStatCount;
        error = fakeFS.nodeStatErr;
    }
    if (error) { errno = error; return -1; }
    if (!fakeFS.files.count(name)) { errno = ENOENT; return -1; }
    std::memset(info, 0, sizeof(*info));
    info->st_mode = (fakeFS.nodeIsDirectory && name == nodeDatabaseFileName) ? S_IFDIR : S_IFREG;
    info->st_size = static_cast<off_t>(fakeFS.files.at(name).size());
    return 0;
}

struct FakeLock {
    int held = 0;
    void lock() { assert(!held); held = 1; }
    void unlock() { assert(held); held = 0; }
};
namespace concurrency {
struct LockGuard {
    FakeLock *lock;
    explicit LockGuard(FakeLock *p) : lock(p) { lock->lock(); }
    ~LockGuard() { lock->unlock(); }
};
}
static FakeLock spi;
static FakeLock *spiLock = &spi;
static HorizonNodeDBGuard::BootGate horizonNodeDBGate;
using NodeNum = uint32_t;
static bool isUsableSatelliteKey(NodeNum n) { return n != 0 && n != UINT32_MAX; }
static bool nodeInfoLiteHasSnr(const meshtastic_NodeInfoLite *n) { return (n->bitfield & NODEINFO_BITFIELD_HAS_SNR_MASK) != 0; }
static bool sanitizeUtf8(char *, size_t) { return false; } // valid ASCII migration fixture
static meshtastic_NodeDatabase nodeDatabase;
static std::map<NodeNum, meshtastic_PositionLite> *s_decodePositionsTarget = nullptr;
static std::map<NodeNum, meshtastic_DeviceMetrics> *s_decodeTelemetryTarget = nullptr;
static std::map<NodeNum, meshtastic_EnvironmentMetrics> *s_decodeEnvironmentTarget = nullptr;
static std::map<NodeNum, meshtastic_StatusMessage> *s_decodeStatusTarget = nullptr;

enum LoadFileResult { LOAD_SUCCESS = 1, NOT_FOUND, NO_FILESYSTEM, DECODE_FAILED, OTHER_FAILURE };
struct FakeWarm {
    void load() { if (fakeFS.warmLoadFails) HorizonStorageFault::noteWarmLoadFailure(); }
};
class NodeDB {
  public:
    FakeWarm warmStore;
    FakeLock satelliteMutex;
    std::map<NodeNum, meshtastic_PositionLite> nodePositions;
    std::map<NodeNum, meshtastic_DeviceMetrics> nodeTelemetry;
    std::map<NodeNum, meshtastic_EnvironmentMetrics> nodeEnvironment;
    std::map<NodeNum, meshtastic_StatusMessage> nodeStatus;
    std::vector<meshtastic_NodeInfoLite> *meshNodes = &nodeDatabase.nodes;
    size_t numMeshNodes = 0;
    bool migrationSavePending = false;
    LoadFileResult loadProto(const char *, size_t, size_t, const pb_msgdesc_t *, void *);
    bool migrateLegacyNodeDatabase();
    void armNodeDatabaseDecodeTargets();
    void disarmNodeDatabaseDecodeTargets();
    void loadNodePortion();
    void finishBoot();
    bool saveNodeDatabaseToDisk();
    size_t getMaxNodesAllocatedSize() const { return 30000; }
    void installDefaultNodeDatabase()
    {
        nodeDatabase.version = DEVICESTATE_CUR_VER;
        nodeDatabase.nodes.clear();
        numMeshNodes = 0;
        meshNodes = &nodeDatabase.nodes;
        nodePositions.clear(); nodeTelemetry.clear(); nodeEnvironment.clear(); nodeStatus.clear();
    }
};

// @PINNED_READCB@
// @PATCHED_CURRENT_CALLBACK@
// @PATCHED_LEGACY_CALLBACK@
// @PINNED_ARM_TARGETS@
// @PINNED_DISARM_TARGETS@
// @PATCHED_LOAD_PROTO@
// @PATCHED_MIGRATION@

void NodeDB::loadNodePortion()
{
    horizonNodeDBGate.begin();
    migrationSavePending = false;
    // @PATCHED_AUTO_RESET_CHECK@
    {
        concurrency::LockGuard guard(&satelliteMutex);
        armNodeDatabaseDecodeTargets();
    }
    struct Disarm {
        NodeDB &self;
        ~Disarm() { self.disarmNodeDatabaseDecodeTargets(); }
    } disarm{*this};
    // @PATCHED_LOAD_DECISION@
    // @PATCHED_WARM_LOAD_GATE@
}

static std::vector<uint8_t> encode(const pb_msgdesc_t *fields, const void *object)
{
    size_t size = 0;
    assert(pb_get_encoded_size(&size, fields, object));
    std::vector<uint8_t> bytes(size);
    pb_ostream_t stream = pb_ostream_from_buffer(bytes.data(), bytes.size());
    assert(pb_encode(&stream, fields, object));
    assert(stream.bytes_written == size);
    return bytes;
}

// @PATCHED_SAVE_GATE@
    ++fakeFS.writes;
    fakeFS.files[nodeDatabaseFileName] = encode(meshtastic_NodeDatabase_fields, &nodeDatabase);
    return true;
}

void NodeDB::finishBoot()
{
    // @PATCHED_BOOT_SAVE@
}

static std::vector<uint8_t> modern(unsigned n, uint32_t version = DEVICESTATE_CUR_VER)
{
    meshtastic_NodeDatabase db{};
    db.version = version;
    for (unsigned i = 0; i < n; ++i) {
        meshtastic_NodeInfoLite node = meshtastic_NodeInfoLite_init_zero;
        node.num = 100 + i;
        node.bitfield = NODEINFO_BITFIELD_HAS_USER_MASK;
        std::strcpy(node.short_name, "TST");
        node.public_key.size = 32;
        for (unsigned j = 0; j < 32; ++j) node.public_key.bytes[j] = static_cast<uint8_t>(i + j + 1);
        db.nodes.push_back(node);
    }
    return encode(meshtastic_NodeDatabase_fields, &db);
}

static std::vector<uint8_t> legacy(unsigned n)
{
    meshtastic_NodeDatabase_Legacy db{};
    db.version = 24;
    for (unsigned i = 0; i < n; ++i) {
        meshtastic_NodeInfoLite_Legacy node = meshtastic_NodeInfoLite_Legacy_init_zero;
        node.num = 100 + i;
        node.has_user = true;
        std::strcpy(node.user.short_name, "OLD");
        node.user.public_key.size = 32;
        for (unsigned j = 0; j < 32; ++j) node.user.public_key.bytes[j] = static_cast<uint8_t>(i + j + 1);
        db.nodes.push_back(node);
    }
    return encode(meshtastic_NodeDatabase_Legacy_fields, &db);
}

static std::vector<uint8_t> modernSpecial(const std::string &test)
{
    meshtastic_NodeDatabase db{};
    db.version = DEVICESTATE_CUR_VER;
    meshtastic_NodeInfoLite node = meshtastic_NodeInfoLite_init_zero;
    node.num = 100;
    node.bitfield = NODEINFO_BITFIELD_HAS_USER_MASK;
    node.public_key.size = 32;
    std::memset(node.public_key.bytes, 7, 32);
    if (test == "modern-zero-node") node.num = 0; // nonempty invalid slot
    if (test == "modern-broadcast") node.num = UINT32_MAX;
    if (test == "modern-partial-key") node.public_key.size = 5;
    if (test == "modern-zero-key") std::memset(node.public_key.bytes, 0, 32);
    db.nodes.push_back(node);
    if (test == "modern-duplicate") db.nodes.push_back(node);
    if (test == "modern-padding") {
        node.num = 101;
        db.nodes.push_back(node);
        db.nodes.resize(MAX_NUM_NODES); // stock writes zero-length padding submessages
    }
    return encode(meshtastic_NodeDatabase_fields, &db);
}

static std::vector<uint8_t> legacySpecial(const std::string &test)
{
    meshtastic_NodeDatabase_Legacy db{};
    db.version = 24;
    meshtastic_NodeInfoLite_Legacy node = meshtastic_NodeInfoLite_Legacy_init_zero;
    node.num = 100;
    node.has_user = true;
    std::strcpy(node.user.short_name, "OLD");
    node.user.public_key.size = 32;
    std::memset(node.user.public_key.bytes, 3, 32);
    if (test == "legacy-zero-node") node.num = 0;
    if (test == "legacy-broadcast") node.num = UINT32_MAX;
    if (test == "legacy-partial-key") node.user.public_key.size = 5;
    if (test == "legacy-zero-key") std::memset(node.user.public_key.bytes, 0, 32);
    if (test == "legacy-rich") {
        node.has_position = true;
        node.position.latitude_i = 123456;
        node.position.longitude_i = -234567;
        node.has_device_metrics = true;
        node.device_metrics.has_battery_level = true;
        node.device_metrics.battery_level = 77;
        node.is_favorite = true;
        node.is_ignored = true;
        node.snr = -3.5f;
        node.last_heard = 1670000000;
    }
    db.nodes.push_back(node);
    if (test == "legacy-duplicate") db.nodes.push_back(node);
    return encode(meshtastic_NodeDatabase_Legacy_fields, &db);
}

static void blocked(NodeDB &db, const std::vector<uint8_t> &before, bool existed = true)
{
    assert(HorizonStorageFault::radioSaveFailed());
    assert(!db.saveNodeDatabaseToDisk()); // direct self-care/reset write also blocked
    db.finishBoot();
    assert(!db.saveNodeDatabaseToDisk()); // not unlocked by the constructor
    assert(fakeFS.writes == 0 && fakeFS.removes == 0);
    if (existed) assert(fakeFS.files.at(nodeDatabaseFileName) == before);
    else assert(!fakeFS.files.count(nodeDatabaseFileName));
}

int main(int argc, char **argv)
{
    assert(argc == 2);
    assert(!HorizonStorageFault::radioSaveFailed());
    const std::string test = argv[1];
    NodeDB db;
    if (test == "presence") {
        using HorizonNodeDBGuard::Presence;
        auto statAs = [](int err, mode_t mode) {
            return [=](const char *, struct stat *s) {
                if (err) { errno = err; return -1; }
                s->st_mode = mode;
                return 0;
            };
        };
        assert(HorizonNodeDBGuard::probeWith(fakeFS, "/prefs/nodes.proto", statAs(ENOENT, 0)) == Presence::Missing);
        assert(HorizonNodeDBGuard::probeWith(fakeFS, "/prefs/nodes.proto", statAs(0, S_IFREG)) == Presence::Present);
        for (int err : {EIO, EACCES, EBADMSG, ENOMEM})
            assert(HorizonNodeDBGuard::probeWith(fakeFS, "/prefs/nodes.proto", statAs(err, 0)) == Presence::Error);
        assert(HorizonNodeDBGuard::probeWith(fakeFS, "/prefs/nodes.proto", statAs(0, S_IFDIR)) == Presence::Error);
        fakeFS.rootDirectory = false;
        assert(HorizonNodeDBGuard::probeWith(fakeFS, "/prefs/nodes.proto", statAs(ENOENT, 0)) == Presence::Error);
        fakeFS.rootDirectory = true; fakeFS.rootOpenFails = true;
        assert(HorizonNodeDBGuard::probeWith(fakeFS, "/prefs/nodes.proto", statAs(ENOENT, 0)) == Presence::Error);
        fakeFS.rootOpenFails = false; fakeFS.mounted = false;
        assert(HorizonNodeDBGuard::probeWith(fakeFS, "/prefs/nodes.proto", statAs(ENOENT, 0)) == Presence::Error);
        return 0;
    }
    if (test == "fresh") {
        db.loadNodePortion();
        assert(!HorizonStorageFault::radioSaveFailed());
        assert(!fakeFS.files.count(nodeDatabaseFileName));
        db.finishBoot();
        assert(fakeFS.writes == 1 && fakeFS.files.count(nodeDatabaseFileName));
        return 0;
    }
    if (test == "gate-sticky") {
        HorizonNodeDBGuard::BootGate gate;
        gate.begin(); gate.reject(); gate.begin(); gate.accept(true);
        assert(!gate.finishBoot());
        assert(gate.beforeWrite() == HorizonNodeDBGuard::Write::Denied);
        assert(HorizonStorageFault::radioSaveFailed());
        return 0;
    }
    std::vector<uint8_t> before = modern(2);
    if (test == "nested-node") before = {0x08, 25, 0x12, 0x02, 0x0a, 0};
    if (test == "nested-position") before = {0x08, 25, 0x1a, 0x02, 0x0a, 0};
    if (test == "nested-telemetry") before = {0x08, 25, 0x22, 0x02, 0x0a, 0};
    if (test == "nested-status") before = {0x08, 25, 0x2a, 0x02, 0x0a, 0};
    if (test == "nested-environment") before = {0x08, 25, 0x32, 0x02, 0x0a, 0};
    if (test == "empty") before.clear();
    if (test == "too-large") before.assign(40000, 0x80);
    if (test == "old-version") before = modern(1, 23);
    if (test == "future-version") before = modern(1, 26);
    if (test == "missing-version") before = {0x12, 0};
    if (test == "legacy" || test == "legacy-open-fail" || test == "legacy-full")
        before = legacy(test == "legacy-full" ? MAX_NUM_NODES : 2);
    if (test == "legacy-over-cap") before = legacy(MAX_NUM_NODES + 1);
    // Old User field is unknown to v25, so the first decode succeeds. The
    // legacy decoder must notice the invalid embedded User in the second pass.
    if (test == "legacy-nested") before = {0x08, 24, 0x12, 0x04, 0x12, 0x02, 0x08, 0x80};
    if (test == "modern-over-cap") before = modern(MAX_NUM_NODES + 1);
    if (test == "modern-zero-node" || test == "modern-broadcast" || test == "modern-partial-key" ||
        test == "modern-zero-key" || test == "modern-duplicate" || test == "modern-padding") before = modernSpecial(test);
    if (test == "legacy-zero-node" || test == "legacy-broadcast" || test == "legacy-partial-key" ||
        test == "legacy-zero-key" || test == "legacy-duplicate" || test == "legacy-rich") before = legacySpecial(test);
    if (test == "unknown-skip-read-fail") {
        before = {0x08, 25, 0xa2, 0x06, 100}; // unknown length-delimited field
        before.insert(before.end(), 100, 0x55);
        fakeFS.failReadAfter = 12;
    }
    const bool initiallyMissing = test == "no-mount" || test == "legacy-only";
    if (!initiallyMissing) fakeFS.files[nodeDatabaseFileName] = before;
    if (test == "no-mount") fakeFS.mounted = false;
    if (test == "legacy-only" || test == "legacy-plus-current")
        fakeFS.files[legacyPrefFileName] = {1, 2, 3};
    if (test == "legacy-stat-error") fakeFS.legacyStatErr = EIO;
    if (test == "node-stat-error") fakeFS.nodeStatErr = EIO;
    if (test == "open-error") fakeFS.nodeOpenFails = true;
    if (test == "directory") fakeFS.nodeIsDirectory = true;
    if (test == "zero-size") fakeFS.bogusZeroSize = true;
    if (test == "short-read") fakeFS.failReadAfter = 5;
    if (test == "legacy-open-fail") fakeFS.failNodeOpenNumber = 2;
    if (test == "warm-load-error") fakeFS.warmLoadFails = true;
    db.loadNodePortion();
    if (test == "warm-load-error") {
        assert(db.numMeshNodes == 2 && HorizonStorageFault::warmLoadFailed());
        blocked(db, before); // a warm failure freezes even an otherwise valid NodeDB
        return 0;
    }
    if (test == "valid" || test == "deferred" || test == "modern-padding") {
        assert(!HorizonStorageFault::radioSaveFailed());
        assert(db.numMeshNodes == 2 && nodeDatabase.nodes[0].num == 100);
        if (test == "deferred") {
            assert(db.saveNodeDatabaseToDisk());
            assert(fakeFS.writes == 0 && fakeFS.files.at(nodeDatabaseFileName) == before);
        }
        db.finishBoot();
        assert(fakeFS.writes == (test == "deferred" ? 1u : 0u));
        assert(db.saveNodeDatabaseToDisk());
        assert(fakeFS.writes == (test == "deferred" ? 2u : 1u));
        return 0;
    }
    if (test == "legacy" || test == "legacy-full" || test == "legacy-rich") {
        assert(!HorizonStorageFault::radioSaveFailed());
        assert(nodeDatabase.version == 25);
        assert(db.numMeshNodes == (test == "legacy-full" ? MAX_NUM_NODES : test == "legacy-rich" ? 1u : 2u));
        assert(nodeDatabase.nodes[0].public_key.size == 32 &&
               nodeDatabase.nodes[0].public_key.bytes[0] == (test == "legacy-rich" ? 3 : 1));
        if (test == "legacy-rich") {
            assert(db.nodePositions.at(100).latitude_i == 123456);
            assert(db.nodeTelemetry.at(100).battery_level == 77);
            assert(nodeDatabase.nodes[0].bitfield & NODEINFO_BITFIELD_IS_FAVORITE_MASK);
        }
        assert(fakeFS.files.at(nodeDatabaseFileName) == before && fakeFS.writes == 0);
        db.finishBoot();
        assert(fakeFS.writes == 1 && fakeFS.files.at(nodeDatabaseFileName) != before);
        return 0;
    }
    assert(nodeDatabase.nodes.empty()); // partial decodes were discarded from the RAM double
    blocked(db, before, !initiallyMissing);
    if (test == "legacy-only" || test == "legacy-plus-current")
        assert(fakeFS.files.at(legacyPrefFileName) == std::vector<uint8_t>({1, 2, 3}));
}
