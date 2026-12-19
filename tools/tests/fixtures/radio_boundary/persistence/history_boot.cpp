#include "PortduinoFS.h"
#include "horizon/HorizonStore.h"
#include <cassert>
#include <chrono>
#include <cstdio>
fs::FS PortduinoFS;
static void compareReplay() {
    PortduinoFS.reset();
    HorizonStore seed;
    seed.setMyNode(1);
    for(unsigned i=0;i<1207;++i) {
        const auto t = i%113==0 && i>=113 ? i-100 : i/2;
        seed.addMessage(2, i%3 ? 1 : UINT32_MAX,0,t,std::string(1+i%233,'a'+i%26).c_str(),false);
    }
    const auto original=*PortduinoFS.files.at("/horizon.msg");
    for(size_t limit : {size_t(1023),size_t(1024),size_t(1025),original.size()-1,original.size()}) {
        PortduinoFS.failReadAfter["/horizon.msg"]=limit;
        HorizonStore fast, reference;
        fast.setMyNode(1); reference.setMyNode(1);
        reference.dmConvo(555); // retain original merge path
        fast.loadMessages(); reference.loadMessages();
        assert(fast.messageSaveFailed()==(limit!=original.size()));
        for(int ch=0;ch<2;ch++) {
            auto &a=ch ? fast.channelConvo(0) : fast.dmConvo(2);
            auto &b=ch ? reference.channelConvo(0) : reference.dmConvo(2);
            assert(!a.restoreHead && a.messages.size()==b.messages.size() && a.lastActivity==b.lastActivity);
            for(size_t j=0;j<a.messages.size();j++) {
                const auto &x=a.messages[j], &y=b.messages[j];
                assert(x.archiveOffset==y.archiveOffset && x.text==y.text && x.time==y.time);
            }
        }
        if(limit!=original.size()) assert(!fast.rewriteMessages());
        assert(*PortduinoFS.files.at("/horizon.msg")==original);
    }
}
int main() {
    compareReplay();
    for (unsigned count : {0u, 600u, 12000u}) {
        PortduinoFS.reset();
        HorizonStore seed;
        seed.setMyNode(1);
        for (unsigned i=0; i<count; ++i)
            seed.addMessage(2,1,0,i,std::string(48,'a').c_str(),false);
        const size_t bytes=count*65;
        File::readCalls=File::replacements=0;
        HorizonStore boot;
        boot.setMyNode(1);
        const auto start=std::chrono::steady_clock::now();
        boot.loadMessages();
        const auto us=std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now()-start).count();
        std::printf("boot records=%u bytes=%zu readCalls=%zu host_us=%lld\n",count,bytes,File::readCalls,(long long)us);
        assert(File::readCalls==(bytes+1023)/1024);
        assert(!boot.messageSaveFailed() && !File::replacements);
        if (count) {
            const auto &v=boot.findDmConvo(2)->messages;
            assert(v.size()==60 && v.front().time==count-60 && v.back().time==count-1);
        }
    }
    PortduinoFS.reset();
    HorizonStore dir;
    File::replacements=0;
    for (unsigned node=1;node<=4;++node) {
        const unsigned repeats[]={0,8,2,12,20};
        for (unsigned i=0;i<repeats[node];++i)
            dir.upsertDossierStable(node,"Peer","rank.a","group.a",i,true);
    }
    assert(File::replacements==0);
    assert(dir.flushRestoredDossiers() && File::replacements==1);
    for (unsigned node=1;node<=4;++node)
        dir.upsertDossierStable(node,"Peer","rank.a","group.a",50,true);
    assert(dir.flushRestoredDossiers() && File::replacements==1);
    std::printf("dossier replacements=%zu\n",File::replacements);
    dir.upsertDossierStable(1,"New","rank.a","group.a",25,true);
    dir.upsertDossierStable(1,"New","rank.a","group.a",26,true);
    PortduinoFS.failRenames.insert("/horizon.dos.tmp");
    assert(!dir.flushRestoredDossiers() && File::replacements==1);
    HorizonStore saved;
    saved.loadDossier();
    assert(std::string(saved.findDossier(1)->callsign)=="Peer");
    PortduinoFS.failRenames.clear();
    assert(dir.flushRestoredDossiers() && File::replacements==2 && dir.findDossier(1)->updated==25);
    dir.upsertDossierStable(1,"New","rank.a","group.a",27);
    assert(File::replacements==3 && dir.findDossier(1)->updated==27);
}
