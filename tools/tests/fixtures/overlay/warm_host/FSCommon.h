#pragma once
// Simulated Arduino filesystem; deliberately not an ESP VFS or power-cut model.
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <vector>

struct Print {
    virtual ~Print() = default;
    virtual size_t write(uint8_t) = 0;
    virtual size_t write(const uint8_t *, size_t) = 0;
};
class String {
    std::string value;
  public:
    String(const char *s) : value(s) {}
    String &operator+=(const char *s) { value += s; return *this; }
    const char *c_str() const { return value.c_str(); }
};
struct FakeFS;
struct FakeHandle {
    FakeFS *fs;
    std::string path;
    size_t position = 0;
    bool directory = false;
    bool closed = false;
    ~FakeHandle();
};
struct File {
    std::shared_ptr<FakeHandle> handle;
    File() = default;
    explicit File(std::shared_ptr<FakeHandle> h) : handle(h) {}
    explicit operator bool() const { return handle && !handle->closed; }
    bool isDirectory() const { return handle && handle->directory; }
    size_t size() const;
    size_t read(uint8_t *out, size_t count);
    int read();
    size_t write(uint8_t ch);
    size_t write(const uint8_t *data, size_t size);
    void close();
};
struct FakeFS {
    std::map<std::string, std::vector<uint8_t>> files;
    bool mounted = true, rootOpenFails = false, rootDirectory = true;
    bool warmOpenFails = false, warmIsDirectory = false, badSize = false;
    bool failTempOpen = false, failTempReadOpen = false, failTempRemoval = false, failRename = false;
    bool tempIsDirectory = false, badTempSize = false;
    bool corruptReadback = false, xorCollision = false;
    size_t tempReadLimit = static_cast<size_t>(-1);
    int statError = 0, shortWriteAt = 0, writeCalls = 0;
    size_t readLimit = static_cast<size_t>(-1);
    unsigned removes = 0, renames = 0, abortCloses = 0;
    const char *mountpoint() const { return mounted ? "/horizon-warm" : nullptr; }
    bool exists(const char *path) const { return files.count(path) != 0; }
    bool remove(const char *path);
    bool mkdir(const char *) { return mounted; }
    File open(const char *path, const char *mode);
};
extern FakeFS fakeFS;
#define FSCom fakeFS
#define FILE_O_WRITE "w"
#define FILE_O_READ "r"
bool renameFile(const char *from, const char *to);
