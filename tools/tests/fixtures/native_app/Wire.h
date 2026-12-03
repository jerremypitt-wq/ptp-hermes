#pragma once
struct FakeWire {
    void begin(int,int,unsigned) {}
    void beginTransmission(uint8_t) {}
    void write(uint8_t) {}
    int endTransmission() { return 0; }
};
inline FakeWire Wire;
