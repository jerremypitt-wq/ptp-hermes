# 2.9.3: CrowPanel Advance 5″ V1.3 — аппаратный маршрут

## Почему предыдущие изменения не помогли

SRAM draw buffer2.9.2 уменьшил CPU-трафик PSRAM, но scanout продолжал
читать PSRAM напрямую из GDMA LovyanGFX. Запись flash и пропуск VSYNC
по-прежнему могли сдвигать кадр. Команда выключения зуммера не меняет
диммирование MT9201. Распиновка LoRa2/8 в2.9.1 была нашей ошибкой.

Ниже изменения исходников, а не заявление об аппаратной верификации.
Писк/сдвиги/приёмопередача после2.9.3 требуют проверки на устройстве.

## Первичные источники

Репозиторий Elecrow, изученная ревизия
`a4aed2fcdb55cde8bd1eea12e613b32b6265ef0a`:
https://github.com/Elecrow-RD/CrowPanel-Advance-5-HMI-ESP32-S3-AI-Powered-IPS-Touch-Screen-800x480

Прочитаны:
- `Eagle_SCH&PCB/Version 1.3/ESP32 Display 5.0 inch V1.3.sch` — цепи питания,
  EN подсветки, STC, RGB, wireless slot.
- `factory_sourcecode/V1.2/HMI-bigInch5/HMI-bigInch5.ino`, строки689–726 —
  именно тест SX1262, а не RF24. SHA256 исходного файла
  `196e9e960843aa29ac47c60451dd71b4371c8d03851a3a6362b83596c85bbd5f`.
- `example/V1.2_and_V1.3/Arduino/lesson-03/BigInch_LVGL/LovyanGFX_Driver.h`
  — RGB565, PCLK16MHz, porch8/4/8, edge1.
- `example/V1.2_and_V1.3/IDF_Code/Lesson03-LVGL_Control_LED/main/waveshare_rgb_lcd_port.c`
  — штатный esp_lcd RGB и bounce_buffer_size_px.
- `Datasheet/P050B028-IPS-CTP-V2.pdf` (18 страниц),
  SHA256 `e25a68cd5c0e0961078df9fb0b837bbb2bb34317782bdef2d7d1ae64a46fedba`.
- `Datasheet/ST7262_V1.0(1).pdf` (95 страниц),
  SHA256 `e4ceffa43980450693bbb73daff9b3322b77a199538faa6cd7b5d904acba4b57`.
- `Datasheet/C182966_LED_driver_MT9201_WJ220906.PDF` (10 страниц),
  SHA256 `17f066dc1285996fdec6140a8a82254e5d5e479ee0ad01a7bc1b681852fbd020`.
  Стр.6, LED Dimming Control: рекомендуемый EN PWM20kHz..1MHz;
  собственная частота преобразования1.2MHz — это НЕ частота PWM STC.

ESP-IDF v5.5.1:
- https://github.com/espressif/esp-idf/blob/v5.5.1/components/esp_lcd/rgb/esp_lcd_panel_rgb.c
- https://github.com/espressif/esp-idf/blob/v5.5.1/components/esp_lcd/Kconfig
- https://github.com/espressif/esp-idf/blob/v5.5.1/components/esp_psram/esp32s3/Kconfig.spiram
- https://github.com/espressif/esp-idf/blob/v5.5.1/docs/en/api-reference/peripherals/lcd/rgb_lcd.rst
- https://github.com/espressif/esp-idf/issues/10010

### Противоречия документации, которые нельзя превращать в настройки

В panel PDF, стр.10, таблица частот8..12MHz относится к480×272, хотя
обложка и интерфейсные страницы описывают800×480. В generic ST7262,
стр.54, приведены23..27MHz для иного набора общих таймингов. Поэтому ни
8..12MHz, ни23..27MHz не перенесены в прошивку автоматически. Выбран16MHz
из точного Arduino-примера Elecrow V1.2/V1.3, с его porch/edge. Это не
заявление об измеренных предельных частотах конкретного экземпляра панели.
Factory SX1262 file независимо проверен по Git blob
`06d6cc5c5f73830e7b43be02e461f0d1c51baa8a` в указанном commit.

