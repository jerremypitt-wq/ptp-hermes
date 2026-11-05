#pragma once
// ПТП «Гермес» - целевые флаги сборки, ВКУС ПРОШИВКИ (single-MCU).
//
// Этот файл fw/overlay.py кладёт поверх src/germes/germes_target.h в дереве
// прошивки Meshtastic v2.8.1. От standalone-версии отличается только флагом
// GERMES_PACKET_LINK: данные идут по внутреннему PacketAPI (PacketServer +
// PacketClient), а не по UART от внешнего радиомодуля.
//
// Следствия GERMES_PACKET_LINK в коде Гермеса:
// - GermesView: плоские сигнатуры setMyInfo/updateMetrics апстримного
//   MeshtasticView (f77bb70), без hasKnownNodeForPacket;
// - notifyConnected("packet") в конце init (PacketClient колбэков не шлёт);
// - строки про «радиомодуль»/«узел» заменены на «ПДА», About без UART-счётчиков.
//
// ARCH_ESP32 намеренно НЕ определяется (см. комментарий в standalone-версии).
#ifndef GERMES_UI
#define GERMES_UI
#endif

// Профиль панели. В дереве прошивки его задаёт env Meshtastic (-D из
// платформенного конфига варианта), а сюда приходит уже определённым.
// Если не пришёл ни один - это 7.0" (командирский комплект), и мы говорим
// об этом в логе, чтобы сборка не «оказалась» не той платой молча.
#if !defined(GERMES_PANEL_35) && !defined(GERMES_PANEL_50) && !defined(GERMES_PANEL_70)
#define GERMES_PANEL_70
#define GERMES_PANEL_DEFAULTED 1
#endif

// Совместимость: часть патчей device-ui исторически проверяет ELECROW_ADV_35.
#if defined(GERMES_PANEL_35) && !defined(ELECROW_ADV_35)
#define ELECROW_ADV_35
#endif

#ifndef GERMES_PACKET_LINK
#define GERMES_PACKET_LINK
#endif
