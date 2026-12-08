// Archive is independent of the RAM window. Actual Store, injected FS.
#include "PortduinoFS.h"
#include "germes/GermesStore.h"
#include <cassert>
#include <string>
namespace HzDossierProfileRuntime {
// GermesStrings links the optional stable-rank resolver after profile runtime
// was introduced. This archive-only fixture deliberately models no active profile.
bool rankIndexForKey(const char *, uint8_t &) { return false; }
bool loaded() { return false; }
bool groupIndexForKey(const char *, uint8_t &) { return false; }
}
fs::FS PortduinoFS;
constexpr const char *path="/germes.msg", *temp="/germes.msg.tmp";
int main() {
    PortduinoFS.reset(); GermesStore s;s.setMyNode(1);
    for (uint32_t peer=2;peer<42;++peer)
        for (unsigned i=0;i<80;++i)
            s.addMessage(peer,1,0,1000+i,("peer="+std::to_string(peer)+" msg="+std::to_string(i)).c_str(),false);
    assert(s.dmList().size()==20 && !s.findDmConvo(2));
    auto original=*PortduinoFS.files.at(path);
    assert(s.rewriteMessages());
    assert(*PortduinoFS.files.at(path)==original); // all 3200 records, not 1200 cached
    GermesStore restarted;restarted.setMyNode(1);restarted.loadMessages();
    assert(!restarted.findDmConvo(2));
    assert(restarted.loadDmHistory(2));
    const auto *old=restarted.findDmConvo(2);
    assert(old && old->messages.size()==60);
    assert(old->messages.front().text=="peer=2 msg=20");
    assert(old->messages.back().text=="peer=2 msg=79");
    assert(restarted.rewriteMessages() && *PortduinoFS.files.at(path)==original);
    // Sustained unread peers cannot grow RAM; every successfully appended
    // record remains available on disk and can be reopened from contacts.
    for (uint32_t peer=100;peer<500;++peer) {
        restarted.addMessage(peer,1,0,peer,"unread",true);
        assert(restarted.dmList().size()<=GermesStore::kMaxDmConvos);
    }
    assert(restarted.dmUnreadIncomplete());
    assert(restarted.rewriteMessages());
    assert(restarted.loadDmHistory(100));
    assert(restarted.findDmConvo(100)->messages[0].text=="unread");
    assert(restarted.loadDmHistory(2));
    original=*PortduinoFS.files.at(path);
    // Failure of explicit deletion does not clear RAM or unrelated archive.
    PortduinoFS.failRenames.insert(temp);
    assert(!restarted.clearConvo(restarted.dmConvo(2)));
    assert(restarted.findDmConvo(2)->messages.size()==60);
    assert(*PortduinoFS.files.at(path)==original);
    PortduinoFS.failRenames.clear();
    assert(restarted.clearConvo(restarted.dmConvo(2)));
    assert(restarted.findDmConvo(2)->messages.empty());
    GermesStore afterDelete;afterDelete.setMyNode(1);afterDelete.loadMessages();
    assert(afterDelete.loadDmHistory(2) && !afterDelete.findDmConvo(2));
    assert(afterDelete.loadDmHistory(3));
    assert(afterDelete.findDmConvo(3)->messages.size()==60);
    // Offsets move after selective deletion: a later ACK must update only
    // its own record, not the one now occupying an earlier disk offset.
    afterDelete.addMessage(1,99,0,777,"same",false,kHzSendPending,11);
    afterDelete.addMessage(1,99,0,777,"same",false,kHzSendPending,12);
    assert(afterDelete.markTextDelivered(12,false));
    assert(afterDelete.rewriteMessages());
    GermesStore ack;ack.setMyNode(1);ack.loadMessages();
    auto c=ack.findDmConvo(99);assert(c && c->messages.size()==2);
    assert(c->messages[0].sendStatus==kHzSendUnknown && c->messages[1].sendStatus==kHzSendFailed);
    // Repeat rewrite, then reopen: identical text/time records remain distinct.
    assert(ack.rewriteMessages());
    GermesStore again;again.setMyNode(1);again.loadMessages();
    c=again.findDmConvo(99);assert(c && c->messages.size()==2);
    assert(c->messages[0].sendStatus==kHzSendUnknown && c->messages[1].sendStatus==kHzSendFailed);
    // Clearing DMs must preserve the full channel archive, not only 60 in RAM.
    for(unsigned i=0;i<100;++i) again.addMessage(2,0xffffffffu,0,100+i,"channel",false);
    assert(again.clearAllDms() && again.dmList().empty());
    assert(PortduinoFS.files.at(path)->size()==100*(17+7));
    GermesStore channels;channels.setMyNode(1);channels.loadMessages();
    assert(channels.findChannelConvo(0)->messages.size()==60);
    assert(channels.clearConvo(channels.channelConvo(0)));
    assert(PortduinoFS.files.at(path)->empty());
    // Source read failure during rewrite must retain the entire original.
    PortduinoFS.reset();GermesStore broken;broken.setMyNode(1);
    broken.addMessage(2,1,0,1,"kept",false);
    original=*PortduinoFS.files.at(path);
    PortduinoFS.failReadAfter[path]=4;
    assert(!broken.rewriteMessages() && *PortduinoFS.files.at(path)==original);
    // RAM-only controller restores still enter the archive on a checked save.
    PortduinoFS.reset();GermesStore imported;imported.setMyNode(1);
    imported.addMessage(2,1,0,1,"restored",false,kHzSendOk,0,false);
    assert(imported.rewriteMessages());original=*PortduinoFS.files.at(path);
    assert(imported.rewriteMessages() && *PortduinoFS.files.at(path)==original);
}
