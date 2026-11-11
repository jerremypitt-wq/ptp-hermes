#pragma once
// ПТК «Гермес» - целевые флаги сборки (вкус standalone / прошивка).
//
// Назначение: общий include-ПЕРВЫМ-файлом для всех единиц трансляции Гермеса.
// Дерево прошивки Meshtastic собирается стоковыми env для панелей Elecrow БЕЗ
// правок platformio.ini: fw/overlay.py поверх копирования перезаписывает этот
// файл версией fw/germes_target_firmware.h (добавляется GERMES_PACKET_LINK).
//
// Плата (ровно один флаг, задаётся в platformio.ini варианта):
//   GERMES_PANEL_35  - CrowPanel Advance 3.5" (ILI9488 SPI 480x320) - совместимость
//   GERMES_PANEL_50  - CrowPanel Advance 5.0" (RGB 800x480)
//   GERMES_PANEL_70  - CrowPanel Advance 7.0" (RGB 800x480)
// 5" и 7" отличаются только номером модели в конфиге платы: разрешение,
// LGFX-тайминги, STC8H1K28 (0x30), GT911 (0x5D) и слот радиомодуля
// (J9+J11 через ключи CH486F, DIP S0/S1 = 01) у них одинаковые. Поэтому
// в коде различать их почти не нужно - только для строки «О приборе» и
// телеметрии hw_model.
//
// Что здесь НЕ определяется и почему:
// - ARCH_ESP32: в дереве прошивки он не задан глобально, а локальное
//   определение рассинхронизировало бы lv_conf.h (LV_ATTRIBUTE_FAST_MEM /
//   IRAM_ATTR) между lib device-ui и нашими TU. Вместо этого все наши
//   #if defined(ARCH_ESP32) продублированы через ARDUINO_ARCH_ESP32,
//   который Arduino-платформа задаёт глобально в обоих вкусах.
// - USE_ILOG: в standalone он идёт через -D, в прошивке логирование
//   включается глобально парой USE_LOG_DEBUG + LOG_DEBUG_INC из ini
//   варианта платы; оба пути дают рабочие макросы ILOG_*.
//
// Файл обязан оставаться чистым Си (инклудится и из GermesLogo.c).
#ifndef GERMES_UI
#define GERMES_UI
#endif

// --- Плата: ровно один профиль ---
// Профиль по умолчанию НЕ подставляется молча: собираемая плата должна быть
// указана в platformio.ini явно, иначе легко прошить 5"-образ на 7" и
// получить неверную телеметрию hw_model. В прошивочном вкусе (оверлей)
// профиль тоже приходит из -D.
#if !defined(GERMES_PANEL_35) && !defined(GERMES_PANEL_50) && !defined(GERMES_PANEL_70)
#define GERMES_PANEL_70
#define GERMES_PANEL_DEFAULTED 1 // сборка без явного -D: сообщаем об этом в логе
#endif
#if (defined(GERMES_PANEL_35) + defined(GERMES_PANEL_50) + defined(GERMES_PANEL_70)) > 1
#error "Гермес: выбери РОВНО одну панель (GERMES_PANEL_35/50/70)"
#endif

// Старое имя флага: часть кода (и патчи device-ui) исторически проверяет
// ELECROW_ADV_35. Оставляем как совместимость для 3.5"-варианта.
#if defined(GERMES_PANEL_35) && !defined(ELECROW_ADV_35)
#define ELECROW_ADV_35
#endif

// RGB-панели (5"/7") держат фреймбуфер в PSRAM и требуют I2C-инициализации
// STC до первого обращения к подсветке.
#if defined(GERMES_PANEL_50) || defined(GERMES_PANEL_70)
#define GERMES_PANEL_RGB 1
#else
#define GERMES_PANEL_RGB 0
#endif
