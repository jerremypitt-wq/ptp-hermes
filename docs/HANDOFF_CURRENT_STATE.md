# Horizon OS — оперативная передача проекта следующему агенту

**Снимок состояния:** 2026-12-08, после коммита `10dacfb715152127265a2c0c58e4eb102eddcdab`.
**Назначение:** быстро восстановить контекст после потери истории чата. Это handoff-снимок, а не замена исходникам, тестам и актуальным статусам GitHub Actions.

## 1. Что строим

Единая платформа **Horizon OS** и настольная программа **Horizon Service Center** для Elecrow CrowPanel Advance.

- Одна прошивочная кодовая база и общий runtime для профилей **Hermes** и **Horizon**. Различия профилей — подписи разделов, брендинг, перечисления и настройки, а не разные механизмы взаимодействия устройств.
- Активные панели: **3.5″ и 5.0″**. 7″ отложена: нет тестового устройства и пользователь прямо запретил включать её в текущую сборочную матрицу.
- 3.5″ должна иметь портретный и альбомный варианты. 5″ — отдельный двухпанельный интерфейс 800×480, а не растянутая версия 3.5″.
- Service Center — одно автономное Windows-приложение: редактирование профиля, карты, диагностика, идентификация устройства, установка прошивки и передача профиля. Никаких дополнительных загрузок/установок на ПК во время работы.
- Совместимость со старыми форматами сейчас не приоритет: существующие приборы можно перепрошить.
- Нельзя объявлять физическую проверку успешной, пока она реально не выполнена на плате.

## 2. Репозиторий и ветки

