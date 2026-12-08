#pragma once
// ПТП «Гермес» - целевые флаги сборки, ВКУС ПРОШИВКИ (single-MCU).
//
// Этот файл fw/overlay.py кладёт поверх src/germes/germes_target.h в дереве
// прошивки Meshtastic v2.8.1. От standalone-версии отличается PacketAPI и
// прошивочными настройками для конкретных панелей.
//
// Следствия GERMES_PACKET_LINK в коде Гермеса:
// - GermesView: плоские сигнатуры setMyInfo/updateMetrics апстримного
//   MeshtasticView (f77bb70), без hasKnownNodeForPacket;
// - notifyConnected("packet") в конце init (PacketClient колбэков не шлёт);
// - строки про «радиомодуль»/«узел» заменены на «ПДА», About без UART-счётчиков.
//
// ARCH_ESP32 намеренно НЕ определяется (см. комментарий в standalone-версии).
// Встроенный Meshtastic Router и NodeDB доступны в этом вкусе: разрешаем
// передавать XEdDSA-подтверждённую идентичность в нейтральное событие текста.
#ifndef GERMES_ENABLE_MESHTASTIC_AUTH_CONTEXT
#define GERMES_ENABLE_MESHTASTIC_AUTH_CONTEXT 1
#endif
#ifndef GERMES_UI
#define GERMES_UI
#endif

// overlay.py подставляет сюда профиль, выбранный через --panel. Он нужен
// во всех единицах трансляции: стоковые env Meshtastic не содержат наших -D,
// а для 5"/7" они вдобавок используют одно и то же окружение.
// @GERMES_OVERLAY_PANEL@
#if !defined(GERMES_PANEL_35) && !defined(GERMES_PANEL_50) && !defined(GERMES_PANEL_70)
#define GERMES_PANEL_35
#define GERMES_PANEL_DEFAULTED 1 // безопасный fallback; production overlay задаёт панель явно
#endif
#if (defined(GERMES_PANEL_35) + defined(GERMES_PANEL_50) + defined(GERMES_PANEL_70)) != 1
#error "Гермес: выбери РОВНО одну панель (GERMES_PANEL_35/50/70)"
#endif

// Идентично standalone-вкусу: влияет на драйвер, яркость, тач и шрифты.
#if defined(GERMES_PANEL_50) || defined(GERMES_PANEL_70)
#if defined(GERMES_PANEL_RGB) && GERMES_PANEL_RGB != 1
#error "Гермес: RGB-профиль не совпадает с выбранной панелью"
#endif
#ifndef GERMES_PANEL_RGB
#define GERMES_PANEL_RGB 1
#endif
#else
#if defined(GERMES_PANEL_RGB) && GERMES_PANEL_RGB != 0
#error "Гермес: SPI-профиль не совпадает с выбранной панелью"
#endif
#ifndef GERMES_PANEL_RGB
#define GERMES_PANEL_RGB 0
#endif
#endif

// MAX17048 физически установлен на J13 у используемой 3.5" панели.
// Это не опция автодетекта платы: для прошивочного профиля 3.5" драйвер
// всегда компилируется. Даже если модуль временно отсоединён, begin() просто
// зафиксирует отсутствие устройства и продолжит работу без него.
#if defined(GERMES_PANEL_35)
#ifdef GERMES_EXTERNAL_MAX17048
#undef GERMES_EXTERNAL_MAX17048
#endif
#define GERMES_EXTERNAL_MAX17048 1
#endif

// Совместимость: часть патчей device-ui исторически проверяет ELECROW_ADV_35.
#if defined(GERMES_PANEL_35) && !defined(ELECROW_ADV_35)
#define ELECROW_ADV_35
#endif

#ifndef GERMES_PACKET_LINK
#define GERMES_PACKET_LINK
#endif
