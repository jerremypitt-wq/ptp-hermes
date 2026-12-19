// Independent single-board runtime, not the Meshtastic application or probe.
// RF bring-up only: fixed nonsecret test frames, no arbitrary chat payload.
#include <Arduino.h>
#include <SPI.h>
#include <Wire.h>
#include <RadioLib.h>
#include <esp_timer.h>
#include "../../variants/elecrow-adv-70/config.h"

namespace {
constexpr int kSck=5, kMiso=4, kMosi=6, kCs=0, kReset=19, kDio1=20, kBusy=2;
constexpr float kMHz = 868.825f; // recorded project starting frequency; NOT legal authorization
constexpr uint64_t kQuietUs = 60000000; // full minute after boot/every attempt
constexpr size_t kFrameBytes = 12;
LGFX_ELECROW_ADV_70 display;
SPIClass radioBus(FSPI); // exclusive: SD/audio are never initialized
Module module(kCs, kDio1, kReset, kBusy, radioBus, SPISettings(2000000, MSBFIRST, SPI_MODE0));
SX1262 radio(&module);
volatile bool irq = false;
bool ready = false, armed = false, stc = false, touchWasDown = false;
uint64_t nextTxUs = 0, armDeadline = 0;
uint32_t sequence = 0, txCount = 0, rxCount = 0, errors = 0;
char command[32]{};
size_t commandSize = 0;
bool commandOverflow = false;
int16_t lastError = 0;
const char *state = "BOOT";

uint64_t nowUs() { return uint64_t(esp_timer_get_time()); }
void IRAM_ATTR dio1() { irq = true; }
void stcCommand(uint8_t value) {
    Wire.beginTransmission(0x30); Wire.write(value);
    if (Wire.endTransmission() != 0) stc = false;
}
void draw() {
    display.fillScreen(0x0000);
    display.setTextColor(0xffff, 0x0000);
    display.setTextSize(3); display.setCursor(20, 18);
    display.println("HORIZON NATIVE / CrowPanel 7");
    display.setTextSize(2);
    display.println(" Independent ESP32-S3 + SX1262 application");
    display.println(" NO Meshtastic / NO device-ui / NO filesystem");
    display.setTextColor(0xffe0, 0x0000);
    display.println(" RF TEST ONLY - NO ENCRYPTION - NO PRIVATE CHAT");
    display.setTextColor(0xffff, 0x0000);
    display.printf("\n State: %s  code=%d\n", state, int(lastError));
    display.printf(" RX=%lu TX=%lu errors=%lu\n", (unsigned long)rxCount,
                   (unsigned long)txCount, (unsigned long)errors);
    display.println(" 868.825 MHz / BW125 / SF7 / CR4:5 / -9 dBm");
    display.println(" CS0 SCK5 MISO4 MOSI6 RST19 IRQ20 BUSY2");
    display.printf(" STC: %s / test armed: %s\n", stc ? "ACK" : "NO ACK", armed ? "YES" : "NO");
    display.println(" UART 115200: status | arm-test | test | disarm");
    display.fillRect(20, 345, 760, 95, armed ? 0x7800 : 0x2104);
    display.setCursor(50, 370);
    display.println(armed ? "TOUCH TO SEND ONE FIXED TEST FRAME" : "TX LOCKED - arm-test via UART first");
}
void fault(int16_t code) {
    ready = false; armed = false; ++errors; lastError = code; state = "RADIO FAULT";
    // Best-effort standby. A failure is NOT proof RF stopped; no automatic retry.
    const int16_t stopped = radio.standby();
    Serial.printf("radio fault=%d standby=%d; TX locked, reboot required\n", int(code), int(stopped));
    draw();
}
bool receiveStart() {
    irq = false;
    const int16_t code = radio.startReceive();
    if (code != RADIOLIB_ERR_NONE) { fault(code); return false; }
    ready = true;
    return true;
}
void sendTest() {
    const uint64_t now = nowUs();
    if (!ready || !armed || now >= armDeadline || now < nextTxUs || sequence == UINT32_MAX) {
        armed = false; state = "TX REFUSED";
        Serial.println("test refused: radio/arming/60s cooldown/sequence; no RF requested"); draw(); return;
    }
    armed = false; // consume authorization BEFORE any radio call
    // A fixed 12-byte nonsecret laboratory frame. Not a future protocol header.
    uint8_t bytes[kFrameBytes] = {'H','Z','T','1'};
    const uint32_t id = 70; // public board-test marker, never broadcast hardware MAC
    ++sequence;
    for (unsigned i=0; i<4; ++i) {
        bytes[4+i] = uint8_t(id >> (8*i)); bytes[8+i] = uint8_t(sequence >> (8*i));
    }
    ready = false;
    nextTxUs = now + kQuietUs; // errors also consume the interval
    int16_t code = radio.standby();
    if (code != RADIOLIB_ERR_NONE) { fault(code); return; }
    const uint64_t began = nowUs();
    code = radio.transmit(bytes, sizeof(bytes)); // RadioLib handles TX timeout
    const uint64_t ended = nowUs();
    nextTxUs = ended + kQuietUs;
    const int16_t stopped = radio.standby();
    if (code != RADIOLIB_ERR_NONE || stopped != RADIOLIB_ERR_NONE) {
        fault(code != RADIOLIB_ERR_NONE ? code : stopped); return;
    }
    // SF7/BW125/12 bytes theoretical time ~42ms. A >200ms call is abnormal;
    // this is a fault detector AFTER the attempt, not a hardware RF cutoff.
    if (ended - began > 200000) { fault(-31990); return; }
    ++txCount; state = "TEST TX COMPLETE (NOT ACK)";
    Serial.printf("test TX complete seq=%lu call_us=%llu; NOT delivery\n",
                  (unsigned long)sequence, (unsigned long long)(ended-began));
    if (receiveStart()) draw();
}
void processCommand() {
    if (!strcmp(command, "status")) {
        const uint64_t now = nowUs();
        Serial.printf("state=%s ready=%u armed=%u RX=%lu TX=%lu errors=%lu wait_ms=%llu\n",
                      state, ready, armed, (unsigned long)rxCount, (unsigned long)txCount,
                      (unsigned long)errors, (unsigned long long)(now<nextTxUs ? (nextTxUs-now)/1000 : 0));
    } else if (!strcmp(command, "arm-test")) {
        armed = ready; armDeadline = nowUs()+kQuietUs;
        Serial.println("Fixed unencrypted test ONLY; check local RF rules/antenna. Arming expires in 60s.");
    } else if (!strcmp(command, "test")) sendTest();
    else if (!strcmp(command, "disarm")) armed = false;
    else Serial.println("Commands: status | arm-test | test | disarm");
    draw();
}
} // namespace