**Канонический репозиторий:** [jerremypitt-wq/ptp-hermes](https://github.com/jerremypitt-wq/ptp-hermes).

Основная ветка проекта для интеграции по исходному плану — `horizon-os`, но текущая рабочая цепочка Service Center/profile runtime находится в другой ветке. Не переключаться на `horizon-os` автоматически, не сверив SHA и PR.

**Текущая рабочая ветка Service Center:** `feat/profile-palette-runtime-v1-validated`  
**Последний известный HEAD:** `10dacfb715152127265a2c0c58e4eb102eddcdab`  
**PR:** [#29 — Deploy profile palette and copyable Service Center diagnostics](https://github.com/jerremypitt-wq/ptp-hermes/pull/29), draft, base `feat/profile-home-runtime-v3-tested`.

PR #29 stacked на предыдущие профильные PR. Открытая цепочка (сверяй текущие SHA перед изменениями):

| PR | Ветка | Смысл |
|---|---|---|
| [#14](https://github.com/jerremypitt-wq/ptp-hermes/pull/14) | `docs/horizon-parallel-development-plans` | План параллельной разработки, базовые решения |
| [#15](https://github.com/jerremypitt-wq/ptp-hermes/pull/15) | `feat/horizon-parallel-implementation` | Общая реализация Horizon OS |
| [#16](https://github.com/jerremypitt-wq/ptp-hermes/pull/16) | `feat/hzsc2-firmware-integration` | HZSC/2 USB-сервис в прошивке |
| [#17](https://github.com/jerremypitt-wq/ptp-hermes/pull/17) | `feat/hzsc2-runtime-integration` | Связь Service Center с HZSC/2 |
| [#18](https://github.com/jerremypitt-wq/ptp-hermes/pull/18) | `feat/profile-runtime-deployment` | Передача профильного пакета |
| [#19](https://github.com/jerremypitt-wq/ptp-hermes/pull/19) | `feat/dynamic-dossier-runtime` | Ранги/права в досье |
| [#20](https://github.com/jerremypitt-wq/ptp-hermes/pull/20) | `feat/profile-theme-runtime-v2` | Брендинг/тема |
| [#21](https://github.com/jerremypitt-wq/ptp-hermes/pull/21) | `feat/profile-theme-runtime-v3` | Продолжение profile runtime |
| [#27](https://github.com/jerremypitt-wq/ptp-hermes/pull/27) | `feat/profile-home-runtime-v3-tested` | Домашняя навигация профиля |
| [#29](https://github.com/jerremypitt-wq/ptp-hermes/pull/29) | `feat/profile-palette-runtime-v1-validated` | Палитра профиля + диагностика Service Center |

Это последовательность зависимых PR, не набор независимых веток для одновременного merge. Перед работой изучить base/head каждого PR и не менять родительские ветки без проверки потомков.

## 3. Карта репозитория

| Путь | Назначение |
|---|---|
| `src/`, `lib/`, `variants/`, `boards/`, `platformio.ini` | Прошивка, общая логика, аппаратные варианты и сборочные конфигурации |
| `profiles/` | Встроенные профили и их данные |
| `tools/flasher/` | GUI/CLI Service Center, прошивочный каталог, упаковка EXE, карта/редакторы, тесты |
| `tools/service_center/` | Общий host backend: профили, bundle, протокол v2, device service |
| `fw/` | Сборочные/пакетные скрипты и связанные firmware tooling |
| `.github/workflows/` | CI: прошивка, host tests, Windows EXE, offline release |
| `docs/` | Архитектура, дорожная карта, аппаратные заметки, эксплуатационные инструкции |
| `docs/superpowers/plans/` | Детальные планы четырёх рабочих потоков (ссылки ниже) |

## 4. Обязательные продуктовые решения

1. **Одна прошивка, два профиля.** Hermes и Horizon — настраиваемые профили единой ОС, без различий в USB/radio/runtime-поведении.
2. **Профиль не привязан к диагонали.** Профиль выбирается отдельно от цели платы/прошивки.
3. **Системный раздел Settings фиксирован.** Его нельзя переименовать или удалить.
4. **Права упрощены:** профиль задаёт список рангов и права каждого ранга; участник выбирает свой ранг в досье на устройстве. Не внедрять подписи организатора, индивидуальные grants, PKI или ручные поля Meshtastic Node ID/ключей/стабильных ID в UI. Внутренние ключи рангов/групп стабильны, отображаемые названия редактируются; групп до 15.
5. **Профиль сети:** регион, hops, transmit/airtime, тип узла, каналы. Не добавлять настройки аппаратных лимитов.
6. **Обычное обновление сохраняет NVS/LittleFS.** Полное стирание — только отдельный recovery/clean-install сценарий с явным подтверждением.
7. **USB J2:** пользователь ожидает прошивку и передачу профиля через OTG. Нормальный режим и ROM Download Mode — разные состояния: ROM bootloader пригоден для esptool, но не может отвечать на прикладной HZSC/2 профильный протокол.
8. Не включать 7″ в текущие сборки и матрицу тестирования.

## 5. Текущие процессы и последний CI-снимок

Последний известный commit — `10dacfb`. При проверке GitHub Actions 2026-12-08:

| Workflow run | Назначение | Статус на момент снимка |
|---|---|---|
| [48129853024](https://github.com/jerremypitt-wq/ptp-hermes/actions/runs/48129853024) | GermesFlasher Windows | **failure** |
| [48129852895](https://github.com/jerremypitt-wq/ptp-hermes/actions/runs/48129852895) | Horizon OS Offline Release | in_progress |
| [48129852814](https://github.com/jerremypitt-wq/ptp-hermes/actions/runs/48129852814) | Germes firmware build | in_progress |
| [48129852780](https://github.com/jerremypitt-wq/ptp-hermes/actions/runs/48129852780) | Germes radio boundary (host) | success |

**Важно:** Windows workflow run `48129853024` уже завершился ошибкой; не считать, что он ещё выполняется. Два других workflow были in_progress на последней проверке; перед продолжением обязательно перечитать статусы и логи. Не выдавать старый EXE из run `48115152764` / artifact `16192082556`: в нём пустой firmware catalog и он воспроизводит пользовательскую ошибку.

### Исправляемая проблема EXE

Пользователь сообщил, что Service Center пишет «В этом сервисном центре нет встроенной сборки для выбранной панели» для обеих панелей, поэтому кнопка установки прошивки неактивна.

Причина, найденная в коде: `tools/flasher/firmware_catalog/catalog.json` был пустым (`packages: []`); скрипт `build_exe.bat` формировал встроенный каталог только при `--release`, тогда как CI вызывал `--ci`.

- Коммит `8f8efa1199dbc7e0939b64c6ab20bca3e4270536` включил release-подготовку для CI, но Windows batch script падал на синтаксисе/кодировке.
- Коммит `10dacfb715152127265a2c0c58e4eb102eddcdab` переписал batch flow на goto labels и добавил release/catalog validation до PyInstaller.
- Логи Windows run `48129853024` уже изучены: все 12 + 9 + 7 host/GUI тестов прошли; упаковка остановилась на `No firmware ZIPs found in D:\\a\\ptp-hermes\\ptp-hermes`. Скрипт release-подготовки ожидает готовые ZIP в корне checkout, но Windows workflow их туда не скачивает/не генерирует. Пакеты, созданные тестами в temporary directories, не являются release inputs. Это не batch syntax error и не проблема PyInstaller.
- Следующий агент должен исправить именно orchestration: либо в Windows job явно скачать firmware artifacts из соответствующего run (сверив commit SHA, panel target и manifest), либо перед упаковкой собрать обе прошивки в том же job. Предпочтительнее artifact handoff между workflow/jobs с pinned run/commit и проверкой содержимого; не брать случайные latest artifacts. Затем повторно запустить Windows workflow. Не выдавать EXE, пока проверка каталога не подтверждена.
- Проверить, что собранный catalog содержит корректные пакеты именно для 3.5″ и 5.0″, что файлы действительно вложены в EXE, а GUI распознаёт обе панели. Проверить хэши/manifest.
- Только затем скачать новый artifact и сверить состав/размеры. Отдельно указать пользователю, что физическая прошивка ещё не проверена.

## 6. Уже реализовано в рабочей цепочке (не путать с hardware-verified)

В Service Center:
- интегрированная GUI-оболочка и встроенный Map Studio в том же процессе; редактор не должен открываться отдельным окном;
- профильное хранилище, built-in profiles, import/export `.hprofile`, валидация архивов и SHA-256;
- редактор тем/палитры и профильные настройки в процессе интеграции;
- Diagnostics page: живой log view, выделение/копирование, Select All, Save, bounded log buffer (до 20 000 строк), сбор stdout/stderr и ошибок фоновых задач;
- startup header в логе содержит время, ОС, Python, путь приложения и frozen EXE mode;
- GUI smoke test проверяет наличие Diagnostics workspace и отсутствие отдельного окна редактора.

В firmware/host:
- несколько стадий HZSC/2 USB service и профильной передачи разведены по PR #16–#18;
- профильные ранги/права и runtime разнесены по PR #19–#21 и #27–#29;
- успешные host tests не доказывают работу на реальной плате.

## 7. План следующих этапов

### P0 — получить рабочий EXE для пользовательского теста

1. Разобрать полный лог Windows run `48129853024` и устранить точную ошибку, не угадывая по batch-коду.
2. Повторно запустить Windows packaging workflow; параллельно отслеживать firmware и offline-release jobs.
3. Добавить жёсткий release gate: каталог не пуст, присутствуют ровно/как минимум ожидаемые targets 3.5 и 5.0, каждый package manifest валиден, SHA-256 всех payload совпадает; ошибка до PyInstaller, если любое условие не выполнено.
4. Проверить содержимое EXE/архива и GUI smoke для каждой панели. Не принимать только факт успешного PyInstaller.
5. Выдать пользователю новый artifact с commit SHA и инструкцией. Старый EXE не использовать.
6. Получить с реального устройства логи: порт/USB VID:PID, HELLO/IDENTIFY, HZSC/2 negotiation, diagnostics, профильный transfer result. Не путать ROM bootloader с режимом Horizon OS.

### P1 — довести транспорт устройства и профильную передачу

- Единый transport/service слой между GUI и firmware; COM discovery, reconnect после reboot/re-enumeration, timeout/cancel, frame validation.
- Протокол HZSC/2: HELLO/IDENTIFY, version/capabilities, diagnostics/logs, profile prepare/write/verify/commit, reboot; ограниченные размеры, sequence/CRC/timeouts и однозначные ошибки.
- Разобрать кейс USB COM13 [303A:1001]: приложение обнаруживает порт, но профиль не передаётся/не подтверждается. Проверить, что приложение подключается к пользовательской прошивке, а не к ROM Download Mode; отдельно проверить reset/re-enumeration и последовательность открытия порта.
- Транзакционная передача профиля: staging → validate → commit; при ошибке старый профиль остаётся активным. Добавить host simulator и негативные тесты.
- Сохранить NVS/LittleFS при обычной прошивке/передаче данных; backup/restore и recovery — отдельные явные операции.

### P2 — единый UI и профильный предпросмотр

- Одна программа и одно окно; никаких отдельных окон Profile Designer/Map Studio.
- Редактор карты полноценный и встроенный, без кнопки «открыть редактор карт» на странице прошивки.
- Путь пользователя: редактирование профиля → страница прошивки с summary → «Установить прошивку». Не выбирать внешние firmware ZIP и не скачивать зависимости.
- Предпросмотр соответствует реальным layout-ам: 3.5″ portrait, 3.5″ landscape, 5″. Предпросмотр контекстный по странице редактора: boot screen, menu+chat, dossier, etc.
- 3.5″ portrait: status line, dossier line, сетка 2×4, version footer; chat: header, message area, input row. 5″ — отдельная двухпанельная компоновка.
- Темы: фон/accent/text colors, шрифты; несколько технических кириллических шрифтов. Два built-in профиля Hermes/Horizon, clone/edit/import/export.
- Диагностика: удобный читаемый log, copy/select/save, фильтрация/уровни/экспорт с контекстом версии/commit, без секретов и личной переписки.

### P3 — завершить профильный runtime и права

- Один portable schema без привязки к диагонали.
- Стабильные внутренние ключи рангов/групп и редактируемые подписи.
- До 15 групп, права назначаются рангу, выбор ранга участником — в досье.
- Валидировать schema version, обязательные поля, ограничения размеров, неизвестные enum и поведение частично повреждённого профиля.
- Сквозной тест: редактирование в Service Center → bundle → USB transfer → reboot → отображение меню/темы/досье и прав на панели.

### P4 — автономный выпуск и аппаратная приёмка

- Clean Windows VM / чистый ПК без сети: старт EXE, определение устройства, каталог прошивок, прошивка, профиль, диагностика, лог export.
- Проверить отсутствие runtime network/pip/PlatformIO/внешнего esptool/внешних firmware ZIP.
- На реальных 3.5″ и 5″: normal update, profile apply, reboot, USB reconnect, radio, display/touch, сохранность пользовательских данных.
- 3.5″ проверить в обеих ориентациях; 5″ — отдельный двухпанельный UI.
- Ошибки: кабель/порт, ROM mode, неподдерживаемая плата, неверный package, checksum, разрыв передачи, отключение питания в безопасных точках.
- Только после этого снимать CI-UNTESTED и заявлять релизную готовность.

## 8. Параллельная организация работы

Можно параллелить независимые потоки, но не делать несколько конфликтующих коммитов в одну ветку:

- **A — Windows EXE/catalog:** отдельный исполнитель, branch от актуального PR #29 head; владеет только `tools/flasher/build_exe.bat`, catalog builder, release tests/workflow.
- **B — HZSC/2 transport:** отдельная ветка от актуальной базы transport PR #17/#18; владеет протоколом, firmware USB handler, host simulator. Не менять UI одновременно с A.
- **C — preview/UI:** отдельная ветка от текущей UI базы; владеет layout/preview/editor widgets, не менять transport и package builder.
- **D — profile runtime/ranks:** отдельная ветка от текущего runtime head; schema, dossier mapping, firmware consumers. Согласовать wire/schema contract с B до интеграции.
- **E — docs/tests/release matrix:** отдельная ветка или только docs PR; handoff, user guide, test matrix, traceability.

Перед началом каждого потока:
1. Зафиксировать base SHA и владельца файлов.
2. Прочитать соответствующий plan и текущие тесты.
3. Сформулировать acceptance criteria и отрицательные сценарии.
4. Работать в отдельной ветке, коммитить законченные вертикальные срезы.
5. После завершения — host tests → firmware build (если затронута прошивка) → GUI smoke (если GUI) → diff review → PR.
6. Перед cherry-pick/merge сверить base SHA и все зависимости; не сливать дочерний PR раньше родительского контракта.

## 9. Документы, которые агент обязан прочитать

- [Общая дорожная карта](DEVELOPMENT_ROADMAP.md)
- [Unified Firmware + Service Tool Roadmap](UNIFIED_FIRMWARE_SERVICE_TOOL_ROADMAP.md)
- [Архитектура Horizon OS / Service Center](HORIZON_OS_SERVICE_CENTER_ARCHITECTURE.md)
- [Offline Service Center release](OFFLINE_SERVICE_CENTER_RELEASE.md)
- [Profile schema](PROFILE_SCHEMA.md)
- [Profile permissions migration](PROFILE_PERMISSION_MIGRATION.md)
- [PR #14: четыре потока](https://github.com/jerremypitt-wq/ptp-hermes/pull/14)
- [План HZSC/2](superpowers/plans/2026-12-08-usb-service-protocol.md)
- [План profile runtime/ranks](superpowers/plans/2026-12-08-profile-runtime-and-ranks.md)
- [План Service Center UI](superpowers/plans/2026-12-08-service-center-workflow.md)
- [План offline release acceptance](superpowers/plans/2026-12-08-offline-release-acceptance.md)
- [Инструкция Service Center](../tools/flasher/README.md)
- [Host backend README](../tools/service_center/README.md)

## 10. Рабочие правила для следующего агента

- Не делать вывод о текущем состоянии по этому снимку без проверки GitHub: сначала branches, PRs, latest commits, workflow runs/jobs/artifacts.
- Не переписывать файлы по памяти; получить актуальные исходники и планы.
- Не считать зелёный host test физическим тестом.
- Не выдавать старые артефакты и не называть пустой firmware catalog «встроенным».
- Не начинать 7″, не добавлять hardware-limit settings, не возвращать PKI/organizer signatures.
- Пользователь предпочитает крупные законченные этапы и независимые параллельные потоки, а не дробление на мелкие запросы. Но каждый поток должен иметь чёткую файловую границу и проверяемую приёмку.
- В конце этапа сообщать: что изменено, commit/PR, какие тесты прошли/упали, workflow run IDs, есть ли новый EXE, и что ещё не проверено на железе.
