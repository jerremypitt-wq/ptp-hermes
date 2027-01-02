// Actual patched pinned NodeDB admission, cleanup, self-care and identity
// methods with host doubles and pinned generated protobuf types. This does not
// execute the full firmware, real radio stack, ESP filesystem or power cuts.
#include "horizon/HorizonNodeDBGuard.h"
#include "meshtastic/deviceonly.pb.h"
#include <algorithm>
#include <cassert>
#include <cstdint>
#include <cstring>
#include <map>
#include <string>
#include <vector>

using NodeNum = uint32_t;
// Contact container is a host double; User and NodeInfo are pinned protobufs.
struct meshtastic_SharedContact {
    NodeNum node_num = 0;
    bool has_user = false;
    meshtastic_User user = meshtastic_User_init_zero;
    bool manually_verified = false;
    bool should_ignore = false;
};
#define MAX_NUM_NODES 4
#define MINIMUM_SAFE_FREE_HEAP 1024
#define HAS_TRAFFIC_MANAGEMENT 0
#define HAS_SCREEN 0
#define MESHTASTIC_EXCLUDE_PKI 1
#define SEGMENT_NODEDATABASE 1
#define ONE_MINUTE_MS 60000
#define NODEINFO_BITFIELD_IS_FAVORITE_MASK (1u << 3)
#define NODEINFO_BITFIELD_IS_IGNORED_MASK (1u << 4)
#define NODEINFO_BITFIELD_IS_KEY_MANUALLY_VERIFIED_MASK (1u << 12)
#ifndef WARM_NODE_COUNT
#define WARM_NODE_COUNT 4
#endif
#define NODEINFO_BITFIELD_HAS_XEDDSA_SIGNED_MASK (1u << 9)
template <typename... Args> static void logSink(const char *, Args &&...) {}
#define LOG_INFO(...) logSink(__VA_ARGS__)
#define LOG_DEBUG(...) logSink(__VA_ARGS__)
#define LOG_WARN(...) logSink(__VA_ARGS__)
#define LOG_ERROR(...) logSink(__VA_ARGS__)
#define LOG_MIGRATION(...) logSink(__VA_ARGS__)

// @PINNED_WARM_ENTRY_DEFINITIONS@

static HorizonNodeDBGuard::BootGate horizonNodeDBGate;
static meshtastic_NodeDatabase nodeDatabase;
static meshtastic_User owner = meshtastic_User_init_zero;
static struct { NodeNum my_node_num = 1; } myNodeInfo;
static struct {
    struct { struct { uint8_t bytes[32]{}; size_t size = 32; } public_key; } security;
    struct { meshtastic_Config_DeviceConfig_Role role = meshtastic_Config_DeviceConfig_Role_CLIENT; } device;
} config;
static constexpr const char *PROTECTED_CAP_WARN_FMT = "protected cap";
enum class KeyCommitTrust { ManuallyVerified, AdminChannelProven };
struct Throttle { static bool isWithinTimespanMs(uint32_t, uint32_t) { return false; } };
static uint32_t millis() { return 123; }
static void printBytes(const char *, const uint8_t *, size_t) {}
static NodeNum derivedNum = 500;
static uint32_t crc32Buffer(const void *, size_t) { return derivedNum; }
static struct Memory { unsigned free = 10000; unsigned getFreeHeap() const { return free; } } memGet;
static struct FakeService { unsigned identityGeneration = 0; void nudgeFromNum() {} } *service = nullptr;
static unsigned copyUserCount = 0, writes = 0, erased = 0, defaultInstalls = 0, demotions = 0;
namespace memaudit { static void set(const char *, size_t) {} }
namespace TypeConversions {
static void CopyUserToNodeInfoLite(meshtastic_NodeInfoLite *node, const meshtastic_User &user)
{
    ++copyUserCount;
    node->public_key.size = user.public_key.size;
    std::memcpy(node->public_key.bytes, user.public_key.bytes, sizeof(node->public_key.bytes));
}
}
static bool memfll(const uint8_t *bytes, uint8_t value, size_t length)
{
    return std::all_of(bytes, bytes + length, [value](uint8_t b) { return b == value; });
}
static void nodeInfoLiteSetBit(meshtastic_NodeInfoLite *node, uint32_t mask, bool enabled)
{
    if (enabled) node->bitfield |= mask; else node->bitfield &= ~mask;
}
static bool nodeInfoLiteIsKeyManuallyVerified(const meshtastic_NodeInfoLite *node)
{
    return (node->bitfield & NODEINFO_BITFIELD_IS_KEY_MANUALLY_VERIFIED_MASK) != 0;
}
#if WARM_NODE_COUNT > 0
static uint8_t warmProtectedCategory(const meshtastic_NodeInfoLite &) { return 0; }
static bool nodeInfoLiteHasXeddsaSigned(const meshtastic_NodeInfoLite *) { return false; }
struct FakeWarm {
    std::map<NodeNum, WarmNodeEntry> entries;
    unsigned absorbs = 0, takes = 0, removes = 0, saves = 0;
    bool absorb(NodeNum, uint32_t, const uint8_t *, uint8_t, uint8_t, bool) { ++absorbs; return true; }
    bool take(NodeNum n, WarmNodeEntry &out)
    {
        ++takes;
        auto it = entries.find(n);
        if (it == entries.end()) return false;
        out = it->second; entries.erase(it); return true;
    }
    void remove(NodeNum n) { ++removes; entries.erase(n); }
    bool contains(NodeNum n) const { return entries.count(n) != 0; }
    bool copyKey(NodeNum n, uint8_t out[32]) const
    {
        const auto it = entries.find(n);
        if (it == entries.end() || memfll(it->second.public_key, 0, sizeof(it->second.public_key))) return false;
        std::memcpy(out, it->second.public_key, sizeof(it->second.public_key));
        return true;
    }
    bool saveIfDirty() { ++saves; return true; }
};
#endif

