#pragma once
// Host double, not the ESP filesystem or Arduino File implementation.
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
    bool closed = false;
    ~FakeHandle();
};
struct File {
    std::shared_ptr<FakeHandle> handle;
    File() = default;
    explicit File(std::shared_ptr<FakeHandle> h) : handle(h) {}
    explicit operator bool() const { return handle && !handle->closed; }
    size_t write(uint8_t ch);
    size_t write(const uint8_t *data, size_t size);
    int read();
    void close();
};
struct FakeFS {
    std::map<std::string, std::vector<uint8_t>> files;
    bool failTempOpen = false, failTempRemoval = false, failRename = false;
    bool shortWrite = false, corruptRead = false;
    unsigned removes = 0, renames = 0, abortCloses = 0;
    bool exists(const char *path) const { return files.count(path) != 0; }
    bool remove(const char *path);
    File open(const char *path, const char *mode);
};
extern FakeFS fakeFS;
#define FSCom fakeFS
#define FILE_O_WRITE "w"
#define FILE_O_READ "r"
bool renameFile(const char *from, const char *to);
#define LOG_DEBUG(...) ((void)0)
#define LOG_INFO(...) ((void)0)
#define LOG_WARN(...) ((void)0)
#define LOG_ERROR(...) ((void)0)
