#pragma once
#include "SPI.h"
#define RADIOLIB_ERR_NONE 0
#define RADIOLIB_ERR_PACKET_TOO_LONG -4
struct Module { Module(int cs,int dio,int rst,int busy,SPIClass &,SPISettings) { assert(cs==0 && dio==20 && rst==19 && busy==2); } };
struct SX1262 {
    inline static unsigned transmissions=0, receiveStarts=0;
    inline static int16_t txResult=0, armResult=0;
    inline static size_t incomingLength=12;
    inline static uint64_t txDuration=50000;
    float tcxoVoltage=3.3f;
    explicit SX1262(Module *) {}
    int16_t begin(float f,float bw,uint8_t sf,uint8_t cr,uint8_t sync,int8_t p,uint16_t pre,float tcxo,bool ldo) {
        assert(f>868.82f && f<868.83f && bw==125 && sf==7 && cr==5 && sync==0x12 && p==-9 && pre==8 && tcxo==3.3f && !ldo); return 0;
    }
    int16_t setDio2AsRfSwitch(bool) { return 0; }
    int16_t explicitHeader() { return 0; }
    int16_t setCRC(int) { return 0; }
    int16_t invertIQ(bool) { return 0; }
    int16_t forceLDRO(bool) { return 0; }
    int16_t standby() { return 0; }
    int16_t startReceive() { ++receiveStarts; return armResult; }
    void setDio1Action(void (*)()) {}
    size_t getPacketLength() { return incomingLength; }
    int16_t readData(uint8_t *p,size_t n) { assert(n==12); memcpy(p,"HZT1",4); return 0; }
    int16_t transmit(uint8_t *p,size_t n) { assert(n==12 && !memcmp(p,"HZT1",4)); ++transmissions; clockUs+=txDuration; return txResult; }
};
