#pragma once
// Host doubles only. They intentionally expose separate stat/open/read faults;
// none of this models the ESP VFS or power loss.
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <map>
#include <memory>
#include <string>
#include <vector>

struct FakeFS;
struct FakeHandle {
    FakeFS *fs;
    std::string path;
    size_t offset = 0;
    bool directory = false;
    bool closed = false;
};

struct File {
    std::shared_ptr<FakeHandle> handle;
    File() = default;
    explicit File(std::shared_ptr<FakeHandle> h) : handle(std::move(h)) {}
    explicit operator bool() const { return handle && !handle->closed; }
    bool isDirectory() const { return handle && handle->directory; }
    size_t size() const;
    int available() const;
    size_t read(uint8_t *out, size_t count);
    int read();
    void close() { if (handle) handle->closed = true; }
};

struct FakeFS {
    std::map<std::string, std::vector<uint8_t>> files;
    bool mounted = true, rootDirectory = true, rootOpenFails = false;
    bool nodeOpenFails = false, nodeIsDirectory = false, bogusZeroSize = false, warmLoadFails = false;
    int legacyStatErr = 0, nodeStatErr = 0, nodeStatCount = 0, nodeOpenCount = 0, failNodeOpenNumber = 0;
    size_t failReadAfter = std::numeric_limits<size_t>::max();
    size_t readCalls = 0, writes = 0, removes = 0;
    const char *mountpoint() const { return mounted ? "/horizon-test" : nullptr; }
    File open(const char *path, const char *mode);
};
extern FakeFS fakeFS;
#define FSCom fakeFS
#define FILE_O_READ "r"
