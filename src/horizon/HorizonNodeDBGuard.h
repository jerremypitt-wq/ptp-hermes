#pragma once

// Used by the patched Meshtastic NodeDB, not by the standalone UART build.
// This protects one file against selected automatic writes after an uncertain
// load. It is not a checksum, a backup, or a guarantee about the filesystem.
#include "FSCommon.h"
#include "horizon/HorizonStorageFault.h"
#include <atomic>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <pb_decode.h>
#include <sys/stat.h>

namespace HorizonNodeDBGuard {

enum class Presence { Missing, Present, Error };

// Match the persisted NodeDB invariant: an absent key is valid, but a partial
// key or an all-zero 32-byte key must not be installed by a live update.
inline bool validPublicKey(const uint8_t *bytes, size_t size)
{
    if (size == 0)
        return true;
    if (!bytes || size != 32)
        return false;
    uint8_t nonzero = 0;
    for (size_t i = 0; i < size; ++i)
        nonzero |= bytes[i];
    return nonzero != 0;
}

// The caller holds spiLock. FSCom.exists() cannot distinguish an absent file
// from a failed open. On the supported ESP LittleFS backend, require a mounted
// root and ask the VFS stat operation directly. Only ENOENT means missing;
// every other error, non-regular file, or uncertain mount is an error.
// Stat is injectable so the exact decision can also be exercised on a host.
template <typename Filesystem, typename Stat>
Presence probeWith(Filesystem &fs, const char *filename, Stat statFile)
{
    const char *mount = fs.mountpoint();
    if (!mount || mount[0] != '/' || !filename || filename[0] != '/')
        return Presence::Error;

    auto root = fs.open("/", FILE_O_READ);
    const bool mountedRoot = root && root.isDirectory();
    if (root)
        root.close();
    if (!mountedRoot)
        return Presence::Error;

    char path[192];
    const int length = std::snprintf(path, sizeof(path), "%s%s", mount, filename);
    if (length < 0 || static_cast<size_t>(length) >= sizeof(path))
        return Presence::Error;
    struct stat info {};
    errno = 0;
    const int result = statFile(path, &info);
    const int error = errno;
    if (result == 0)
        return S_ISREG(info.st_mode) ? Presence::Present : Presence::Error;
    return error == ENOENT ? Presence::Missing : Presence::Error;
}

inline Presence probe(const char *filename)
{
    return probeWith(FSCom, filename, [](const char *path, struct stat *info) { return ::stat(path, info); });
}

// Nanopb supplies nullptr when skipping an unknown field. Read and check those
// bytes too, rather than trusting available()==0 as a successful EOF. The
// stream starts with the actual, bounded file size, not an optimistic ceiling.
inline bool readExact(pb_istream_t *stream, uint8_t *buffer, size_t count)
{
    auto *file = static_cast<File *>(stream->state);
    uint8_t scratch[64];
    while (count) {
        const size_t amount = buffer ? count : (count < sizeof(scratch) ? count : sizeof(scratch));
        if (file->read(buffer ? buffer : scratch, amount) != amount)
            return false;
        if (buffer)
            buffer += amount;
        count -= amount;
    }
    return true;
}

enum class Write { Allowed, Deferred, Denied };

// The supported firmware has one NodeDB load in its constructor. While it
// runs, direct self-care/identity saves are deferred. A failed load is sticky
// for this boot, including explicit resetNodes(); only a reboot after the
// underlying problem is resolved can retry. factoryReset remains destructive.
// Encrypted reload is intentionally not supported by the overlay.
class BootGate {
  public:
    void begin()
    {
        if (state.load(std::memory_order_acquire) == State::Blocked)
            return;
        accepted = false;
        initialMissing = false;
        pending.store(false, std::memory_order_relaxed);
        state.store(State::Loading, std::memory_order_release);
    }

    void accept(bool missing)
    {
        if (state.load(std::memory_order_acquire) == State::Loading) {
            accepted = true;
            initialMissing = missing;
        }
    }

    void reject()
    {
        accepted = false;
        state.store(State::Blocked, std::memory_order_release);
        HorizonStorageFault::noteRadioSaveFailure();
    }

    bool isLoading() const { return state.load(std::memory_order_acquire) == State::Loading; }

    Write beforeWrite()
    {
        const State current = state.load(std::memory_order_acquire);
        if (current == State::Loading) {
            pending.store(true, std::memory_order_release);
            return Write::Deferred;
        }
        if (current == State::Blocked)
            return Write::Denied;
        return Write::Allowed;
    }

    // Call once after cleanup, identity setup and self-care, while constructing
    // NodeDB and before publishing it to other tasks. Returns whether a save
    // was deferred or the definitely-missing new file needs its first save.
    bool finishBoot()
    {
        if (state.load(std::memory_order_acquire) != State::Loading || !accepted) {
            reject();
            return false;
        }
        state.store(State::Writable, std::memory_order_release);
        const bool wasDeferred = pending.exchange(false, std::memory_order_acq_rel);
        return initialMissing || wasDeferred;
    }

  private:
    enum class State { Loading, Writable, Blocked };
    std::atomic<State> state{State::Loading};
    std::atomic<bool> pending{false};
    bool accepted = false;
    bool initialMissing = false;
};

} // namespace HorizonNodeDBGuard