class NodeDB {
  public:
    std::vector<meshtastic_NodeInfoLite> *meshNodes = &nodeDatabase.nodes;
    pb_size_t numMeshNodes = 0;
#if WARM_NODE_COUNT > 0
    FakeWarm warmStore;
    void demoteOldestHotNodesToWarm() { ++demotions; }
#endif
    bool trimSatellites = false;
    meshtastic_NodeInfoLite *updateGUIforNode = nullptr;
    uint32_t lastNodeDbSave = 0;
    NodeNum getNodeNum() const { return myNodeInfo.my_node_num; }
    bool isFull();
    meshtastic_NodeInfoLite *getMeshNode(NodeNum);
    meshtastic_NodeInfoLite *getOrCreateMeshNode(NodeNum);
    void cleanupMeshDB();
    void nodeDBSelfCare();
    void removeNodeByNum(NodeNum);
    bool createNewIdentity();
    void addFromContact(meshtastic_SharedContact);
    bool updateUser(uint32_t, meshtastic_User &, uint8_t, bool);
    void commitRemoteKey(NodeNum, const uint8_t *, KeyCommitTrust);
    bool isKnownXeddsaSigner(NodeNum) const { return false; }
    bool setProtectedFlag(meshtastic_NodeInfoLite *n, uint32_t flag, bool value)
    {
        nodeInfoLiteSetBit(n, flag, value);
        return true;
    }
    void stampContactHeardNow(meshtastic_NodeInfoLite *) {}
    void sortMeshDB() {}
    void notifyObservers(bool) {}
    bool saveToDisk(int) { return saveNodeDatabaseToDisk(); }
    void eraseNodeSatellites(NodeNum) { ++erased; }
    bool enforceSatelliteCaps() { return trimSatellites; }
    void installDefaultNodeDatabase()
    {
        ++defaultInstalls;
        nodeDatabase.nodes.assign(MAX_NUM_NODES, meshtastic_NodeInfoLite{});
        numMeshNodes = 0;
        meshNodes = &nodeDatabase.nodes;
    }
    bool saveNodeDatabaseToDisk()
    {
        const auto decision = horizonNodeDBGate.beforeWrite();
        if (decision == HorizonNodeDBGuard::Write::Deferred) return true;
        if (decision == HorizonNodeDBGuard::Write::Denied) return false;
        ++writes;
        return true;
    }
};

