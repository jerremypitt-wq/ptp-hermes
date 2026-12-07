# Аудит идентичности отправителя для подписанных прав Horizon OS

Дата: 2026-12-07.  
Связанный документ: `docs/GAME_AUTHORIZATION_PROTOCOL.md`.

## 1. Зафиксированные версии — важное уточнение

Коммит `device-ui` `9ec70c8aedbf23e5ef8accb4246bd4cbcac82c77` подтверждён: это merge-коммит от 2026-10-13 в UI-библиотеке. Сам по себе он **не задаёт версию сетевого ядра Meshtastic**: `library.json` содержит UI-зависимости (LVGL, nanopb и др.), но не Meshtastic firmware.

Фактическая версия firmware для overlay-сборки Hermes зафиксирована отдельно:

- Meshtastic firmware: commit `8e6a88d06f44cad26f1e8d7cd402939ccacb9b4c` (28.09.2026), который используется как tag `v2.8.1`.
- Protobuf submodule firmware: `meshtastic/protobufs` commit `8f97d66a63ce10cfb12f94203e361691647f5ad3`.
- device-ui, автоматически устанавливаемый в Meshtastic firmware v2.8.1: `f77bb709cd83449467520d14344308c63690b624`.
- В `fw/overlay.py` закреплены SHA-256 исходников `CryptoEngine.cpp` и других патчащихся файлов; криптографический файл проверяется до применения overlay.

Источники версии в этом репозитории: `fw/README.md`, `fw/overlay.py`. Таким образом, дальнейшие выводы ниже относятся к точной ревизии firmware v2.8.1, а не выводятся из одного лишь SHA UI-библиотеки.

## 2. Что подтверждено исходным кодом Hermes

В `src/germes/GermesView.cpp`:

- `packetReceived(const meshtastic_MeshPacket &p)` получает полный принятый `MeshPacket`.
- `onRadioText(HzRxText &message)` получает только `from`, `to`, канал, текст и время. В текущем адаптере признак проверенной подписи до этого callback не переносится.
- Маяк `GM:DOSSIER` отправляется как широковещательный текст, содержащий заявленные ранг/группу/позывной. Приёмник записывает заявленный ранг в справочник.
- Удаление точки `GM:POID` также является широковещательным текстом. Текущая проверка сравнивает заявленный node ID с `from`, но ранг мастера берёт из payload и/или справочника досье.
- В `packetReceived` уже различаются PKI-лички и обычные пакеты общего PSK-канала через `p.pki_encrypted`, но код пока не использует `p.xeddsa_signed`.

Важная особенность потока UI: в закреплённом `device-ui` `ViewController::packetReceived(p)` сначала синхронно вызывает `view->packetReceived(p)`, а затем для `TEXT_MESSAGE_APP` вызывает `view->newMessage(...)`. Это позволяет передать проверенный признак подписи из первого callback во второй без изменения радиопротокола и без поиска пакета по тексту.

## 3. Что делает Meshtastic v2.8.1

### 3.1 Канальный PSK не аутентифицирует отправителя

Обычный broadcast-канал использует AES-CTR с общим PSK. AES-CTR здесь не имеет MAC/tag аутентичности. Любой участник, знающий PSK, может сформировать или изменить обычный пакет канала; один лишь `MeshPacket.from` не является доказательством личности.

PKI (X25519 + AES-CCM) обеспечивает аутентифицированное шифрование unicast между двумя узлами с известными ключами, но не даёт публично проверяемого доказательства для широковещательной команды, которую должны проверять все участники игры.

### 3.2 В закреплённом firmware уже есть XEdDSA для MeshPacket

В точной ревизии firmware v2.8.1 присутствуют:

- `CryptoEngine::xeddsa_sign()` и `CryptoEngine::xeddsa_verify()` в `src/mesh/CryptoEngine.cpp`.
- Поле `Data.xeddsa_signature` фиксированной длины 64 байта.
- Поле `MeshPacket.xeddsa_signed` (protobuf field 22), которое firmware выставляет после проверки подписи. Это локальный результат проверки, а не доверенный флаг из эфира.
- Проверка входящих подписей в `Router::checkXeddsaReceivePolicy()`.
- Получение авторитетного публичного ключа отправителя через `NodeDB::copyPublicKeyAuthoritative()`.

