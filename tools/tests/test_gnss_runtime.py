"""Host replay of fragmented LC76G output and scheduled I2C transfers."""
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
SOURCE = r'''
#include "horizon/HorizonGnss.h"
#include <cassert>
#include <string>
#include <cstdio>
#include <cstring>
using namespace HorizonGnss;
std::string sentence(std::string s) {
    unsigned sum = 0;
    for (char c : s) sum ^= unsigned(c);
    char tail[8];
    snprintf(tail, sizeof(tail), "*%02X\r\n", sum);
    return "$" + s + tail;
}
void send(Receiver &r, std::string s, uint32_t now) {
    for (auto c : s) r.feed((const uint8_t *)&c, 1, now);
}
struct Fake {
    unsigned calls = 0;
    bool reject = false;
    uint32_t length = 4096;
    std::string data;
    bool write(unsigned addr, const uint8_t *cmd, unsigned n) {
        ++calls;
        const uint8_t q[] = {8,0,81,170,4,0,0,0};
        const uint8_t d[] = {0,32,81,170,120,0,0,0};
        assert(n == 8 && addr == 0x50 && !memcmp(cmd, calls == 3 ? d : q, n));
        return !reject;
    }
    bool read(unsigned addr, uint8_t *p, unsigned n) {
        ++calls;
        assert(addr == 0x54);
        if (calls == 4) {
            assert(n == 120);
            memset(p, 0, n);
            memcpy(p, data.c_str(), data.size());
        } else {
            assert(n == 4);
            for (int i = 0; i < 4; ++i) p[i] = uint8_t(length >> (8*i));
        }
        return true;
    }
};
int main() {
    Session s;
    s.state = State::Looking;
    s.baud = 9600;
    s.started = 0xfffffff0u;
    auto &r = s.rx;
    std::string empty = sentence("GNRMC,,V,,,,,,,,,,N,V");
    std::string gga = sentence("GNGGA,,,,,,0,00,99.99,,,,,,");
    send(r, "$GPGGA,123*00\r\n$bad"+empty.substr(0,10)+"\n", 0);
    send(r, "$" + std::string(512,'A') + "\r\n", 0);
    send(r, sentence("XXRMC,,A,,,,,,,,,") + sentence("GPXXX,noise") + sentence("GPRMC,A"), 0);
    assert(!r.valid && r.errors && !r.detected());
    assert(!s.nextSpeed(3983) && s.nextSpeed(3984));
    send(r, empty, 4000);
    assert(!r.detected() && r.fixState(4001) == 0);
    send(r, gga, 4020);
    s.update(4020);
    assert(s.state == State::Online && !s.nextSpeed(4020) && r.used(4021) == 0);
    send(r, "$GPGGA,123519,4807.038,N,01131.000,E,1,08,0.9,545.4,M,46.9,M,,*47\r\n", 4200);
    assert(r.fixState(4200) == 1 && r.used(4200) == 8 && !strcmp(r.lastType,"GPGGA"));
    send(r, sentence("GPGSV,1,1,02,01,40,100,28,02,70,150,45,1"), 4300);
    assert(r.signal(4300) == 45 && r.signal(9300) == -1);
    assert(r.fixState(7700) == -1 && r.used(7700) == -1);
    s.update(9299);
    assert(s.state == State::Online);
    send(r, "$GPRMC,,A*ff\r\n", 9300);
    s.update(9300);
    assert(s.state == State::Lost);
    s = Session{};
    s.started = 0xfffffff0u;
    s.state = State::Looking;
    s.update(8984);
    assert(s.state == State::Missing);
    Fake bus;
    bus.data = empty + gga;
    for (unsigned ms=0; ms<40; ++ms) s.i2c.poll(bus, r, ms);
    assert(bus.calls == 4 && r.detected() && r.valid == 2 && !s.i2c.errors);
    bus.length = 4097;
    s.i2c.poll(bus,r,40);
    s.i2c.poll(bus,r,50);
    s.i2c.poll(bus,r,549);
    assert(bus.calls == 6 && s.i2c.errors == 1);
    bus.reject = true;
    s.i2c.poll(bus,r,550);
    assert(bus.calls == 7 && s.i2c.errors == 2);
    bus.reject = false; bus.length = 0;
    for (unsigned ms=1050;ms<1160;ms++) s.i2c.poll(bus,r,ms);
    assert(bus.calls == 9 && s.i2c.errors == 2);
}
'''