// @PATCHED_IS_FULL@
// @PATCHED_GET_MESH_NODE@
// @PATCHED_GET_OR_CREATE@
// @PATCHED_CLEANUP@
// @PATCHED_SELFCARE@
// @PATCHED_REMOVE@
// @PATCHED_IDENTITY@
// @PATCHED_CONTACT@
// @PATCHED_UPDATE_USER@
// @PATCHED_COMMIT_REMOTE_KEY@

static meshtastic_NodeInfoLite node(NodeNum id, uint8_t key, bool hasUser = true)
{
    meshtastic_NodeInfoLite n = meshtastic_NodeInfoLite_init_zero;
    n.num = id;
    n.bitfield = hasUser ? (1u << 5) : 0;
    if (key) { n.public_key.size = 32; std::memset(n.public_key.bytes, key, 32); }
    return n;
}
static void loaded(NodeDB &db, std::vector<meshtastic_NodeInfoLite> values)
{
    nodeDatabase.nodes = std::move(values);
    db.meshNodes = &nodeDatabase.nodes;
    db.numMeshNodes = static_cast<pb_size_t>(nodeDatabase.nodes.size());
    owner.public_key.size = 32;
    std::memset(owner.public_key.bytes, 9, 32);
    horizonNodeDBGate.begin();
    horizonNodeDBGate.accept(false);
}
static void blocked(NodeDB &db)
{
    assert(HorizonStorageFault::radioSaveFailed());
    assert(!horizonNodeDBGate.finishBoot());
    assert(!db.saveNodeDatabaseToDisk() && writes == 0);
}

