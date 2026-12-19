// Patched WarmNodeStore load/save and checked temp files on host doubles,
// using pinned ErriezCRC32 1.0.1. Not ESP/LittleFS hardware.
#include "configuration.h"
#include "SafeFile.h"
#include "horizon/HorizonNodeDBGuard.h"
#include "horizon/HorizonAtomicFile.h"
#include "ErriezCRC32.h"
#include <algorithm>
#include <cassert>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

FakeFS fakeFS;
static FakeLock fakeLock;
FakeLock *spiLock = &fakeLock;
static const char *const warmName = "/prefs/warm.dat";
static const char *const warmTmp = "/prefs/warm.dat.tmp";
static bool safePower = true;
static bool powerHAL_isPowerLevelSafe() { return safePower; }

FakeHandle::~FakeHandle()
{
    if (!closed && path == warmTmp) {
        assert(spiLock->held); // aborted SafeFile is destroyed while locked
        ++fs->abortCloses;
    }
}
void File::close()
{
    assert(spiLock->held);
    if (handle) handle->closed = true;
}
size_t File::size() const
{
    assert(spiLock->held);
    if (!*this || isDirectory()) return 0;
    if (handle->path == warmName && handle->fs->badSize) return 0;
    if (handle->path == warmTmp && handle->fs->badTempSize) return 0;
    return handle->fs->files.at(handle->path).size();
}
size_t File::read(uint8_t *out, size_t count)
{
    assert(spiLock->held);
    if (!*this || isDirectory()) return 0;
    FakeFS &fs = *handle->fs;
    const auto &bytes = fs.files.at(handle->path);
    const size_t limit = handle->path == warmName ? std::min(bytes.size(), fs.readLimit) :
                         handle->path == warmTmp ? std::min(bytes.size(), fs.tempReadLimit) : bytes.size();
    const size_t available = handle->position < limit ? limit - handle->position : 0;
    const size_t got = std::min(count, available);
    if (got) {
        std::memcpy(out, bytes.data() + handle->position, got);
        if (handle->path == warmTmp && fs.corruptReadback && handle->position == 0) out[0] ^= 1;
    }
    handle->position += got;
    return got;
}
int File::read()
{
    uint8_t byte = 0;
    return read(&byte, 1) == 1 ? byte : EOF;
}
size_t File::write(uint8_t ch) { return write(&ch, 1); }
size_t File::write(const uint8_t *data, size_t size)
{
    assert(spiLock->held);
    if (!*this) return 0;
    FakeFS &fs = *handle->fs;
    ++fs.writeCalls;
    size_t count = size;
    if (fs.shortWriteAt == fs.writeCalls) count = size ? size - 1 : 0;
    auto &bytes = fs.files[handle->path];
    bytes.insert(bytes.end(), data, data + count);
    if (fs.xorCollision && fs.writeCalls == 2 && count >= 2) {
        bytes[bytes.size() - 1] ^= 1;
        bytes[bytes.size() - 2] ^= 1; // preserves SafeFile's one-byte XOR
    }
    return count;
}
bool FakeFS::remove(const char *path)
{
    assert(spiLock->held);
    ++removes;
    if (failTempRemoval && std::string(path) == warmTmp) return false;
    return files.erase(path) != 0;
}
File FakeFS::open(const char *path, const char *mode)
{
    assert(spiLock->held);
    if (!mounted) return File{};
    const std::string name(path);
    if (name == "/") {
        if (rootOpenFails) return File{};
        return File(std::make_shared<FakeHandle>(FakeHandle{this, name, 0, rootDirectory, false}));
    }
    if (name == warmName && warmOpenFails) return File{};
    if (mode[0] == 'w') {
        if (failTempOpen) return File{};
        files[name].clear();
    } else if (!exists(path) || (name == warmTmp && failTempReadOpen)) {
        return File{};
    }
    const bool directory = (name == warmName && warmIsDirectory) || (name == warmTmp && tempIsDirectory);
    return File(std::make_shared<FakeHandle>(FakeHandle{this, name, 0, directory, false}));
}
bool renameFile(const char *from, const char *to)
{
    concurrency::LockGuard guard(spiLock);
    ++fakeFS.renames;
    if (fakeFS.failRename || !fakeFS.exists(from)) return false;
    fakeFS.files[to] = fakeFS.files[from];
    fakeFS.files.erase(from);
    return true;
}
extern "C" int __wrap_stat(const char *path, struct stat *info)
{
    assert(spiLock->held);
    constexpr const char prefix[] = "/horizon-warm";
    assert(std::strncmp(path, prefix, sizeof(prefix) - 1) == 0);
    const std::string name(path + sizeof(prefix) - 1);
    assert(name == warmName);
    if (fakeFS.statError) { errno = fakeFS.statError; return -1; }
    if (!fakeFS.files.count(name)) { errno = ENOENT; return -1; }
    std::memset(info, 0, sizeof(*info));
    info->st_mode = fakeFS.warmIsDirectory ? S_IFDIR : S_IFREG;
    info->st_size = static_cast<off_t>(fakeFS.files.at(name).size());
    return 0;
}

