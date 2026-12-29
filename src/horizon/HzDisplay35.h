#pragma once
#include <stdint.h>
#include <stdio.h>

// RAM only. Only the GUI task touches this state. Times are milliseconds
// in the same unsigned clock domain, including on the tick that wraps to 0.
struct HzDisplay35 {
    enum Mode : uint8_t { Base, Fast, Dma, Spi };
    struct Frame {
        uint32_t hold = 0, first = 0, end = 0, draw = 0, pixels = 0, blocks = 0;
        uint8_t from = 0, to = 0;
        bool touch = false;
    } last;

    Mode mode = Fast;
    uint32_t seq = 0, pixels = 0, blocks = 0, reused = 0;
    uint32_t started = 0;

    bool boosted() const { return mode == Spi; }
    bool expired(uint32_t now) const { return boosted() && now - started >= 60000u; }
    uint32_t period(bool pressed, bool asleep) const
    {
        return pressed && !asleep && mode != Base ? 10u : 20u;
    }

    void select(Mode next, uint32_t now)
    {
        *this = {};
        mode = next;
        started = now;
    }

    void cancel()
    {
        down = eligible = pending = false;
        releasedBy = nullptr;
    }

    // An LVGL click is dispatched synchronously during the release read.
    // Never associate the next network event or lock timeout with this tap.
    void sample(const void *device, unsigned count, uint32_t now)
    {
        releasedBy = nullptr;
        if (count) {
            if (!down) {
                pressedAt = now;
                eligible = true;
            }
            down = true;
            if (count != 1) eligible = false;
        } else if (down) {
            down = false;
            if (eligible) {
                releasedBy = device;
                release = now;
            }
        }
    }

    void open(const void *active, uint8_t from, uint8_t to, uint32_t now)
    {
        frame = {};
        frame.from = from;
        frame.to = to;
        if (active && active == releasedBy) {
            frame.touch = true;
            frame.hold = release - pressedAt;
            origin = release;
        }
        releasedBy = nullptr;
        opened = now;
        pending = true;
    }

    // Feedback is actual SPI completion, not the next tick or optical latency.
    void sent(uint32_t count, uint32_t finished, bool finalBlock)
    {
        pixels += count;
        ++blocks;
        if (!pending) return;
        if (!frame.blocks && frame.touch) frame.first = finished - origin;
        frame.pixels += count;
        ++frame.blocks;
        if (!finalBlock) return;
        frame.draw = finished - opened;
        if (frame.touch) frame.end = finished - origin;
        last = frame;
        ++seq;
        pending = false;
    }

    bool report(char *out, size_t capacity, uint32_t run, uint32_t now) const
    {
        const char *name = mode == Base ? "base" : mode == Dma ? "dma" : boosted() ? "spi" : "fast";
        const int n = snprintf(out, capacity,
            "HZSC/1 SCREEN run=%08x t=%u mode=%s mhz=%u seq=%u from=%u to=%u tap=%u hold=%u "
            "first=%u end=%u draw=%u px=%u parts=%u pixels=%u blocks=%u reused=%u\n",
            unsigned(run), unsigned(now), name, boosted() ? 80u : 40u, unsigned(seq),
            unsigned(last.from), unsigned(last.to), unsigned(last.touch), unsigned(last.hold),
            unsigned(last.first), unsigned(last.end), unsigned(last.draw), unsigned(last.pixels),
            unsigned(last.blocks), unsigned(pixels), unsigned(blocks), unsigned(reused));
        return n > 0 && size_t(n) < capacity;
    }

  private:
    Frame frame;
    uint32_t pressedAt = 0, release = 0, origin = 0, opened = 0;
    const void *releasedBy = nullptr;
    bool down = false, eligible = false, pending = false;
};

inline HzDisplay35 &hzDisplay35()
{
    static HzDisplay35 state;
    return state;
}
