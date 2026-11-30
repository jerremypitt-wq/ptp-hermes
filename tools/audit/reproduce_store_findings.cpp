// Audit reproducer: assertions confirm defects, NOT desired regression behavior.
// Uses actual GermesStore and the existing in-memory FS double; no ESP32/flash.
#include "PortduinoFS.h"
#include "germes/GermesStore.h"
#include <cassert>
#include <cstdio>
fs::FS PortduinoFS;
int main() {
    {
        GermesStore s; s.setMyNode(1);
        for (uint32_t n=2;n<130;++n)
            s.addMessage(n,1,0,n,"unread",true,0,0,false);
        assert(s.dmList().size()==GermesStore::kMaxDmConvos);
        assert(s.dmUnreadIncomplete());
        std::puts("FIXED: unread RAM conversations remain capped at 20");
    }
    PortduinoFS.files.clear();
    {
        GermesStore s; s.setMyNode(1);
        s.addMessage(2,1,0,10,"must survive",false);
        auto before=*PortduinoFS.files.at("/germes.msg");
        PortduinoFS.failWriteAfter["/germes.msg.tmp"]=3;
        assert(!s.rewriteMessages());
        assert(*PortduinoFS.files.at("/germes.msg")==before);
        assert(before.size()>3);
        std::puts("FIXED: short rewrite preserves original history");
    }
    PortduinoFS.files.clear(); PortduinoFS.failWriteAfter.clear();
    {
        GermesStore s; s.setMyNode(1);
        s.addMessage(1,2,0,10,"awaiting ACK",false,kHzSendPending,123);
        GermesStore reloaded; reloaded.setMyNode(1); reloaded.loadMessages();
        auto c=reloaded.findDmConvo(2);
        assert(c && c->messages.size()==1 && c->messages[0].sendStatus==kHzSendUnknown);
        std::puts("FIXED: pending message becomes UNKNOWN after restart without ACK");
    }
    PortduinoFS.files.clear();
    {
        GermesStore s; s.setMyNode(1);
        for(uint32_t n=2;n<23;++n)
            s.addMessage(n,1,0,n,"read conversation",false);
        assert(!s.findDmConvo(2));
        s.rewriteMessages();
        GermesStore reloaded; reloaded.setMyNode(1);reloaded.loadMessages();
        assert(reloaded.loadDmHistory(2));
        assert(reloaded.findDmConvo(2));
        std::puts("FIXED: evicted read conversation survives rewrite and reopens from archive");
    }
}
