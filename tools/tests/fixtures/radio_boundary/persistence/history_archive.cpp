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
static void testPersistentUnread() {
    PortduinoFS.reset();
    HorizonStore s;
    s.setMyNode(1);
    for (unsigned round=0; round<2; ++round) {
        for (unsigned peer=2; peer<402; ++peer)
            s.addMessage(peer,1,1,100-round,"identical",true);
    }
    s.addMessage(1,2,1,102,"outgoing",true);
    s.addMessage(7,UINT32_MAX,2,100,"channel",true);
    assert(s.unreadDms()==800 && s.unreadChannels()==1);
    assert(s.dmList().size()<=20);
    const auto original=*PortduinoFS.files.at(path);
    HorizonStore boot;
    boot.setMyNode(1); boot.loadMessages();
    assert(boot.unreadTotal()==801 && !boot.dmUnreadIncomplete());
    HzArchivePage page;
    page.start();
    scan(boot, page);
    assert(page.rows.front().key==2 && page.rows.front().unread==2);
    for(unsigned peer=2;peer<42;++peer) {
        assert(boot.loadDmHistory(peer));
        auto &c=boot.dmConvo(peer);
        assert(c.unread==2);
        boot.markRead(c);
        assert(c.unread==0 && boot.unreadDms()==800-2*(peer-1));
        boot.markRead(c);
        assert(boot.dmList().size()<=20);
        if(peer==2) assert(*PortduinoFS.files.at(path)==original);
    }
    assert(boot.unreadTotal()==721);
    page.start();
    scan(boot, page);
    for(const auto &row:page.rows) assert(!row.unread);
    boot.markRead(boot.channelConvo(2));
    boot.addMessage(3,1,1,1,"new after read",true);
    HorizonStore again;
    again.setMyNode(1); again.loadMessages();
    assert(again.unreadDms()==721 && again.unreadChannels()==0);
    assert(again.loadDmHistory(3) && again.dmConvo(3).unread==1);
    again.markRead(again.dmConvo(3));
    assert(again.clearConvo(again.dmConvo(50)));
    assert(again.unreadDms()==718);
    again.addMessage(50,1,1,1,"after clear",true);
    HorizonStore finalBoot;
    finalBoot.setMyNode(1); finalBoot.loadMessages();
    assert(finalBoot.unreadTotal()==719);
    assert(finalBoot.loadDmHistory(50) && finalBoot.dmConvo(50).unread==1);
    assert(finalBoot.clearAllDms() && finalBoot.unreadTotal()==0);
}

static void testCursorFailures() {
    const char *read="/horizon.idx", *tmp="/horizon.idx.tmp";
    for (unsigned fault=0;fault<5;++fault) {
        PortduinoFS.reset();
        HorizonStore s;
        s.setMyNode(1);
        s.addMessage(2,1,0,1,"legacy",false);
        s.addMessage(2,1,0,2,"first",true);
        s.markRead(s.dmConvo(2));
        auto cursor=*PortduinoFS.files.at(read);
        s.addMessage(2,1,0,2,"first",true);
        auto source=*PortduinoFS.files.at(path);
        if (fault==0) PortduinoFS.failOpenWrites.insert(tmp);
        if (fault==1) PortduinoFS.failWriteAfter[tmp]=10;
        if (fault==2) PortduinoFS.failReadAfter[tmp]=8;
        if (fault==3) PortduinoFS.corruptOnRead.insert(tmp);
        if (fault==4) PortduinoFS.failRenames.insert(tmp);
        s.markRead(s.dmConvo(2));
        assert(s.messageSaveFailed() && s.unreadDms()==1);
        assert(cursor==*PortduinoFS.files.at(read) && source==*PortduinoFS.files.at(path));
        HorizonStore boot;
        boot.setMyNode(1); boot.loadMessages();
        assert(boot.unreadDms()==1 && boot.dmConvo(2).messages.size()==3);
        (*PortduinoFS.files.at(read))[5]^=1;
        HorizonStore bad;
        bad.setMyNode(1); bad.loadMessages();
        assert(bad.messageSaveFailed() && bad.unreadDms()==2 && bad.dmUnreadIncomplete());
        assert(!bad.rewriteMessages() && source==*PortduinoFS.files.at(path));
    }
    PortduinoFS.reset();
    HorizonStore s;
    s.setMyNode(1);
    s.addMessage(2,1,0,1,"old",true);
    s.addMessage(2,UINT32_MAX,2,1,"broadcast",true);
    s.markRead(s.dmConvo(2));
    assert(s.unreadChannels()==1);
    PortduinoFS.failRemoves.insert(read);
    assert(!s.clearConvo(s.dmConvo(2)));
    HorizonStore afterInterruptedFold;
    afterInterruptedFold.setMyNode(1); afterInterruptedFold.loadMessages();
    assert(afterInterruptedFold.dmConvo(2).messages.size()==1);
    assert(!afterInterruptedFold.unreadDms() && afterInterruptedFold.unreadChannels()==1);
    PortduinoFS.failRemoves.clear();
    assert(afterInterruptedFold.clearAll());
    afterInterruptedFold.addMessage(2,1,0,2,"new",true);
    HorizonStore clean;
    clean.setMyNode(1); clean.loadMessages();
    assert(clean.unreadTotal()==1 && !clean.messageSaveFailed());
}

