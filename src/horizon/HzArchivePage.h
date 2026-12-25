#pragma once
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

// A read-only view over the existing append log. Peer directory sorted by
// unsigned ID, conversation sorted by descending record offset, not RTC time.
struct HzArchivePage {
    static constexpr size_t Limit = 12;
    struct Row {
        uint32_t key, time;
        bool outgoing;
        std::string text;
        uint32_t unread = 0;
    };
    enum class State { Start, Scanning, Ready, Error };
    State state = State::Start;
    uint32_t peer = 0, cursor = 0, owner = 0, revision = 0;
    bool reverse = false, previous = false, next = false;
    size_t offset = 0, total = 0;
    std::vector<Row> rows;

    void start(uint32_t target = 0, uint32_t boundary = 0, bool backwards = false) {
        rows.clear();
        peer = target;
        cursor = boundary;
        reverse = backwards;
        previous = next = false;
        offset = total = 0;
        state = State::Start;
    }

    void fail() {
        rows.clear();
        previous = next = false;
        state = State::Error;
    }
};