## LoRa: заводской SX1262 test имеет приоритет над именами generic-slot

Проверенный factory code задаёт:

| Сигнал | GPIO |
|---|---:|
| NSS/CS | **8** |
| BUSY | **2** |
| RESET | 19 |
| DIO1 | 20 |
| SCK/MISO/MOSI | 5/4/6 |

Он также использует DIO2 RF switch и DIO3 TCXO. Эти параметры сохранены.
Надписи IO2_W_CS/IO8_W_BUSY на основной схеме не следовало переносить
на SX1262: это generic-slot обозначения. В2.9.3 SHA-overlay принимает
как чистый variant.h Meshtastic, так и наш старый патч2/8 с проверенным
бекапом, затем устанавливает8/2 только для50. Варианты35/70 не меняются.
Не добавлен слепой перебор GPIO: он мог бы управлять BUSY как выходом.

### Конкуренты за выводы, не выключаемые удалением USE_PIN_BUZZER

Полнотекстовая проверка pinned Meshtastic выявила:
- `src/buzz/buzz.cpp::playTones` не проверяет USE_PIN_BUZZER. Он назначает
  PIN_BUZZER либо берёт сохранённый `config.device.buzzer_gpio` и вызывает
  tone(). `main.cpp` вызывает стартовую мелодию ПОСЛЕ initLoRa. На5″ это
  могло переключить новыйNSS8 в PWM даже при успешной инициализации радио.
  Простого удаления PIN_BUZZER недостаточно для старого сохранённого GPIO.
- `variant.h` задаёт HAS_GPS=1 и GPS_RX/TX19/20. При ранее включённом GPS
  UART занял бы RESET/DIO1 радио. GPS_DEFAULT_NOT_PRESENT лишь значение
  по умолчанию, не запрет уже сохранённого режима.

Поэтому только на50 variant убирает PIN_BUZZER и задаёт HAS_GPS=0;
SHA-патч playTones полностью блокирует системный GPIO-tone на50 независимо
от сохранённого buzzer_gpio. Наш HorizonSound/STC продолжает уведомления.
Ни одно сохранённое поле не стирается. Mesh-позиции, RTC/mesh time не
зависят от физического GPS UART; приём/передача позиций остаются.

`-2` — CHIP_NOT_FOUND, отсутствие SPI-идентификации, а не неверный регион.
Новый pinout исправляет доказанное несоответствие factory code, но ещё
не доказывает, что модуль запитан, выбран WM-путь DIP или исправен аппаратно.
При аппаратной проверке нужен результат SX126x init, затем реальный RX/TX,
а не только соединение локального PacketAPI.

## RGB: штатный IDF-драйвер вместо ручного GDMA Lovyan

Для firmware5″ `HorizonRgbBus` предоставляет Panel_RGB тот же framebuffer
через getDMABuffer, но инициализирует RGB штатным esp_lcd:

- один RGB565 framebuffer в PSRAM;
- два SRAM bounce buffer по16 000 байт (10 строк);
- штатное владение interrupt/descriptor allocation/cleanup в IDF;
- PCLK16MHz и прежние porch8/4/8;
- сохранена 8-битная перестановка линий stock Bus_RGB для byte-swapped RGB565;
- framebuffer обнуляется ДО старта scanout;
- cache invalidation bounce-buffer отключён: он может терять записи CPU;
- при ошибке явный отказ, без незаметного возврата к старому пути.

В hybrid `custom_sdkconfig` включены:
`CONFIG_LCD_RGB_ISR_IRAM_SAFE`, `CONFIG_LCD_RGB_RESTART_IN_VSYNC`,
`CONFIG_SPIRAM_XIP_FROM_PSRAM`, `CONFIG_SPIRAM_FETCH_INSTRUCTIONS`,
`CONFIG_SPIRAM_RODATA`. Без IRAM-safe/XIP wrapper не компилируется:
просто дописать -D к Arduino недостаточно, IDF-библиотеки надо пересобрать.

