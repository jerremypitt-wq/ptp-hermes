// Archive is independent of the RAM window. Actual Store, injected FS.
#include "PortduinoFS.h"
#include "horizon/HorizonStore.h"
#include <cassert>
#include <string>
fs::FS PortduinoFS;
constexpr const char *path="/horizon.msg", *temp="/horizon.msg.tmp";
static void scan(HorizonStore &store, HzArchivePage &page) {
    do {
        const auto start = page.offset;
        store.scanArchive(page, 11);
        assert(page.offset - start <= 11 * 250);
        assert(page.rows.size() <= HzArchivePage::Limit);
    } while (page.state == HzArchivePage::State::Scanning);
    assert(page.state == HzArchivePage::State::Ready);
}

static void testPages() {
    PortduinoFS.reset();
    HorizonStore s;
    s.setMyNode(1);
    HzArchivePage page;
    scan(s,page);
    assert(page.rows.empty());
    for (uint32_t peer=2050; peer>1; --peer)
        s.addMessage(peer,1,0,0,"inbound",true);
    s.addMessage(1,0x80000007u,0,0,"high node",false);
    s.addMessage(2,0xffffffffu,0,123,"channel",true);
    for (unsigned i=0;i<80;i++)
        s.addMessage(i%2?1:2,i%2?2:1,0,0,std::to_string(i).c_str(),true);
    const auto unread=s.unreadTotal();
    const auto original=*PortduinoFS.files.at(path);
    uint32_t expected=2;
    page.start();
    for (;;) {
        scan(s,page);
        assert(page.previous == (expected>2));
        for (const auto &row:page.rows) {
            assert(row.key == (expected==2051 ? 0x80000007u : expected));
            ++expected;
        }
        if (!page.next) break;
        page.start(0,page.rows.back().key);
    }
    assert(expected==2052);
    page.start(0,page.rows.front().key,true);
    scan(s,page);
    assert(page.rows.size()==12 && page.rows.front().key==2030 && page.next && page.previous);
    page.start(2);
    int index=79;
    for (;;) {
        scan(s,page);
        for (const auto &row:page.rows) {
            assert(row.text == (index<0 ? "inbound" : std::to_string(index)));
            assert(row.outgoing == (index>=0 && index%2!=0));
            --index;
        }
        if (!page.next) break;
        page.start(2,page.rows.back().key);
    }
    assert(index==-2);
    page.start(2,page.rows.front().key,true);
    scan(s,page);
    assert(page.rows.front().text=="19" && page.rows.back().text=="8");
    assert(*PortduinoFS.files.at(path)==original && s.unreadTotal()==unread);
    page.start();
    s.scanArchive(page,1);
    assert(s.rewriteMessages());
    s.scanArchive(page);
    assert(page.state==HzArchivePage::State::Error && page.rows.empty());
    page.start();
    PortduinoFS.failReadAfter[path]=500;
    s.scanArchive(page,100);
    assert(page.state==HzArchivePage::State::Error && page.rows.empty());
}
int main() {
    testPages();
    PortduinoFS.reset(); HorizonStore s;s.setMyNode(1);
    for (uint32_t peer=2;peer<42;++peer)
        for (unsigned i=0;i<80;++i)
            s.addMessage(peer,1,0,1000+i,("peer="+std::to_string(peer)+" msg="+std::to_string(i)).c_str(),false);
    assert(s.dmList().size()==20 && !s.findDmConvo(2));
    auto original=*PortduinoFS.files.at(path);
    assert(s.rewriteMessages());
    assert(*PortduinoFS.files.at(path)==original); // all 3200 records, not 1200 cached
    HorizonStore restarted;restarted.setMyNode(1);restarted.loadMessages();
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
        assert(restarted.dmList().size()<=HorizonStore::kMaxDmConvos);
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
    HorizonStore afterDelete;afterDelete.setMyNode(1);afterDelete.loadMessages();
    assert(afterDelete.loadDmHistory(2) && !afterDelete.findDmConvo(2));
    assert(afterDelete.loadDmHistory(3));
    assert(afterDelete.findDmConvo(3)->messages.size()==60);
    // Offsets move after selective deletion: a later ACK must update only
    // its own record, not the one now occupying an earlier disk offset.
    afterDelete.addMessage(1,99,0,777,"same",false,kHzSendPending,11);
    afterDelete.addMessage(1,99,0,777,"same",false,kHzSendPending,12);
    assert(afterDelete.markTextDelivered(12,false));
    assert(afterDelete.rewriteMessages());
    HorizonStore ack;ack.setMyNode(1);ack.loadMessages();
    auto c=ack.findDmConvo(99);assert(c && c->messages.size()==2);
    assert(c->messages[0].sendStatus==kHzSendUnknown && c->messages[1].sendStatus==kHzSendFailed);
    // Repeat rewrite, then reopen: identical text/time records remain distinct.
    assert(ack.rewriteMessages());
    HorizonStore again;again.setMyNode(1);again.loadMessages();
    c=again.findDmConvo(99);assert(c && c->messages.size()==2);
    assert(c->messages[0].sendStatus==kHzSendUnknown && c->messages[1].sendStatus==kHzSendFailed);
    // Clearing DMs must preserve the full channel archive, not only 60 in RAM.
    for(unsigned i=0;i<100;++i) again.addMessage(2,0xffffffffu,0,100+i,"channel",false);
    assert(again.clearAllDms() && again.dmList().empty());
    assert(PortduinoFS.files.at(path)->size()==100*(17+7));
    HorizonStore channels;channels.setMyNode(1);channels.loadMessages();
    assert(channels.findChannelConvo(0)->messages.size()==60);
    assert(channels.clearConvo(channels.channelConvo(0)));
    assert(PortduinoFS.files.at(path)->empty());
    channels.addMessage(2,1,0,20,"retain",true);
    PortduinoFS.failRemoves.insert(path);
    assert(!channels.clearAll() && !channels.dmList().empty());
    assert(!PortduinoFS.files.at(path)->empty());
    PortduinoFS.failRemoves.clear();
    assert(channels.clearAll() && channels.dmList().empty());
    assert(!PortduinoFS.files.count(path) && channels.clearAll());
    // Source read failure during rewrite must retain the entire original.
    PortduinoFS.reset();HorizonStore broken;broken.setMyNode(1);
    broken.addMessage(2,1,0,1,"kept",false);
    original=*PortduinoFS.files.at(path);
    PortduinoFS.failReadAfter[path]=4;
    assert(!broken.rewriteMessages() && *PortduinoFS.files.at(path)==original);
    // RAM-only controller restores still enter the archive on a checked save.
    PortduinoFS.reset();HorizonStore imported;imported.setMyNode(1);
    imported.addMessage(2,1,0,1,"restored",false,kHzSendOk,0,false);
    assert(imported.rewriteMessages());original=*PortduinoFS.files.at(path);
    assert(imported.rewriteMessages() && *PortduinoFS.files.at(path)==original);
}