При обычном режиме Meshtastic подписывает исходящие пакеты, если они:
1. являются broadcast (либо licensed-unicast в специальном режиме);
2. не PKI-зашифрованы;
3. помещаются в лимит LoRa с добавлением 64-байтовой подписи.

Следовательно, короткие игровые broadcast-сообщения `GM:DOSSIER`, `GM:POID` и будущие команды могут использовать уже существующую подпись Meshtastic. Подпись формируется на уровне firmware автоматически; отдельный самодельный ключ подписи устройства для этой цели не требуется.

Подпись покрывает каноническую последовательность: `from`, packet `id`, `to`, `portnum`, `request_id`, `reply_id`, `emoji`, `bitfield`, флаги `want_response/has_bitfield` и payload. Поле channel и hop-поля намеренно не входят в подпись, поскольку канал/маршрут могут обрабатываться иначе при ретрансляции. Поэтому игровой протокол обязан включать `gameId`, тип операции, целевой объект и уникальный nonce/sequence непосредственно в подписываемый payload, а канал проверять отдельно.

### 3.3 Важные ограничения XEdDSA в этом firmware

- Политика `packet_signature_policy` по умолчанию — `COMPATIBLE` (значение 0): для совместимости обычные неподписанные пакеты принимаются. Это **не мешает** приложению требовать подпись для игровых привилегированных операций.
- Некорректная или неверная 64-байтовая подпись отклоняется Router. Но отсутствие подписи при политике COMPATIBLE не означает отказ всего пакета.
- Если подписываемый пакет не помещается в радио-кадр, firmware не добавляет подпись. Для привилегированных команд приложение должно fail closed: не выполнять команду, если `xeddsa_signed == false` или подпись не имеет ожидаемого размера.
- PKI-пакет сам по себе не следует считать заменой подписи broadcast-команды. Для игрового broadcast-командного пути требовать `to == BROADCAST`, ожидаемый канал, `pki_encrypted == false` и `xeddsa_signed == true`.
- Подпись привязывает пакет к публичному ключу Meshtastic-узла, но сама по себе не делает этот узел доверенным игровым участником.

### 3.4 Как ключ связывается с node ID

В NodeInfo публичный ключ устройства имеет длину 32 байта. При первом контакте firmware проверяет подпись XEdDSA NodeInfo и условие `CRC32(public_key) == MeshPacket.from`, после чего сохраняет ключ и помечает узел как подписывающий. При последующих пакетах подпись проверяется по авторитетному ключу NodeDB; входящий флаг `xeddsa_signed` предварительно не считается доверенным.

Это существенно сильнее простого доверия к `from`, но не отменяет реестр организатора: 32-битный node ID не должен быть единственным идентификатором в grant. Grant должен содержать fingerprint публичного ключа устройства, а при выполнении команды Horizon OS должна сравнить его с ключом, которым Meshtastic действительно проверил подпись. Нельзя брать fingerprint из одного неподтверждённого NodeInfo/beacon payload.

## 4. Архитектурное решение после аудита

**Для аутентификации игровых действий используем штатную XEdDSA-идентичность Meshtastic v2.8.1, а не вводим вторую пару ключей устройства.**

Схема:

1. Meshtastic Router проверяет XEdDSA подпись пакета и выставляет `p.xeddsa_signed`.
2. Hermes/Horizon переносит этот флаг и фактическую идентичность ключа через callback в игровой обработчик.
3. Игровой обработчик требует verified signature, broadcast destination, нужный канал, корректный `gameId`, nonce/sequence и отсутствие повтора.
4. Grant организатора отдельно подписан ключом игры (предложенный ECDSA P-256/SHA-256); он привязан к fingerprint публичного ключа Meshtastic-устройства, game ID, serial, сроку и capabilities.
5. Неподписанные, неверно подписанные, неизвестные и отозванные отправители не могут выполнять привилегированные действия, даже если их обычные сообщения остаются видимыми в режиме совместимости Meshtastic.

