// Checked NodeDB writer with actual pinned nanopb, generated descriptors and
// patched NodeDB callback. Filesystem and locks are host doubles, not ESP/VFS.
#include "horizon/HorizonNodeDBSave.h"
#include "meshtastic/deviceonly.pb.h"
#include "meshtastic/deviceonly_legacy.pb.h"
#include <pb_decode.h>
#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

FakeFS fakeFS;
static FakeLock lock;
FakeLock *spiLock = &lock;
static constexpr const char *name = "/prefs/nodes.proto";
static constexpr const char *temp = "/prefs/nodes.proto.tmp";
static meshtastic_NodeDatabase *mutateMessage = nullptr;
static bool appendOnClose = false;
static constexpr size_t MAX_NUM_NODES = 4;
#define MESHTASTIC_EXCLUDE_POSITIONDB 1
#define MESHTASTIC_EXCLUDE_TELEMETRYDB 1
#define MESHTASTIC_EXCLUDE_ENVIRONMENTDB 1
#define MESHTASTIC_EXCLUDE_STATUSDB 1
static bool nodeInfoLiteHasSnr(const meshtastic_NodeInfoLite *) { return false; }

FakeHandle::~FakeHandle()
{
    // The checked file explicitly closes every live handle under the SPI lock.
    assert(closed);
}
void File::close()
{
    assert(spiLock->held);
    if (!handle || handle->closed) return;
    if (handle->path == temp) {
        auto &bytes = handle->fs->files[handle->path];
        if (handle->fs->xorCollision && bytes.size() >= 2) {
            bytes[0] ^= 1; bytes[1] ^= 1; // passes a one-byte XOR
            handle->fs->xorCollision = false;
        }
        if (appendOnClose) { bytes.push_back(0x42); appendOnClose = false; }
        if (mutateMessage) {
            assert(!mutateMessage->nodes.empty());
            mutateMessage->nodes[0].public_key.bytes[0] ^= 1;
            mutateMessage = nullptr;
        }
    }
    handle->closed = true;
}
size_t File::size() const
{
    assert(spiLock->held);
    if (!*this || isDirectory()) return 0;
    if (handle->path == temp && handle->fs->badTempSize) return 0;
    return handle->fs->files.at(handle->path).size();
}
size_t File::read(uint8_t *out, size_t count)
{
    assert(spiLock->held);
    if (!*this || isDirectory()) return 0;
    auto &fs = *handle->fs;
    const auto &bytes = fs.files.at(handle->path);
    const size_t limit = std::min(bytes.size(), fs.tempReadLimit);
    const size_t available = handle->position < limit ? limit - handle->position : 0;
    const size_t got = std::min(count, available);
    if (got) {
        std::memcpy(out, bytes.data() + handle->position, got);
        if (fs.corruptReadback && handle->position == 0) out[0] ^= 1;
    }
    handle->position += got;
    return got;
}
int File::read()
{
    uint8_t byte = 0;
    return read(&byte, 1) == 1 ? byte : EOF;
}
size_t File::write(uint8_t byte) { return write(&byte, 1); }
size_t File::write(const uint8_t *data, size_t count)
{
    assert(spiLock->held);
    if (!*this || isDirectory()) return 0;
    auto &fs = *handle->fs;
    ++fs.writeCalls;
    const size_t written = fs.shortWriteAt == fs.writeCalls && count ? count - 1 : count;
    auto &bytes = fs.files[handle->path];
    bytes.insert(bytes.end(), data, data + written);
    return written;
}
bool FakeFS::remove(const char *path)
{
    assert(spiLock->held);
    ++removes;
    if (failTempRemoval) return false;
    return files.erase(path) != 0;
}
File FakeFS::open(const char *path, const char *mode)
{
    assert(spiLock->held);
    const std::string filename(path);
    if (mode[0] == 'w') {
        if (failTempOpen) return File{};
        files[filename].clear();
    } else if (failTempReadOpen || !files.count(filename)) {
        return File{};
    }
    auto handle = std::make_shared<FakeHandle>();
    handle->fs = this;
    handle->path = filename;
    handle->position = 0;
    handle->directory = tempIsDirectory;
    handle->closed = false;
    return File(handle);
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

// @PATCHED_CURRENT_CALLBACK@
// The unused descriptor is linked from the pinned fixture but not exercised.
bool meshtastic_NodeDatabase_Legacy_callback(pb_istream_t *, pb_ostream_t *, const pb_field_t *) { return false; }

static meshtastic_NodeDatabase database()
{
    meshtastic_NodeDatabase db{};
    db.version = 25;
    for (unsigned i = 0; i < 2; ++i) {
        meshtastic_NodeInfoLite n = meshtastic_NodeInfoLite_init_zero;
        n.num = 100 + i;
        n.public_key.size = 32;
        std::memset(n.public_key.bytes, static_cast<int>(7 + i), 32);
        std::strcpy(n.short_name, "TST");
        n.snr = 1.5f;
        db.nodes.push_back(n);
    }
    db.nodes.resize(MAX_NUM_NODES); // stock empty padding submessages
    meshtastic_NodePositionEntry position = meshtastic_NodePositionEntry_init_zero;
    position.num = 100; position.has_position = true; position.position.latitude_i = 123456;
    db.positions.push_back(position);
    meshtastic_NodeTelemetryEntry telemetry = meshtastic_NodeTelemetryEntry_init_zero;
    telemetry.num = 101; telemetry.has_device_metrics = true;
    telemetry.device_metrics.has_battery_level = true; telemetry.device_metrics.battery_level = 77;
    db.telemetry.push_back(telemetry);
    return db;
}
static std::vector<uint8_t> encode(const meshtastic_NodeDatabase &db)
{
    size_t size = 0;
    assert(pb_get_encoded_size(&size, meshtastic_NodeDatabase_fields, &db));
    std::vector<uint8_t> result(size);
    pb_ostream_t stream = pb_ostream_from_buffer(result.data(), result.size());
    assert(pb_encode(&stream, meshtastic_NodeDatabase_fields, &db));
    assert(stream.bytes_written == size);
    return result;
}

int main(int argc, char **argv)
{
    assert(argc == 2);
    const std::string test = argv[1];
    auto db = database();
    const auto old = std::vector<uint8_t>{0x17, 0x52, 0x34};
    fakeFS.files[name] = old;
    auto expected = encode(db);
    if (test == "write-short") fakeFS.shortWriteAt = 1;
    if (test == "write-open-fail") fakeFS.failTempOpen = true;
    if (test == "read-open-fail") fakeFS.failTempReadOpen = true;
    if (test == "stale-remove-fail") { fakeFS.files[temp] = {4}; fakeFS.failTempRemoval = true; }
    if (test == "rename-fail") fakeFS.failRename = true;
    if (test == "read-short") fakeFS.tempReadLimit = 2;
    if (test == "read-corrupt") fakeFS.corruptReadback = true;
    if (test == "bad-size") fakeFS.badTempSize = true;
    if (test == "directory") fakeFS.tempIsDirectory = true;
    if (test == "xor-collision") fakeFS.xorCollision = true;
    if (test == "trailing") appendOnClose = true;
    if (test == "changing-message") mutateMessage = &db;
    const size_t requested = test == "size-too-small" ? expected.size() - 1 :
                             test == "size-too-large" ? expected.size() + 1 : expected.size();
    const char *path = test == "null-path" ? nullptr : name;
    const pb_msgdesc_t *fields = test == "null-descriptor" ? nullptr : meshtastic_NodeDatabase_fields;
    const void *message = test == "null-message" ? nullptr : &db;
    const bool ok = HorizonNodeDBSave::save(path, requested, fields, message);
    assert(!spiLock->held);
    if (test == "success") {
        assert(ok && fakeFS.files.at(name) == expected && fakeFS.renames == 1 && !fakeFS.files.count(temp));
        return 0;
    }
    assert(!ok && fakeFS.files.at(name) == old);
    assert(fakeFS.renames == (test == "rename-fail" ? 1u : 0u));

    // Retry without injections. An unsuccessful temp must not prevent a
    // subsequent complete write, while the sticky UI flag is tested elsewhere.
    fakeFS.shortWriteAt = 0; fakeFS.writeCalls = 0; fakeFS.failTempOpen = false; fakeFS.failTempReadOpen = false;
    fakeFS.failTempRemoval = false; fakeFS.failRename = false; fakeFS.tempReadLimit = static_cast<size_t>(-1);
    fakeFS.corruptReadback = false; fakeFS.badTempSize = false; fakeFS.tempIsDirectory = false;
    fakeFS.xorCollision = false; appendOnClose = false; mutateMessage = nullptr;
    expected = encode(db);
    assert(HorizonNodeDBSave::save(name, expected.size(), meshtastic_NodeDatabase_fields, &db));
    assert(fakeFS.files.at(name) == expected && !fakeFS.files.count(temp) && !spiLock->held);
}
