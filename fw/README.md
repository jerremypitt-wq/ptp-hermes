# «Гермес» в дереве прошивки Meshtastic (single-MCU)

Комплектная плата Elecrow CrowPanel Advance 3.5 + SX1262 — это single-MCU:
радио висит на SPI того же ESP32-S3, отдельного радиомодуля с UART нет.
Поэтому «Гермес» собирается прямо в дереве `meshtastic/firmware`
стоковым окружением `elecrow-adv-35-tft`, а данные берёт по внутреннему
PacketAPI (PacketServer + PacketClient) вместо UART-клиента.

`fw/overlay.py` копирует файлы и точечно меняет `src/FSCommon.h`,
`src/mesh/NodeDB.cpp`, `NodeDBLegacyMigration.cpp` и `WarmNodeStore.cpp`.
Отключены автоформатирование **при сбое монтирования** и аварийное
форматирование после отказа сохранения радио. Основной путь автоматического
вытеснения радио запрещён: новые узлы могут не добавиться при заполнении.
Для `nodes.proto` и `warm.dat` старый файл сохраняется до попытки замены,
временная копия побайтово сверяется перед переименованием. Некоторые ошибки
загрузки блокируют дальнейшую запись базы до перезагрузки. Это частичная
защита: полнота данных при загрузке, другие файлы и реальная работа
LittleFS/флеш-памяти не гарантированы; при нехватке места запись может отказать.
Изменения не испытаны на устройстве, перед испытаниями необходима резервная
копия. Подробные ограничения —
[в плане перехода](../docs/GERMESMESH.md). Оригиналы изменённых файлов
сохраняются в `.stock-germes`. Без форка и без правок основного
`platformio.ini`. Скрипт
`build.py` дополнительно устанавливает свой `variants/esp32s3/germes.ini`
через штатный `extra_configs`: три отдельных env наследуют настройки плат
Meshtastic и сохраняют отдельные результаты. Вкус сборки и профиль панели
записываются в `germes_target.h` (в том числе флаг `GERMES_PACKET_LINK`).
Слот радиоплагина на плате — J9+J11 (распиновка и нюансы: ключ U8/IO45,
общий CS/BOOT, общий I2C с тачем — в `docs/GERMES.md`, раздел single-MCU).

## Версии и зависимости

| Компонент | Пин |
|---|---|
| Прошивка | тег `v2.8.1` (`v2.8.1.8e6a88d`) |
| device-ui в ней | `f77bb70` (апстрим, авто-установка через lib_deps) |
| NodeStore (вендор) | из форка `jerremypitt-wq/device-ui@9ec70c8`, файлы `fw/vendor/graphics/common/`; локально адаптирован аллокатор для сборки без исключений |
| LVGL в device-ui | v9.3.0 |
| Сборочный Core в CI | `platformio==6.1.19` и отдельный `pioarduino==6.1.19` в `penv`; ограничения в `fw/pio-constraints.txt` |

Все `meshtastic_*`-символы, используемые Гермесом, на месте в генерации
v2.8.1; дрейф API форк→f77 закрыт `#ifdef GERMES_PACKET_LINK` (плоские
`setMyInfo`/`updateMetrics`, без `hasKnownNodeForPacket`, гард от затирания
имени заглушкой «Meshtastic XXXX»).

