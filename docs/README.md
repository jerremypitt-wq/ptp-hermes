# Документация Horizon OS

Этот каталог содержит эксплуатационные инструкции, описание текущего кода,
архитектурные решения, планы и исторические отчёты. Документы с пометкой
«план», «эксперимент» или «исторический» не подтверждают реализованную функцию.

## Начать отсюда

| Документ | Назначение и актуальность |
|---|---|
| [../README.md](../README.md) | Краткое описание проекта, аппаратная матрица и ограничения |
| [../fw/README.md](../fw/README.md) | Реальная схема сборки и закреплённые зависимости |
| [DEVELOPMENT_ROADMAP.md](DEVELOPMENT_ROADMAP.md) | Этапы работ; актуальный статус находится в начале |
| [FIRMWARE_REVIEW_STATUS.md](FIRMWARE_REVIEW_STATUS.md) | Известные риски и незакрытые дефекты |
| [FIRMWARE_ARCHITECTURE.md](FIRMWARE_ARCHITECTURE.md) | Архитектурные границы прошивки |
| [FIRMWARE_CHANGELOG.md](FIRMWARE_CHANGELOG.md) | История версий Hermes; не журнал всех незарелизованных изменений Horizon |
| [HORIZON.md](HORIZON.md) | Справочник существующей реализации Hermes |
| [FIRMWARE_SWITCHING.md](FIRMWARE_SWITCHING.md) | Контракт переключения Horizon ↔ Hermes на совместимой разметке |
| [GAME_AUTHORIZATION_PROTOCOL.md](GAME_AUTHORIZATION_PROTOCOL.md) | Проект подписанных игровых назначений и требования безопасности |
| [../tools/flasher/README.md](../tools/flasher/README.md) | Сервисный Центр, сборка и ограничения автономного выпуска |

## Эксплуатация и железо

| Документ | Назначение | Статус |
|---|---|---|
| [FIRST_BOOT.md](FIRST_BOOT.md) | Первое включение и настройка Hermes | Историческая инструкция; сверять с текущей прошивкой |
| [MAP.md](MAP.md) | Форматы карт и точек, ID, сетевой обмен | Справочник реализации; проверять по текущему коду |
| [POWER_SUPPLY.md](POWER_SUPPLY.md) | Цепь питания CrowPanel Advance 3.5″ | Только указанная аппаратная модель |
| [MAX17048.md](MAX17048.md) | Подключение топливомера и измерение батареи | Проверять ревизию платы и схему разъёма |
| [CROWPANEL-7.md](CROWPANEL-7.md) / [CROWPANEL-7-P4.md](CROWPANEL-7-P4.md) | Аппаратные заметки 7″ | Не означает включение 7″ в активную сборку |

## Планы и эксперименты

| Документ | Статус |
|---|---|
| [HORIZONMESH.md](HORIZONMESH.md) | Проект HzMesh; не рабочий радиостек |
| [NATIVE_REPLAY.md](NATIVE_REPLAY.md) | Изолированный эксперимент окна повторов |
| [NATIVE_SEQUENCE.md](NATIVE_SEQUENCE.md) | Эксперимент sequence lease |
| [SX1262_RX_EXPERIMENT.md](SX1262_RX_EXPERIMENT.md) | RX-only эксперимент; не образ полной прошивки |
| [BUILD_LOG_293_REVIEW.md](BUILD_LOG_293_REVIEW.md) | Исторический разбор конкретного лога сборки 2.9.3 |
| [FIRMWARE_CODE_REVIEW_2026-11-05.md](FIRMWARE_CODE_REVIEW_2026-11-05.md) | Исторический снимок аудита; актуальные выводы сверять с review status |

## Правило актуальности

1. Для сборки смотри platformio.ini, fw/README.md и CI workflow.
2. Для поведения смотри код текущей ветки и тесты; документы не заменяют проверку.
3. Для ограничений используй FIRMWARE_REVIEW_STATUS.md и актуальный блок roadmap.
4. Версия Hermes задаётся в src/horizon/HorizonStrings.h; Horizon и инструменты
   могут развиваться отдельно от номера версии Hermes.
5. Если исторический документ расходится с текущим кодом, не следуй его
   инструкциям до сверки и исправления.
