#include "horizon_target.h"
#include "horizon/HzNodeRetentionAdvisor.h"

namespace HzNodeRetention {
namespace {
bool validId(uint32_t id) { return id != 0 && id != UINT32_MAX; }

struct Scan {
    size_t expected = 0;
    size_t visited = 0;
    uint32_t candidate = 0;
    uint32_t candidateIdle = 0;
    uint32_t seen[kMaximumNodes]{};
    bool sawOwn = false;
    bool inconsistent = false;
};
struct ScanContext {
    const Request *request;
    Scan *scan;
};
} // namespace

Advice suggest(const IHzNodeSource &source, const Request &request)
{
    Advice out;
    if (request.capacity > kMaximumNodes || !validId(request.ownNode) || !validId(request.incomingNode) ||
        request.ownNode == request.incomingNode)
        return out;

    const size_t count = source.nodeCount();
    if (count > request.capacity)
        return out; // заявленная вместимость меньше уже имеющихся записей
    HzNodeInfo existing;
    if (source.findNode(request.incomingNode, existing)) {
        out.status = count && existing.id == request.incomingNode ? Status::AlreadyPresent : Status::InvalidSource;
        return out;
    }
    if (count < request.capacity) {
        out.status = Status::SpaceAvailable;
        return out;
    }
    if (!count) {
        out.status = Status::NoCandidate; // нулевая вместимость
        return out;
    }
    if (!request.localProtectionComplete || !request.localIdleReliable || !request.inspect) {
        out.status = Status::NotReady;
        return out;
    }
    HzNodeInfo self;
    if (!source.findNode(request.ownNode, self)) {
        out.status = Status::NotReady;
        return out;
    }
    if (self.id != request.ownNode) {
        out.status = Status::InvalidSource;
        return out;
    }

    Scan scan;
    scan.expected = count;
    const ScanContext context{&request, &scan};
    source.visitNodes(&context, [](const void *raw, const HzNodeInfo &node) {
        const auto &ctx = *static_cast<const ScanContext *>(raw);
        Scan &state = *ctx.scan;
        if (state.visited >= state.expected) {
            state.inconsistent = true;
            return;
        }
        const size_t index = state.visited++;
        if (state.inconsistent)
            return;
        if (!validId(node.id) || node.id == ctx.request->incomingNode) {
            state.inconsistent = true;
            return;
        }
        for (size_t i = 0; i < index; ++i) {
            if (state.seen[i] == node.id) {
                state.inconsistent = true;
                return;
            }
        }
        state.seen[index] = node.id; // index < expected <= kMaximumNodes
        if (node.id == ctx.request->ownNode) {
            state.sawOwn = true;
            return;
        }
        // Только локальная информация вызывающего: lastHeard, имена и ключи
        // источника не являются основанием для выбора жертвы.
        const LocalObservation observation = ctx.request->inspect(ctx.request->context, node.id);
        if (observation.protection != Protection::ExplicitlyUnprotected || !observation.hasLocalIdle ||
            observation.localIdleSeconds < ctx.request->minimumIdleSeconds)
            return;
        if (!state.candidate || observation.localIdleSeconds > state.candidateIdle ||
            (observation.localIdleSeconds == state.candidateIdle && node.id < state.candidate)) {
            state.candidate = node.id;
            state.candidateIdle = observation.localIdleSeconds;
        }
    });
    if (scan.inconsistent || !scan.sawOwn || scan.visited != count || source.nodeCount() != count) {
        out.status = Status::InvalidSource;
        return out;
    }
    // Несоответствие обхода поиску тоже запрещает совет. Это не блокировка:
    // источник и факты обязаны оставаться стабильными на время всего вызова.
    for (size_t i = 0; i < scan.visited; ++i) {
        HzNodeInfo found;
        if (!source.findNode(scan.seen[i], found) || found.id != scan.seen[i]) {
            out.status = Status::InvalidSource;
            return out;
        }
    }
    if (source.findNode(request.incomingNode, existing) || source.nodeCount() != count) {
        out.status = Status::InvalidSource;
    } else if (!scan.candidate) {
        out.status = Status::NoCandidate;
    } else {
        out.status = Status::Suggested;
        out.node = scan.candidate;
        out.localIdleSeconds = scan.candidateIdle;
    }
    return out;
}
} // namespace HzNodeRetention
