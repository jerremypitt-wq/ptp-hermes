#pragma once
#include <stdint.h>

// Сервисный канал по USB Serial/JTAG на 3,5″ и по USB-UART0 на 5″.
#ifdef HORIZON_UI
class HorizonView;
namespace HorizonUsbService {
void begin(const char *firmwareVersion, const char *panelId, HorizonView *view = nullptr);
void poll(void);
bool recentInput();
uint32_t profileRestartSeconds();
}
#endif
