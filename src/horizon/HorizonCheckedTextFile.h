#pragma once
// Small, same-task text saves on Arduino LittleFS/Portduino. No claim of
// power-loss durability; never remove the destination before rename.
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <string>
namespace HorizonCheckedTextFile {
class Builder {
    std::string text_;
    bool ok_ = true;
  public:
    void printf(const char *format, ...) {
        char line[256];
        va_list args;
        va_start(args, format);
        int n = vsnprintf(line, sizeof(line), format, args);
        va_end(args);
        if (n < 0 || static_cast<size_t>(n) >= sizeof(line) || text_.size() + n > 2048) {
            ok_ = false;
            return;
        }
        text_.append(line, static_cast<size_t>(n));
    }
    bool ok() const { return ok_; }
    const std::string &text() const { return text_; }
};
template <typename FS> bool prepare(FS &fs, const char *temp, const std::string &text)
{
    auto f = fs.open(temp, "w");
    if (!f) return false;
    bool ok = f.printf("%s", text.c_str()) == text.size();
    f.close();
    if (!ok) return false;
    f = fs.open(temp, "r");
    if (!f) return false;
    ok = f.size() == text.size();
    char chunk[128];
    for (size_t offset = 0; ok && offset < text.size();) {
        const size_t count = text.size() - offset < sizeof(chunk) ? text.size() - offset : sizeof(chunk);
        ok = f.read(reinterpret_cast<uint8_t *>(chunk), count) == count &&
             memcmp(chunk, text.data() + offset, count) == 0;
        offset += count;
    }
    f.close();
    return ok;
}
template <typename FS> bool replace(FS &fs, const char *path, const char *temp, const std::string &text)
{
    return prepare(fs, temp, text) && fs.rename(temp, path);
}
} // namespace HorizonCheckedTextFile
