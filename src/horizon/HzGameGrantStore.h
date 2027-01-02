#pragma once
#include "HzGameAction.h"

namespace HzGameGrant {
// One serialized owner task. The caller supplies the pinned anchor and the
// authoritative game + fingerprint. No automatic enrollment on missing data.
template <typename FS> class GrantStore {
    FS &fs;
    const PinnedP256 anchor;
    static constexpr size_t Trailer = 4 * 8 + 32;
    uint8_t bytes[MaxPacket + Trailer]{};
    char path[72]{}, temp[76]{};
    size_t length = 0;

    bool select(const Context &ctx)
    {
        uint8_t identity[48], digest[32];
        memcpy(identity, ctx.game, 16);
        memcpy(identity + 16, ctx.fingerprint, 32);
        if (mbedtls_sha256(identity, sizeof(identity), digest, 0)) return false;
        constexpr char hex[] = "0123456789abcdef";
        memcpy(path, "/hzg-", 5);
        for (size_t i = 0; i < 32; ++i) {
            path[5 + i * 2] = hex[digest[i] >> 4];
            path[6 + i * 2] = hex[digest[i] & 15];
        }
        memcpy(temp, path, 69);
        memcpy(temp + 69, ".tmp", 5);
        return true;
    }

    bool load(const Context &ctx, uint64_t &serial)
    {
        if (!select(ctx)) return false;
        auto file = fs.open(path, "r");
        if (!file) return false;
        const size_t size = file.size();
        bool ok = size >= Header + Signature + Trailer && size <= sizeof(bytes) && file.read(bytes, size) == size;
        file.close();
        if (!ok) return false;
        uint8_t digest[32];
        if (mbedtls_sha256(bytes, size - 32, digest, 0) || memcmp(digest, bytes + size - 32, 32)) return false;
        length = size - Trailer;
        // An expired assignment still sets a replay floor. Only the signed
        // game and fingerprint identify the slot, even if the node changed.
        Context previous = ctx;
        previous.lastSerial = 0;
        previous.trustedNow = number(bytes + 97, 8);
        previous.node = uint32_t(number(bytes + 53, 4));
        Record prior;
        if (!candidate(bytes, length, previous, anchor, prior)) return false;
        serial = prior.serial;
        return true;
    }

    bool commit()
    {
        const size_t size = length + Trailer;
        uint8_t digest[32];
        if (mbedtls_sha256(bytes, size - 32, digest, 0)) return false;
        memcpy(bytes + size - 32, digest, 32);
        auto file = fs.open(temp, "w");
        if (!file) return false;
        bool ok = file.write(bytes, size) == size;
        file.close();
        if (ok) {
            file = fs.open(temp, "r");
            ok = file && file.size() == size;
            for (size_t i = 0; ok && i < size;) {
                uint8_t chunk[64];
                const size_t n = size - i < sizeof(chunk) ? size - i : sizeof(chunk);
                ok = file.read(chunk, n) == n && !memcmp(chunk, bytes + i, n);
                i += n;
            }
            if (file) file.close();
        }
        if (ok && fs.rename(temp, path)) return true;
        fs.remove(temp);
        return false;
    }

    bool install(Context ctx, const uint8_t *packet, size_t size)
    {
        Record next;
        if (!candidate(packet, size, ctx, anchor, next)) return false;
        memcpy(bytes, packet, size);
        length = size;
        memset(bytes + length, 0, Trailer);
        return commit();
    }

  public:
    GrantStore(FS &storage, const PinnedP256 &key) : fs(storage), anchor(key) {}
    // Restricted to explicitly confirmed first provisioning, never remote input.
    bool enroll(Context ctx, const uint8_t *packet, size_t size)
    {
        return !ctx.lastSerial && select(ctx) && !fs.exists(path) && install(ctx, packet, size);
    }
    bool update(Context ctx, const uint8_t *packet, size_t size)
    {
        uint64_t floor = 0;
        if (!load(ctx, floor) || floor < ctx.lastSerial) return false;
        ctx.lastSerial = floor;
        return install(ctx, packet, size);
    }
    const char *consume(Context ctx, const HzRxText &rx, uint8_t channel, Capability op)
    {
        uint64_t serial = 0;
        if (!load(ctx, serial) || serial < ctx.lastSerial) return nullptr;
        ctx.lastSerial = serial;
        return authorizeText(rx, channel, op, ctx, anchor, bytes, length,
            [&](const Context &, Capability permission, uint64_t seq) {
                unsigned slot = 0;
                while ((1u << slot) != uint8_t(permission)) ++slot;
                auto *counter = bytes + length + 8 * slot;
                if (seq <= number(counter, 8)) return false;
                for (int i = 7; i >= 0; --i) {
                    counter[i] = uint8_t(seq);
                    seq >>= 8;
                }
                return commit();
            });
    }
};
} // namespace HzGameGrant
