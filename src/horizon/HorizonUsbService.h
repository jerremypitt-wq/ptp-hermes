#pragma once
#include <stdint.h>

// Сервисный USB-канал J2 (ESP32-S3 USB Serial/JTAG). Не использует UART0,
// который остаётся доступен для диагностического вывода.
#ifdef HORIZON_UI
namespace HorizonUsbService {
void begin(const char *firmwareVersion, const char *panelId);
void poll(void);
uint32_t profileRestartSeconds();
}
#endif
