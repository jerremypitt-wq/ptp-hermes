# HorizonOS 2.11.32 · проверка GPS

02.01.2027 · [PR №34](https://github.com/jerremypitt-wq/ptp-hermes/pull/34) · [Исходники 23e6b2f](https://github.com/jerremypitt-wq/ptp-hermes/commit/23e6b2f4313b8757dddc39e5bd29d54324bec233) · [Сборка](https://github.com/jerremypitt-wq/ptp-hermes/actions/runs/53305255917)

[Сервисный Центр для Windows](https://github.com/jerremypitt-wq/ptp-hermes/actions/runs/53305255917/artifacts/18469464139) включает обе прошивки. Сохранить резервную копию и использовать обычное обновление подходящей панели без очистки. Для первой проверки открыть GPS справа от позывного, затем «Проверка GPS». [Порядок и ограничения испытаний](GPS_2_11_32.md).

## Проверка комплекта

| Панель | Размер BIN, байт | SHA-256 соответствующего ELF из BIN |
|---|---:|---|
| [3,5″](https://github.com/jerremypitt-wq/ptp-hermes/actions/runs/53305255917/artifacts/18468703138) · [ELF](https://github.com/jerremypitt-wq/ptp-hermes/actions/runs/53305255917/artifacts/18469291891) | 2897456 | `d41f88167bc2d2a66cab6930676f028a7d4048a15e7235154efb4ff8bc64ea7a` |
| [5″](https://github.com/jerremypitt-wq/ptp-hermes/actions/runs/53305255917/artifacts/18469636677) · [ELF](https://github.com/jerremypitt-wq/ptp-hermes/actions/runs/53305255917/artifacts/18469612893) | 2822320 | `51b7d9dac40a4499a78658b3619fb50ce939a1c75887c4390e14cbf98a745459` |

Проверены метки ESP32-S3, версия в манифестах и образах, строки нового экрана, размеры и пары BIN/ELF. Таблица разделов каждой панели побайтно совпадает с 2.11.31. Пакеты, встроенные в GUI, совпадают с отдельными архивами. [Контрольные суммы пяти артефактов](candidate-2.11.32.json) проверены по GitHub Actions. Манифест не подписан.

| Windows | SHA-256 |
|---|---|
| HorizonServiceCenter.exe | `3349aa1187322ebc3df773b7eb5c632a39bcc44d2162607b2cbf081e2a6f2b91` |
| HorizonServiceCenter-CLI.exe | `31525f7612571dc7d6ae2a4dc762a88f5e74af2234e852068891d5b84dc8ec3e` |

[Тесты на ПК](https://github.com/jerremypitt-wq/ptp-hermes/actions/runs/53305255873) и [диагностическая сборка](https://github.com/jerremypitt-wq/ptp-hermes/actions/runs/53305255842) прошли. Добавлены проверки разрывов строк, контрольной суммы, распознавания без спутников, занятости UART, смены скорости, времён ожидания, работы без АЦП на J15 и транзакций I2C. В ходе первой проверки потребовалось дополнить имитацию LovyanGFX чтением без регистра. Повторный запуск прошёл без отключения тестов.

**Аппаратная приёмка открыта.** Проверить кабель и приём NMEA с LC76G, холодный запуск, повторное обнаружение, потерю потока, сон и работу тача, MAX17048, часов и радио. Проверка обнаруживает протокол, модель приёмника по нему не устанавливается. До подтверждения на стенде использовать как испытательную версию.
