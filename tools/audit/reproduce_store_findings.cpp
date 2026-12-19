// Audit reproducer: assertions confirm defects, NOT desired regression behavior.
// Uses actual HorizonStore and the existing in-memory FS double; no ESP32/flash.
#include "PortduinoFS.h"
#include "horizon/HorizonStore.h"
#include <cassert>
#include <cstdio>
fs::FS PortduinoFS;
int main() {
    {
        HorizonStore s; s.setMyNode(1);
        for (uint32_t n=2;n<130;++n)
            s.addMessage(n,1,0,n,"unread",true,0,0,false);
        assert(s.dmList().size()==HorizonStore::kMaxDmConvos);
        assert(s.dmUnreadIncomplete());
        std::puts("FIXED: unread RAM conversations remain capped at 20");
    }
    PortduinoFS.files.clear();
    {
        HorizonStore s; s.setMyNode(1);
        s.addMessage(2,1,0,10,"must survive",false);
        auto before=*PortduinoFS.files.at("/horizon.msg");
        PortduinoFS.failWriteAfter["/horizon.msg.tmp"]=3;
        assert(!s.rewriteMessages());
        assert(*PortduinoFS.files.at("/horizon.msg")==before);
        assert(before.size()>3);
        std::puts("FIXED: short rewrite preserves original history");
    }
    PortduinoFS.files.clear(); PortduinoFS.failWriteAfter.clear();
    {
        HorizonStore s; s.setMyNode(1);
        s.addMessage(1,2,0,10,"awaiting ACK",false,kHzSendPending,123);
        HorizonStore reloaded; reloaded.setMyNode(1); reloaded.loadMessages();
        auto c=reloaded.findDmConvo(2);
        assert(c && c->messages.size()==1 && c->messages[0].sendStatus==kHzSendUnknown);
        std::puts("FIXED: pending message becomes UNKNOWN after restart without ACK");
    }
    PortduinoFS.files.clear();
    {
        HorizonStore s; s.setMyNode(1);
        for(uint32_t n=2;n<23;++n)
            s.addMessage(n,1,0,n,"read conversation",false);
        assert(!s.findDmConvo(2));
        s.rewriteMessages();
        HorizonStore reloaded; reloaded.setMyNode(1);reloaded.loadMessages();
        assert(reloaded.loadDmHistory(2));
        assert(reloaded.findDmConvo(2));
        std::puts("FIXED: evicted read conversation survives rewrite and reopens from archive");
    }
}