using NodeNum = uint32_t;
#define WARM_NODE_COUNT 4
// @PINNED_WARM_ENTRY_DEFINITIONS@
// @PINNED_WARM_HEADER_DEFINITIONS@
// @PATCHED_WARM_FILE_STATE@

class WarmNodeStore {
  public:
    WarmNodeEntry storage[WARM_NODE_COUNT]{};
    WarmNodeEntry *entries = storage;
    bool dirty = false;
    void load();
    bool save();
    bool saveIfDirty();
    void stage(unsigned slot, NodeNum num, uint8_t byte)
    {
        assert(slot < WARM_NODE_COUNT);
        storage[slot].num = num;
        storage[slot].last_heard = 0x180;
        std::memset(storage[slot].public_key, byte, sizeof(storage[slot].public_key));
        dirty = true;
    }
};
// @PINNED_PACK_ENTRIES@
// @PATCHED_WARM_LOAD@
// @PATCHED_WARM_SAVE@
// @PINNED_WARM_SAVE_IF_DIRTY@

static std::vector<uint8_t> snapshot(uint32_t magic, unsigned count)
{
    assert(count <= WARM_NODE_COUNT);
    WarmNodeEntry records[WARM_NODE_COUNT]{};
    for (unsigned i = 0; i < count; ++i) {
        records[i].num = 100 + i;
        records[i].last_heard = 0x1ff;
        std::memset(records[i].public_key, static_cast<int>(i + 1), sizeof(records[i].public_key));
    }
    WarmStoreHeader h{};
    h.magic = magic; h.count = static_cast<uint16_t>(count); h.entrySize = sizeof(WarmNodeEntry);
    h.crc = crc32Buffer(records, count * sizeof(WarmNodeEntry));
    std::vector<uint8_t> bytes(sizeof(h) + count * sizeof(WarmNodeEntry));
    std::memcpy(bytes.data(), &h, sizeof(h));
    std::memcpy(bytes.data() + sizeof(h), records, count * sizeof(WarmNodeEntry));
    return bytes;
}
static WarmStoreHeader header(const std::vector<uint8_t> &bytes)
{
    assert(bytes.size() >= sizeof(WarmStoreHeader));
    WarmStoreHeader h{};
    std::memcpy(&h, bytes.data(), sizeof(h));
    return h;
}
static void replaceHeader(std::vector<uint8_t> &bytes, const WarmStoreHeader &h)
{
    assert(bytes.size() >= sizeof(h));
    std::memcpy(bytes.data(), &h, sizeof(h));
}
static void modifyRecord(std::vector<uint8_t> &bytes, unsigned index, NodeNum num)
{
    WarmStoreHeader h = header(bytes);
    assert(index < h.count);
    WarmNodeEntry record{};
    const size_t offset = sizeof(h) + index * sizeof(record);
    std::memcpy(&record, bytes.data() + offset, sizeof(record));
    record.num = num;
    std::memcpy(bytes.data() + offset, &record, sizeof(record));
    h.crc = crc32Buffer(bytes.data() + sizeof(h), h.count * sizeof(record));
    replaceHeader(bytes, h);
}

