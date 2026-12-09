#pragma once
// ПТП «Горизонт» - целевые флаги сборки, ВКУС ПРОШИВКИ (single-MCU).
//
// Этот файл fw/overlay.py кладёт поверх src/horizon/horizon_target.h в дереве
// прошивки Meshtastic v2.8.1. От standalone-версии отличается PacketAPI и
// прошивочными настройками для конкретных панелей.
//
// Следствия HORIZON_PACKET_LINK в коде Горизонта:
// - HorizonView: плоские сигнатуры setMyInfo/updateMetrics апстримного
//   MeshtasticView (f77bb70), без hasKnownNodeForPacket;
// - notifyConnected("packet") в конце init (PacketClient колбэков не шлёт);
// - строки про «радиомодуль»/«узел» заменены на «ПДА», About без UART-счётчиков.
//
// ARCH_ESP32 намеренно НЕ определяется (см. комментарий в standalone-версии).
// Встроенный Meshtastic Router и NodeDB доступны в этом вкусе: разрешаем
// передавать XEdDSA-подтверждённую идентичность в нейтральное событие текста.
#ifndef HORIZON_ENABLE_MESHTASTIC_AUTH_CONTEXT
#define HORIZON_ENABLE_MESHTASTIC_AUTH_CONTEXT 1
#endif
#ifndef HORIZON_UI
#define HORIZON_UI
#endif

// overlay.py подставляет сюда профиль, выбранный через --panel. Он нужен
// во всех единицах трансляции: стоковые env Meshtastic не содержат наших -D,
// а для 5"/7" они вдобавок используют одно и то же окружение.
// @HORIZON_OVERLAY_PANEL@
#if !defined(HORIZON_PANEL_35) && !defined(HORIZON_PANEL_50) && !defined(HORIZON_PANEL_70)
#define HORIZON_PANEL_35
#define HORIZON_PANEL_DEFAULTED 1 // безопасный fallback; production overlay задаёт панель явно
#endif
#if (defined(HORIZON_PANEL_35) + defined(HORIZON_PANEL_50) + defined(HORIZON_PANEL_70)) != 1
#error "Горизонт: выбери РОВНО одну панель (HORIZON_PANEL_35/50/70)"
#endif

// Идентично standalone-вкусу: влияет на драйвер, яркость, тач и шрифты.
#if defined(HORIZON_PANEL_50) || defined(HORIZON_PANEL_70)
#if defined(HORIZON_PANEL_RGB) && HORIZON_PANEL_RGB != 1
#error "Горизонт: RGB-профиль не совпадает с выбранной панелью"
#endif
#ifndef HORIZON_PANEL_RGB
#define HORIZON_PANEL_RGB 1
#endif
#else
#if defined(HORIZON_PANEL_RGB) && HORIZON_PANEL_RGB != 0
#error "Горизонт: SPI-профиль не совпадает с выбранной панелью"
#endif
#ifndef HORIZON_PANEL_RGB
#define HORIZON_PANEL_RGB 0
#endif
#endif

// MAX17048 физически установлен на J13 у используемой 3.5" панели.
// Это не опция автодетекта платы: для прошивочного профиля 3.5" драйвер
// всегда компилируется. Даже если модуль временно отсоединён, begin() просто
// зафиксирует отсутствие устройства и продолжит работу без него.
#if defined(HORIZON_PANEL_35)
#ifdef HORIZON_EXTERNAL_MAX17048
#undef HORIZON_EXTERNAL_MAX17048
#endif
#define HORIZON_EXTERNAL_MAX17048 1
#endif

// Совместимость: часть патчей device-ui исторически проверяет ELECROW_ADV_35.
#if defined(HORIZON_PANEL_35) && !defined(ELECROW_ADV_35)
#define ELECROW_ADV_35
#endif

#ifndef HORIZON_PACKET_LINK
#define HORIZON_PACKET_LINK
#endif