Публичный ключ для сравнения fingerprint должен поступать из авторитетного NodeDB после успешной проверки подписи. Если текущий UI callback не предоставляет его напрямую, добавляется узкий accessor в адаптер Hermes/Horizon; нельзя подменять его данными из самозаявленного досье.

## 5. Что ещё требуется до реализации

1. Статическая проверка build-конфига уже выполнена: `fw/germes_envs.ini` не задаёт `MESHTASTIC_MINIMIZE_BUILD`, `MESHTASTIC_EXCLUDE_PKI` или `MESHTASTIC_EXCLUDE_XEDDSA`; общий ESP32 build config также не включает `MESHTASTIC_MINIMIZE_BUILD`. В `src/configuration.h` PKI исключается только внутри этого minimize-режима. Это указывает, что XEdDSA/PKI не отключены для 3.5″ env, но окончательное подтверждение — фактический compile/build log целевого env; сборка пока не запускалась.
2. Проверить реальный максимальный размер `GM:DOSSIER` / `GM:POID` и будущих команд с 64-байтовой подписью; длинные данные должны дробиться на отдельные подписанные части с общим transaction ID и защитой от подмены/повтора.
3. Добавить в нейтральное событие `HzRxText` признак `authenticatedByMeshtastic` и, при необходимости, fingerprint/32-байтовый ключ. Заполнять их только из синхронного `packetReceived(p)` → `newMessage(...)` пути. Восстановленные из истории сообщения всегда считать неподтверждёнными.
4. Перевести `GM:DOSSIER` в display-only: ранг из него не может повышать права. Новый grant и подписанная команда — отдельные форматы.
5. Заменить `GM:POID` и другие privileged actions на проверку подписи устройства + grant организатора в точке выполнения.
6. Добавить тесты: PSK-only forged `from`, неверная подпись, отсутствующая подпись, подмена payload/portnum/to, повтор packet ID/nonce, другой game ID, fingerprint mismatch, отозванный grant, неподписанная legacy-команда и пакет, не поместившийся с подписью.

## 6. Ограничения гарантии

XEdDSA подтверждает владение приватным ключом Meshtastic-узла в момент подписи, но приватный ключ хранится в конфигурации устройства. Без отдельно подтверждённых Secure Boot/Flash Encryption нельзя обещать защиту от физического извлечения ключа, клонирования прошивки или владельца физического устройства. Это защита от обычного участника общего PSK, а не аппаратный root of trust.

Также XEdDSA не защищает от повторной передачи ранее подписанного корректного пакета: replay window/nonce и устойчивый счётчик игровых операций обязательны на уровне Horizon OS.

## 7. Источники исходного кода

- Hermes: `src/germes/GermesView.cpp`, `src/germes/GermesMeshtasticRx.cpp`, `fw/README.md`, `fw/overlay.py`.
- Meshtastic firmware v2.8.1: [commit 8e6a88d06f44cad26f1e8d7cd402939ccacb9b4c](https://github.com/meshtastic/firmware/commit/8e6a88d06f44cad26f1e8d7cd402939ccacb9b4c), файлы `src/mesh/Router.cpp`, `src/mesh/CryptoEngine.cpp`, `src/mesh/NodeDB.h`, `src/mesh/generated/meshtastic/mesh.pb.h`, `src/mesh/generated/meshtastic/config.pb.h`.
- Protobuf schema: [commit 8f97d66a63ce10cfb12f94203e361691647f5ad3](https://github.com/meshtastic/protobufs/commit/8f97d66a63ce10cfb12f94203e361691647f5ad3), `meshtastic/mesh.proto`, `meshtastic/config.proto`.
- device-ui used by firmware v2.8.1: [commit f77bb709cd83449467520d14344308c63690b624](https://github.com/meshtastic/device-ui/commit/f77bb709cd83449467520d14344308c63690b624), `source/graphics/common/ViewController.cpp`.
- Separately pinned UI dependency in current `platformio.ini`: [commit 9ec70c8aedbf23e5ef8accb4246bd4cbcac82c77](https://github.com/jerremypitt-wq/device-ui/commit/9ec70c8aedbf23e5ef8accb4246bd4cbcac82c77).
