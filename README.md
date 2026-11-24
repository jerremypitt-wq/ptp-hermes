# ПТК «Гермес» / CFT "Hermes"

Прошивка тактического планшета для страйкбольных ролевых игр живого
действия: связь по LoRa-сети, карта, досье, чаты подразделений. Одна прошивка — два бренда на две стороны
конфликта: **ПТК «Гермес»** (полевой тактический комплекс, светлая сторона)
и **CFT "Hermes"** (Combat Field Tablet, тёмная сторона). Переключается в
настройках пунктом «Лого», язык интерфейса — пунктом «Язык устройства»
(русский / English). Подробности — `docs/GERMES.md`.

**Железо:** Elecrow CrowPanel Advance 3.5" (ESP32-S3) + LoRa-модуль SX1262
отдельной платой в слот J9+J11 (SPI + DIO1/BUSY/NRESET) + батарея 3.7 В
в штатный разъём J3.

## Сборка и прошивка

Основной путь — single-MCU: сборка в дереве `meshtastic/firmware`
стоковым env `elecrow-adv-35-tft` через `fw/overlay.py`
(процедура — в [fw/README.md](fw/README.md);
коротко: `build.bat`, затем `package.bat`).

Запасной путь — standalone (панель + внешнее радио по UART0/J10,
сейчас не используется — J10 свободен):

```bash
pio run -e elecrow-adv-35-germes             # сборка
pio run -e elecrow-adv-35-germes -t upload   # прошивка через J2 (OTG)
```

## Документация

- [docs/GERMES.md](docs/GERMES.md) — описание прошивки: экраны, настройки,
  мастер-пароль, интеграция с Meshtastic, хост-проверка синтаксиса
- [docs/FIRMWARE_CHANGELOG.md](docs/FIRMWARE_CHANGELOG.md) — журнал изменений прошивки
- [docs/FIRST_BOOT.md](docs/FIRST_BOOT.md) — инструкция по первому включению
- [docs/POWER_SUPPLY.md](docs/POWER_SUPPLY.md) — цепь питания: батарея,
  тумблер, делитель для индикатора заряда, какой USB-C выводить в корпусе
- [docs/patches/](docs/patches/) — патчи к форку device-ui

## Основа

Репозиторий основан на [meshtastic/standalone-ui](https://github.com/meshtastic/standalone-ui)
(MUI) и использует форк [jerremypitt-wq/device-ui](https://github.com/jerremypitt-wq/device-ui).
Штатные окружения MUI под другие платы из `platformio.ini` удалены —
осталось только `elecrow-adv-35-germes`.
