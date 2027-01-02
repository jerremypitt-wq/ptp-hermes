# -*- coding: utf-8 -*-
"""Сборка таблицы перевода HorizonLang.cpp из пар (ru, en).

Таблица живёт в исходнике (src/horizon/HorizonLang.cpp), а этот скрипт - только
генератор: экранирование кавычек и переводы в одном месте, руками не
ошибиться. Правки переводов - здесь, затем перегенерировать.
"""

import io

# (русский ключ, английский перевод). Ключ обязан совпадать с литералом в
# коде символ-в-символ: иначе gmTr вернёт исходную строку и на английском
# останется русский текст (ловится tools/build/tests/test_lang.py).
PAIRS = [
    ("%s   %u мс назад", "%s   %u ms ago"),
    ("GPS не найден", "GPS not found"),
    ("TX модуля подключите к RX1 панели.", "Connect GNSS TX to panel RX1."),
    ("Автопроверка", "Auto-check"),
    ("Адреса 0x50 и 0x54 нужны только GPS.", "Reserve 0x50 and 0x54 for GPS only."),
    ("Байт: %u   Строк: %u", "Bytes: %u   Sentences: %u"),
    ("В решении: %s", "Used: %s"),
    ("Вкл", "On"),
    ("Выкл", "Off"),
    ("Для LC76G на J13. Проверьте SDA и SCL.", "LC76G on J13. Check SDA and SCL."),
    ("До перезапуска КПК.", "Until the PDA restarts."),
    ("Есть байты, нет подтверждения GPS", "Data received, GPS unconfirmed"),
    ("Есть фиксация", "Fix acquired"),
    ("Интервал", "Interval"),
    ("К GPS", "Back to GPS"),
    ("Модуль GPS найден", "GPS receiver detected"),
    ("Настройки GPS", "GPS settings"),
    ("Настройки модуля не меняются.", "Receiver settings are unchanged."),
    ("Нет данных. Проверьте кабель и питание", "No data. Check cable and power"),
    ("Нет свежих данных уже 5 с", "No fresh data for 5 s"),
    ("Новый тест", "New test"),
    ("Обновление экрана: %u мс", "Screen refresh: %u ms"),
    ("Ожидание двух строк NMEA", "Waiting for two NMEA sentences"),
    ("Ошибки NMEA: %u   I2C: %u", "NMEA errors: %u   I2C: %u"),
    ("Пик C/N0 за 5 с: %s dB-Hz", "5 s peak C/N0: %s dB-Hz"),
    ("Поиск модуля", "Looking for GPS"),
    ("Поиск спутников", "Searching for satellites"),
    ("Порт недоступен", "Port unavailable"),
    ("Последние данные: %u мс назад", "Last data: %u ms ago"),
    ("Поток NMEA", "NMEA stream"),
    ("Принято байт: %u", "Bytes received: %u"),
    ("Проверим 9600 и 115200 бод.", "Testing 9600 and 115200 baud."),
    ("Проверка GPS", "Check GPS"),
    ("Проверка подключения", "Connection check"),
    ("Проверка при входе: %s", "Check on entry: %s"),
    ("Проверьте J13, питание и линии I2C", "Check J13, power and I2C wiring"),
    ("Проверьте занятость порта", "Check if the port is in use"),
    ("Протокол NMEA   /   %s", "NMEA protocol   /   %s"),
    ("Прочерк означает отсутствие данных.", "A dash means no data."),
    ("Связь с GPS потеряна", "Lost GPS connection"),
    ("Спутники", "Satellites"),
    ("Спутники для проверки не нужны.", "No satellites needed for this test."),
    ("Спутников в решении: %s", "Satellites used: %s"),
    ("Статус неизвестен", "Unknown status"),
    ("Строк GSV: %u", "GSV sentences: %u"),
    ("Тест NMEA", "NMEA test"),
    ("Тест потока NMEA", "NMEA stream test"),
    ("Тест спутников", "Satellite test"),
    ("рубль", "ruble"),
    ("Рубль", "Ruble"),
    ("рубля", "rubles"),
    ("Рубля", "Rubles"),
    ("рублей", "rubles"),
    ("Рублей", "Rubles"),
    ("жетон", "token"),
    ("Жетон", "Token"),
    ("жетона", "tokens"),
    ("Жетона", "Tokens"),
    ("жетонов", "tokens"),
    ("Жетонов", "Tokens"),
    ("монета", "coin"),
    ("Монета", "Coin"),
    ("монеты", "coins"),
    ("Монеты", "Coins"),
    ("монет", "coins"),
    ("Монет", "Coins"),
    ("кредит", "credit"),
    ("Кредит", "Credit"),
    ("кредита", "credits"),
    ("Кредита", "Credits"),
    ("кредитов", "credits"),
    ("Кредитов", "Credits"),
    ("балл", "point"),
    ("Балл", "Point"),
    ("балла", "points"),
    ("Балла", "Points"),
    ("баллов", "points"),
    ("Баллов", "Points"),
    ("очко", "point"),
    ("Очко", "Point"),
    ("очка", "points"),
    ("Очка", "Points"),
    ("очков", "points"),
    ("Очков", "Points"),
    ("Жёлтый", "Yellow"),
    ("Белый", "White"),
    ("Стальной", "Steel"),
    ("Зелёный", "Green"),
    ("Мастер-PIN", "Master PIN"),
    ("Инструменты", "Tools"),
    ("Песок", "Sand"),
    ("Красный", "Red"),
    ("Графит", "Graphite"),
    ("Олива", "Olive"),
    ("Ночной красный", "Night red"),
    ("Полевой", "Field"),
    # --- запор экрана, диагностика и ссылки на точки ---
    ("1 мин", "1 min"),
    ("2 мин", "2 min"),
    ("5 мин", "5 min"),
    ("10 мин", "10 min"),
    ("30 мин", "30 min"),
    ("PIN закрывает интерфейс, но не шифрует файлы на приборе.", "PIN locks the interface but does not encrypt files on the device."),
    ("PIN и таймаут блокировки", "PIN and lock timeout"),
    ("PIN пользователя", "User PIN"),
    ("PIN пользователя задан", "User PIN set"),
    ("PIN пользователя убран", "User PIN removed"),
    ("PIN: ровно 4 цифры", "PIN: exactly 4 digits"),
    ("Блокировка экрана", "Screen lock"),
    ("Включён", "Enabled"),
    ("Выключен", "Disabled"),
    ("Задан (4 цифры)", "Set (4 digits)"),
    ("Задать PIN пользователя", "Set user PIN"),
    ("Блокировать при простое", "Lock when idle"),
    ("Блокировка", "Lock"),
    ("Блокировка включена", "Lock enabled"),
    ("Блокировка выключена", "Lock disabled"),
    ("Блокировка экрана", "Screen lock"),
    ("Блокировка при простое — в разделе «Блокировка экрана».", "Idle screen lock is configured under Screen lock."),
    ("Мастер-PIN снимает блокировку. Пять промахов подряд - пауза 30 с.", "The master PIN always unlocks. Five failed attempts cause a 30 s delay."),
    ("Не задан - запирает мастер-PIN", "Not set - master PIN unlocks"),
    ("Новый PIN (4 цифры)", "New PIN (4 digits)"),
    ("Новый PIN - ровно 4 цифры.", "New PIN must be exactly 4 digits."),
    ("Новый PIN пользователя (4 цифры):", "New user PIN (4 digits):"),
    ("Нужно 4 цифры", "Enter 4 digits"),
    ("Перезапуск: %s (код %d)", "Restart: %s (code %d)"),
    ("Поделиться", "Share"),
    ("Подождите 30 с", "Wait 30 s"),
    ("Прибор заперт. Введите PIN.", "Device locked. Enter PIN."),
    ("Сменить PIN пользователя", "Change user PIN"),
    ("Точка ещё принимается", "Point is still being received"),
    ("Точка: %s (нажмите - открыть)", "Point: %s (tap to open)"),
    ("Убрать PIN пользователя", "Remove user PIN"),
    ("Задержка блокировки", "Lock after"),
    ("без названия", "Untitled"),
    ("Группировка", "Group"),
    ("Вкладка карты недоступна", "Map tab unavailable"),
    ("Файл карты вкладки недоступен или повреждён", "Map tab file missing or invalid"),
    ("Нет подтверждённых контактов", "No confirmed contacts"),
    ("в чате подразделения", "in the squad chat"),
    ("питание", "power on"),
    ("внешний сброс", "external reset"),
    ("программный сброс", "software reset"),
    ("аварийный сброс", "panic reset"),
    ("сторож прерываний", "interrupt watchdog"),
    ("сторож задачи", "task watchdog"),
    ("сторож", "watchdog"),
    ("глубокий сон", "deep sleep"),
    ("просадка питания", "brownout"),
    ("сброс SDIO", "SDIO reset"),
    ("сброс USB", "USB reset"),
    ("сброс по JTAG", "JTAG reset"),
    ("сброс по eFuse", "eFuse reset"),
    ("сбой питания", "power glitch"),
    ("блокировка CPU", "CPU lockup"),
    ("другая причина", "other reason"),

    # --- каркас, меню, навигация ---
    ("Настройки", "Settings"),
    ("Прибор", "Device"),
    ("Прибор и радиомодуль", "Device and radio"),
    ("Кнопка настроек", "Settings"),
    ("Главное меню", "Main menu"),
    ("Общий чат", "General chat"),
    ("Подразделение", "Squad"),
    ("Звание другого профиля", "Rank from another profile"),
    ("Подразделение другого профиля", "Unit from another profile"),
    ("Объявления", "Announce"),
    ("Контакты", "Contacts"),
    ("Открытые чаты", "Open chats"),
    ("Досье", "Dossier"),
    ("Карта", "Map"),
    ("Пусто", "Empty"),
    ("Автор: %s", "Author: %s"),
    ("Применить", "Apply"),
    ("Закрыть", "Close"),
    ("Отмена", "Cancel"),
    ("Сохранить", "Save"),
    ("Удалить", "Delete"),
    ("Сбросить", "Reset"),
    ("Очистить", "Clear"),
    ("Править", "Edit"),
    ("Домой", "Home"),
    ("Перезагрузить прибор, чтобы ключи вступили в силу?", "Restart the device to apply the keys?"),
    ("Перезагрузить радиомодуль, чтобы ключи вступили в силу?", "Restart the radio module to apply the keys?"),
    ("Написать", "Message"),
    ("Да", "Yes"),
    ("Нет", "No"),
    ("да", "yes"),
    ("нет", "no"),
    ("Все", "All"),
    ("Готово", "Done"),
    ("Отправить", "Send"),
    ("Стоп", "Stop"),
    ("Остановить", "Stop"),

    # --- экран и тема ---
    ("Экран и тема", "Display and theme"),
    ("Яркость, таймаут, вид", "Brightness, timeout, look"),
    ("Яркость экрана", "Screen brightness"),
    ("Таймаут экрана", "Screen timeout"),
    ("Тема", "Theme"),
    ("Цвет", "Color"),
    ("Hermes\nMatrix", "Hermes\nMatrix"),
    ("Цветовая тема", "Color theme"),
    ("Ориентация", "Orientation"),
    ("Альбомная", "Landscape"),
    ("Книжная", "Portrait"),
    ("Ориентация применится после перезагрузки прибора.", "Orientation applies after reboot."),
    ("Ревизия платы (подсветка/зуммер)", "Board revision (backlight/buzzer)"),
    ("Определять автоматически", "Detect automatically"),
    ("V1.1 (STC, 0x05…0x10)", "V1.1 (STC, 0x05…0x10)"),
    ("V1.2+/V1.3+ (STC, 0…245)", "V1.2+/V1.3+ (STC, 0…245)"),
    ("V1.0 без STC (зуммер на IO8)", "V1.0, no STC (buzzer on IO8)"),
    ("Экран настроен", "Display configured"),
    ("Тема применена", "Theme applied"),

    # --- время ---
    ("Время", "Time"),
    ("Часы", "Clock"),

    ("Часы прибора", "Device clock"),
    ("Дата и время", "Date and time"),
    ("Дата", "Date"),
    ("День", "Day"),
    ("Месяц", "Month"),
    ("Год", "Year"),
    ("Минуты", "Minutes"),
    ("Установить время", "Set time"),
    ("Установить дату", "Set date"),
    ("Текущее время", "Current time"),
    ("Дата и время установлены", "Date and time set"),
    ("Дата и время сохраняются и переживают перезагрузку; ", "Date and time persist across reboots; "),
    ("после долгого выключения их подправит сеть.", "after a long power-off the mesh corrects them."),
    ("Синхронизация времени", "Time sync"),
    ("Разослать дату/время всем", "Broadcast date/time"),
    ("Разослать %s %s всем устройствам?", "Broadcast %s %s to all devices?"),
    ("Время разослано", "Time broadcast"),
    ("Время: %s %s (%.32s)", "Time: %s %s (%.32s)"),

    # --- звук ---
    ("Звук", "Sound"),
    ("Уведомления", "Notifications"),
    ("Набор звуков", "Sound set"),
    ("Бесшумный режим", "Silent mode"),
    ("Бесшумный режим включён", "Silent mode on"),
    ("Сейчас бесшумный режим", "Silent mode is on"),
    ("Звук включён", "Sound on"),
    ("Бесшумный режим глушит бипы сообщений. Тосты на экране остаются.", "Silent mode mutes message beeps. On-screen toasts stay."),
    ("Проверить звук", "Test sound"),
    ("Одиночный", "Single"),
    ("Двойной", "Double"),
    ("Тройной", "Triple"),

    # --- мастер ---
    ("Мастер", "Master"),
    ("Каналы, радио, сброс", "Channels, radio, reset"),
    ("Каналы, радио, сброс (PIN)", "Channels, radio, reset (PIN)"),
    ("Мастер-пароль", "Master PIN"),
    ("Смена PIN", "Change PIN"),
    ("Сменить PIN", "Change PIN"),
    ("Старый PIN", "Old PIN"),
    ("Новый PIN (4-8 цифр)", "New PIN (4-8 digits)"),
    ("Новый PIN ещё раз", "New PIN again"),
    ("Мастер-PIN:", "Master PIN:"),
    ("Мастер-PIN для досье:", "Master PIN for dossier:"),
    ("PIN для досье и сброса", "PIN for dossier and reset"),
    ("PIN изменён", "PIN changed"),
    ("PIN не совпадают", "PINs do not match"),
    ("PIN: 4-8 цифр", "PIN: 4-8 digits"),
    ("PIN: только цифры", "PIN: digits only"),
    ("Старый PIN неверный", "Old PIN is wrong"),
    ("Неверный PIN", "Wrong PIN"),
    ("Заводской PIN: 0000.\nНе забудь новый PIN!", "Factory PIN: 0000.\nDo not forget the new PIN!"),
    ("Доступ мастера", "Master access"),

    # --- каналы ---
    ("Каналы чатов", "Chat channels"),
    ("Канал", "Channel"),
    ("Канал %u", "Channel %u"),
    ("Номер канала", "Channel number"),
    ("Имя канала в эфире", "On-air channel name"),
    ("Ключ канала", "Channel key"),
    ("Номер, имя и ключ", "Number, name and key"),
    ("Канал 0 - только для общего чата", "Channel 0 is for the general chat only"),
    ("Канал уже занят другим разделом", "Channel is already used by another section"),
    ("Канал отправлен", "Channel sent"),
    ("Канал отправлен на узел", "Channel sent to node"),
    ("Настройки радио", "Radio settings"),
    ("Настройки радиомодуля", "Radio module settings"),
    ("Настройки отправлены", "Settings sent"),
    ("Настройки отправлены на узел", "Settings sent to node"),
    ("На канале свой ключ. Он сохранится, пока вы явно не выберете другой.", "This channel has a custom key. It will be kept unless you explicitly choose another."),
    ("Не менять (текущий)", "Keep current"),
    ("Закрытый чат: одинаковый ключ подразделения на всех приборах.", "Private chat: same squad key on every device."),
    ("Общий чат - канал", "General chat - channel"),
    ("Объявления - канал", "Announce - channel"),
    ("Чат подразделения - канал", "Squad chat - channel"),
    ("Чаты: общий %u, группа %u, инфо %u", "Chats: general %u, squad %u, info %u"),
    ("Общий %u · Подразд. %u · Объявл. %u", "General %u · Squad %u · Announce %u"),
    ("Канал 0", "Channel 0"),
    ("Канал 1", "Channel 1"),
    ("Канал 2", "Channel 2"),
    ("Канал 3", "Channel 3"),
    ("Канал 4", "Channel 4"),
    ("Канал 5", "Channel 5"),
    ("Канал 6", "Channel 6"),
    ("Канал 7", "Channel 7"),

    # --- радио ---
    ("Устройство", "Device"),
    ("Устройство (LoRa)", "Device (LoRa)"),
    ("Регион LoRa", "LoRa region"),
    ("Модем-пресет", "Modem preset"),
    ("Роль устройства", "Device role"),
    ("Хопы (дальность)", "Hops (range)"),
    ("Режим", "Mode"),
    ("Передача в эфир", "Transmit"),
    ("Видимость", "Visibility"),
    ("Регион, пресет, роль, радиомолчание", "Region, preset, role, radio silence"),
    ("Выкл. передача = радиомолчание:\nприбор только слушает эфир.", "TX off = radio silence:\nthe device only listens."),
    ("Эфир: %s / %s, хопы %u", "Air: %s / %s, hops %u"),
    ("Эфир: %s / %s, только приём", "Air: %s / %s, RX only"),
    ("Эфир: нет данных", "Air: no data"),
    ("Эфир: нет данных от радиомодуля", "Air: no data from radio"),
    ("ЭФИР ВЫКЛ: регион LoRa не задан!", "AIR OFF: LoRa region not set!"),
    ("Обмен: внутренний (PacketAPI)", "Link: internal (PacketAPI)"),
    ("Связь с узлом: %s", "Node link: %s"),
    ("Связь: %s", "Link: %s"),
    ("Узел: !%08x (%s)", "Node: !%08x (%s)"),
    ("Узел: неизвестен - радио молчит", "Node: unknown - radio is silent"),
    ("Узлов в базе: %u, в сети: %u", "Nodes in DB: %u, online: %u"),
    ("Нет связи с радиомодулем", "No link to radio module"),
    ("Подключение к радиомодулю...", "Connecting to radio module..."),
    ("Синхронизация с узлом...", "Syncing with node..."),
    ("Команда отправлена", "Command sent"),
    ("Сброс запрошен. Выполнение не подтверждено.", "Reset requested. Completion not confirmed."),
    ("Узлы с экрана удалены. Запрос сброса не подтверждён.", "Nodes removed from screen. Reset request not confirmed."),
    ("Перезагрузить радиомодуль для применения?", "Reboot the radio module to apply?"),
    ("Перезагрузить прибор для применения?", "Reboot the device to apply?"),
    ("Перезагрузить прибор для смены ориентации?", "Reboot the device to change orientation?"),
    ("Нужна перезагрузка прибора. Перезагрузить?", "Device reboot required. Reboot now?"),
    ("Прибор перезагружается...", "Device is rebooting..."),
    ("Узел перезагружается...", "Node is rebooting..."),
    ("Узел выключается...", "Node is shutting down..."),
    ("Прибор перезагружается", "Device is rebooting"),
    ("Перезапусти приложение", "Restart the app"),
    ("Сначала установите время", "Set the time first"),

    # --- сброс ---
    ("Сброс", "Reset"),
    ("Осторожно: данные удалятся", "Careful: data will be erased"),
    ("Сбросить настройки прибора", "Reset device settings"),
    ("Досье, каналы, тема, чаты, PIN=0000", "Dossier, channels, theme, chats, PIN=0000"),
    ("Сбросить NodeDB", "Reset NodeDB"),
    ("Сбросить NodeDB узла", "Reset node NodeDB"),
    ("Забыть все узлы сети", "Forget all mesh nodes"),
    ("Забыть все узлы сети, включая собеседников? История не очищается, сведения о ключах могут пропасть.", "Forget all mesh nodes, including chat partners? History is not cleared, but key information may be lost."),
    ("Заводской сброс прибора", "Factory reset device"),
    ("Заводской сброс узла", "Factory reset node"),
    ("Полный сброс прибора (мастер)", "Full device reset (master)"),
    ("Полный сброс радиомодуля (мастер)", "Full radio module reset (master)"),
    ("Дождитесь загрузки истории", "Wait for history to finish loading"),
    ("Журнал сообщений очищен не полностью", "Message log only partially cleared"),
    ("Стереть историю транзакций", "Clear transaction history"),
    ("Баланс и защита переводов сохранятся", "Balance and replay protection are kept"),
    ("Необратимо очистить список транзакций? Защитные записи останутся.", "Permanently clear the transaction list? Security records will remain."),
    ("Не удалось проверить настройки или журнал кошелька", "Cannot verify settings or wallet journal"),
    ("Сначала завершите восстановление переводов", "Finish transfer recovery first"),
    ("Недостаточно места для очистки", "Insufficient space to clear history"),
    ("Очистка транзакций не подтверждена", "Transaction history clearing not confirmed"),
    ("История транзакций очищена", "Transaction history cleared"),
    ("Нет связи. Локальные данные сохранены", "Offline. Local data preserved"),
    ("Локальные данные сброшены. Запрос заводского сброса отклонён.", "Local data reset. Factory reset request rejected."),
    ("Очистить историю чатов", "Clear chat history"),
    ("Только сообщения, настройки целы", "Messages only, settings kept"),
    ("Сбросить настройки, включая PIN, и удалить все чаты?", "Reset settings including PINs and delete all chats?"),
    ("Удалить местные настройки, чаты и досье и полностью сбросить радиомодуль?", "Delete local settings, chats and dossiers and fully reset the radio module?"),
    ("Удалить ВСЮ историю сообщений на этом приборе?", "Delete ALL message history on this device?"),
    ("Прибор сброшен", "Device reset"),
    ("История очищена", "History cleared"),
    ("Сбросить все", "Reset all"),
    ("Сбросить все настройки", "Reset all settings"),

    # --- о приборе ---
    ("О ПТП", "About"),
    ("Версия и состояние", "Version and state"),
    ("О приборе", "About"),
    ("Версия", "Version"),
    ("Сетевой узел: !%08x", "Network node: !%08x"),
    ("Сетевой узел: нет данных", "Network node: unknown"),
    ("Позывной: %s", "Callsign: %s"),
    ("не задан", "unset"),
    ("ID прибора: нет данных", "Device ID: unknown"),
    ("ID прибора: %04X%08X", "Device ID: %04X%08X"),
    ("Техническая информация", "Technical information"),
    ("Аппаратная ревизия: нет данных", "Hardware revision: unknown"),
    ("Сборка (ELF): %02x%02x%02x%02x", "Build (ELF): %02x%02x%02x%02x"),
    ("LittleFS: свободно %u из %u КиБ", "LittleFS: %u of %u KiB free"),
    ("LittleFS: нет данных", "LittleFS: unknown"),
    ("Flash: %u КиБ", "Flash: %u KiB"),
    ("PSRAM: %u КиБ", "PSRAM: %u KiB"),
    ("RTC: не обнаружены", "RTC: not detected"),
    ("RTC: проверьте время и батарейку", "RTC: check time and battery"),
    ("RTC: обнаружены", "RTC: detected"),
    ("Аккумулятор: есть измерение", "Battery: reading available"),
    ("Аккумулятор: нет измерения", "Battery: no reading"),
    ("Безопасность", "Security"),
    ("Блокировка при простое — в разделе «Безопасность».", "Idle screen lock is configured under Security."),
    ("Тихое затемнение изображения. Подсветка работает на полной мощности.", "Quiet image dimming. Backlight stays at full power."),
    ("Стартовый баланс", "Starting balance"),
    ("Данные записаны.\nПерезапуск через %u с", "Data saved.\nRestarting in %u s"),
    ("Данные записаны.", "Data saved."),
    ("Перезапуск через %u с", "Restarting in %u s"),
    ("Терминал", "Terminal"),
    ("Белый терминал", "White terminal"),
    ("Красный терминал", "Red terminal"),
    ("Стальной терминал", "Steel terminal"),
    ("Матрица", "Matrix"),
    ("Янтарь", "Amber"),
    ("Светлая", "Light"),
    ("Стальная", "Steel"),
    ("Тема профиля", "Profile theme"),
    ("%llu КР", "%llu CR"),
    ("%s · %llu КР · %08lX", "%s · %llu CR · %08lX"),
    ("ДОСТУПНЫЙ БАЛАНС", "AVAILABLE BALANCE"),
    ("Завершена", "Completed"),
    ("Завершено: %s", "Completed: %s"),
    ("Неизвестно", "Unknown"),
    ("Не удалось зарезервировать перевод", "Could not reserve the transfer"),
    ("Нет ответа за время проверки. Резерв снят", "No response during verification. Reservation released"),
    ("Очередь радио занята. Повторите позже", "Radio queue busy. Try again later"),
    ("Такой перевод уже ожидает подтверждения", "This transfer is already awaiting confirmation"),
    ("Восстановление подтверждения", "Recovering confirmation"),
    ("Зачислено. Ожидается ответ отправителя", "Credited. Waiting for sender acknowledgement"),
    ("Не удалось подтвердить резерв перевода (%u)", "Could not confirm the reservation (%u)"),
    ("Не удалось сохранить отмену перевода", "Could not save the transfer cancellation"),
    ("Зачислена", "Credited"),
    ("История операций", "Transaction history"),
    ("Введите PIN", "Enter PIN"),
    ("Ввести PIN", "Enter PIN"),
    ("Повторите PIN", "Repeat PIN"),
    ("PIN не сохранён", "PIN not saved"),
    ("PIN не удалён", "PIN not removed"),
    ("Удалить PIN и отключить блокировку при простое?", "Remove PIN and disable idle lock?"),
    ("В резерве: %s %s", "Reserved: %s %s"),
    ("Нет доступных получателей", "No recipients available"),
    ("Приём переводов не заявлен", "No payment announcement"),
    ("принимает переводы", "accepts payments"),
    ("Выберите получателя", "Select a recipient"),
    ("Доступный баланс", "Available balance"),
    ("КР", "CR"),
    ("Начисление", "Wallet credit"),
    ("Новее", "Newer"),
    ("Новое мероприятие с нуля", "New event with zero balance"),
    ("Новое мероприятие с переносом", "New event with carried balance"),
    ("Сброс не начат. Проверьте память", "Reset not started. Check storage"),
    ("Очистка не завершена. Настройки и PIN сохранены", "Cleanup incomplete. Settings and PIN retained"),
    ("Данные очищены. Настройки и PIN не сброшены", "Data cleared. Settings and PIN not reset"),
    ("Сбросить настройки и радио, удалить чаты и досье?", "Reset settings and radio, delete chats and dossiers?"),
    ("Не удалось очистить историю", "Could not clear history"),
    ("Ошибка настроек. Нужна копия.", "Config error. Restore backup."),
    ("Ошибка сохранения настроек кошелька", "Could not save wallet settings"),
    ("Ошибка чтения истории", "Could not read wallet history"),
    ("Перевести", "Transfer"),
    ("Принимать платежи", "Accept payments"),
    ("Проверьте получателя и сумму", "Check the recipient and amount"),
    ("Старее", "Older"),
    ("Сумма перевода", "Transfer amount"),
    ("Уведомления о переводах", "Transfer notifications"),
    ("Кошелёк или радиосвязь недоступны", "Wallet or radio unavailable"),
    ("Проверка получателя уже выполняется", "Checking recipient availability"),
    ("Необходимо установить пинкод для подтверждений транзакции", "Set a PIN to confirm transactions"),
    ("Слишком много попыток. Подождите 30 секунд", "Too many attempts. Wait 30 seconds"),
    ("Недостаточно средств", "Insufficient funds"),
    ("Не удалось запросить доступность получателя", "Could not reach the recipient"),
    ("Радио занято. Проверка будет повторена", "Radio busy. Checking again shortly"),
    ("Радио занято. Резерв сохранён", "Radio busy. Funds remain reserved"),
    ("Радио занято. Перевод отменён", "Radio busy. Transfer cancelled"),
    ("Проверяем ключ получателя…", "Verifying recipient key…"),
    ("Ожидаем отправки запроса по радио…", "Waiting for radio transmission…"),
    ("Сеть изменилась. Проверка получателя отменена", "Network changed. Recipient check cancelled"),
    ("Ключ получателя не подтверждён. Перевод отменён", "Recipient key unverified. Transfer cancelled"),
    ("Проверяем доступность получателя…", "Checking recipient availability…"),
    ("Не удалось зарезервировать перевод (%u)", "Could not reserve the transfer (%u)"),
    ("Перевод ожидает подтверждения", "Transfer awaiting confirmation"),
    ("Получено %s %s", "Received %s %s"),
    ("Переведено %s %s", "Sent %s %s"),
    ("Получатель недоступен. Перевод не начат", "Recipient unavailable. Transfer did not start"),
    ("Кошелёк", "Wallet"),
    ("Кошелёк принадлежит другому устройству", "Wallet belongs to another device"),
    ("Личный игровой счёт", "Personal game account"),
    ("Не подтверждена запись. Кошелёк заблокирован", "Write not confirmed. Wallet locked"),
    ("Ожидает подтверждения", "Awaiting confirmation"),
    ("Ожидается идентификатор устройства", "Waiting for device ID"),
    ("Операций пока нет", "No transactions yet"),
    ("Отклонена", "Rejected"),
    ("Ошибка чтения хранилища кошелька", "Wallet storage read error"),
    ("Подтверждена", "Confirmed"),
    ("Хранилище кошелька недоступно", "Wallet storage unavailable"),
    ("Хранилище повреждено. Операции заблокированы", "Wallet storage is corrupted. Operations disabled"),
    ("Одиночки", "Loners"),
    ("Долг", "Duty"),
    ("Свобода", "Freedom"),
    ("Наёмники", "Mercenaries"),
    ("Учёные", "Scientists"),
    ("Бандиты", "Bandits"),
    ("Монолит", "Monolith"),
    ("Грех", "Sin"),
    ("Военные", "Military"),
    ("Чистое небо", "Clear Sky"),
    ("Загрузите карту из Сервисного Центра", "Upload a map from Service Center"),
    ("Информация о переводе", "Transfer details"),
    ("Комментарий перевода", "Transfer comment"),
    ("Комментарий слишком длинный", "Transfer comment is too long"),
    ("Настройки кошелька", "Wallet settings"),
    ("Некорректный комментарий", "Invalid transfer comment"),
    ("Отправитель: %s", "Sender: %s"),
    ("Получатель: %s", "Recipient: %s"),
    ("Поменять PIN", "Change PIN"),
    ("Таймаут блокировки", "Lock timeout"),
    ("Удалить PIN", "Remove PIN"),
    ("Установить PIN", "Set PIN"),
    ("Установить PIN для переводов?", "Set a PIN for transfers?"),
    ("Плата: %s", "Board: %s"),
    ("Узел", "Node"),
    ("Позывной", "Callsign"),
    ("Сеть HzMesh · язык: %s", "Mesh: HzMesh · language: %s"),
    ("прошивка %s", "firmware %s"),

    # --- досье ---
    ("Досье", "Dossier"),
    ("Досье: правка", "Dossier: edit"),
    ("Досье не заполнено", "Dossier is empty"),
    ("Досье неизвестно", "Dossier unknown"),
    ("Имя персонажа", "Character name"),
    ("Персонаж игрока", "Player character"),
    ("Ранг", "Rank"),
    ("Заполни имя и позывной", "Fill in name and callsign"),
    ("Досье сохранено", "Dossier saved"),
    ("Досье сохранено. Изменится имя узла Meshtastic. Отправить обновление? Радиостек может перезапустить прибор.", "Dossier saved. The Meshtastic node name will change. Send the update? The radio stack may reboot the device."),
    ("Досье сохранено. Имя узла Meshtastic оставлено прежним.", "Dossier saved. The Meshtastic node name was left unchanged."),
    ("Команда принята. Перезапуск выполняет Meshtastic.", "Command accepted. Meshtastic will handle the restart."),
    ("Не удалось отправить обновление имени.", "Could not send the name update."),
    ("Обновить имя", "Update name"),

    # --- общие элементы ---
    ("В сети", "Online"),
    ("В сети: %u", "Online: %u"),
    ("В сети: %u !", "Online: %u !"),
    ("Список узлов экрана был заполнен. Некоторые узлы могли не добавиться.", "Screen node list was full. Some nodes may not have been added."),
    ("Радио не добавило узел: база полна или мало памяти.", "Radio could not add a node: database full or low memory."),
    ("База радио может забывать узлы независимо от экрана.", "The radio can forget nodes independently of this screen."),
    ("Ошибка базы или записи радио. Данные могут не сохраняться.", "Radio database or save error. Data may not be saved."),
    ("Нет связи", "No link"),
    ("Нет ответа", "No answer"),
    ("В избранном", "Favorite"),
    ("★ В избранном", "★ Favorite"),
    ("☆ В избранное", "☆ Add to favorites"),
    ("Убрано из избранного", "Removed from favorites"),
    ("Избранные (%u)", "Favorites (%u)"),
    ("Нет избранных контактов", "No favorite contacts"),
    ("Имя в сети", "Mesh name"),
    ("Канал", "Channel"),
    ("в сети", "online"),
    ("Вы: ", "You: "),
    ("Вы · %s", "You · %s"),
    ("Вы · %s · не доставлено", "You · %s · not delivered"),
    ("История личных сообщений", "Direct message history"),
    ("В чат", "Chat"),
    ("Собеседник", "Peer"),
    ("Вы", "You"),
    ("В архиве нет сообщений", "No archived messages"),
    ("Архив недоступен или изменился. Откройте его снова.", "Archive unavailable or changed. Reopen it."),
    ("Чтение архива…", "Reading archive…"),
    ("По номеру узла", "By node ID"),
    ("Сначала новые", "Newest first"),
    ("Архив личных сообщений", "Direct message archive"),
    ("Личные", "Direct"),
    ("Избранное", "Favorites"),
    ("Все", "All"),
    ("Сообщение...", "Message..."),
    ("Никого нет в сети", "Nobody is online"),
    ("Никого на связи\nСырые узлы - в детекторе", "Nobody online\nRaw nodes are in the detector"),
    ("Пока тихо в эфире...\nНапиши первым.", "Quiet on air...\nBe the first to write."),
    ("Личных чатов пока нет.\nОткрой Контакты и напиши бойцу.", "No direct chats yet.\nOpen Contacts and message a fighter."),
    ("Личные чаты очищены", "Direct chats cleared"),
    ("Личное сообщение не отправлено", "Direct message not sent"),
    ("Защита не подтверждена", "Privacy not verified"),
    ("Удалить ВСЮ историю личных сообщений на этом приборе?", "Delete ALL direct message history on this device?"),
    ("Выбери контакт", "Pick a contact"),
    ("Выбери контакт слева", "Pick a contact on the left"),
    ("Нет права отправлять сообщения в канал объявлений", "You do not have permission to send announcements"),
    ("Нет права редактировать общие точки", "No permission to edit shared points"),
    ("Нет права создавать общие точки", "No permission to create shared points"),
    ("Кому отправить точку", "Who gets the point"),
    ("Выбери раздел", "Pick a section"),
    ("Лог", "Log"),
    ("Лог пакетов", "Packet log"),

    # --- карта ---
    ("Карта", "Map"),
    ("Новая точка", "New point"),
    ("Вид", "Shape"),
    ("Изменить контур", "Edit outline"),
    ("Максимум 6 вершин", "Up to 6 vertices"),
    ("Нужны 3–6 вершин без пересечений", "Use 3 to 6 vertices without crossings"),
    ("Площадь", "Area"),
    ("Убрать", "Undo"),
    ("Точка: правка", "Point: edit"),
    ("Тип", "Type"),
    ("Название (до 20 букв)", "Name (max 20 chars)"),
    ("Название - до 20 букв", "Name - max 20 chars"),
    ("Комментарий (до 150 букв)", "Comment (max 150 chars)"),
    ("Комментарий - до 150 букв", "Comment - max 150 chars"),
    ("Например: Бар", "e.g. Bar"),
    ("Что здесь?", "What is here?"),
    ("Сохранено", "Saved"),
    ("Сохранено, но не отправлено", "Saved, but not sent"),
    ("Точка создана", "Point created"),
    ("Точка удалена", "Point deleted"),
    ("Точка: %s", "Point: %s"),
    ("Удалить точку «%s»?", "Delete point \"%s\"?"),
    ("Введи название точки", "Enter the point name"),
    ("Кому видна точка", "Who can see the point"),
    ("Общая", "Shared"),
    ("Частная", "Private"),
    ("Общие", "Shared"),
    ("Личные", "Direct"),
    ("Подразделение\nОтправить контакту", "Squad\nSend to contact"),
    ("Общая\nПодразделение\nОтправить контакту", "Shared\nSquad\nSend to contact"),
    ("Публичная\nЧастная", "Public\nPrivate"),
    ("Фильтры", "Filters"),
    ("По типу", "By type"),
    ("По доступу", "By access"),
    ("Выбрать контакт...", "Pick a contact..."),
    ("Контакт: %s", "Contact: %s"),
    ("Нет места для точек", "No room for points"),
    ("Для твоего ранга общий канал недоступен", "The general channel is not available for your rank"),
    ("Карта: не хватает памяти для экрана", "Map: not enough memory for the screen"),
    ("Карта: неверный размер файла (%u)", "Map: bad file size (%u)"),
    ("Карта: ошибка чтения данных", "Map: data read error"),

    # --- инструменты ---
    ("Инструменты Mesh", "Mesh tools"),
    ("Детектор", "Detector"),
    ("Детектор Mesh", "Mesh detector"),
    ("Детектор, сканер, маршрут", "Detector, scanner, route"),
    ("Сканер", "Scanner"),
    ("Сканер сигналов", "Signal scanner"),
    ("Сканер шлёт запросы позиции и меряет ответы. 8 замеров - дальше итог.", "The scanner sends position requests and times replies. 8 samples, then the result."),
    ("Сканер: узел", "Scanner: node"),
    ("Маршрут", "Route"),
    ("Маршрут найден", "Route found"),
    ("Маршрут: узел", "Route: node"),
    ("Статистика", "Statistics"),
    ("Эфир и диагностика", "Air and diagnostics"),
    ("Эфир пуст - подожди или проверь антенну", "Air is empty - wait or check the antenna"),
    ("Пока тихо - пакеты копятся сами", "Quiet so far - packets accumulate"),
    ("Пока тихо - эфир молчит", "Quiet so far - the air is silent"),
    ("Нет узлов - загляни в детектор эфира", "No nodes - check the air detector"),
    ("Узлов в эфире: %u", "Nodes on air: %u"),
    ("Всего пакетов: %u", "Packets total: %u"),
    ("Выбери инструмент слева", "Pick a tool on the left"),
    ("выбери цель", "pick a target"),
    ("Туда:", "To:"),
    ("Обратно:", "Back:"),
    ("Прямой эфир, без хопов", "Direct air, no hops"),
    ("Опрос... %u с", "Polling... %u s"),
    ("Узел не ответил за 20 с", "Node did not answer in 20 s"),
    ("Готово: %u/%u", "Done: %u/%u"),
    ("Замер %u/%u%s", "Sample %u/%u%s"),
    ("замер RSSI/SNR узла", "node RSSI/SNR sample"),
    ("трассировка пути до узла", "path trace to node"),
    ("последние пакеты эфира", "latest air packets"),
    ("пакеты по узлам", "packets per node"),
    ("кто сейчас в эфире", "who is on air now"),
    ("последние 30", "latest 30"),
    ("не слышно", "not heard"),

    # --- батарея ---
    ("Батарея", "Battery"),
    ("Замер делителя", "Divider reading"),
    ("Замер и калибровка", "Reading and calibration"),
    ("Калибровка", "Calibration"),
    ("Калибровка сохранена", "Calibration saved"),
    ("замер не найден", "reading not found"),
    ("Делитель не найден.\nПроверьте пайку и J15 pin 2.", "Divider not found.\nCheck the solder joint and J15 pin 2."),
    ("Замерьте батарею мультиметром, подгоните ползунок под его показания и нажмите Применить.", "Measure the battery with a multimeter, match the slider to it and press Apply."),
    ("Замер: %d.%02d В (GPIO%d)", "Reading: %d.%02d V (GPIO%d)"),
    ("%d.%02d В", "%d.%02d V"),
    ("MAX17048 не обнаружен. Проверьте J13, питание и I2C.", "MAX17048 not detected. Check J13, power and I2C."),
    ("Автономность и состояние", "Battery runtime and status"),
    ("Монитор аккумулятора", "Battery monitor"),
    ("Нет показаний MAX17048", "MAX17048 readings unavailable"),
    ("MAX17048  %d%%   %d.%03d В", "MAX17048  %d%%   %d.%03d V"),
    ("Общее время работы %u:%02u:%02u", "Total runtime %u:%02u:%02u"),
    ("Ошибка чтения. Показано время с запуска.", "Read error. Showing time since boot."),
    ("Время работы не сохранено", "Runtime not saved"),
    ("Сбросить общее время работы?", "Reset total runtime?"),
    ("Точка изменена. Откройте её заново", "Point changed. Reopen it"),
    ("Не удалось сохранить точку", "Could not save point"),
    ("Обновить точки", "Refresh points"),
    ("Разослать изменения", "Send changes"),
    ("Начата сверка точек", "Point sync started"),
    ("Сверка точек не завершена", "Point sync incomplete"),
    ("Поиск КПК запрошен", "Device search requested"),
    ("Общий канал недоступен", "General channel unavailable"),
    ("Повторите поиск позже", "Try searching again later"),
    ("Радио занято", "Radio busy"),
    ("Запрос не отправлен", "Request not sent"),
    ("Передача отключена", "Transmission disabled"),
    ("Запрошены общие точки", "Shared points requested"),
    ("Повторите запрос позже", "Try again later"),
    ("Сброс не начат. База узлов недоступна", "Reset not started. Node database unavailable"),
    ("Не все узлы удалены. Повторите сброс", "Some nodes remain. Retry reset"),
    ("Не удалось очистить избранное", "Could not clear favorites"),
    ("Сбросить время", "Reset runtime"),
    ("Не удалось сбросить время", "Could not reset runtime"),
    ("Время работы сброшено", "Runtime reset"),

    # --- таблицы строк (HorizonStrings) ---
    ("Ночная", "Night"),
    ("Ночная (так)", "Night (yes)"),
    ("Дневная", "Day"),
    ("Красная", "Red"),
    ("Зелёная", "Green"),
    ("Песочная", "Sand"),
    ("Зимняя", "Winter"),
    ("Рядовой", "Private"),
    ("Сержант", "Sergeant"),
    ("Офицер", "Officer"),
    ("Командир", "Commander"),
    ("Боец", "Fighter"),
    ("Новичок", "Rookie"),
    ("Штаб", "HQ"),
    ("1-я рота", "1st company"),
    ("2-я рота", "2nd company"),
    ("Разведка", "Recon"),
    ("Снайперы", "Snipers"),
    ("Штурмовая", "Assault"),
    ("Сапёры", "Engineers"),
    ("Связь", "Signals"),
    ("Медики", "Medics"),
    ("Резерв", "Reserve"),
    ("Точка интереса", "Point of interest"),
    ("КП", "CP"),
    ("Огневая точка", "Fire position"),
    ("Мина/растяжка", "Mine/tripwire"),
    ("Техника", "Vehicle"),
    ("Не задан (UNSET)", "Unset"),
    ("Россия (RU)", "Russia (RU)"),
    ("Европа 868 (EU)", "Europe 868 (EU)"),
    ("Европа 433", "Europe 433"),
    ("Украина 868", "Ukraine 868"),
    ("Украина 433", "Ukraine 433"),
    ("США (US)", "USA (US)"),
    ("Казахстан 433", "Kazakhstan 433"),
    ("Казахстан 863", "Kazakhstan 863"),
    ("LongFast (стандарт)", "LongFast (default)"),
    ("LongSlow (дальний)", "LongSlow (long range)"),
    ("Клиент", "Client"),
    ("Клиент (мут)", "Client (mute)"),
    ("Роутер", "Router"),
    ("Роутер+клиент", "Router+client"),
    ("Ретранслятор", "Repeater"),
    ("Трекер", "Tracker"),
    ("15 секунд", "15 seconds"),
    ("30 секунд", "30 seconds"),
    ("1 минута", "1 minute"),
    ("5 минут", "5 minutes"),
    ("Никогда", "Never"),
    ("Без ключа", "No key"),
    ("Default", "Default"),

    # --- двухпанельные настройки ---
    ("< Назад", "< Back"),
    ("Разделы слева", "Sections on the left"),
    ("Мастер-пароль", "Master PIN"),

    # --- бренд и язык (пункты настроек «Лого» и «Язык устройства») ---
    ("Лого", "Logo"),
    ("Ошибка истории. Новые сообщения могут не сохраниться.", "History error. New messages may not be saved."),
    ("Ошибка сохранения настроек. Изменения могут быть потеряны.", "Settings save failed. Changes may be lost."),
    ("Часть непрочитанных диалогов в архиве. Счётчик неполный; откройте контакт.", "Some unread chats are archived. Count is incomplete; open a contact."),
    ("ПОЧТА %u+", "MAIL %u+"),
    ("Вы · %s · доставка неизвестна", "You · %s · delivery unknown"),
    ("Язык устройства", "Device language"),
    ("Язык", "Language"),
    ("Язык интерфейса", "Interface language"),
    ("Язык интерфейса и лого", "Interface language and logo"),
    ("Русский", "Russian"),
    ("Лого: %s", "Logo: %s"),
    ("Язык: русский", "Language: Russian"),
    ("Переключить на CFT \"Hermes\"?", "Switch to CFT \"Hermes\"?"),
    ("Переключить на ПТК «Горизонт»?", "Switch to PTK «Hermes»?"),
    ("Светлая сторона: ПТК «Горизонт» (полевой тактический комплекс).", "Light side: PTK «Hermes» (field tactical complex)."),
    ("Тёмная сторона: CFT \"Hermes\" (Combat Field Tablet).", "Dark side: CFT \"Hermes\" (Combat Field Tablet)."),
    ("Переключить интерфейс на English?", "Switch the interface to English?"),
    ("Переключить язык устройства на русский?", "Switch the device language to Russian?"),

    # --- добавлено по итогам test_lang.py ---
    ("Без изменений", "No changes"),
    ("Дата: %s", "Date: %s"),
    ("Сейчас: %s", "Now: %s"),
    ("Сейчас: %s %s", "Now: %s %s"),
    ("Проверка", "Test"),
    ("Чат подразделения", "Squad chat"),
    ("Публичная", "Public"),
    ("Отправить контакту", "Send to contact"),
    ("Прибор, NodeDB, заводской", "Device, NodeDB, factory"),
    ("ПТК «Горизонт», прошивка %s", "PTK «Hermes», firmware %s"),
    ("UART от радио: %u байт / %u кадров", "UART from radio: %u bytes / %u frames"),
    ("%s %s>%s ch%u %s %uБ", "%s %s>%s ch%u %s %uB"),
    ("%s %s>all ch%u %s %uБ", "%s %s>all ch%u %s %uB"),
    ("Т%u П%u И%u М%u ТЛ%u С%u", "T%u P%u I%u M%u TL%u S%u"),
    # многострочные подсказки: строки проверяются по отдельности
    ("Выкл. передача = радиомолчание:", "TX off = radio silence:"),
    ("прибор только слушает эфир.", "the device only listens."),
    ("Делитель не найден.", "Divider not found."),
    ("Проверьте пайку и J15 pin 2.", "Check the solder joint and J15 pin 2."),
    ("Заводской PIN: 0000.", "Factory PIN: 0000."),
    ("Не забудь новый PIN!", "Do not forget the new PIN!"),
    ("Личных чатов пока нет.", "No direct chats yet."),
    ("Открой Контакты и напиши бойцу.", "Open Contacts and message a fighter."),
    ("Пока тихо в эфире...", "Quiet on air..."),
    ("Напиши первым.", "Be the first to write."),
    ("Никого на связи", "Nobody online"),
    ("Сырые узлы - в детекторе", "Raw nodes are in the detector"),
    # служебные метки лога пакетов и датчиков (видны в инструментах Mesh)
    (" · напрямую", " · direct"),
    ("порт %u", "port %u"),
    ("админ", "admin"),
    ("аудио", "audio"),
    ("железо", "hardware"),
    ("инфо", "info"),
    ("карта", "map"),
    ("маршрут", "route"),
    ("нагрузка", "load"),
    ("ответ", "reply"),
    ("позиция", "position"),
    ("приват", "private"),
    ("сенсор", "sensor"),
    ("сим", "id"),
    ("соседи", "neighbours"),
    ("текст", "text"),
    ("телеметрия", "telemetry"),
    ("точка", "point"),

    # --- служебные и логи (видны в «О приборе» и на экранах отладки) ---
    ("Эфир", "Air"),
    ("Порт", "Port"),
    ("Соседи", "Neighbours"),
    ("Нагрузка", "Load"),
    ("Телеметрия", "Telemetry"),
    ("Текст", "Text"),
    ("Позиция", "Position"),
    ("Точка", "Point"),
    ("Сим", "ID"),
    ("Сенсор", "Sensor"),
    ("Железо", "Hardware"),
    ("Аудио", "Audio"),
    ("Инфо", "Info"),
    ("Админ", "Admin"),
    ("Приват", "Private"),
    ("Ответ", "Reply"),
    ("Карта: точка", "Map: point"),
    ("Эфир: диагностика", "Air: diagnostics"),
    ("Слышен", "Heard"),
    ("Короткое", "Short"),
    ("Запуск...", "Starting..."),
    ("ПОЧТА %u", "MAIL %u"),
    ("ПРОБЕЛ", "SPACE"),
]