`.github/workflows/germes-firmware-build.yml` проверяет сборку и упаковку
каждой из трёх панелей в Linux CI с указанным коммитом Meshtastic. При успехе
артефакты помечаются `CI-UNTESTED` и хранятся 14 дней. Успешная сборка не
заменяет проверку прошивки, периферии и обновления данных на реальном ПДА.
Отдельные профили `native/platformio.ini` проверяют сборку автономных ядер и
экспериментального RX-only адаптера SX1262 с RadioLib на общем ESP32-S3; радио
они не запускают и не являются сборками приложения или профилями панелей.
Диагностические результаты нельзя прошивать. [Ограничения RX](../docs/SX1262_RX_EXPERIMENT.md).
Подробности —
[в плане перехода](../docs/GERMESMESH.md#экспериментальное-ядро-ретрансляции-не-радио).
Тег Meshtastic закреплён, но сам он ссылается на подвижную ветку
`meshtastic/pioarduino-platform-espressif32` `55.03.311`; это не полный пин
всех внешних зависимостей. В сборке без C++-исключений нехватка памяти в
аллокаторе NodeStore приводит к `abort()`, а не к возврату нулевого указателя;
поведение при нехватке памяти на приборе нужно проверить отдельно.

## Процедура (Windows, PowerShell)

На чистой машине платформа устанавливает в отдельный `penv` новейший
`pioarduino`: версия 6.2 выбирает SCons 4.11 и вложенная сборка падает с
`No module named 'SCons.Tool.FortranCommon'`. Только внешнего пина PlatformIO
недостаточно. Ниже — изолированное окружение с теми же ограничениями, что CI;
оно не меняет общий `~/.platformio`. `build.bat` использует системный
`py` и сам не фиксирует уже установленный Core или отдельный `penv`, поэтому
для этого окружения вызывайте Python явно. Нужен Python 3.11 и интернет.

Из корня репозитория в PowerShell:

```powershell
py -3.11 -m venv .germes-tools\python
$rootTools = (Resolve-Path .germes-tools).Path
$py = Join-Path $rootTools 'python\Scripts\python.exe'
$env:PLATFORMIO_CORE_DIR = Join-Path $rootTools 'platformio'
$env:PIP_CONSTRAINT = (Resolve-Path fw\pio-constraints.txt).Path
$env:UV_CONSTRAINT = $env:PIP_CONSTRAINT
& $py -m pip install 'platformio==6.1.19' 'pillow>=10,<13'
& $py -m venv (Join-Path $env:PLATFORMIO_CORE_DIR 'penv')
$penvPy = Join-Path $env:PLATFORMIO_CORE_DIR 'penv\Scripts\python.exe'
& $penvPy -m pip install 'pioarduino==6.1.19'
& $py tools\build\build.py --panel 35 --package
# Или --all --package для всех трёх панелей.
# Для интерактивного выбора: & $py tools\build\build.py --choose --package
```

`--package` запускает упаковку после успешной сборки тем же изолированным Python;
существующие ZIP/папки сохраняются, новое имя получает суффикс `-2`, `-3` и т. д.
В меню `--choose` пункты 1, 2, 3 и 4 соответствуют панелям 3.5″, 5.0″,
7.0″ и всем трём; 0 отменяет запуск. Без `--package` прямой вызов `build.py`
только собирает. При отдельной упаковке укажите ту же панель, например
`& $py tools\build\package.py --panel 35`: она не запоминает выбор из меню
и без аргумента берёт `GERMES_ENV` либо 7.0″. `package.bat` использует
системный `py`, а не изолированный `$py`.

Переменные окружения действуют в текущем окне PowerShell: при следующем запуске
задайте их снова. При переходе на другую версию Python создайте новое отдельное
окружение; не перенастраивайте общий `penv` других проектов. Если в этой папке
уже есть чужие данные, выберите другой новый каталог вместо `.germes-tools`.
Полная сборка с этими ограничениями проходит в Linux CI; сборка прошивки в
Windows и работа готовых образов на приборе требуют отдельной проверки.

В `--all` каждой диагонали собирается собственный образ ФС: обзор карты для
3.5″ и планшета имеет разный размер. `--game <папка>` выбирает исходный набор
карт, `--no-fs` пропускает сборку ФС (в старом каталоге могут остаться прежние
файлы). При `--package --no-fs` создаётся ZIP с суффиксом `-no-fs` без образа
ФС — он годится для обновления с сохранением ФС, но не для полного стирания или
первой записи на чистую плату. Прошивка целого образа ФС удаляет пользовательские
данные.

Вручную (для 3.5″, в том же окне с `$py` и переменными выше; путь к
оверлею замените на свой):

```powershell
git clone --branch v2.8.1.8e6a88d --depth 1 https://github.com/meshtastic/firmware firmware-hz
cd firmware-hz
& $py -m platformio pkg install -e elecrow-adv-35-tft
& $py C:\path\to\pda-germes\fw\overlay.py --fw . --panel 35 --env elecrow-adv-35-tft
& $py -m platformio run -e elecrow-adv-35-tft
# проверка, что собрался именно Гермес, а не стоковый MUI:
Select-String "GERMES_PACKET_LINK" .\src\germes\germes_target.h
# Загрузка на устройство не проверена; сначала проверьте образ и сохраните данные.
# & $py -m platformio run -e elecrow-adv-35-tft -t upload
# & $py -m platformio device monitor -b 115200
```

`pio pkg install` нужен ДО оверлея, чтобы шаг 9 (boot-заливка) застал
установленный device-ui. Если libdeps не было — overlay предупредит, файлы
всё равно скопируются; тогда повторить `overlay.py` после первой сборки.

Полевая прошивка готовых бинарников без VSCode/интернета — отдельный
инструмент `tools/flasher/` (один `.exe` + папка пакета): см. его README.

Проверка без сборки: `overlay.py --fw . --dry-run`. Оверлей проверяет полные
SHA-256 закреплённых `FSCommon.h`, `NodeDB.cpp`, `NodeDBLegacyMigration.cpp`,
`WarmNodeStore.cpp`, `CryptoEngine.cpp` и `TextMessageModule.cpp`, а также
неизменённые `SafeFile.{h,cpp}`, `FSCommon.cpp`,
`NodeDB.h`, `WarmNodeStore.h`, `mesh-pb-constants.{h,cpp}` и файлы схем
`deviceonly`/`deviceonly_legacy` (`.pb.h` и `.pb.cpp`). Окончания CRLF
допустимы. Это не проверка всех транзитивных зависимостей. Только оригинал
или точный собственный патч с корректной резервной
копией принимаются. Изменённый файл, чужая/отсутствующая копия патча или ссылка
останавливают применение до копирования; `--force` снимает только проверку
пина device-ui, а не эти проверки. Для другого исходника нужна отдельная
проверка и обновление патча, а не принудительное применение. Не запускайте два
оверлея одновременно на одном дереве.

Откат: `overlay.py --fw . --revert` восстановит `tftSetup.cpp` из `.stock`,
`FSCommon.h`, `NodeDB.cpp`, `NodeDBLegacyMigration.cpp`, `WarmNodeStore.cpp`,
`CryptoEngine.cpp` и `TextMessageModule.cpp` из `.stock-germes`, затем удалит
`src/germes`.
Если управляемый исходник или копия были изменены, откат останавливается, не
перезаписывая их; сначала сохраните свои правки и разберитесь с расхождением.
`--revert --dry-run` только проверяет и показывает действия. Boot-патч в `.pio`
не откатывается. Откат исходников **возвращает стоковые риски форматирования,
записи и вывода секретов/текста в журналы**, а не восстанавливает файлы с
устройства.

## Карта файлов

| Источник (этот репозиторий) | Назначение в дереве прошивки |
|---|---|
| `src/germes/*.{h,cpp,c}` | `src/germes/` (весь UI как есть) |
| `fw/vendor/graphics/common/NodeStore.*` | `src/germes/graphics/common/` (нет в апстриме) |
| `variants/elecrow-adv-35/config.h` | `src/germes/config.h` (класс панели, тач 0x14) |
| `fw/germes_target_firmware.h` | `src/germes/germes_target.h` (флаг `GERMES_PACKET_LINK` и выбранная панель) |
| `fw/germes_envs.ini` | `variants/esp32s3/germes.ini` (автоматически через `build.py`) |
| `fw/tftSetup_germes.cpp` | `src/graphics/tftSetup.cpp` (клей; оригинал → `.stock`) |
| `src/FSCommon.h` апстрима | `FSBegin()` вызывает `FSCom.begin(false)` вместо автоформата (оригинал → `.stock-germes`) |
| `src/mesh/NodeDB.cpp` апстрима | ограничения вытеснения, загрузки и записи радио, индикация ошибок (оригинал → `.stock-germes`) |
| `src/mesh/NodeDBLegacyMigration.cpp` апстрима | проверка ошибок чтения legacy-базы (оригинал → `.stock-germes`) |
| `src/mesh/WarmNodeStore.cpp` апстрима | проверка загрузки и временная копия `warm.dat` (оригинал → `.stock-germes`) |
| `src/mesh/CryptoEngine.cpp` апстрима | без двух выводов части производного общего ключа PKI (оригинал → `.stock-germes`) |
| `src/modules/TextMessageModule.cpp` апстрима | без вывода текста в конкретном радио-логе (оригинал → `.stock-germes`) |

Почему это работает без правок ini: `src/germes/` компилируется общим
`src_filter +<*>`; quoted-инклуды (`"config.h"`, `"germes_target.h"`,
`"graphics/common/NodeStore.h"`) резолвятся относительно каталога;
`"germes/..."`, `"meshtastic/..."`, `"mesh-pb-constants.h"` покрыты
штатными `-Isrc -Isrc/mesh -Isrc/mesh/generated`; `"fonts.h"` подтягивает
extra-скрипт самого device-ui по `-D VIEW_320x240`; логи `ILOG_*` едут через
глобальные `USE_LOG_DEBUG` + `LOG_DEBUG_INC` варианта.

## Осознанные отличия от стока

- Экземпляр DeviceScreen не создаётся (экраном владеет GermesView);
  `deviceScreen = nullptr` существует только как символ для WakeKey.cpp.
- Нет обсерверов light sleep (привязаны к методам DeviceScreen).
  Яркость/таймаут рулит сам DisplayDriver по настройкам Гермеса.
- Тач GT911: в конфиге 0x14, но драйвер LovyanGFX при отсутствии ответа сам
  перебирает 0x14/0x5D — на комплектном железе чип отвечает на **0x5D**
  (видно и в скане I2C самой прошивки), тач работает без правок.
- Перезагрузка из настроек / сбросы действуют на весь ПДА (строки в UI
  так и говорят), т.к. радио — часть той же прошивки.
- Шаг 8 убирает две строки с частью PKI-ключа и одну строку с текстом из
  журнала встроенного радио, не меняя криптографию и не удаляя историю. Это
  не устраняет остальные логи (в частности device-ui) и не шифрует файлы.
  Внешнее UART-радио этот патч не затрагивает.
- Шаг 9 красит boot-заливку из зелёной (0x3DDA83) в чёрную — тот же патч,
  что `bin/patch_deviceui_boot.py` делает для standalone.

## Диагностика

- `No module named 'SCons.Tool.FortranCommon'` → проверьте версии обоих
  Python-окружений и наличие `PIP_CONSTRAINT`/`UV_CONSTRAINT`: одного внешнего
  `platformio==6.1.19` недостаточно. Не исправляйте общий `penv` без учёта
  других проектов; используйте отдельную папку по инструкции выше.
- `TypeError: ... not NoneType` в `arduino.py`, строка `Path(FRAMEWORK_DIR)` →
  возможно, не установлен `framework-arduinoespressif32`. Оверлей пакеты не
  меняет. Попробуйте новое изолированное окружение PlatformIO и повторную
  установку зависимостей; общий кэш других проектов не удаляйте.
- `esptool: error: unrecognized arguments: --flash-mode ...` на шаге
  `elf2image` → возможно, используется старый `tool-esptoolpy` v4 вместо v5,
  необходимого платформе 55.03.311. Проверьте расположение Core и соберите в
  новом изолированном окружении, не удаляя пакеты из общего `~/.platformio`.
- `InvalidSchema: Missing dependencies for SOCKS support` при скачивании
  пакетов → в системе/переменных окружения задан SOCKS-прокси, а в Python
  PlatformIO нет `PySocks`. Лечение:
  ```powershell
  & $penvPy -m pip install "requests[socks]"
  & $py -m platformio run -e elecrow-adv-35-tft
  ```
  Если прокси мёртв или не нужен — вместо этого выключить его (переменные
  `*_PROXY` и «Параметры → Сеть → Прокси» Windows) и повторить сборку.
- Overlay ругается на пин device-ui → дерево не на v2.8.1 (либо `--force`
  на свой риск: API могло уплыть). `--force` не обходит проверку исходников и
  резервных копий ФС/NodeDB: не удаляйте свои изменения или копии вслепую.
- `GERMES_PACKET_LINK` не задан (собрался UART-вкус в прошивке: вечное
  «Нет связи») → шаг 4 не применился; проверить `src/germes/germes_target.h`.
- Пустой экран после прошивки → сначала проверить стоковый `.bin` с сайта
  Meshtastic (диагностика железа), затем `pio device monitor`.