int main(int argc, char **argv)
{
    assert(argc == 2);
    assert(!HorizonStorageFault::radioSaveFailed());
    const std::string test = argv[1];
    WarmNodeStore store;
    if (test == "fresh") {
        store.load();
        assert(!HorizonStorageFault::warmLoadFailed());
        store.stage(0, 999, 5);
        assert(store.saveIfDirty() && !store.dirty);
        assert(fakeFS.files.count(warmName) && !fakeFS.files.count(warmTmp));
        assert(fakeFS.removes == 0 && fakeFS.renames == 1);
        WarmNodeStore reload; reload.load();
        assert(!HorizonStorageFault::radioSaveFailed());
        assert(reload.storage[0].num == 999 && reload.storage[0].public_key[0] == 5);
        return 0;
    }
    uint32_t magic = WARM_STORE_MAGIC;
    if (test == "legacy-v1") magic = WARM_STORE_MAGIC_V1;
    if (test == "legacy-v2") magic = WARM_STORE_MAGIC_V2;
    std::vector<uint8_t> old = snapshot(magic, test == "empty-valid" || test == "empty-crc" ? 0 : 2);
    if (test == "bad-magic" || test == "bad-reserved" || test == "bad-entry-size" || test == "over-cap" ||
        test == "empty-crc") {
        WarmStoreHeader h = header(old);
        if (test == "bad-magic") h.magic ^= 1;
        if (test == "bad-reserved") h.reserved = 1;
        if (test == "bad-entry-size") ++h.entrySize;
        if (test == "over-cap") h.count = WARM_NODE_COUNT + 1;
        if (test == "empty-crc") h.crc ^= 1;
        replaceHeader(old, h);
    }
    if (test == "bad-crc") old.back() ^= 1;
    if (test == "trailing") old.push_back(0);
    if (test == "zero-node") modifyRecord(old, 0, 0);
    if (test == "broadcast-node") modifyRecord(old, 0, UINT32_MAX);
    if (test == "duplicate-node") modifyRecord(old, 1, 100);
    if (test == "header-truncated") old.resize(5);
    fakeFS.files[warmName] = old;
    if (test == "no-mount") fakeFS.mounted = false;
    if (test == "root-open-fail") fakeFS.rootOpenFails = true;
    if (test == "root-not-directory") fakeFS.rootDirectory = false;
    if (test == "stat-error") fakeFS.statError = EIO;
    if (test == "open-error") fakeFS.warmOpenFails = true;
    if (test == "directory") fakeFS.warmIsDirectory = true;
    if (test == "size-error") fakeFS.badSize = true;
    if (test == "header-short-read") fakeFS.readLimit = 6;
    if (test == "entries-short-read") fakeFS.readLimit = sizeof(WarmStoreHeader) + 3;
    if (test == "allocation-error") store.entries = nullptr;
    store.load();

    if (test == "legacy-v1" || test == "legacy-v2") {
        assert(!HorizonStorageFault::warmLoadFailed() && store.dirty);
        assert(store.storage[0].num == 100 && store.storage[0].public_key[0] == 1);
        if (test == "legacy-v1") assert(store.storage[0].last_heard == 0);
        else assert((store.storage[0].last_heard & 0x40) == 0);
        assert(store.saveIfDirty() && header(fakeFS.files.at(warmName)).magic == WARM_STORE_MAGIC);
        return 0;
    }
    if (test == "valid" || test == "empty-valid") {
        assert(!HorizonStorageFault::radioSaveFailed() && !store.dirty);
        if (test == "valid") assert(store.storage[1].num == 101 && store.storage[1].public_key[0] == 2);
        else assert(store.storage[0].num == 0);
        assert(store.saveIfDirty() && fakeFS.files.at(warmName) == old);
        return 0;
    }
    const bool writeCase = test.rfind("write-", 0) == 0 || test == "xor-collision";
    if (writeCase) {
        assert(!HorizonStorageFault::warmLoadFailed());
        store.stage(2, 102, 3);
        if (test == "write-header-short") fakeFS.shortWriteAt = 1;
        if (test == "write-body-short") fakeFS.shortWriteAt = 2;
        if (test == "write-open-fail") fakeFS.failTempOpen = true;
        if (test == "write-stale-remove-fail") {
            fakeFS.files[warmTmp] = {7, 8}; fakeFS.failTempRemoval = true;
        }
        if (test == "write-rename-fail") fakeFS.failRename = true;
        if (test == "write-readback-fail") fakeFS.corruptReadback = true;
        if (test == "write-read-open-fail") fakeFS.failTempReadOpen = true;
        if (test == "write-read-short") fakeFS.tempReadLimit = sizeof(WarmStoreHeader) + 1;
        if (test == "write-bad-temp-size") fakeFS.badTempSize = true;
        if (test == "write-temp-directory") fakeFS.tempIsDirectory = true;
        if (test == "write-power-fail") safePower = false;
        if (test == "xor-collision") fakeFS.xorCollision = true;
        const bool result = store.saveIfDirty();
        // Paired corruption that passed the old one-byte XOR must now fail
        // before rename, just like every other simulated write failure.
        assert(!result && store.dirty && HorizonStorageFault::radioSaveFailed());
        assert(fakeFS.files.at(warmName) == old); // exact old bytes preserved
        fakeFS.shortWriteAt = 0; fakeFS.failTempOpen = false; fakeFS.failTempReadOpen = false;
        fakeFS.failTempRemoval = false; fakeFS.failRename = false; fakeFS.corruptReadback = false;
        fakeFS.tempReadLimit = static_cast<size_t>(-1); fakeFS.badTempSize = false;
        fakeFS.tempIsDirectory = false; fakeFS.xorCollision = false; safePower = true;
        assert(store.saveIfDirty() && !store.dirty);
        WarmNodeStore reload; reload.load();
        assert(reload.storage[0].num == 100 && reload.storage[1].num == 101 && reload.storage[2].num == 102);
        assert(HorizonStorageFault::radioSaveFailed()); // sticky despite retry
        return 0;
    }
    assert(HorizonStorageFault::warmLoadFailed() && HorizonStorageFault::radioSaveFailed());
    for (const auto &entry : store.storage) assert(entry.num == 0); // partial data cleared
    store.entries = store.storage; // even allocation recovery cannot authorize a write this boot
    store.stage(0, 999, 9);
    assert(!store.saveIfDirty() && store.dirty);
    assert(fakeFS.files.at(warmName) == old && fakeFS.renames == 0 && fakeFS.removes == 0);
}