class Gnss(unittest.TestCase):
    def test_uart_ownership_and_baud(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            (root / 'Arduino.h').write_text('#include <cstddef>\n')  # No ADC functions on J15.
            (root / 'driver').mkdir()
            (root / 'driver/uart.h').write_text(r'''
#pragma once
#include <cassert>
#include <cstring>
#include <string>
struct uart_config_t { int baud_rate, data_bits, parity, stop_bits, flow_ctrl, source_clk; };
enum { ESP_OK, UART_NUM_1, UART_DATA_8_BITS, UART_PARITY_DISABLE, UART_STOP_BITS_1,
       UART_HW_FLOWCTRL_DISABLE, UART_SCLK_DEFAULT, UART_PIN_NO_CHANGE };
inline bool busy = true;
inline int baud = 0;
inline std::string stream;
inline bool uart_is_driver_installed(int n) { assert(n == 1); return busy; }
inline int uart_param_config(int, const uart_config_t *cfg) { baud = cfg->baud_rate; return ESP_OK; }
inline int uart_set_pin(int n, int tx, int rx, int, int) {
    assert(n == 1 && tx == UART_PIN_NO_CHANGE && rx == 18);
    return ESP_OK;
}
inline int uart_driver_install(int, int, int, int, void *, int) { assert(!busy); busy = true; return ESP_OK; }
inline void uart_driver_delete(int) { assert(busy); busy = false; }
inline int uart_read_bytes(int, void *p, size_t n, int wait) {
    assert(busy && !wait && n <= 256);
    n = stream.copy(static_cast<char *>(p), n);
    stream.erase(0, n);
    return int(n);
}
inline int uart_set_baudrate(int, int speed) { baud = speed; return ESP_OK; }
inline int uart_flush_input(int) { stream.clear(); return ESP_OK; }
''')
            (root / 'main.cpp').write_text(r'''
#include "driver/uart.h"
#include "horizon/HorizonGnss.h"
#include "horizon/HorizonBattery.h"
using namespace HorizonGnss;
int main() {
    start(0);
    assert(session().state == State::PortError);
    stop();
    assert(busy && baud == 0);
    busy = false;
    start(10);
    assert(busy && baud == 9600);
    stream = "bad input";
    poll(4009);
    assert(baud == 9600);
    poll(4010);
    assert(baud == 115200 && session().previousBytes == 9);
    std::string frame = "$GPGGA,123519,4807.038,N,01131.000,E,1,08,0.9,545.4,M,46.9,M,,*47\r\n";
    stream = frame + frame;
    poll(4020);
    assert(session().state == State::Online);
    assert(gmBatteryDetectPin() < 0 && busy);
    poll(9020);
    assert(!busy && session().state == State::Lost);
    start(10000);
    stream = frame + frame;
    poll(10001);
    poll(14001);
    assert(busy && baud == 9600 && session().state == State::Online);
    stop();
    assert(!busy && session().state == State::Idle && !session().rx.valid);
}
''')
            exe = root / 'uart.exe'
            subprocess.run(['g++', '-std=c++17', '-Wall', '-Wextra', '-Werror', '-Isrc', '-I', tmp,
                            '-DHORIZON_PACKET_LINK', '-DHORIZON_PANEL_35', '-DARDUINO_ARCH_ESP32',
                            str(root / 'main.cpp'), 'src/horizon/HorizonGnss.cpp',
                            'src/horizon/HorizonBattery.cpp', '-o', str(exe)], cwd=ROOT, check=True)
            subprocess.run([str(exe)], check=True)

    def test_receiver(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / 'gnss.cpp'
            path.write_text(SOURCE, encoding='utf-8')
            exe = path.with_suffix('.exe')
            flags = ['-std=c++17', '-Wall', '-Wextra', '-Werror']
            if os.environ.get('HORIZON_GNSS_SANITIZE') == '1':
                flags += ['-fsanitize=address,undefined', '-fno-omit-frame-pointer', '-no-pie']
            subprocess.run(['g++', *flags, '-Isrc', str(path), 'src/horizon/HorizonGnss.cpp',
                            '-o', str(exe)], cwd=ROOT, check=True)
            subprocess.run([str(exe)], check=True)


if __name__ == '__main__':
    unittest.main()
