"""Compile the pinned MeshPacketQueue with host packet stubs. No radio or flash I/O."""
import argparse
import hashlib
from pathlib import Path
import re
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[2]
FILES = {
    "MeshPacketQueue.cpp": "8301f35fed31a0034808fa9152113dd3d5b38998e50c1b1c7b277fc8fdcc595a",
    "MeshPacketQueue.h": "5c5e339d51cd059e29f782950821e8b6ebffa1d9842ed5364cc86accd187835a",
}

STUB = r"""
#pragma once
#include <cstdint>
#include <cstddef>
using NodeNum = uint32_t;
using PacketId = uint32_t;
constexpr int meshtastic_MeshPacket_decoded_tag=1, meshtastic_PortNum_ROUTING_APP=5,
    meshtastic_PortNum_TEXT_MESSAGE_APP=1, meshtastic_PortNum_ADMIN_APP=6;
struct meshtastic_MeshPacket {
    uint32_t id, priority, from=11, tx_after=0, hop_limit=0;
    bool want_ack=false;
    int which_payload_variant=1;
    struct {int portnum=0, request_id=0; bool want_response=false;} decoded{};
};
inline bool isFromUs(const meshtastic_MeshPacket *p) {return p->from==11;}
inline uint32_t getFrom(const meshtastic_MeshPacket *p) {return p->from;}
namespace Time {inline uint32_t getMillis(){return 100;}}
namespace Throttle {inline bool deadlinePassedAt(uint32_t now,uint32_t t){return int32_t(now-t)>=0;}}
inline struct Pool {void release(meshtastic_MeshPacket*){}} packetPool;
#define LOG_WARN(...) ((void)0)
"""

MAIN = r"""
#include "MeshPacketQueue.h"
#include "horizon/HzWalletFlight.h"
#include <cassert>
#include <cstdio>
void fixPriority(meshtastic_MeshPacket *);
using namespace HzWallet;

int main() {
    for (auto kind : {Message::ProbeReply, Message::ProbeWithCommentReply}) {
        for (bool full : {false, true}) {
            MeshPacketQueue q(full ? 7 : 16);
            auto priority=[](Message type) {
                return Flights::finishing(type) ? meshtastic_MeshPacket_Priority_HIGH
                                                : meshtastic_MeshPacket_Priority_RELIABLE;
            };
            using Packet=meshtastic_MeshPacket;
            Packet ack{1,0}, chat{2,0}, receipt{3,priority(Message::Receipt)},
                   reply{4,priority(kind)}, incoming{5,meshtastic_MeshPacket_Priority_RELIABLE,33},
                   later{6,priority(Message::FinalAck)}, idle{7,meshtastic_MeshPacket_Priority_BACKGROUND},
                   other{8,meshtastic_MeshPacket_Priority_RELIABLE};
            ack.decoded.portnum=meshtastic_PortNum_ROUTING_APP;
            chat.decoded.portnum=meshtastic_PortNum_TEXT_MESSAGE_APP;
            fixPriority(&ack);
            fixPriority(&chat);
            for(auto *p : {&idle,&other,&incoming,&chat,&receipt,&reply,&later,&ack})
                assert(q.enqueue(p));
            for(auto *p : {&ack,&chat,&receipt,&reply,&later,&incoming,&other})
                assert(q.dequeue()==p);
            if(!full) assert(q.dequeue()==&idle);
            assert(q.empty());
            std::printf("type=%u full=%d · queue order OK\n",unsigned(kind),int(full));
        }
    }
}
"""


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("mesh", type=Path, help="Meshtastic 8e6a88d src/mesh directory")
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as folder:
        work = Path(folder)
        for name, digest in FILES.items():
            data = (args.mesh / name).read_bytes().replace(b"\r\n", b"\n")
            if hashlib.sha256(data).hexdigest() != digest:
                raise SystemExit(f"Unexpected source version: {name}")
            (work / name).write_bytes(data)
        header = (ROOT / "lib/mesh/generated/meshtastic/mesh.pb.h").read_text(encoding="utf-8")
        priorities = re.findall(r"(meshtastic_MeshPacket_Priority_[A-Z_]+) = (\d+)", header)
        (work / "MeshTypes.h").write_text(STUB + "".join(
            f"constexpr uint32_t {key}={value};\n" for key, value in priorities))
        for name in ("NodeDB", "Throttle", "UptimeClock", "configuration"):
            (work / (name + ".h")).touch()
        (work / "main.cpp").write_text(MAIN, encoding="utf-8")
        subprocess.run(["g++", "-std=c++17", "-I", str(ROOT/"src"), "main.cpp",
                        "MeshPacketQueue.cpp", "-o", "probe"], cwd=work, check=True)
        subprocess.run([str(work / "probe")], check=True)


if __name__ == "__main__":
    main()
