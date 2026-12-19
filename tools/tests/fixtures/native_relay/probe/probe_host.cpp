// Executes the actual diagnostic entry point on a host-only Arduino double.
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
    assert(std::strstr(Serial.output,
                       "HORIZON NATIVE DIAGNOSTIC relay-selftest=PASS airtime-selftest=PASS replay-selftest=PASS ingress-deny-selftest=PASS sequence-deny-selftest=PASS; NO UI, NO RADIO, NO STORAGE"));
    loop();
    assert(delayed == 1000);
}
