#pragma once
// Хостовый двойник файловой системы для настоящего HorizonStore.cpp.
// Не моделирует атомарность флеша, драйвер LittleFS или ошибки питания.
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <map>
#include <memory>
#include <set>
#include <string>

class File {
    std::shared_ptr<std::string> data_;
    size_t position_ = 0;
    size_t readLimit_ = std::numeric_limits<size_t>::max();
    size_t writeLimit_ = std::numeric_limits<size_t>::max();
    size_t written_ = 0;
    bool writable_ = false;

  public:
    inline static size_t readCalls = 0, replacements = 0;
    File() = default;
    File(std::shared_ptr<std::string> data, size_t position, bool writable, size_t readLimit, size_t writeLimit)
        : data_(data), position_(position), readLimit_(readLimit), writeLimit_(writeLimit), writable_(writable) {}
    explicit operator bool() const { return !!data_; }
    size_t size() const { return data_ ? data_->size() : 0; }
    int available() const { return data_ && position_ < data_->size() ? 1 : 0; }
    bool seek(size_t at) {
        if (!data_ || at > data_->size()) return false;
        position_ = at;
        return true;
    }
    size_t read(uint8_t *out, size_t count)
    {
        ++readCalls;
        if (!data_ || position_ >= data_->size() || position_ >= readLimit_)
            return 0;
        count = std::min(count, std::min(data_->size() - position_, readLimit_ - position_));
        std::copy_n(reinterpret_cast<const uint8_t *>(data_->data()) + position_, count, out);
        position_ += count;
        return count;
    }
    size_t readBytesUntil(char delimiter, char *out, size_t count)
    {
        size_t n = 0;
        uint8_t c = 0;
        while (n < count && read(&c, 1) == 1) {
            if (c == static_cast<uint8_t>(delimiter)) break;
            out[n++] = static_cast<char>(c);
        }
        return n;
    }
    size_t write(const uint8_t *bytes, size_t count)
    {
        if (!data_ || !writable_ || written_ >= writeLimit_)
            return 0;
        count = std::min(count, writeLimit_ - written_);
        if (!count) return 0;
        if (position_ + count > data_->size()) data_->resize(position_ + count);
        std::copy_n(reinterpret_cast<const char *>(bytes), count, &(*data_)[position_]);
        position_ += count;
        written_ += count;
        return count;
    }
    void close() {}
};

namespace fs {
class FS {
  public:
    std::map<std::string, std::shared_ptr<std::string>> files;
    std::set<std::string> failRenames, failRemoves;
    std::set<std::string> corruptOnRead;
    std::set<std::string> failOpenReads;
    std::set<std::string> failOpenWrites;
    std::map<std::string, size_t> failReadAfter;
    std::map<std::string, size_t> failWriteAfter;

    void reset()
    {
        files.clear(); failOpenReads.clear(); failOpenWrites.clear();
        failRenames.clear(); failRemoves.clear(); corruptOnRead.clear();
        failReadAfter.clear(); failWriteAfter.clear();
    }
    File open(const char *name, const char *mode)
    {
        const std::string path(name);
        const bool write = mode[0] != 'r';
        if ((!write && failOpenReads.count(path)) || (write && failOpenWrites.count(path))) return {};
        auto it = files.find(path);
        if (write && mode[0] == 'w') {
            files[path] = std::make_shared<std::string>();
            it = files.find(path);
        } else if (write && it == files.end()) {
            files[path] = std::make_shared<std::string>();
            it = files.find(path);
        }
        if (it == files.end()) return {};
        if (!write && corruptOnRead.count(path) && !it->second->empty())
            (*it->second)[0] ^= 1;
        const size_t readLimit = failReadAfter.count(path) ? failReadAfter[path] : std::numeric_limits<size_t>::max();
        const size_t writeLimit = failWriteAfter.count(path) ? failWriteAfter[path] : std::numeric_limits<size_t>::max();
        const size_t position = mode[0] == 'a' ? it->second->size() : 0;
        return File(it->second, position, write, readLimit, writeLimit);
    }
    bool exists(const char *name) const { return files.count(name) != 0; }
    bool rename(const char *from, const char *to) {
        if (failRenames.count(from) || !files.count(from)) return false;
        ++File::replacements;
        files[to] = files.at(from);
        files.erase(from);
        return true;
    }
    bool remove(const char *name) { return !failRemoves.count(name) && files.erase(name) != 0; }
};
} // namespace fs
extern fs::FS PortduinoFS;
