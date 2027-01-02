#pragma once

#include "horizon/IHzNodeSource.h"
#include <stddef.h>
#include <stdint.h>

// Экспериментальная read-only оценка заполнения, не подключённая к радио/UI.
// Она НЕ удаляет записи, не вызывает BeforeEvict и не разрешает отправку.
// Никакие сведения из радио не являются доказательством личности или доверия.
namespace HzNodeRetention {

// Ограничение именно этого экспериментального сканирования, не лимит сети.
// Нужен локальный буфер до 250 ID; нагрузка и размер стека на ESP не измерены.
constexpr size_t kMaximumNodes = 250;

enum class Protection : uint8_t { Unknown, Protected, ExplicitlyUnprotected };

struct LocalObservation {
    // ExplicitlyUnprotected допустим только после проверки ВСЕХ локальных
    // причин сохранить узел (собственный, чаты, избранное, ожидающие операции
    // и т. п.). При неизвестных сведениях вызывающий возвращает Unknown.
    Protection protection = Protection::Unknown;
    bool hasLocalIdle = false;
    uint32_t localIdleSeconds = 0;
};
using Inspect = LocalObservation (*)(const void *context, uint32_t node);

struct Request {
    size_t capacity = 0; // действительная вместимость источника, 0..kMaximumNodes
    uint32_t ownNode = 0;
    uint32_t incomingNode = 0; // только новая запись, отличная от собственной
    uint32_t minimumIdleSeconds = 0; // выбирается вызывающим, не сетевой стандарт
    // Эти флаги — утверждения вызывающего, а не проверки внутри механизма.
    // Возраст каждого узла должен быть получен из надёжных локальных часов;
    // сетевой lastHeard может относиться к другому домену или быть подделан.
    // Откат/переполнение часов, сон и перезагрузка не должны превращать
    // неизвестный возраст в большую достоверную длительность.
    bool localProtectionComplete = false;
    bool localIdleReliable = false;
    const void *context = nullptr;
    Inspect inspect = nullptr;
};

enum class Status : uint8_t {
    InvalidRequest,
    InvalidSource,
    AlreadyPresent,
    SpaceAvailable,
    NotReady,
    NoCandidate,
    Suggested,
};

struct Advice {
    Status status = Status::InvalidRequest;
    uint32_t node = 0; // только при Suggested
    uint32_t localIdleSeconds = 0;
};

// При полной базе выбирает только явно незащищённый узел с известным
// локальным возрастом >= minimumIdleSeconds; среди них — самый давний,
// при равенстве меньший ID. Собственный и входящий узлы не выбираются.
// Неизвестная защита или возраст исключают этот узел; отсутствие общих
// сведений/часов исключает любой совет. Обход полной базы проверяет число,
// допустимость и уникальность ID и их поиск в источнике. Источник обязан
// соблюдать контракт IHzNodeSource: выборочные проверки не доказывают его
// корректность при произвольной порче или конкурентных изменениях.
// Пустая вместимость не имеет кандидата. AlreadyPresent/SpaceAvailable — лишь
// диагностика по переданной вместимости, а не гарантия успешной записи.
//
// Это лишь снимок для эксперимента: до возможного удаления нужен отдельный
// согласованный механизм, повторная проверка всей защиты и атомарность с
// вставкой. Контракт не потокобезопасен; источник и локальные факты нельзя
// изменять во время suggest, а inspect не должен вызывать его реентерабельно.
// Вызывающий отвечает за актуальность и полноту локальных сведений. Сам
// алгоритм не выделяет heap, но может вызывать произвольный источник/inspect.
// Проверка уникальности квадратична, локальный буфер занимает до 1000 байт
// плюс служебные данные; время/размер стека на устройстве не проверялись.
Advice suggest(const IHzNodeSource &source, const Request &request);

} // namespace HzNodeRetention
