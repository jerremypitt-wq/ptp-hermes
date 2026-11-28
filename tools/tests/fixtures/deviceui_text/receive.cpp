#include <cstddef>
#include "LogMessage.h"
#include <cassert>
#include <cstring>
#include <string>
#include <vector>
#define ILOG_WARN(...) (++warnings)
#define ILOG_ERROR(...) (++warnings)
constexpr unsigned c_max_channels = 8;
unsigned warnings = 0;
struct Packet {
    uint32_t from = 42, to = 1, channel = 1, rx_time = 123456;
    struct { struct { size_t size = 0; uint8_t bytes[233]; } payload; } decoded;
};
struct View {
    std::string text;
    unsigned calls = 0;
    void newMessage(uint32_t, uint32_t, uint32_t, const char *s, uint32_t &time)
    { ++calls; text = s; if (!time) time = 999; }
};
struct Log {
    std::vector<uint8_t> bytes;
    size_t count() const { return 0; }
    void write(const LogMessageEnv &msg) {
        bytes.clear();
        msg.serialize([&](const uint8_t *p, size_t n) { bytes.insert(bytes.end(), p, p+n); return n; });
    }
};
bool receive(const Packet &p, View *view, Log &log, bool messagesRestored = true, bool configCompleted = true)
{
    switch (1) { case 1: {
// @RECEIVE@
    } }
    return true;
}
int main()
{
    for (size_t n = 0; n <= 233; ++n) {
        Packet p;
        memset(p.decoded.payload.bytes, 'x', 233);
        p.decoded.payload.size = n;
        View view;
        Log log;
        assert(receive(p, &view, log));
        assert(view.calls == 1 && view.text == std::string(n, 'x'));
        LogMessageEnv restored;
        size_t pos = 0;
        restored.deserialize([&](uint8_t *out, size_t count) {
            assert(pos + count <= log.bytes.size());
            memcpy(out, log.bytes.data() + pos, count); pos += count; return count;
        });
        assert(restored._size == n && restored.time == 123456);
        assert(restored.bytes[n] == 0 && !memcmp(restored.bytes, view.text.data(), n));
        for (size_t i = 0; i < n; ++i) {
            p.decoded.payload.bytes[i] = 0;
            View rejected; Log empty;
            assert(!receive(p, &rejected, empty));
            assert(!rejected.calls && empty.bytes.empty());
            p.decoded.payload.bytes[i] = 'x';
        }
    }
    for (size_t n : {234u, 65535u}) {
        Packet p; p.decoded.payload.size = n;
        View view; Log log;
        assert(!receive(p, &view, log) && !view.calls && log.bytes.empty());
    }
    Packet p; p.rx_time = 0;
    View view; Log log;
    assert(receive(p, &view, log)); // callback-adjusted time must be journaled
    LogMessageEnv restored;
    size_t pos = 0;
    restored.deserialize([&](uint8_t *out, size_t n) {
        memcpy(out, log.bytes.data()+pos, n); pos += n; return n;
    });
    assert(restored.time == 999);
}
