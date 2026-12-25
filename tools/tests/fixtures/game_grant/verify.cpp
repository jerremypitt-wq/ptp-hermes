#include "horizon/HzGameGrantStore.h"
#include "../radio_boundary/persistence/PortduinoFS.h"
#include <cassert>
#include <cstdio>

int main()
{
    using namespace HzGameGrant;
    PinnedP256 anchor;
    Context ctx;
    memset(ctx.game, 1, sizeof(ctx.game));
    uint8_t sender[32];
    memset(sender, 2, sizeof(sender));
    assert(!mbedtls_sha256(sender, sizeof(sender), ctx.fingerprint, 0));
    ctx.node = 0x12345678;
    ctx.trustedNow = 1700000010;
    uint8_t grant[MaxPacket], revoke[Header + Signature];
    assert(fread(anchor.point, 1, 65, stdin) == 65);
    assert(fread(grant, 1, sizeof(grant), stdin) == sizeof(grant));
    assert(fread(revoke, 1, sizeof(revoke), stdin) == sizeof(revoke));
    Record result;
    auto check = [&]() { return candidate(grant, sizeof(grant), ctx, anchor, result); };
    assert(check() && !result.revoked && result.permissions == 9 && result.serial == 42);
    assert(strlen(result.rank) == 63 && strlen(result.group) == 63);
    for (size_t n = 0; n < sizeof(grant); ++n) {
        assert(!candidate(grant, n, ctx, anchor, result));
        grant[n] ^= 1;
        assert(!check() && !result.permissions);
        grant[n] ^= 1;
    }
    assert(!candidate(grant, sizeof(grant) + 1, ctx, anchor, result));
    ctx.node++;
    assert(!check());
    ctx.node--;
    ctx.fingerprint[0]++;
    assert(!check());
    ctx.fingerprint[0]--;
    ctx.game[0]++;
    assert(!check());
    ctx.game[0]--;
    anchor.point[1] ^= 1;
    assert(!check());
    anchor.point[1] ^= 1;
    ctx.trustedNow = 0;
    assert(!check());
    ctx.trustedNow = 1699999999;
    assert(!check());
    ctx.trustedNow = 1700000020;
    assert(!check());
    ctx.trustedNow--;
    assert(check());
    ctx.lastSerial = result.serial;
    const char *command = "HZC1:01010101010101010101010101010101:000000000000002a:01:0000000000000001:test";
    HzRxText rx{ctx.node, UINT32_MAX, 3, command, 0, false, {true, 1, 1, sender, 32}};
    uint64_t saved = 0;
    bool writable = true;
    auto consume = [&](const Context &c, Capability op, uint64_t sequence) {
        assert(c.lastSerial == 42 && op == Capability::Announce);
        if (!writable || sequence <= saved) return false;
        saved = sequence;
        return true;
    };
    auto allow = [&]() {
        return authorizeText(rx, 3, Capability::Announce, ctx, anchor, grant, sizeof(grant), consume);
    };
    rx.restored = true;
    assert(!allow());
    rx.restored = false;
    rx.transportAuth.signatureVerified = false;
    assert(!allow());
    rx.transportAuth.signatureVerified = true;
    sender[1]++;
    assert(!allow());
    sender[1]--;
    rx.channel++;
    assert(!allow());
    rx.channel--;
    rx.to = 9;
    assert(!allow());
    rx.to = UINT32_MAX;
    assert(!authorizeText(rx, 3, Capability::DeleteAny, ctx, anchor, grant, sizeof(grant), consume));
    writable = false;
    assert(!allow() && !saved);
    writable = true;
    const char *accepted = allow();
    assert(accepted && !strcmp(accepted, "test") && saved == 1 && !allow());
    assert(!check());
    fs::FS flash;
    Context enrollment = ctx;
    enrollment.lastSerial = 0;
    GrantStore<fs::FS> first(flash, anchor);
    assert(!first.update(enrollment, grant, sizeof(grant)));
    assert(first.enroll(enrollment, grant, sizeof(grant)));
    assert(!first.enroll(enrollment, grant, sizeof(grant)));
    assert(!first.update(enrollment, grant, sizeof(grant)));
    const std::string path = flash.files.begin()->first;
    flash.failRenames.insert(path + ".tmp");
    assert(!first.consume(enrollment, rx, 3, Capability::Announce));
    flash.failRenames.clear();
    assert(first.consume(enrollment, rx, 3, Capability::Announce));
    GrantStore<fs::FS> restart(flash, anchor);
    assert(!restart.consume(enrollment, rx, 3, Capability::Announce));
    const auto previous = *flash.files.at(path);
    flash.failWriteAfter[path + ".tmp"] = 20;
    assert(!restart.update(enrollment, revoke, sizeof(revoke)));
    assert(*flash.files.at(path) == previous);
    flash.failWriteAfter.clear();
    assert(restart.update(enrollment, revoke, sizeof(revoke)));
    GrantStore<fs::FS> revoked(flash, anchor);
    assert(!revoked.update(enrollment, grant, sizeof(grant)));
    assert(!revoked.update(enrollment, revoke, sizeof(revoke)));
    rx.text = "HZC1:01010101010101010101010101010101:000000000000002a:01:0000000000000002:test";
    assert(!revoked.consume(enrollment, rx, 3, Capability::Announce));
    flash.corruptOnRead.insert(path);
    assert(!revoked.update(enrollment, grant, sizeof(grant)));
    assert(!revoked.enroll(enrollment, grant, sizeof(grant)));
    assert(candidate(revoke, sizeof(revoke), ctx, anchor, result));
    assert(result.revoked && !result.permissions && result.serial == 43);
    ctx.lastSerial = result.serial;
    assert(!check() && !candidate(revoke, sizeof(revoke), ctx, anchor, result));
}
