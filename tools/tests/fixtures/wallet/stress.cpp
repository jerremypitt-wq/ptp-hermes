#include "horizon/HzWalletProtocol.h"
#include "horizon/HzWalletRetry.h"
#include <cassert>
using namespace HzWallet;

struct Memory : DurableState {
    State state;
    explicit Memory(uint32_t owner) {
        state.owner=owner;
        state.balance=500;
        state.entries.resize(64);
    }
    Write commit(const State &next) noexcept override {
        state=next;
        return Write::Durable;
    }
};

static void transfer(Memory &a, Memory &b, uint8_t sequence) {
    Ledger sender(a), receiver(b);
    assert(sender.load(a.state) && receiver.load(b.state));
    Protocol s(sender), r(receiver);
    const auto from=a.state.owner, to=b.state.owner;
    const auto before=a.state.balance, other=b.state.balance;
    TxId id{}; id.bytes[0]=sequence;
    assert(sender.prepareOutgoing(id,to,5,{},true)==Result::Ok);
    ProtocolReply reply{};
    WirePacket probe{Message::Probe,id,from,to,0,kLegacyEconomy,{}};
    assert(r.receive(probe,from,to,reply)==ProtocolResult::Handled);
    assert(matchesProbeReply(reply.packet,id,to,from,to,false));
    assert(sender.confirmProbe(id)==Result::Ok);
    WirePacket frame{};
    size_t cursor=0;
    assert(s.nextRetryPacket(cursor,from,frame) && frame.type==Message::Prepare);
    // Duplicate PREPARE, drop the first READY, reload durable state.
    assert(r.receive(frame,from,to,reply)==ProtocolResult::Handled);
    assert(receiver.load(b.state));
    assert(r.receive(frame,from,to,reply)==ProtocolResult::Handled);
    frame=reply.packet;
    assert(frame.type==Message::Ready && s.receive(frame,to,from,reply)==ProtocolResult::Handled);
    // Ambiguous COMMIT. A stale REJECT must not release this reservation.
    assert(sender.load(a.state));
    WirePacket reject{Message::Reject,id,to,from,5,kLegacyEconomy,{}};
    assert(s.receive(reject,to,from,reply)==ProtocolResult::LedgerRejected);
    assert(sender.reserved()==5);
    assert(s.nextRetryPacket(cursor,from,frame) && frame.type==Message::StatusQuery);
    assert(r.receive(frame,from,to,reply)==ProtocolResult::Handled);
    frame=reply.packet;
    assert(s.receive(frame,to,from,reply)==ProtocolResult::Handled);
    frame=reply.packet;
    assert(frame.type==Message::Commit);
    for(int i=0;i<4;i++) {
        assert(r.receive(frame,from,to,reply)==ProtocolResult::Handled);
        assert(receiver.load(b.state) && b.state.balance==other+5);
    }
    frame=reply.packet;
    assert(frame.type==Message::Receipt);
    for(int i=0;i<4;i++) {
        assert(s.receive(frame,to,from,reply)==ProtocolResult::Handled);
        assert(sender.load(a.state) && a.state.balance==before-5);
    }
    frame=reply.packet;
    assert(frame.type==Message::FinalAck);
    // Drop FINAL_ACK. Reordered READY must finish the exchange in one frame.
    WirePacket late{Message::Ready,id,to,from,5,kLegacyEconomy,{}};
    assert(s.receive(late,to,from,reply)==ProtocolResult::Handled);
    assert(reply.send && reply.packet.type==Message::FinalAck);
    frame=reply.packet;
    assert(r.receive(frame,from,to,reply)==ProtocolResult::NoResponse && !reply.send);
    assert(!s.nextRetryPacket(cursor,from,frame) && !r.nextRetryPacket(cursor,to,frame));
    assert(!sender.reserved() && !a.state.hasPendingTransfers() && !b.state.hasPendingTransfers());
    assert(a.state.balance+b.state.balance==1000);
}
// Both endpoints prepare before receiving anything. Replay one direction
// across every durable boundary while the opposite reservation is still live.
static void duplex() {
    Memory a(101), b(202);
    Ledger left(a), right(b);
    Protocol l(left), r(right);
    for(unsigned i=0;i<20;i++) {
        assert(left.load(a.state) && right.load(b.state));
        TxId x{}, y{};
        x.bytes[0]=2*i+1; y.bytes[0]=2*i+2;
        assert(left.prepareOutgoing(x,202,5)==Result::Ok);
        assert(right.prepareOutgoing(y,101,7)==Result::Ok);
        WirePacket lr{},rl{};
        size_t cursor=0;
        assert(l.nextRetryPacket(cursor,101,lr) && r.nextRetryPacket(cursor,202,rl));
        for(auto phase : {Message::Prepare,Message::Ready,Message::Commit,Message::Receipt,Message::FinalAck}) {
            assert(lr.type==phase && rl.type==phase);
            ProtocolReply back{},forth{};
            const auto expected=phase==Message::FinalAck ? ProtocolResult::NoResponse : ProtocolResult::Handled;
            assert(r.receive(lr,101,202,back)==expected);
            assert(right.load(b.state));
            if(phase!=Message::FinalAck) assert(r.receive(lr,101,202,back)==expected);
            assert(l.receive(rl,202,101,forth)==expected);
            assert(left.load(a.state) && right.load(b.state));
            lr=forth.packet; rl=back.packet;
        }
        assert(!left.reserved() && !right.reserved());
        assert(!a.state.hasPendingTransfers() && !b.state.hasPendingTransfers());
        assert(a.state.balance==500+2*(i+1) && b.state.balance==500-2*(i+1));
    }
}
int main() {
    duplex();
    Memory a(100),b(200);
    for(int i=1;i<=20;i++) {
        transfer(a,b,2*i-1);
        transfer(b,a,2*i);
    }
    assert(a.state.balance==500 && b.state.balance==500);
    RetryWindow w;
    WirePacket p{};
    p.type=Message::Prepare;
    p.id.bytes[0]=1;
    const uint32_t t=UINT32_MAX-1000;
    w.attempted(p,t,true);
    assert(!w.due(p,t+14999) && w.due(p,t+15000));
    w.attempted(p,t+15000,false);
    assert(!w.due(p,t+44999) && w.due(p,t+45000));
    p.type=Message::Commit;
    assert(w.due(p,t+15001));
    w.attempted(p,t+15001,true);
    p.type=Message::StatusQuery;
    assert(!w.due(p,t+15002));
    for(unsigned i=0;i<10000;i++) {
        w.attempted(p,i*120000u,false);
        assert(!w.due(p,i*120000u+4999) && w.due(p,i*120000u+120000));
    }
    p.receiver=100;
    assert(w.due(p,t));
    w.attempted(p,t,true);
    assert(!w.due(p,t+14999) && w.due(p,t+25000));
    p.receiver=101;
    assert(w.due(p,t+1));
    Memory c(300);
    Ledger ledger(c); assert(ledger.load(c.state));
    TxId x{},y{}; x.bytes[0]=10;y.bytes[0]=11;
    assert(ledger.prepareOutgoing(x,100,2)==Result::Ok);
    assert(ledger.prepareOutgoing(y,200,3)==Result::Ok);
    Protocol scheduler(ledger); size_t cursor=0;
    assert(scheduler.nextRetryPacket(cursor,300,p));
    w.attempted(p,123,true);
    cursor=0;
    assert(scheduler.nextRetryPacket(cursor,300,p,[&](const WirePacket &v){return w.due(v,124);}));
    assert(sameId(p.id,y));
    assert(ledger.reserved()==5);
}
