// Реальная локальная POSIX-ФС для host-проверки, НЕ реализация ESP/LittleFS.
// Программа получает заранее созданный временный каталог, принадлежащий тесту.
#include "horizon/HzPeerJournal.h"
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

class HostSlots final : public IHzPeerSlots
{
  public:
    explicit HostSlots(const char *directory) : dir_(open(directory, O_RDONLY | O_DIRECTORY | O_CLOEXEC)) {}
    ~HostSlots() override { if (dir_ >= 0) close(dir_); }

    Read read(uint8_t slot, uint8_t *buffer, size_t capacity, size_t &used) override
    {
        used = 0;
        if (dir_ < 0 || slot > 1) return Read::Error;
        const int fd = openat(dir_, name(slot), O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
        if (fd < 0) return errno == ENOENT ? Read::Missing : Read::Error;
        struct stat status{};
        if (fstat(fd, &status) != 0 || !S_ISREG(status.st_mode) || status.st_size < 0) {
            close(fd);
            return Read::Error;
        }
        if (static_cast<uintmax_t>(status.st_size) > capacity) {
            return close(fd) == 0 ? Read::TooLarge : Read::Error;
        }
        const size_t size = static_cast<size_t>(status.st_size);
        while (used < size) {
            const ssize_t n = ::read(fd, buffer + used, size - used);
            if (n < 0 && errno == EINTR) continue;
            if (n <= 0) { close(fd); used = 0; return Read::Error; }
            used += static_cast<size_t>(n);
        }
        uint8_t extra;
        ssize_t extraRead;
        do { extraRead = ::read(fd, &extra, 1); } while (extraRead < 0 && errno == EINTR);
        const bool closed = close(fd) == 0;
        if (extraRead != 0 || !closed) { used = 0; return Read::Error; }
        return Read::Found;
    }

    Write replace(uint8_t slot, const uint8_t *bytes, size_t size) override
    {
        if (dir_ < 0 || slot > 1) return Write::Indeterminate;
        char temp[64];
        if (snprintf(temp, sizeof(temp), ".hzpeer-%u-%ld.tmp", static_cast<unsigned>(slot), static_cast<long>(getpid())) < 0)
            return Write::Indeterminate;
        const int fd = openat(dir_, temp, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
        if (fd < 0) return Write::Indeterminate;
        size_t written = 0;
        bool ok = true;
        while (written < size) {
            const ssize_t n = ::write(fd, bytes + written, size - written);
            if (n < 0 && errno == EINTR) continue;
            if (n <= 0) { ok = false; break; }
            written += static_cast<size_t>(n);
        }
        if (ok && fsync(fd) != 0) ok = false;
        if (close(fd) != 0) ok = false;
        if (ok && renameat(dir_, temp, dir_, name(slot)) != 0) ok = false;
        if (ok && fsync(dir_) != 0) ok = false;
        if (!ok) {
            // Файл, созданный ЭТИМ вызовом; после rename имя уже отсутствует.
            unlinkat(dir_, temp, 0);
            return Write::Indeterminate;
        }
        return Write::Durable;
    }

  private:
    static const char *name(uint8_t slot) { return slot == 0 ? "slot-0.hzpj" : "slot-1.hzpj"; }
    int dir_;
};

static HzPeerUpdate peer(uint32_t id, const char *name, const uint8_t *key)
{
    HzPeerUpdate p;
    p.id = id;
    p.longName = {name, strlen(name)};
    p.advertisedKey = {key, 32};
    return p;
}

int main(int argc, char **argv)
{
    if (argc != 3) return 2;
    HostSlots slots(argv[1]);
    HzPeerJournal<3> journal(slots);
    const auto state = journal.open();
    uint8_t key[32];
    for (size_t i = 0; i < sizeof(key); ++i) key[i] = static_cast<uint8_t>(i + 1);
    HzSavedPeer saved;
    if (strcmp(argv[2], "initialize") == 0) {
        if (state != HzPeerJournalCore::State::Uninitialized || journal.initializeNew() != HzPeerJournalCore::Result::Saved ||
            journal.remember(peer(42, "Alice", key)) != HzPeerJournalCore::Result::Saved) return 3;
        puts("created generation 2");
    } else if (strcmp(argv[2], "resume") == 0) {
        if (state != HzPeerJournalCore::State::Ready || journal.count() != 1 || journal.generation() != 2 ||
            !journal.copyPeer(42, saved) || strcmp(saved.longName, "Alice") != 0 ||
            memcmp(saved.advertisedKey, key, sizeof(key)) != 0 ||
            journal.remember(peer(43, "Bob", key)) != HzPeerJournalCore::Result::Saved) return 4;
        puts("reopened and saved generation 3");
    } else if (strcmp(argv[2], "inspect") == 0) {
        if (state != HzPeerJournalCore::State::Ready || journal.count() != 2 || journal.generation() != 3 ||
            journal.check() != HzPeerJournalCore::State::Ready || !journal.copyPeer(42, saved) ||
            !journal.copyPeer(43, saved) || strcmp(saved.longName, "Bob") != 0) return 5;
        puts("two peers survived two process restarts");
    } else if (strcmp(argv[2], "corrupt") == 0) {
        if (state != HzPeerJournalCore::State::Corrupt || journal.initializeNew() != HzPeerJournalCore::Result::NotReady ||
            journal.remember(peer(44, "Do not save", key)) != HzPeerJournalCore::Result::NotReady) return 6;
        puts("corruption detected; no rewrite");
    } else if (strcmp(argv[2], "unmounted") == 0) {
        if (state != HzPeerJournalCore::State::IoError || journal.initializeNew() != HzPeerJournalCore::Result::NotReady) return 7;
        puts("unavailable directory is not an empty journal");
    } else {
        return 2;
    }
    return 0;
}