void setup() {
    Serial.begin(115200);
    Wire.begin(15,16,400000);
    Wire.beginTransmission(0x30); stc = Wire.endTransmission() == 0;
    if (stc) { stcCommand(0); stcCommand(247); stcCommand(249); stcCommand(250); }
    display.init(); display.setRotation(0);
    state = "INITIALIZING RADIO / TX LOCKED"; draw();
    enableLoopWDT(); // stuck RadioLib BUSY should reset loop task, not authorize TX
    radioBus.begin(kSck, kMiso, kMosi, kCs);
    int16_t code = radio.begin(kMHz,125.0f,7,5,0x12,-9,8,3.3f,false);
    if (code == RADIOLIB_ERR_NONE && radio.tcxoVoltage != 3.3f) code = -31991;
    if (code == RADIOLIB_ERR_NONE) code = radio.setDio2AsRfSwitch(true);
    if (code == RADIOLIB_ERR_NONE) code = radio.explicitHeader();
    if (code == RADIOLIB_ERR_NONE) code = radio.setCRC(2);
    if (code == RADIOLIB_ERR_NONE) code = radio.invertIQ(false);
    if (code == RADIOLIB_ERR_NONE) code = radio.forceLDRO(false);
    if (code != RADIOLIB_ERR_NONE) { fault(code); return; }
    radio.setDio1Action(dio1);
    nextTxUs = nowUs()+kQuietUs;
    state = "LISTENING / TX LOCKED";
    if (receiveStart()) draw();
    Serial.println("HORIZON NATIVE RF bring-up. No crypto, no chat, no filesystem. TX requires arm-test + test.");
}

void loop() {
    // Bound work per iteration; serial flooding cannot permanently starve RX.
    for (unsigned n=0; n<64 && Serial.available(); ++n) {
        const char c = char(Serial.read());
        if (c=='\r') continue;
        if (c=='\n') {
            if (!commandOverflow) { command[commandSize]=0; processCommand(); }
            else Serial.println("command too long: discarded");
            commandSize=0; commandOverflow=false;
        } else if (commandSize+1<sizeof(command)) command[commandSize++]=c;
        else commandOverflow=true;
    }
    if (armed && nowUs()>=armDeadline) { armed=false; draw(); }
    uint16_t x=0,y=0;
    const bool touched=display.getTouch(&x,&y);
    if (touched && !touchWasDown && x>=20 && x<780 && y>=345 && y<440) sendTest();
    touchWasDown=touched;
    if (ready && irq) {
        irq=false;
        const int16_t stopped=radio.standby();
        if (stopped!=RADIOLIB_ERR_NONE) { fault(stopped); return; }
        uint8_t bytes[kFrameBytes]{};
        const size_t length=radio.getPacketLength();
        int16_t code=RADIOLIB_ERR_PACKET_TOO_LONG;
        if (length==sizeof(bytes)) code=radio.readData(bytes,sizeof(bytes));
        if (code==RADIOLIB_ERR_NONE && !memcmp(bytes,"HZT1",4)) {
            ++rxCount; state="FIXED TEST RX / UNAUTHENTICATED";
            Serial.println("fixed test received (CRC only, identity NOT verified)");
        } else { ++errors; state="RX DROPPED"; }
        if (receiveStart()) draw();
    }
    delay(5);
}
