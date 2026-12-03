// Host-only smoke of the build-check entry point. It must not touch a radio.
#include <Arduino.h>
#include <cassert>
#include <cstring>

FakeSerial Serial;
static unsigned long delayed;
void delay(unsigned long ms) { delayed += ms; }
void setup();
void loop();

int main()
{
    setup();
    assert(Serial.baud == 115200);
    assert(std::strstr(Serial.output, "RX COMPILE CHECK ONLY; NO RADIO OBJECT, NO UI, NO DATA; DO NOT FLASH"));
    assert(std::strstr(Serial.output, "EMPTY PLAN REFUSED"));
    loop();
    assert(delayed == 1000);
}
