#include "horizon/HzContactDiscovery.h"
#include "horizon/IHzRadioRx.h"
#include "horizon/HzWalletRetry.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <set>
#include <string>
#include <vector>

constexpr unsigned c_max_channels=8;
constexpr int meshtastic_Channel_Role_DISABLED=0;
#define HZ_NO_LINK "no link"
uint32_t t=0;
uint32_t millis(){return t;}
struct Channel {bool has_settings=true; int role=1;};
struct HorizonConfig {
    uint8_t generalCh=2;
    const char *callsign="Alice";
    static HorizonConfig &instance(){static HorizonConfig cfg;return cfg;}
};
struct HorizonProfileRuntime {
    static std::string characterRankKey(){return "rank.1";}
    static std::string characterGroupKey(){return "group.1";}
};
struct Radio {
    bool accept=true;
    unsigned sends=0;
    std::vector<uint8_t> data;
    bool broadcastPrivatePayload(uint8_t ch,uint8_t hops,const uint8_t *p,size_t n) {
        assert(ch==2 && hops==3 && n<=233);
        ++sends;
        data.assign(p,p+n);
        return accept;
    }
};
struct Store {
    uint32_t peer=0;
    std::string call;
    unsigned writes=0;
    void upsertDossierStable(uint32_t from,const char *name,const char *rank,const char *group,uint32_t now,bool restored){
        assert(!restored && now==123 && !strcmp(rank,"rank.1") && !strcmp(group,"group.1"));
        peer=from;call=name;++writes;
    }
};
struct HorizonView {
    Radio radio,*radioTx=&radio;
    uint32_t ownNode=7;
    bool connected=true, known=true, nodesDirty=false, gotLoRa=false;
    Channel channel;
    struct {uint8_t hop_limit=0; bool tx_enabled=true; int region=1;} lora;
    Store store;
    HzContactDiscovery contactDiscovery;
    uint32_t nearby=2;
    uint32_t onlineCount() const {return nearby;}
    bool radioConnected() const {return connected && ownNode;}
    const Channel *radioChannel(uint8_t) const {return known?&channel:nullptr;}
    uint32_t getActTime() const {return 123;}
    HzNodeWriteResult onRadioNode(const HzRxNodeUpdate &e){
        assert(e.node==store.peer && e.onlyIfMissing && e.mode==HzNodeUpdateMode::NoUserSnapshot && e.channel==2);
        return HzNodeWriteResult::Inserted;
    }
    bool contactChannelReady(uint8_t ch) const;
    bool sendContactFrame(uint8_t ch,bool request);
    const char *requestContactRefresh();
    bool handleContactDiscovery(const HzRxPrivatePayload &p);
    void contactDiscoveryTick(uint32_t nowMs);
    void recordLiveContact(uint32_t from,uint8_t channel,const HzDossierIdentity::Beacon &beacon);
};
// @METHODS@
int main(){
    auto &cfg=HorizonConfig::instance();
    HorizonView a,b;
    b.ownNode=42;
    a.connected=false;
    assert(a.requestContactRefresh() && !a.radio.sends);
    a.connected=true;
    a.known=false;
    assert(a.requestContactRefresh() && !a.radio.sends);
    a.known=true;a.channel.role=0;
    assert(a.requestContactRefresh() && !a.radio.sends);
    a.channel.role=1;
    a.gotLoRa=true;a.lora.tx_enabled=false;
    assert(a.requestContactRefresh() && !a.radio.sends);
    a.lora.tx_enabled=true;a.lora.region=0;
    assert(a.requestContactRefresh() && !a.radio.sends);
    a.lora.region=1;
    cfg.generalCh=8;assert(a.requestContactRefresh() && !a.radio.sends);cfg.generalCh=2;
    t=UINT32_MAX-900;
    HzWallet::queuePressure().observe(t,0,8);
    assert(a.requestContactRefresh() && !a.radio.sends);
    HzWallet::queuePressure().observe(t,6,8);
    assert(!a.requestContactRefresh() && a.radio.sends==1);
    auto bytes=a.radio.data;
    const auto query=[&](HorizonView &v,uint32_t from,uint32_t to,uint32_t ch){
        return v.handleContactDiscovery({from,to,ch,bytes.data(),bytes.size(),false});
    };
    assert(!b.handleContactDiscovery({1,UINT32_MAX,2,nullptr,0,false}));
    query(b,7,42,2);query(b,42,UINT32_MAX,2);query(b,0,UINT32_MAX,2);query(b,7,UINT32_MAX,1);
    query(b,UINT32_MAX,UINT32_MAX,2);query(b,7,UINT32_MAX,258);
    auto original=bytes;
    bytes.back()=0;query(b,7,UINT32_MAX,2);
    bytes=original;bytes[4]=99;query(b,7,UINT32_MAX,2);
    bytes=original;bytes.resize(7);query(b,7,UINT32_MAX,2);
    bytes=original;bytes.resize(240,'A');query(b,7,UINT32_MAX,2);
    assert(!b.nodesDirty && !b.store.writes && !b.contactDiscovery.active());
    bytes=original;
    assert(query(b,7,UINT32_MAX,2) && b.nodesDirty && b.store.call=="Alice");
    cfg.callsign="Beta";
    const auto start=t;
    for(unsigned i=0;i<30;++i) {
        assert(query(b,7,UINT32_MAX,2));
        assert(a.requestContactRefresh());
    }
    assert(a.radio.sends==1 && !b.radio.sends);
    // A reply sent before a third device started its search is lost to it.
    // C must still get one reply. Repeated C requests share the same slot.
    {
        HorizonView responder, c;
        responder.ownNode=42;c.ownNode=33;
        query(responder,7,UINT32_MAX,2);
        unsigned first=0;
        for(;first<=15000;first+=50){
            t=start+first;responder.contactDiscoveryTick(t);
            if(responder.radio.sends)break;
        }
        assert(responder.radio.sends==1);
        t=start+16000;
        assert(!c.requestContactRefresh());
        bytes=c.radio.data;
        for(int i=0;i<20;++i) query(responder,33,UINT32_MAX,2);
        for(unsigned ms=16000;ms<52000;ms+=50){
            t=start+ms;responder.contactDiscoveryTick(t);
            if(ms<first+20000) assert(responder.radio.sends==1);
        }
        assert(responder.radio.sends==2);
        bytes=responder.radio.data;
        assert(query(c,42,UINT32_MAX,2) && c.nodesDirty && c.store.peer==42);
        t=start;bytes=original;
    }
    for(unsigned ms=0;ms<25000;ms+=50){
        t=start+ms;b.contactDiscoveryTick(t);
        if(ms<1000)assert(!b.radio.sends);
    }
    assert(b.radio.sends==1);
    bytes=b.radio.data;
    HorizonView observer;observer.ownNode=33;
    query(observer,42,UINT32_MAX,2);
    assert(!observer.nodesDirty && !observer.contactDiscovery.active());
    assert(query(a,42,UINT32_MAX,2) && a.nodesDirty && a.store.call=="Beta" && a.store.peer==42);
    t=start+30000;
    a.contactDiscoveryTick(t);b.contactDiscoveryTick(t);
    assert(!a.contactDiscovery.cooling(t));
    assert(a.radio.sends==1 && b.radio.sends==1);
    t=start+165000;
    a.contactDiscoveryTick(t);
    assert(!a.contactDiscovery.active());
    a.nodesDirty=false;
    query(a,42,UINT32_MAX,2);
    assert(!a.nodesDirty);
    a.radio.accept=false;
    assert(a.requestContactRefresh() && a.radio.sends==2);
    t+=30000;
    a.radio.accept=true;
    assert(!a.requestContactRefresh() && a.radio.sends==3);
    bytes=a.radio.data;
    // A changed general channel, a disconnect or a regular announcement cancels the queued response.
    for(int i=0;i<4;++i){
        HorizonView peer;peer.ownNode=44;
        query(peer,7,UINT32_MAX,2);
        if(!i)cfg.generalCh=3;
        if(i==1)peer.connected=false;
        if(i==2)peer.contactDiscovery.covered();
        if(i==3){peer.gotLoRa=true;peer.lora.tx_enabled=false;}
        for(unsigned ms=0;ms<22000;ms+=50)peer.contactDiscoveryTick(t+ms);
        assert(!peer.radio.sends);
        cfg.generalCh=2;
    }
    HorizonView congested;congested.ownNode=45;
    query(congested,7,UINT32_MAX,2);
    for(unsigned ms=0;ms<=22000;ms+=50){
        HzWallet::queuePressure().observe(t+ms,0,8);
        congested.contactDiscoveryTick(t+ms);
    }
    HzWallet::queuePressure().observe(t+22500,8,8);
    congested.contactDiscoveryTick(t+23000);
    assert(!congested.radio.sends);
    std::set<unsigned> slots;
    t+=30000;
    assert(!a.requestContactRefresh());
    bytes=a.radio.data;
    for(unsigned peer=100;peer<164;++peer){
        HorizonView v;v.ownNode=peer;v.nearby=64;
        query(v,7,UINT32_MAX,2);
        for(unsigned ms=0;ms<156000;ms+=50){
            v.contactDiscoveryTick(t+ms);
            if(v.radio.sends){slots.insert(ms/1000);assert(a.contactDiscovery.listening(t+ms,2));break;}
        }
        assert(v.radio.sends==1);
    }
    std::fprintf(stderr,"64 peers, distinct 1s reply slots: %zu\n",slots.size());
    assert(slots.size()>=40 && *slots.rbegin()>=100);
}