Это не возврат2.8.2: никакой правки Lovyan ISR, прямых LCD_CAM/GDMA
регистров или IRAM-флага на непроверенном callback. Работает штатный
IDF driver, со своим штатным размещением ISR-данных.

XIP требует дополнительной PSRAM для кода и rodata. Поэтому только для50
LVGL arena уменьшена с3 до2MiB, SRAM draw buffer16КБ сохранён. Это не
изменяет persistent storage или ограничение количества сохранённых диалогов.
Но запас heap и худший UI-сценарий (карта + история + клавиатура) надо
проверить на реальном ESP32: host-тест этого доказать не может.

Bounce buffers и XIP адресуют starvation/cache-off, однако по исходникам
невозможно гарантировать отсутствие любого сдвига при любой нагрузке.
Для35/70 backend и sdkconfig не меняются. Legacy standalone Arduino2.x
остаётся на stock Bus_RGB; новый scanout относится к native-radio firmware.

## Писк: тихая яркость без запуска PWM подсветки

Схема: STC P1.1 -> MT9201 EN; зуммер управляется отдельным STC P2.7.
Опубликованной команды задания частоты STC не найдено. Схема не позволяет
ESP32 переподключить этот EN к собственному LEDC.

С учётом наблюдения пользователя «при100% тихо»5″ по умолчанию использует:
- ненулевая яркость -> команда0 в STC (постоянный максимум подсветки);
- яркость изображения -> масштабирование RGB565 непосредственно перед
  синхронным partial flush; RGB/BGR и порядок байтов сохраняются;
- изменение уровня инвалидирует экран и оба overlay-слоя;
- сон ->245, пробуждение ->0 с возвратом сохранённого уровня изображения;
- ни тема, ни яркость не включают промежуточные уровни STC PWM;
- повторная смена ненулевой яркости не пишет в STC вообще, если максимум
  уже подтверждён; cache хранит только успешные записи, не блокируя retry
  после ошибки и переходы off/wake.

**Это обход, а не перепрошивка PWM STC.** Потребление LEDs при затемнении
не уменьшается, чёрный уровень LCD остаётся как при полной подсветке,
число полезных градаций RGB565 уменьшается. UI предупреждает о полной
мощности подсветки. Флаг `HORIZON_STC_PWM_DIMMING` возвращает аппаратное
диммирование, если для другого экземпляра оно предпочтительнее.

Сам факт исчезновения писка именно на данном устройстве ещё не проверен.
Если он останется при постоянной команде0, надо измерять питание и искать
другой источник; нельзя считать измеренной частоту STC или излучающий элемент.

## Регрессии и проверка

Добавлены host-тесты:
- native wrapper: передача конфигурации, framebuffer zero-before-start,
  перестановка всех16линий, bounce size, обработка ошибок всех init-этапов,
  отсутствие двойного delete и отказ без необходимых sdkconfig;
- RGB565 dim: все65536цветов, оба byte order, unaligned buffers, границы,
  максимум/ноль, область действия35/50/70 и opt-out;
- реальные HorizonDisplay/HorizonStc с mock LVGL: flush, redraw, sleep/wake,
  сохранение выбранного уровня и отсутствие PWM-команд на50;
- LoRa: compile-time макросы, HAS_GPS/PIN_BUZZER и обновление ошибочного2/8;
- весь реальный pinned buzz.cpp выполняется на host: для50 нет GPIO-tone
  при сохранённых buzzer_gpio0/8/3/19/20; для35/70 поведение сохранено;
- существующие host-тесты storage, приватной истории, ключей, UI и boot-patch.

Статус firmware CI и аппаратной проверки сообщается отдельно. Не делать
uploadfs, erase или reset настроек: для изменения драйверов это не требуется.
