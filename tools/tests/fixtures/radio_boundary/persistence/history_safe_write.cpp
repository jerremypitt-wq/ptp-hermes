// Real codec/store, injected filesystem failures; no hardware durability claim.
#include "PortduinoFS.h"
#include "germes/GermesStore.h"
#include <cassert>
#include <string>
namespace HzDossierProfileRuntime {
bool loaded() { return false; }
bool rankIndexForKey(const char *, uint8_t &) { return false; }
const char *rankId(uint8_t) { return nullptr; }
bool groupIndexForKey(const char *, uint8_t &) { return false; }
const char *groupId(uint8_t) { return nullptr; }
}
fs::FS PortduinoFS;
constexpr const char *path="/germes.msg", *temp="/germes.msg.tmp";
static void seed(GermesStore &s) {
    s.setMyNode(1);
    s.addMessage(2,1,0,100,"old personal message",false);
    assert(!s.messageSaveFailed());
}
int main() {
    // Every short write boundary, including empty file and partial text.
    for (size_t limit=0;limit<37;++limit) {
        PortduinoFS.reset(); GermesStore s;seed(s);
        const auto before=*PortduinoFS.files.at(path);
        PortduinoFS.failWriteAfter[temp]=limit;
        assert(!s.rewriteMessages());
        assert(s.messageSaveFailed() && *PortduinoFS.files.at(path)==before);
        // A restart ignores incomplete/stale temporary files.
        GermesStore restored;restored.setMyNode(1);restored.loadMessages();
        assert(restored.findDmConvo(2)->messages[0].text=="old personal message");
        PortduinoFS.failWriteAfter.clear();
        assert(s.rewriteMessages()); // safe retry; fault indication stays sticky
        assert(s.messageSaveFailed() && *PortduinoFS.files.at(path)==before);
        assert(!PortduinoFS.exists(temp));
    }
    for (int fault=0;fault<6;++fault) {
        PortduinoFS.reset();GermesStore s;seed(s);
        const auto before=*PortduinoFS.files.at(path);
        switch(fault) {
        case 0: PortduinoFS.failOpenWrites.insert(temp);break;
        case 1: PortduinoFS.failOpenReads.insert(temp);break;
        case 2: PortduinoFS.failReadAfter[temp]=5;break;
        case 3: PortduinoFS.corruptOnRead.insert(temp);break;
        case 4: PortduinoFS.failRenames.insert(temp);break;
        case 5: *PortduinoFS.files.at(path)+="tail";break;
        }
        if(fault==5) {
            GermesStore loaded;loaded.loadMessages();
            auto damaged=*PortduinoFS.files.at(path);
            assert(loaded.messageSaveFailed());
            assert(!loaded.rewriteMessages());
            GermesMessage m;m.text="do not append";
            assert(!loaded.saveMessage(m));
            assert(*PortduinoFS.files.at(path)==damaged);
        } else {
            assert(!s.rewriteMessages());
            assert(s.messageSaveFailed() && *PortduinoFS.files.at(path)==before);
        }
    }
    // Short source read is not proof of corruption; never rewrite its prefix.
    for (size_t limit=0;limit<37;++limit) {
        PortduinoFS.reset();GermesStore s;seed(s);
        const auto before=*PortduinoFS.files.at(path);
        PortduinoFS.failReadAfter[path]=limit;
        GermesStore loaded;loaded.loadMessages();
        assert(loaded.messageSaveFailed() && !loaded.rewriteMessages());
        assert(*PortduinoFS.files.at(path)==before);
    }
    // Open read failure blocks writes; genuinely missing file permits creation.
    PortduinoFS.reset();GermesStore s;seed(s);
    const auto before=*PortduinoFS.files.at(path);
    PortduinoFS.failOpenReads.insert(path);
    GermesStore unavailable;unavailable.loadMessages();
    GermesMessage m;m.text="new";
    assert(unavailable.messageSaveFailed() && !unavailable.saveMessage(m));
    assert(*PortduinoFS.files.at(path)==before);
    PortduinoFS.reset();GermesStore fresh;fresh.loadMessages();
    assert(!fresh.messageSaveFailed() && fresh.saveMessage(m));
    // Partial append must not permit subsequent records behind unreadable tail.
    PortduinoFS.reset();GermesStore partial;seed(partial);
    PortduinoFS.failWriteAfter[path]=4;
    assert(!partial.saveMessage(m));
    auto damaged=*PortduinoFS.files.at(path);
    assert(damaged.substr(0,before.size())==before);
    PortduinoFS.failWriteAfter.clear();
    assert(!partial.saveMessage(m) && !partial.rewriteMessages());
    assert(*PortduinoFS.files.at(path)==damaged);
    // Empty explicit rewrite also commits a verified empty temporary file.
    PortduinoFS.reset();GermesStore empty;assert(empty.rewriteMessages());
    assert(PortduinoFS.files.at(path)->empty());
}
