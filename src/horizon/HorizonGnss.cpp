#include "horizon_target.h"
#include "horizon/HorizonGnss.h"
#include <string.h>

#if defined(HORIZON_PACKET_LINK) && defined(HORIZON_PANEL_35) && defined(ARDUINO_ARCH_ESP32)
#include <driver/uart.h>
#define HZ_GNSS_UART 1
#elif defined(HORIZON_PACKET_LINK) && defined(HORIZON_PANEL_50) && defined(ARDUINO_ARCH_ESP32)
#include "horizon/HorizonI2cBus.h"
#define HZ_GNSS_I2C 1
#endif

namespace HorizonGnss {
namespace {
int digit(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
}
int number(const char *s) {
    if (!*s) return -1;
    int value = 0;
    for (; *s; ++s) {
        if (*s < '0' || *s > '9') return -1;
        value = value * 10 + (*s - '0');
        if (value > 99) return -1;
    }
    return value;
}
}

void Receiver::feed(const uint8_t *data, size_t count, uint32_t now)
{
    bytes += count;
    for (size_t i = 0; i < count; ++i) {
        uint8_t c = data[i];
        if (c == '$') {
            if (length) ++errors;
            line[0] = '$';
            length = 1;
        } else if (!length) {
            continue;
        } else if (c == '\r' || c == '\n') {
            line[length] = 0;
            if (!parse(now)) ++errors;
            length = 0;
        } else if (length >= sizeof(line) - 1 || c < 32 || c > 126) {
            ++errors;
            length = 0;
        } else {
            line[length++] = char(c);
        }
    }
}

bool Receiver::parse(uint32_t now)
{
    if (length < 11 || line[6] != ',' || line[length-3] != '*') return false;
    int hi = digit(line[length-2]), lo = digit(line[length-1]);
    if (hi < 0 || lo < 0) return false;
    unsigned sum = 0;
    for (size_t i = 1; i < length-3; ++i) {
        if (line[i] == '*') return false;
        sum ^= unsigned(line[i]);
    }
    if (sum != unsigned(16 * hi + lo)) return false;
    // Unrelated valid sentences (including proprietary PAIR) are not evidence.
    if (!((line[1] == 'G' && strchr("PNLABQI", line[2])) ||
          (line[1] == 'B' && line[2] == 'D'))) return true;
    line[length-3] = 0;
    const char *fields[22] = {line + 1};
    unsigned nf = 1;
    for (char *p = line + 1; *p; ++p) {
        if (*p != ',') continue;
        *p = 0;
        if (nf < 22) fields[nf++] = p + 1;
    }
    const char *kind = line + 3;
    if (!strcmp(kind, "RMC")) {
        if (nf < 10 || (strcmp(fields[2], "A") && strcmp(fields[2], "V"))) return false;
        fix = fields[2][0] == 'A';
        fixAt = now;
        ++rmc;
    } else if (!strcmp(kind, "GGA")) {
        if (nf < 10) return false;
        int quality = number(fields[6]);
        if (quality < 0 || quality > 8) return false;
        fix = quality > 0 && quality <= 5;
        fixAt = satsAt = now;
        satellites = number(fields[7]);
        ++gga;
    } else if (!strcmp(kind, "GSV")) {
        if (nf < 4 || number(fields[1]) < 1 || number(fields[2]) < 1 ||
            number(fields[2]) > number(fields[1]) || number(fields[3]) < 0) return false;
        if (now - signalAt >= 5000) peak = -1;
        for (unsigned i = 7; i < nf; i += 4) {
            int cn = number(fields[i]);
            if (cn > peak && cn > 0) {
                if (peak < 0) signalAt = now;
                peak = cn;
            }
        }
        ++gsv;
    } else {
        return true;
    }
    memcpy(lastType, fields[0], 6);
    ++valid;
    last = now;
    return true;
}

namespace {
Session live;
#if defined(HZ_GNSS_UART)
bool owned = false;
bool openPort() {
    if (uart_is_driver_installed(UART_NUM_1)) return false;
    uart_config_t cfg = {};
    cfg.baud_rate = 9600;
    cfg.data_bits = UART_DATA_8_BITS;
    cfg.parity = UART_PARITY_DISABLE;
    cfg.stop_bits = UART_STOP_BITS_1;
    cfg.flow_ctrl = UART_HW_FLOWCTRL_DISABLE;
    cfg.source_clk = UART_SCLK_DEFAULT;
    // RX only. No boot/config bytes to the receiver, no changes to GPIO17.
    if (uart_param_config(UART_NUM_1, &cfg) != ESP_OK ||
        uart_set_pin(UART_NUM_1, UART_PIN_NO_CHANGE, 18, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE) != ESP_OK ||
        uart_driver_install(UART_NUM_1, 2048, 0, 0, nullptr, 0) != ESP_OK) return false;
    owned = true;
    return true;
}
#elif defined(HZ_GNSS_I2C)
struct Bus {
    bool write(uint8_t addr, const uint8_t *p, size_t n) { return HorizonI2cBus::write(addr, p, n); }
    bool read(uint8_t addr, uint8_t *p, size_t n) { return HorizonI2cBus::read(addr, p, n); }
};
#endif
void closePort() {
#if defined(HZ_GNSS_UART)
    if (owned) uart_driver_delete(UART_NUM_1);
    owned = false;
#endif
}
}

const Session &session() { return live; }
void stop() { closePort(); live = Session{}; }

void start(uint32_t now)
{
    stop();
    live.started = now;
    live.state = State::Looking;
#if defined(HZ_GNSS_UART)
    live.baud = 9600;
    if (!openPort()) live.state = State::PortError;
#elif !defined(HZ_GNSS_I2C)
    live.state = State::PortError;
#endif
}

void poll(uint32_t now)
{
    if (!live.active()) return;
#if defined(HZ_GNSS_UART)
    uint8_t buf[256];
    int n = uart_read_bytes(UART_NUM_1, buf, sizeof(buf), 0);
    if (n > 0) live.rx.feed(buf, size_t(n), now);
    if (n < 0) live.state = State::PortError;
    if (live.nextSpeed(now)) {
        if (uart_set_baudrate(UART_NUM_1, 115200) != ESP_OK || uart_flush_input(UART_NUM_1) != ESP_OK)
            live.state = State::PortError;
        live.previousBytes = live.rx.bytes;
        live.rx = Receiver{};
        live.baud = 115200;
    }
#elif defined(HZ_GNSS_I2C)
    Bus bus;
    live.i2c.poll(bus, live.rx, now);
#endif
    live.update(now);
    if (!live.active()) closePort();
}
}
