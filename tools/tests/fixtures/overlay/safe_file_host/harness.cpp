// Real pinned SafeFile.cpp and real writecb/saveProto bodies for the generic
// preference path. NodeDB uses a separate checked temp writer. FakeFS is not
// ESP LittleFS and does not model power loss or VFS semantics.
#include "SafeFile.h"
#include "horizon/HorizonStorageFault.h"
#include <algorithm>
#include <cassert>
#include <cstdint>
#include <vector>

FakeFS fakeFS;
static FakeLock fakeLock;
FakeLock *spiLock = &fakeLock;

FakeHandle::~FakeHandle()
{
    if (!closed) {
        // An aborted SafeFile is closed by File destruction. The production
        // code must still hold the shared SPI lock at that point.
        assert(spiLock->held);
        ++fs->abortCloses;
        closed = true;
    }
}
void File::close()
{
    assert(spiLock->held);
    if (handle) handle->closed = true;
}

bool FakeFS::remove(const char *path)
{
    ++removes;
    if (failTempRemoval && std::string(path).find(".tmp") != std::string::npos)
        return false;
    return files.erase(path) != 0;
}

File FakeFS::open(const char *path, const char *mode)
{
    const std::string name(path);
    if (mode[0] == 'w') {
        if (failTempOpen) return File();
        files[name].clear();
    } else if (!exists(path)) {
        return File();
    }
    auto h = std::make_shared<FakeHandle>();
    h->fs = this; h->path = name;
    return File(h);
}

size_t File::write(uint8_t ch) { return write(&ch, 1); }
size_t File::write(const uint8_t *data, size_t size)
{
    if (!*this) return 0;
    assert(spiLock->held);
    size_t count = size;
    if (handle->fs->shortWrite) {
        handle->fs->shortWrite = false;
        count = size >= 2 ? size - 2 : 0;
    }
    auto &bytes = handle->fs->files[handle->path];
    bytes.insert(bytes.end(), data, data + count);
    return count;
}
int File::read()
{
    if (!*this) return -1;
    assert(spiLock->held);
    auto &bytes = handle->fs->files[handle->path];
    if (handle->position >= bytes.size()) return -1;
    uint8_t value = bytes[handle->position++];
    if (handle->fs->corruptRead && handle->position == 1) value ^= 0x01;
    return value;
}
bool renameFile(const char *from, const char *to)
{
    // Mirrors the lock in the pinned FSCommon.cpp; rename semantics are fake.
    concurrency::LockGuard guard(spiLock);
    ++fakeFS.renames;
    if (fakeFS.failRename || !fakeFS.exists(from)) return false;
    fakeFS.files[to] = fakeFS.files[from];
    fakeFS.files.erase(from);
    return true;
}

struct pb_msgdesc_t {};
struct pb_ostream_t;
using PbCallback = bool (*)(pb_ostream_t *, const uint8_t *, size_t);
struct pb_ostream_t { PbCallback callback; void *state; size_t max_size; };
#define PB_GET_ERROR(...) "host-double"

// @PINNED_WRITECB@

enum class EncodeMode { Success, EncodeFailsAfterBytes, ShortWrite, SameXorCorruption };
static EncodeMode encodeMode;
static bool powerSafe = true;
static bool powerHAL_isPowerLevelSafe() { return powerSafe; }
static bool isRadioProfileFile(const char *) { return false; }
static bool shouldDeferBootPersistence(bool, bool, bool) { return false; }
static bool pb_encode(pb_ostream_t *stream, const pb_msgdesc_t *, const void *object)
{
    const auto &bytes = *static_cast<const std::vector<uint8_t> *>(object);
    if (encodeMode == EncodeMode::ShortWrite) fakeFS.shortWrite = true;
    if (!stream->callback(stream, bytes.data(), bytes.size())) return false;
    if (encodeMode == EncodeMode::SameXorCorruption) {
        auto &tmp = fakeFS.files["/prefs/other.proto.tmp"];
        assert(tmp.size() >= 2);
        tmp[0] ^= 1; tmp[1] ^= 1; // two flipped bits cancel in the 8-bit XOR
    }
    return encodeMode != EncodeMode::EncodeFailsAfterBytes;
}