int main(int argc, char **argv)
{
    assert(argc == 2);
    const std::string test = argv[1];
    NodeDB db;
    if (test == "cleanup") {
        loaded(db, {node(1, 9), node(2, 7, false), node(3, 0, false), node(4, 8)});
        db.cleanupMeshDB();
        assert(db.numMeshNodes == 4 && db.getMeshNode(2)->public_key.bytes[0] == 7);
        assert(db.getMeshNode(3) && erased == 0);
#if WARM_NODE_COUNT > 0
        assert(db.warmStore.absorbs == 0);
#endif
        return 0;
    }
    if (test == "full" || test == "low-memory") {
        if (test == "full") loaded(db, {node(1, 9), node(2, 2), node(3, 3), node(4, 4)});
        else { loaded(db, {node(1, 9)}); memGet.free = 1; }
        const auto original = nodeDatabase.nodes;
        assert(db.getOrCreateMeshNode(1) != nullptr); // existing nodes remain accessible
        for (unsigned i = 0; i < 100; ++i) assert(db.getOrCreateMeshNode(100 + i) == nullptr);
        assert(HorizonStorageFault::radioAdmissionBlocked());
        assert(db.numMeshNodes == original.size() && nodeDatabase.nodes.size() == original.size());
        for (size_t i = 0; i < original.size(); ++i)
            assert(std::memcmp(&nodeDatabase.nodes[i], &original[i], sizeof(original[i])) == 0);
        assert(erased == 0 && writes == 0);
#if WARM_NODE_COUNT > 0
        assert(db.warmStore.absorbs == 0);
#endif
        return 0;
    }
    if (test == "invalid-inbound") {
        loaded(db, {node(1, 9), node(2, 7)});
        assert(!horizonNodeDBGate.finishBoot());
        const auto before = nodeDatabase.nodes;
        assert(!db.getOrCreateMeshNode(0) && !db.getOrCreateMeshNode(UINT32_MAX));
        meshtastic_SharedContact c{};
        c.node_num = 2; c.has_user = true; c.user.public_key.size = 32; // all zero
        db.addFromContact(c);
        c.node_num = 3; c.user.public_key.size = 5;
        db.addFromContact(c);
        c.has_user = false; c.user.public_key.size = 0;
        db.addFromContact(c);
        meshtastic_User u = meshtastic_User_init_zero;
        u.public_key.size = 3;
        assert(!db.updateUser(2, u, 0, false));
        assert(!db.updateUser(3, u, 0, false));
        u.public_key.size = 32; // all zero
        assert(!db.updateUser(2, u, 0, false));
        uint8_t zeroKey[32]{};
        db.commitRemoteKey(2, zeroKey, KeyCommitTrust::ManuallyVerified);
        db.commitRemoteKey(3, zeroKey, KeyCommitTrust::ManuallyVerified);
        assert(db.numMeshNodes == before.size() && !db.getMeshNode(3));
        for (size_t i = 0; i < before.size(); ++i)
            assert(std::memcmp(&nodeDatabase.nodes[i], &before[i], sizeof(before[i])) == 0);
        assert(copyUserCount == 0 && writes == 0 && !HorizonStorageFault::radioSaveFailed());

        // An absent key is different from an invalid one: the upstream
        // contact path must retain the previously saved valid key.
        c.node_num = 2; c.has_user = true; c.user.public_key.size = 0;
        db.addFromContact(c);
        assert(db.getMeshNode(2)->public_key.size == 32 && db.getMeshNode(2)->public_key.bytes[0] == 7);
        assert(writes == 1);
        u.public_key.size = 32; std::memset(u.public_key.bytes, 11, 32);
        assert(db.updateUser(3, u, 0, false));
        assert(db.getMeshNode(3)->public_key.bytes[0] == 11 && writes == 2);
        std::memset(zeroKey, 12, 32);
        db.commitRemoteKey(3, zeroKey, KeyCommitTrust::ManuallyVerified);
        assert(db.getMeshNode(3)->public_key.bytes[0] == 12);
        return 0;
    }
    if (test == "space") {
        loaded(db, {node(1, 9)});
        for (NodeNum i = 2; i <= 4; ++i) assert(db.getOrCreateMeshNode(i)->num == i);
        assert(!HorizonStorageFault::radioAdmissionBlocked() && db.numMeshNodes == MAX_NUM_NODES);
        return 0;
    }
#if WARM_NODE_COUNT > 0
    if (test == "warm-hit") {
        loaded(db, {node(1, 9)});
        WarmNodeEntry saved{}; saved.num = 20; saved.last_heard = 0x180;
        std::memset(saved.public_key, 42, 32); db.warmStore.entries[20] = saved;
        const auto *promoted = db.getOrCreateMeshNode(20);
        assert(promoted && promoted->public_key.size == 32 && promoted->public_key.bytes[0] == 42);
        assert(db.warmStore.takes == 1 && db.warmStore.entries.empty());
        return 0;
    }
#endif
    if (test == "self-full" || test == "self-over" || test == "self-key-mismatch" ||
        test == "self-key-missing" || test == "self-key-partial" || test == "self-key-zero" ||
        test == "self-invalid-no-row") {
        if (test == "self-full") loaded(db, {node(2, 2), node(3, 3), node(4, 4), node(5, 5)});
        else if (test == "self-over") loaded(db, {node(1, 9), node(2, 2), node(3, 3), node(4, 4), node(5, 5)});
        else if (test == "self-invalid-no-row") loaded(db, {node(2, 2), node(3, 3)});
        else loaded(db, {node(1, test == "self-key-mismatch" ? 8 : 9), node(2, 2)});
        if (test == "self-key-missing") owner.public_key.size = 0;
        if (test == "self-key-partial" || test == "self-invalid-no-row") owner.public_key.size = 5;
        if (test == "self-key-zero") std::memset(owner.public_key.bytes, 0, 32);
        const auto disk = nodeDatabase.nodes;
        db.nodeDBSelfCare();
        assert(defaultInstalls == 1 && demotions == 0);
        assert(disk.size() >= 2 && disk[1].num ==
               (test == "self-full" || test == "self-invalid-no-row" ? 3u : 2u));
        blocked(db);
        return 0;
    }
    if (test == "self-present" || test == "self-space") {
        if (test == "self-present") loaded(db, {node(2, 2), node(1, 9), node(3, 3), node(4, 4)});
        else loaded(db, {node(2, 2), node(3, 3)});
        db.nodeDBSelfCare();
        assert(db.meshNodes->at(0).num == 1 && db.getMeshNode(2)->public_key.bytes[0] == 2);
        assert(defaultInstalls == 0 && demotions == 0 && !HorizonStorageFault::radioSaveFailed());
        assert(!horizonNodeDBGate.finishBoot());
        assert(db.saveNodeDatabaseToDisk() && writes == 1);
        return 0;
    }
    if (test == "self-unprovisioned" || test == "self-keyless") {
        if (test == "self-unprovisioned") loaded(db, {});
        else loaded(db, {node(1, 0), node(2, 2)});
        owner.public_key.size = 0; // expected on a fresh/keyless device
        db.nodeDBSelfCare();
        assert(db.getMeshNode(1) && db.getMeshNode(1)->public_key.size == 0);
        assert(defaultInstalls == 0 && !HorizonStorageFault::radioSaveFailed());
        assert(!horizonNodeDBGate.finishBoot());
        // This fake checks the gate only; actual firmware can skip keyless saves.
        assert(db.saveNodeDatabaseToDisk() && writes == 1);
        return 0;
    }
#if WARM_NODE_COUNT > 0
    if (test == "self-warm-match" || test == "self-warm-keyless" || test == "self-warm-mismatch" ||
        test == "self-warm-owner-missing" || test == "self-warm-owner-zero") {
        loaded(db, {node(2, 2)});
        WarmNodeEntry saved{}; saved.num = 1;
        if (test != "self-warm-keyless")
            std::memset(saved.public_key, test == "self-warm-mismatch" ? 8 : 9, sizeof(saved.public_key));
        db.warmStore.entries[1] = saved;
        if (test == "self-warm-owner-missing" || test == "self-warm-keyless") owner.public_key.size = 0;
        if (test == "self-warm-owner-zero") std::memset(owner.public_key.bytes, 0, 32);
        db.nodeDBSelfCare();
        if (test == "self-warm-match" || test == "self-warm-keyless") {
            assert(defaultInstalls == 0 && !HorizonStorageFault::radioSaveFailed());
            assert(db.getMeshNode(1));
            assert(db.getMeshNode(1)->public_key.size == (test == "self-warm-match" ? 32u : 0u));
            assert(!horizonNodeDBGate.finishBoot());
            assert(db.saveNodeDatabaseToDisk() && writes == 1);
        } else {
            assert(defaultInstalls == 1 && db.warmStore.saves == 0);
            blocked(db); // RAM may change; no hot or warm persistence is attempted
        }
        return 0;
    }
#endif
    if (test == "identity-old" || test == "identity-new-collision") {
        if (test == "identity-old") { loaded(db, {node(1, 9), node(2, 2)}); derivedNum = 500; }
        else { loaded(db, {node(2, 2), node(500, 5)}); derivedNum = 500; }
        const auto disk = nodeDatabase.nodes;
        assert(db.createNewIdentity());
        assert(disk[1].num == (test == "identity-old" ? 2u : 500u));
        blocked(db); // RAM may change; the disk-write gate remains shut
        return 0;
    }
#if WARM_NODE_COUNT > 0
    if (test == "identity-old-warm" || test == "identity-new-warm") {
        loaded(db, {node(2, 2)}); derivedNum = 500;
        WarmNodeEntry saved{};
        saved.num = test == "identity-old-warm" ? 1 : 500;
        std::memset(saved.public_key, 42, sizeof(saved.public_key));
        db.warmStore.entries[saved.num] = saved;
        assert(db.createNewIdentity());
        blocked(db); // RAM may change, but neither store may be written
        assert(db.warmStore.saves == 0);
        return 0;
    }
#endif
    if (test == "fresh-identity") {
        loaded(db, {}); derivedNum = 500;
        assert(db.createNewIdentity() && !HorizonStorageFault::radioSaveFailed());
        assert(db.getMeshNode(500));
        assert(!horizonNodeDBGate.finishBoot());
        assert(db.saveNodeDatabaseToDisk() && writes == 1);
        return 0;
    }
    assert(false && "unknown case");
}