static void testDeliveryJournal() {
    PortduinoFS.reset();
    HorizonStore s;
    s.setMyNode(1);
    s.addMessage(1,51,0,49,"timeout",false,kHzSendPending,80);
    assert(s.expireText(80) && !s.markTextDelivered(80,true));
    assert(s.dmConvo(51).messages.back().sendStatus==kHzSendUnknown);
    s.addMessage(1,2,0,50,"same",false,kHzSendPending,81);
    s.addMessage(1,2,0,50,"same",false,kHzSendPending,82);
    for (uint32_t peer=3;peer<34;++peer)
        s.addMessage(peer,1,0,peer+100,"unread",true);
    assert(!s.findDmConvo(2));
    const auto original=*PortduinoFS.files.at(path);
    assert(s.markTextDelivered(82,true) && s.markTextDelivered(81,false));
    assert(!s.markTextDelivered(81,true));
    assert(s.flushDeliveryUpdates() && *PortduinoFS.files.at(path)==original);
    HorizonStore boot;
    boot.setMyNode(1); boot.loadMessages();
    assert(boot.loadDmHistory(2));
    auto &c=boot.dmConvo(2);
    assert(c.messages.size()==2 && c.messages[0].sendStatus==kHzSendFailed && c.messages[1].sendStatus==kHzSendOk);
    assert(boot.unreadDms()==31);
    assert(boot.rewriteMessages());
    assert(!PortduinoFS.exists("/horizon.idx"));
    HorizonStore again;
    again.setMyNode(1); again.loadMessages();
    assert(again.loadDmHistory(2));
    assert(again.dmConvo(2).messages[0].sendStatus==kHzSendFailed);
    assert(again.dmConvo(2).messages[1].sendStatus==kHzSendOk);
    again.addMessage(1,50,0,100,"ack after delete",false,kHzSendPending,99);
    assert(again.clearConvo(again.dmConvo(2)));
    assert(again.markTextDelivered(99,true));
    assert(again.loadDmHistory(51) && again.dmConvo(51).messages.back().sendStatus==kHzSendUnknown);
    PortduinoFS.failRenames.insert("/horizon.idx.tmp");
    assert(!again.flushDeliveryUpdates() && again.messageSaveFailed());
    PortduinoFS.failRenames.clear();
    assert(again.flushDeliveryUpdates());
    HorizonStore finalBoot;
    finalBoot.setMyNode(1); finalBoot.loadMessages();
    assert(finalBoot.loadDmHistory(50) && finalBoot.dmConvo(50).messages[0].sendStatus==kHzSendOk);
    auto &raw=*PortduinoFS.files.at(path);
    raw.back()^=1;
    HorizonStore altered;
    altered.setMyNode(1); altered.loadMessages();
    assert(altered.messageSaveFailed() && !altered.rewriteMessages());
}
static void testJournalLimit() {
    PortduinoFS.reset();
    HorizonStore s;
    s.setMyNode(1);
    for (unsigned i=1;i<=35;++i) {
        s.addMessage(1,2,0,i,"mixed",false,kHzSendPending,i);
        assert(s.markTextDelivered(i,i%2==0));
    }
    assert(s.flushDeliveryUpdates());
    HorizonStore restarted;
    restarted.setMyNode(1); restarted.loadMessages();
    assert(!restarted.messageSaveFailed());
    const auto &v=restarted.dmConvo(2).messages;
    assert(v.size()==35);
    for(unsigned i=0;i<35;++i)
        assert(v[i].sendStatus==(i%2==0?kHzSendFailed:kHzSendOk));
    restarted.addMessage(2,1,0,66,"first",true);
    restarted.markRead(restarted.dmConvo(2));
    restarted.addMessage(2,1,0,66,"next",true);
    PortduinoFS.failRemoves.insert(path);
    assert(!restarted.clearAll());
    HorizonStore retained;
    retained.setMyNode(1); retained.loadMessages();
    assert(retained.unreadDms()==1);
    PortduinoFS.failRemoves.clear();
    PortduinoFS.failRemoves.insert("/horizon.idx");
    assert(!retained.clearAll());
    HorizonMessage test;
    assert(!retained.saveMessage(test));
    PortduinoFS.failRemoves.clear();
    assert(retained.clearAll() && retained.saveMessage(test));
}

static void testLocalPaymentNotice() {
    PortduinoFS.reset();
    HorizonStore s;
    s.setMyNode(1);
    s.addMessage(2,1,0,50,"credit",true,kHzWalletNotice);
    s.addMessage(1,2,0,51,"debit",false,kHzWalletNotice);
    s.addMessage(2,1,0,52,"credit",true); // same text from the peer, never a local notice
    HorizonStore boot;
    boot.setMyNode(1); boot.loadMessages();
    auto &c=boot.dmConvo(2);
    assert(c.unread==2 && c.messages.size()==3);
    assert(c.messages[0].sendStatus==kHzWalletNotice && !c.messages[0].outgoing);
    assert(c.messages[1].sendStatus==kHzWalletNotice && c.messages[1].outgoing);
    assert(c.messages[2].sendStatus==kHzSendOk);
    boot.markRead(c);
    assert(boot.rewriteMessages());
    HorizonStore again;
    again.setMyNode(1); again.loadMessages();
    const auto &dm=again.dmConvo(2);
    assert(dm.unread==0 && dm.messages.size()==3);
    assert(dm.messages[0].sendStatus==kHzWalletNotice && dm.messages[1].sendStatus==kHzWalletNotice);
    assert(dm.messages[2].sendStatus==kHzSendOk);
}

int main() {
    testLocalPaymentNotice();
    testJournalLimit();
    testDeliveryJournal();
    testCursorFailures();
    testPersistentUnread();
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
    assert(!restarted.dmUnreadIncomplete() && restarted.unreadDms()==400);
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