def cpp_escape(s):
    out = []
    for ch in s:
        if ch == '\\':
            out.append('\\\\')
        elif ch == '"':
            out.append('\\"')
        elif ch == '\n':
            out.append('\\n')
        elif ch == '\t':
            out.append('\\t')
        else:
            out.append(ch)
    return ''.join(out)


def main():
    seen = {}
    dupes = []
    for ru, en in PAIRS:
        if ru in seen:
            if seen[ru] != en:
                dupes.append(ru)
        else:
            seen[ru] = en
    if dupes:
        raise SystemExit("ОШИБКА: разные переводы для одного ключа: %s" % ", ".join(sorted(set(dupes))))

    lines = []
    lines.append('#include "horizon_target.h" // целевые флаги сборки (вкус: standalone/прошивка)')
    lines.append('// ПТК «Горизонт» / CFT «Hermes» - таблица перевода интерфейса (RU -> EN).')
    lines.append('// СГЕНЕРИРОВАНО tools/build/gen_lang.py - правки делать там и перегенерировать.')
    lines.append('//')
    lines.append('// Ключ - русская строка ровно в том виде, как она стоит в коде. Если')
    lines.append('// литерал в экране изменили, а ключ нет - строка останется русской на')
    lines.append('// английском; это ловит tools/build/tests/test_lang.py.')
    lines.append('#ifdef HORIZON_UI')
    lines.append('')
    lines.append('')
    lines.append('#if defined(ARCH_ESP32) || defined(ARDUINO_ARCH_ESP32)')
    lines.append('#include <Arduino.h> // раньше lvgl.h: IRAM_ATTR для LV_ATTRIBUTE_FAST_MEM')
    lines.append('#endif')
    lines.append('')
    lines.append('#include "horizon/HorizonLang.h"')
    lines.append('#include "lvgl.h" // ДО обёрток: макросы не должны ломать объявления LVGL')
    lines.append('#include "horizon/HorizonLangWrap.h"')
    lines.append('#include <stdarg.h>')
    lines.append('#include <stdio.h>')
    lines.append('#include <string.h>')
    lines.append('')
    lines.append('namespace HorizonLang {')
    lines.append('')
    lines.append('const char *const kNames[(int)Lang::COUNT] = {"Русский", "English"};')
    lines.append('')
    lines.append('static Lang gLang = Lang::RU; // по умолчанию русский (ПТК «Горизонт»)')
    lines.append('')
    lines.append('Lang current(void)')
    lines.append('{')
    lines.append('    return gLang;')
    lines.append('}')
    lines.append('')
    lines.append('void set(Lang l)')
    lines.append('{')
    lines.append('    if ((int)l >= 0 && (int)l < (int)Lang::COUNT)')
    lines.append('        gLang = l;')
    lines.append('}')
    lines.append('')
    lines.append('const Pair kTable[] = {')
    for ru, en in PAIRS:
        lines.append('    {"%s", "%s"},' % (cpp_escape(ru), cpp_escape(en)))
    lines.append('};')
    lines.append('const size_t kTableCount = sizeof(kTable) / sizeof(kTable[0]);')
    lines.append('')
    lines.append('} // namespace HorizonLang')
    lines.append('')
    lines.append('namespace {')
    lines.append('')
    lines.append('// Перевод одной строки без разбора многострочности. nullptr - не найдено.')
    lines.append('const char *lookup(const char *s)')
    lines.append('{')
    lines.append('    if (!s)')
    lines.append('        return nullptr;')
    lines.append('    // Линейный поиск: таблица отсортирована по частоте использования,')
    lines.append('    // а строк на экране единицы - на 240 МГц это доли микросекунды.')
    lines.append('    for (size_t i = 0; i < HorizonLang::kTableCount; i++) {')
    lines.append('        if (!strcmp(HorizonLang::kTable[i].ru, s))')
    lines.append('            return HorizonLang::kTable[i].en;')
    lines.append('    }')
    lines.append('    return nullptr;')
    lines.append('}')
    lines.append('')
    lines.append('// Кольцевые буферы: LVGL копирует строку себе, поэтому возвращённый')
    lines.append('// указатель живёт до переполнения кольца. Размер с запасом на самые')
    lines.append('// длинные подсказки, которых в таблице больше всего.')
    lines.append('constexpr int kSlots = 8;')
    lines.append('constexpr size_t kSlotSize = 256;')
    lines.append('char gRing[kSlots][kSlotSize];')
    lines.append('int gRingNext = 0;')
    lines.append('')
    lines.append('char *ringSlot(void)')
    lines.append('{')
    lines.append('    char *p = gRing[gRingNext];')
    lines.append('    gRingNext = (gRingNext + 1) % kSlots;')
    lines.append('    p[0] = \'\\0\';')
    lines.append('    return p;')
    lines.append('}')
    lines.append('')
    lines.append('} // namespace')
    lines.append('')
    lines.append('const char *gmTr(const char *s)')
    lines.append('{')
    lines.append('    if (!s || !*s)')
    lines.append('        return s;')
    lines.append('    if (HorizonLang::current() == HorizonLang::Lang::RU)')
    lines.append('        return s; // русский - это язык исходных литералов, поиск не нужен')
    lines.append('')
    lines.append('    // Многострочные строки (опции dropdown) переводим построчно:')
    lines.append('    // «Канал 0\\nКанал 1» -> "Channel 0\\nChannel 1".')
    lines.append('    if (!strchr(s, \'\\n\')) {')
    lines.append('        const char *en = lookup(s);')
    lines.append('        return en ? en : s;')
    lines.append('    }')
    lines.append('    char *out = ringSlot();')
    lines.append('    size_t used = 0;')
    lines.append('    const char *p = s;')
    lines.append('    while (*p && used + 2 < kSlotSize) {')
    lines.append('        const char *nl = strchr(p, \'\\n\');')
    lines.append('        size_t len = nl ? (size_t)(nl - p) : strlen(p);')
    lines.append('        char line[128];')
    lines.append('        if (len >= sizeof(line))')
    lines.append('            len = sizeof(line) - 1;')
    lines.append('        memcpy(line, p, len);')
    lines.append('        line[len] = \'\\0\';')
    lines.append('        const char *tr = lookup(line);')
    lines.append('        if (!tr)')
    lines.append('            tr = line;')
    lines.append('        size_t tl = strlen(tr);')
    lines.append('        if (used + tl + 2 >= kSlotSize)')
    lines.append('            tl = kSlotSize - used - 2;')
    lines.append('        memcpy(out + used, tr, tl);')
    lines.append('        used += tl;')
    lines.append('        if (nl) {')
    lines.append('            out[used++] = \'\\n\';')
    lines.append('            p = nl + 1;')
    lines.append('        } else {')
    lines.append('            break;')
    lines.append('        }')
    lines.append('    }')
    lines.append('    out[used] = \'\\0\';')
    lines.append('    return out;')
    lines.append('}')
    lines.append('')
    lines.append('const char *gmTrf(const char *fmt, ...)')
    lines.append('{')
    lines.append('    char *out = ringSlot();')
    lines.append('    const char *f = gmTr(fmt);')
    lines.append('    va_list ap;')
    lines.append('    va_start(ap, fmt);')
    lines.append('    vsnprintf(out, kSlotSize, f, ap);')
    lines.append('    va_end(ap);')
    lines.append('    return out;')
    lines.append('}')
    lines.append('')
    lines.append('// --- транспорт: обёртки вызываются из HorizonLangWrap.h ---')
    lines.append('int gmVSPrintf(char *buf, size_t cap, const char *fmt, va_list ap)')
    lines.append('{')
    lines.append('    if (!buf || cap == 0)')
    lines.append('        return 0;')
    lines.append('    buf[0] = \'\\0\';')
    lines.append('    if (!fmt)')
    lines.append('        return 0;')
    lines.append('    // Перевод шаблона; порядок аргументов сохраняется, поэтому')
    lines.append('    // подстановка значений остаётся на совести формата.')
    lines.append('    const char *tf = gmTr(fmt);')
    lines.append('    int n = vsnprintf(buf, cap, tf, ap);')
    lines.append('    if (n < 0)')
    lines.append('        buf[0] = \'\\0\';')
    lines.append('    return n;')
    lines.append('}')
    lines.append('')
    lines.append('void gmLabelFmt(lv_obj_t *obj, const char *fmt, ...)')
    lines.append('{')
    lines.append('    char buf[kSlotSize];')
    lines.append('    va_list ap;')
    lines.append('    va_start(ap, fmt);')
    lines.append('    gmVSPrintf(buf, sizeof(buf), fmt, ap);')
    lines.append('    va_end(ap);')
    lines.append('    // LVGL копирует строку, а шаблон уже переведён до форматирования.')
    lines.append('    // Скобки обходят текстовый макрос: аргументы не переводятся повторно.')
    lines.append('    (lv_label_set_text)(obj, buf);')
    lines.append('}')
    lines.append('')
    lines.append('#endif // HORIZON_UI')
    lines.append('')

    src = "\n".join(lines)
    with io.open("src/horizon/HorizonLang.cpp", "w", encoding="utf-8", newline="\n") as f:
        f.write(src)
    print("HorizonLang.cpp: %d строк таблицы, %d символов" % (len(PAIRS), len(src)))


if __name__ == "__main__":
    main()
