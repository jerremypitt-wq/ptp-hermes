#pragma once

// Сервисный USB-канал J2 (ESP32-S3 USB Serial/JTAG). Не использует UART0,
// который остаётся доступен для диагностического вывода.
#ifdef GERMES_UI
namespace GermesUsbService {
void begin(const char *firmwareVersion, const char *panelId);
void poll(void);
}
#endif
