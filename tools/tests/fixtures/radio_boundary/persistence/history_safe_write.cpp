// Real codec/store, injected filesystem failures; no hardware durability claim.
#include "PortduinoFS.h"
#include "horizon/HorizonStore.h"
#include <cassert>
#include <string>
fs::FS PortduinoFS;
constexpr const char *path="/horizon.msg", *temp="/horizon.msg.tmp";
static void seed(HorizonStore &s) {
    s.setMyNode(1);
    s.addMessage(2,1,0,100,"old personal message",false);
    assert(!s.messageSaveFailed());
}
static void checkDossier() {
    const char *file = "/horizon.dos", *pending = "/horizon.dos.tmp";
    for (int fault=0; fault<6; ++fault) {
        PortduinoFS.reset();
        HorizonStore store;
        store.upsertDossierStable(9, "Old", "unknown.rank", "unknown.group", 10);
        const auto original = *PortduinoFS.files.at(file);
        switch (fault) {
        case 0: PortduinoFS.failOpenWrites.insert(pending); break;
        case 1: PortduinoFS.failWriteAfter[pending]=7; break;
        case 2: PortduinoFS.failOpenReads.insert(pending); break;
        case 3: PortduinoFS.failReadAfter[pending]=5; break;
        case 4: PortduinoFS.corruptOnRead.insert(pending); break;
        case 5: PortduinoFS.failRenames.insert(pending); break;
        }
        store.upsertDossierStable(9, "New", "unknown.rank", "unknown.group", 11);
        assert(*PortduinoFS.files.at(file)==original);
        HorizonStore restored;
        restored.loadDossier();
        assert(restored.findDossier(9) && std::string(restored.findDossier(9)->callsign)=="Old");
        assert(std::string(restored.findDossier(9)->rankId)=="unknown.rank");
        assert(std::string(restored.findDossier(9)->groupId)=="unknown.group");
    }
    PortduinoFS.reset();
    HorizonStore directory;
    for (unsigned id=80; id; --id)
        directory.upsertDossierStable(id, "Peer", "rank", "group", 0);
    unsigned count=0;
    for (unsigned id=1; id<=80; ++id)
        count += directory.findDossier(id)!=nullptr;
    assert(count==HorizonStore::kMaxDossierDir && directory.findDossier(1));
    const auto persisted = *PortduinoFS.files.at(file);
    PortduinoFS.failReadAfter[file] = 135;
    HorizonStore partial;
    partial.loadDossier();
    partial.upsertDossierStable(100, "Late", "rank", "group", 1);
    assert(!partial.saveDossier() && *PortduinoFS.files.at(file)==persisted);
    PortduinoFS.failReadAfter.clear();
    PortduinoFS.failOpenReads.insert(file);
    HorizonStore unreadable;
    unreadable.loadDossier();
    assert(!unreadable.saveDossier() && *PortduinoFS.files.at(file)==persisted);
    PortduinoFS.failOpenReads.clear();
    HorizonStore complete;
    complete.loadDossier();
    assert(complete.findDossier(1) && complete.saveDossier());
    directory.clearDossiers();
    assert(!PortduinoFS.exists(file) && !PortduinoFS.exists(pending));
}
static void checkArchiveContinuity() {
    // Successful write() is insufficient if the closed record cannot be verified.
    for (int fault=0; fault<3; ++fault) {
        PortduinoFS.reset();
        HorizonStore s;
        HorizonMessage m;
        m.text="new";
        if (fault==0) PortduinoFS.failOpenReads.insert(path);
        if (fault==1) PortduinoFS.failReadAfter[path]=19;
        if (fault==2) PortduinoFS.corruptOnRead.insert(path);
        assert(!s.saveMessage(m));
        assert(s.messageSaveFailed() && m.archiveOffset==(size_t)-1);
        auto saved=*PortduinoFS.files.at(path);
        assert(!s.saveMessage(m) && !s.rewriteMessages());
        assert(saved==*PortduinoFS.files.at(path));
    }
    for (int fault=0; fault<5; ++fault) {
        PortduinoFS.reset();
        HorizonStore seedStore;
        seed(seedStore);
        const auto first=*PortduinoFS.files.at(path);
        seedStore.addMessage(1,2,0,200,"pending",false,kHzSendPending,123);
        HorizonStore s;
        s.setMyNode(1);
        s.loadMessages();
        auto &data=*PortduinoFS.files.at(path);
        if (fault==0) data=first; // complete record lost at boundary
        if (fault==1) data+=first;
        if (fault==2) data.back()^=1; // unrelated same-length record
        if (fault==3) data.clear();
        if (fault==4) PortduinoFS.files.erase(path);
        auto current=PortduinoFS.exists(path)?*PortduinoFS.files.at(path):std::string{};
        assert(!s.rewriteMessages());
        HorizonMessage m;m.text="blocked";
        assert(s.messageSaveFailed() && !s.saveMessage(m));
        if (fault==4) assert(!PortduinoFS.exists(path));
        else assert(*PortduinoFS.files.at(path)==current);
    }
    {
        PortduinoFS.reset();
        HorizonStore stale;
        seed(stale);
        auto &message=stale.dmConvo(2).messages.front();
        ++message.archiveOffset; // no longer aligned to a record
        auto before=*PortduinoFS.files.at(path);
        assert(!stale.rewriteMessages() && stale.messageSaveFailed());
        assert(*PortduinoFS.files.at(path)==before);
    }
    {
        PortduinoFS.reset();
        HorizonStore missing;
        seed(missing);
        PortduinoFS.files.erase(path);
        HorizonMessage next;
        assert(!missing.saveMessage(next) && !PortduinoFS.exists(path));
    }
    PortduinoFS.reset();
    HorizonStore s;
    seed(s);
    *PortduinoFS.files.at(path)+=*PortduinoFS.files.at(path);
    auto changed=*PortduinoFS.files.at(path);
    HorizonMessage m;m.text="blocked";
    assert(!s.saveMessage(m) && changed==*PortduinoFS.files.at(path));
    assert(s.clearAll() && s.saveMessage(m) && m.archiveOffset==0);
}
int main() {
    checkArchiveContinuity();
    checkDossier();
    // Every short write boundary, including empty file and partial text.
    for (size_t limit=0;limit<37;++limit) {
        PortduinoFS.reset(); HorizonStore s;seed(s);
        const auto before=*PortduinoFS.files.at(path);
        PortduinoFS.failWriteAfter[temp]=limit;
        assert(!s.rewriteMessages());
        assert(s.messageSaveFailed() && *PortduinoFS.files.at(path)==before);
        // A restart ignores incomplete/stale temporary files.
        HorizonStore restored;restored.setMyNode(1);restored.loadMessages();
        assert(restored.findDmConvo(2)->messages[0].text=="old personal message");
        PortduinoFS.failWriteAfter.clear();
        assert(s.rewriteMessages()); // safe retry; fault indication stays sticky
        assert(s.messageSaveFailed() && *PortduinoFS.files.at(path)==before);
        assert(!PortduinoFS.exists(temp));
    }
    for (int fault=0;fault<6;++fault) {
        PortduinoFS.reset();HorizonStore s;seed(s);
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
            HorizonStore loaded;loaded.loadMessages();
            auto damaged=*PortduinoFS.files.at(path);
            assert(loaded.messageSaveFailed());
            assert(!loaded.rewriteMessages());
            HorizonMessage m;m.text="do not append";
            assert(!loaded.saveMessage(m));
            assert(*PortduinoFS.files.at(path)==damaged);
        } else {
            assert(!s.rewriteMessages());
            assert(s.messageSaveFailed() && *PortduinoFS.files.at(path)==before);
        }
    }
    // Short source read is not proof of corruption; never rewrite its prefix.
    for (size_t limit=0;limit<37;++limit) {
        PortduinoFS.reset();HorizonStore s;seed(s);
        const auto before=*PortduinoFS.files.at(path);
        PortduinoFS.failReadAfter[path]=limit;
        HorizonStore loaded;loaded.loadMessages();
        assert(loaded.messageSaveFailed() && !loaded.rewriteMessages());
        assert(*PortduinoFS.files.at(path)==before);
    }
    // Open read failure blocks writes; genuinely missing file permits creation.
    PortduinoFS.reset();HorizonStore s;seed(s);
    const auto before=*PortduinoFS.files.at(path);
    PortduinoFS.failOpenReads.insert(path);
    HorizonStore unavailable;unavailable.loadMessages();
    HorizonMessage m;m.text="new";
    assert(unavailable.messageSaveFailed() && !unavailable.saveMessage(m));
    assert(*PortduinoFS.files.at(path)==before);
    PortduinoFS.reset();HorizonStore fresh;fresh.loadMessages();
    assert(!fresh.messageSaveFailed() && fresh.saveMessage(m));
    // Partial append must not permit subsequent records behind unreadable tail.
    PortduinoFS.reset();HorizonStore partial;seed(partial);
    PortduinoFS.failWriteAfter[path]=4;
    assert(!partial.saveMessage(m));
    auto damaged=*PortduinoFS.files.at(path);
    assert(damaged.substr(0,before.size())==before);
    PortduinoFS.failWriteAfter.clear();
    assert(!partial.saveMessage(m) && !partial.rewriteMessages());
    assert(*PortduinoFS.files.at(path)==damaged);
    // Empty explicit rewrite also commits a verified empty temporary file.
    PortduinoFS.reset();HorizonStore empty;assert(empty.rewriteMessages());
    assert(PortduinoFS.files.at(path)->empty());
}
