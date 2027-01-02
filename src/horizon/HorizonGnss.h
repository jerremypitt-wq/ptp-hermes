#pragma once
#include <stddef.h>
#include <stdint.h>

// Owned and polled exclusively by the Horizon UI task. No location storage.
namespace HorizonGnss {
struct Receiver {
    uint32_t bytes = 0, errors = 0, valid = 0, rmc = 0, gga = 0, gsv = 0;
    uint32_t last = 0, fixAt = 0, satsAt = 0, signalAt = 0;
    int8_t fix = -1, satellites = -1, peak = -1;
    char lastType[6] = {};

    void feed(const uint8_t *data, size_t count, uint32_t now);
    bool detected() const { return valid >= 2; }
    int fixState(uint32_t now) const { return now - fixAt < 3500 ? fix : -1; }
    int used(uint32_t now) const { return now - satsAt < 3500 ? satellites : -1; }
    int signal(uint32_t now) const { return now - signalAt < 5000 ? peak : -1; }
    void discardPartial() { length = 0; }
  private:
    char line[128] = {};
    size_t length = 0;
    bool parse(uint32_t now);
};

// LC76G application note, section 2. One transfer per poll. Never hold
// the shared display bus while the receiver is preparing its reply.
struct I2cReader {
    uint32_t errors = 0;
    template<class Bus> void poll(Bus &bus, Receiver &rx, uint32_t now)
    {
        if (now - prior < wait) return;
        prior = now;
        wait = 10;
        uint8_t data[120];
        if (phase == AskSize || phase == AskBytes) {
            bool size = phase == AskSize;
            uint8_t cmd[] = {uint8_t(size ? 8 : 0), uint8_t(size ? 0 : 0x20),
                             0x51, 0xaa, uint8_t(size ? 4 : chunk), 0, 0, 0};
            if (bus.write(0x50, cmd, sizeof(cmd))) {
                phase = size ? GetSize : GetBytes;
                return;
            }
        } else if (phase == GetSize) {
            if (bus.read(0x54, data, 4)) {
                const uint32_t n = data[0] | (uint32_t(data[1]) << 8) |
                                   (uint32_t(data[2]) << 16) | (uint32_t(data[3]) << 24);
                if (n <= 4096) {
                    chunk = uint8_t(n > sizeof(data) ? sizeof(data) : n);
                    phase = chunk ? AskBytes : AskSize;
                    if (!chunk) wait = 100;
                    return;
                }
            }
        } else if (bus.read(0x54, data, chunk)) {
            rx.feed(data, chunk, now);
            phase = AskSize;
            return;
        }
        ++errors;
        rx.discardPartial();
        phase = AskSize;
        wait = 500;
    }
  private:
    enum Step { AskSize, GetSize, AskBytes, GetBytes } phase = AskSize;
    uint32_t prior = 0, wait = 0;
    uint8_t chunk = 0;
};

enum class State { Idle, Looking, Online, Missing, Lost, PortError };
struct Session {
    Receiver rx;
    I2cReader i2c;
    State state = State::Idle;
    uint32_t started = 0, baud = 0, previousBytes = 0;
    bool active() const { return state == State::Looking || state == State::Online; }
    bool nextSpeed(uint32_t now) const {
        return state == State::Looking && baud == 9600 && !rx.detected() && now - started >= 4000;
    }
    void update(uint32_t now) {
        if (!active()) return;
        if (rx.detected()) state = now - rx.last >= 5000 ? State::Lost : State::Online;
        else if (now - started >= 9000) state = State::Missing;
    }
};
const Session &session();
void start(uint32_t now);
void poll(uint32_t now);
void stop();
}