class NodeDB {
  public:
    bool bootInitializationInProgress = false, configLoadComplete = true, configDecodeFailed = false;
    bool saveProto(const char *, size_t, const pb_msgdesc_t *, const void *, bool);
    bool stockSaveProto(const char *, size_t, const pb_msgdesc_t *, const void *, bool);
};

// @STOCK_SAVE_PROTO@
// @PATCHED_SAVE_PROTO@

static const char *name = "/prefs/other.proto";
static const char *tmp = "/prefs/other.proto.tmp";
static const std::vector<uint8_t> oldData{'O', 'L', 'D'};
// Last two bytes XOR to zero: a short write of the first two can pass the
// upstream 8-bit XOR readback despite losing the tail.
static const std::vector<uint8_t> newData{0x31, 0x32, 0x44, 0x44};
static const pb_msgdesc_t descriptor{};

static void reset()
{
    fakeFS = FakeFS{};
    fakeFS.files[name] = oldData;
    encodeMode = EncodeMode::Success;
    powerSafe = true;
}
static bool save(NodeDB &db, bool patched, bool atomic, const std::vector<uint8_t> &bytes = newData)
{
    return patched ? db.saveProto(name, bytes.size(), &descriptor, &bytes, atomic)
                   : db.stockSaveProto(name, bytes.size(), &descriptor, &bytes, atomic);
}
int main()
{
    NodeDB db;
    reset();
    assert(save(db, true, true));
    assert(fakeFS.files[name] == newData && !fakeFS.exists(tmp));
    assert(fakeFS.removes == 0 && fakeFS.renames == 1);

    // A genuine explicit empty/reset-style payload can still replace the old
    // file. This simulates a write only, not the full manual reset protocol.
    reset(); const std::vector<uint8_t> emptyDatabase{0x08, 0x01};
    assert(save(db, true, true, emptyDatabase));
    assert(fakeFS.files[name] == emptyDatabase);

    // On the original implementation, even a fullAtomic file is committed
    // after protobuf encoding fails; the patched function does not rename it.
    for (auto mode : {EncodeMode::EncodeFailsAfterBytes, EncodeMode::ShortWrite}) {
        reset(); encodeMode = mode;
        assert(!save(db, false, true));
        assert(fakeFS.files[name] != oldData && fakeFS.renames == 1);
        reset(); encodeMode = mode;
        assert(!save(db, true, true));
        assert(fakeFS.files[name] == oldData && fakeFS.renames == 0);
        assert(fakeFS.abortCloses == 1 && !spiLock->held);
        assert(fakeFS.exists(tmp));
        // A later clean attempt discards the stale temp, not the old file.
        encodeMode = EncodeMode::Success;
        assert(save(db, true, true));
        assert(fakeFS.files[name] == newData);
    }

    reset(); fakeFS.failTempOpen = true;
    assert(!save(db, true, true));
    assert(fakeFS.files[name] == oldData && fakeFS.renames == 0);

    reset(); fakeFS.failRename = true;
    assert(!save(db, true, true));
    assert(fakeFS.files[name] == oldData && fakeFS.renames == 1 && fakeFS.exists(tmp));

    reset(); fakeFS.corruptRead = true;
    assert(!save(db, true, true));
    assert(fakeFS.files[name] == oldData && fakeFS.renames == 0);

    reset(); fakeFS.files[tmp] = {1, 2}; fakeFS.failTempRemoval = true;
    assert(!save(db, true, true));
    assert(fakeFS.files[name] == oldData && fakeFS.renames == 0);

    reset(); powerSafe = false;
    assert(!save(db, true, true));
    assert(fakeFS.files[name] == oldData && fakeFS.removes == 0);

    // Other non-atomic pref writes are intentionally not changed by this patch.
    reset(); fakeFS.failTempOpen = true;
    assert(!save(db, true, false));
    assert(!fakeFS.exists(name));

    // Explicit limitation: an XOR collision can certify corrupted bytes and
    // replace the old file despite fullAtomic + a successful encode.
    reset(); encodeMode = EncodeMode::SameXorCorruption;
    assert(save(db, true, true));
    assert(fakeFS.files[name] != oldData && fakeFS.files[name] != newData);
    assert(fakeFS.renames == 1);
}
