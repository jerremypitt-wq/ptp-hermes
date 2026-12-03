// @APP@
int main() {
    setup();
    assert(ready && !armed && SX1262::transmissions==0 && watchdogStarts==1);
    Serial.push("test\n"); loop(); assert(SX1262::transmissions==0);
    Serial.push("arm-test\ntest\n"); loop(); assert(SX1262::transmissions==0); // boot quiet period
    clockUs=61000000;
    Serial.push("arm-test\ntest\n"); loop();
    assert(SX1262::transmissions==1 && txCount==1 && !armed && ready);
    Serial.push("test\n"); loop(); assert(SX1262::transmissions==1);
    clockUs+=61000000;
    Serial.push("arm-test\n"); loop();
    clockUs+=61000000;
    Serial.push("test\n"); loop(); assert(SX1262::transmissions==1); // expired arm
    // Oversized commands discarded as a whole, not executed as a prefix.
    Serial.push(std::string(80,'x')+"arm-test\n");
    loop(); loop(); assert(!armed && SX1262::transmissions==1);
    irq=true; loop(); assert(rxCount==1 && ready);
    SX1262::incomingLength=200; irq=true; loop(); assert(rxCount==1 && errors==1);
    SX1262::txResult=-7;
    Serial.push("arm-test\ntest\n"); loop();
    assert(SX1262::transmissions==2 && !ready && !armed);
    clockUs+=61000000;
    Serial.push("arm-test\ntest\n"); loop(); assert(SX1262::transmissions==2); // fault is latched
}
