"""Host checks for the group-channel evidence filter and its UI integration."""
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[3]
HARNESS = r'''#include "horizon/HorizonGroupContacts.h"
#include <cassert>
#include <cstdint>
int main() {
    HorizonGroupContacts g;
    const uint8_t key[] = {1, 0, 3};
    const uint8_t other[] = {1, 0, 4};
    assert(!g.contains(100));
    g.configure(true, 1, "SQUAD", 123, key, sizeof(key));
    assert(!g.observe(100, 0, true));     // wrong channel
    assert(!g.observe(100, 1, false));    // ciphertext, not decoded
    assert(!g.observe(0, 1, true));        // invalid sender
    assert(!g.observe(UINT32_MAX, 1, true));
    assert(g.observe(100, 1, true));
    assert(!g.observe(100, 1, true) && g.contains(100));
    g.configure(true, 1, "SQUAD", 123, key, sizeof(key));
    assert(g.contains(100));              // identical config preserves evidence
    g.configure(true, 2, "SQUAD", 123, key, sizeof(key));
    assert(!g.contains(100) && !g.observe(100, 1, true));
    assert(g.observe(200, 2, true));
    g.configure(true, 2, "OTHER", 123, key, sizeof(key));
    assert(!g.contains(200));             // different name
    assert(g.observe(200, 2, true));
    g.configure(true, 2, "OTHER", 124, key, sizeof(key));
    assert(!g.contains(200));             // different ID
    assert(g.observe(200, 2, true));
    g.configure(true, 2, "OTHER", 124, other, sizeof(other));
    assert(!g.contains(200));             // binary key change, after NUL
    assert(g.observe(200, 2, true));
    g.remove(200);
    assert(!g.contains(200));
    assert(g.observe(200, 2, true));
    g.configure(false, 2, "OTHER", 124, other, sizeof(other));
    assert(!g.contains(200));
    g.configure(true, 2, "OTHER", 124, other, sizeof(other));
    assert(!g.contains(200));             // reconnect does not restore old peers
    // Invalid key length/pointer never becomes evidence for a partial config.
    g.observe(200, 2, true);
    g.configure(true, 2, "OTHER", 124, nullptr, 3);
    assert(!g.contains(200) && !g.observe(201, 2, true));
    g.configure(true, 2, "OTHER", 124, key, 33);
    assert(!g.observe(201, 2, true));
    // Empty secondary PSK inherits the primary key. Changing that key,
    // channel role or AEAD setting must invalidate earlier observations.
    g.configure(true, 2, "OTHER", 124, nullptr, 0, 2, false, key, sizeof(key));
    assert(g.observe(200, 2, true));
    g.configure(true, 2, "OTHER", 124, nullptr, 0, 2, false, other, sizeof(other));
    assert(!g.contains(200) && g.observe(200, 2, true));
    g.configure(true, 2, "OTHER", 124, nullptr, 0, 2, true, other, sizeof(other));
    assert(!g.contains(200) && g.observe(200, 2, true));
    g.configure(true, 2, "OTHER", 124, nullptr, 0, 1, true, nullptr, 0);
    assert(!g.contains(200) && g.observe(200, 2, true));
    g.configure(true, 2, "OTHER", 124, nullptr, 0, 2, false, nullptr, 1);
    assert(!g.contains(200) && !g.observe(200, 2, true));
    g.configure(true, 2, "OTHER", 124, nullptr, 0);
    for (uint32_t i = 1; i <= 250; ++i) assert(g.observe(i, 2, true));
    assert(!g.observe(251, 2, true) && g.contains(250));
    g.remove(100);
    assert(g.observe(251, 2, true) && !g.contains(100));
    g.clear();
    assert(!g.contains(1) && !g.observe(1, 2, true));
}
'''

# Compile the actual receive/configuration methods with small Meshtastic doubles.
# This tests their behavior, not just the presence of calls in source text.
INTEGRATION_PRELUDE = r'''#include "horizon/HorizonTimeSync.h"
#include "horizon/HorizonGroupContacts.h"
#include "horizon/HzWalletPresence.h"
#include "horizon/HzDossierBeaconGate.h"
#include "horizon/HzContactDiscovery.h"
#include "horizon/HzWalletKeyExchange.h"
#include <cassert>
#include <cstdint>
#include <cstring>
#define ILOG_INFO(...) ((void)0)
#define meshtastic_MeshPacket_decoded_tag 4
#define meshtastic_MeshPacket_encrypted_tag 5
#define meshtastic_MeshPacket_pki_encrypted_tag 17
#define meshtastic_ChannelSettings_use_aead_tag 8
constexpr int c_max_channels = 8;
enum Role { meshtastic_Channel_Role_DISABLED, meshtastic_Channel_Role_PRIMARY, meshtastic_Channel_Role_SECONDARY };
using meshtastic_PortNum = int;
constexpr int meshtastic_PortNum_UNKNOWN_APP = 0, meshtastic_PortNum_TEXT_MESSAGE_APP = 1,
    meshtastic_PortNum_RANGE_TEST_APP = 2, meshtastic_PortNum_POSITION_APP = 3, meshtastic_PortNum_NODEINFO_APP = 4,
    meshtastic_PortNum_ROUTING_APP = 5, meshtastic_PortNum_TRACEROUTE_APP = 6, meshtastic_PortNum_TELEMETRY_APP = 7,
    meshtastic_PortNum_NEIGHBORINFO_APP = 8, meshtastic_PortNum_ADMIN_APP = 9, meshtastic_PortNum_PRIVATE_APP = 256;
struct Key { size_t size = 0; uint8_t bytes[32] = {}; };
struct Settings { char name[12] = {}; uint32_t id = 0; Key psk; bool use_aead = false; };
struct meshtastic_Channel { int8_t index = 0; bool has_settings = true; Settings settings; Role role = meshtastic_Channel_Role_DISABLED; };
struct meshtastic_MeshPacket {
    uint32_t from = 0, to = 0, channel = 0, rx_time = 0;
    int which_payload_variant = 0, rx_rssi = 0; float rx_snr = 0;
    bool pki_encrypted = false;
    struct { int portnum = 0; struct { size_t size = 0; } payload; } decoded;
    struct { size_t size = 0; } encrypted;
};
struct HorizonChannelInfo { bool known = false, disabled = false, primary = false, hasKey = false; char name[12] = {}; size_t pskLen = 0; };
struct HorizonConfig {
    uint8_t groupCh = 1, generalCh = 0, announceCh = 2;
    static HorizonConfig &instance() { static HorizonConfig c; return c; }
};
struct MeshtasticView { void packetReceived(const meshtastic_MeshPacket &) {} };
struct Nodes {
    uint32_t lastRemoved = 0;
    bool removeNode(uint32_t node) { lastRemoved = node; return true; }
};
class HorizonView : public MeshtasticView {
public:
    uint8_t observedGeneralCh=UINT8_MAX;
    HorizonGroupContacts groupContacts;
    HzWallet::RecipientDirectory walletRecipients;
    struct { bool requested=false; } poiRefresh;
    std::vector<int> poiRx_;
    uint32_t lastReportedNode=0;
    void cancelNetworkProbe() {}
    void cancelRadioTools() {}
    void discardRadioCaches(bool networkChanged = true);
    uint32_t walletDiscoveryReplyAt=0, lastWalletDiscoveryMs=0;
    bool walletDiscoveryRequested=false, advertisedWallet=false;
    HzContactDiscovery contactDiscovery;
    HzDossierBeaconGate walletPresenceGate;
    meshtastic_Channel radioCh[c_max_channels] = {};
    bool radioChKnown[c_max_channels] = {};
    struct { HorizonChannelInfo channels[c_max_channels]; } store;
    Nodes nodeStore;
    Nodes *nodeWriter = &nodeStore;
    struct GmPacketEntry { uint32_t time = 0, from = 0, to = 0; uint8_t ch = 0; uint16_t port = 0, size = 0; int16_t rssi = 0; float snr = 0; };
    struct GmNodeStats { uint32_t node = 0; unsigned txt = 0, pos = 0, inf = 0, trc = 0, tel = 0, nbr = 0, sum = 0; };
    static constexpr size_t kPacketLogMax = 30, kStatsMaxNodes = 250;
    std::vector<GmPacketEntry> pktLog;
    std::vector<GmNodeStats> nodeStats_;
    uint32_t statsTotal_ = 0;
    bool connected = true, nodesDirty = false, channelsDirty = false, toolsDirty = false, timeStale = false;
    uint32_t ownNode = 42, clockPositionNode = 0;
    bool radioConnected() const { return connected && ownNode != 0; }
    uint32_t getActTime() const { return 0; }
    void setActTime(uint32_t) {}
    void persistTime() {}
    bool consumedPrivate_ = false;
    bool handleTimeSync(const meshtastic_MeshPacket &) { return false; }
    void notePacketTools(const meshtastic_MeshPacket &);
    void syncGroupContacts();
    void packetReceived(const meshtastic_MeshPacket &);
    void updateChannelConfig(const meshtastic_Channel &);
    void removeNode(uint32_t);
    void onRadioNodeRemoved(uint32_t);
    void notifyDisconnected(const char *);
};
'''

INTEGRATION_MAIN = r'''
int main() {
    HorizonView view;
    auto &cfg = HorizonConfig::instance();
    meshtastic_Channel primary, group;
    primary.index = 0; primary.role = meshtastic_Channel_Role_PRIMARY;
    primary.settings.psk.size = 1; primary.settings.psk.bytes[0] = 1;
    group.index = 1; group.role = meshtastic_Channel_Role_SECONDARY;
    std::strcpy(group.settings.name, "team");
    meshtastic_MeshPacket p;
    p.which_payload_variant = meshtastic_MeshPacket_decoded_tag;
    p.from = 101; p.to = 202; p.channel = 1;
    view.updateChannelConfig(group); // primary hasn't arrived; no inherited key yet
    view.packetReceived(p);
    assert(!view.groupContacts.contains(101));
    view.updateChannelConfig(primary);
    view.packetReceived(p);
    assert(view.groupContacts.contains(101));
    assert(!view.groupContacts.contains(202)); // recipient is not the sender
    p.from = 102; p.pki_encrypted = true; view.packetReceived(p);
    p.pki_encrypted = false; p.which_payload_variant = 5; view.packetReceived(p);
    p.which_payload_variant = meshtastic_MeshPacket_decoded_tag;
    p.channel = 2; view.packetReceived(p);
    p.channel = 1; p.from = 42; view.packetReceived(p);
    p.from = 0; view.packetReceived(p);
    p.from = UINT32_MAX; view.packetReceived(p);
    assert(!view.groupContacts.contains(102) && !view.groupContacts.contains(42));
    primary.settings.psk.bytes[0] = 2; view.updateChannelConfig(primary);
    assert(!view.groupContacts.contains(101)); // inherited key changed
    p.from = 101; view.packetReceived(p); assert(view.groupContacts.contains(101));
    view.walletDiscoveryReplyAt=98;
    primary.settings.use_aead=true; view.updateChannelConfig(primary);
    assert(!view.walletDiscoveryReplyAt);
    group.settings.use_aead = true; view.updateChannelConfig(group);
    assert(!view.groupContacts.contains(101));
    view.packetReceived(p); assert(view.groupContacts.contains(101));
    view.walletDiscoveryReplyAt=88;
    cfg.generalCh = 1; view.syncGroupContacts(); assert(!view.groupContacts.contains(101));
    assert(!view.walletDiscoveryReplyAt);
    view.walletDiscoveryReplyAt=98;
    view.updateChannelConfig(primary); assert(view.walletDiscoveryReplyAt==98);
    ++primary.settings.psk.bytes[0]; view.updateChannelConfig(primary);
    assert(!view.walletDiscoveryReplyAt); // inherited key
    cfg.generalCh = 0; view.syncGroupContacts(); assert(!view.groupContacts.contains(101));
    view.packetReceived(p); view.removeNode(101); assert(!view.groupContacts.contains(101));
    assert(view.nodeStore.lastRemoved == 101);
    view.packetReceived(p); assert(view.groupContacts.contains(101));
    group.role = meshtastic_Channel_Role_DISABLED; view.updateChannelConfig(group);
    assert(!view.groupContacts.contains(101));
    group.role = meshtastic_Channel_Role_SECONDARY; view.updateChannelConfig(group);
    assert(!view.groupContacts.contains(101));
    view.packetReceived(p); assert(view.groupContacts.contains(101));
    view.walletRecipients.observe(101, 2, 100);
    view.poiRefresh.requested=true;
    view.poiRx_.push_back(1);
    view.walletDiscoveryReplyAt=98;
    view.walletPresenceGate.request();
    view.walletPresenceGate.requestForNetwork();
    view.notifyDisconnected(""); view.connected = true;
    assert(!view.walletDiscoveryReplyAt && view.walletPresenceGate.pending());
    assert(!view.walletRecipients.contains(101, 2, 105));
    assert(!view.poiRefresh.requested && view.poiRx_.empty());
    view.packetReceived(p); assert(!view.groupContacts.contains(101));
    view.updateChannelConfig(primary); view.updateChannelConfig(group);
    assert(!view.groupContacts.contains(101));
    view.packetReceived(p); assert(view.groupContacts.contains(101));
    group.settings.psk.size = 33; view.updateChannelConfig(group);
    assert(!view.groupContacts.contains(101));
    view.packetReceived(p); assert(!view.groupContacts.contains(101));
    // Encrypted union content must not be interpreted as a decoded port or size.
    meshtastic_MeshPacket enc;
    enc.from = 555; enc.channel = 1; enc.which_payload_variant = meshtastic_MeshPacket_encrypted_tag;
    enc.decoded.portnum = meshtastic_PortNum_TEXT_MESSAGE_APP; enc.decoded.payload.size = 121;
    enc.encrypted.size = 7;
    view.packetReceived(enc);
    assert(view.pktLog.back().port == meshtastic_PortNum_UNKNOWN_APP && view.pktLog.back().size == 7);
    assert(view.nodeStats_.back().node == 555 && view.nodeStats_.back().txt == 0 && view.nodeStats_.back().sum == 1);
}
'''


class GroupContactsRuntime(unittest.TestCase):
    def test_evidence_and_capacity(self):
        compiler = shutil.which("g++")
        if not compiler:
            self.skipTest("g++ not installed")
        with tempfile.TemporaryDirectory(prefix="gm-group-") as directory:
            tmp = Path(directory)
            (tmp / "test.cpp").write_text(HARNESS, encoding="utf-8")
            result = subprocess.run(
                [compiler, "-std=c++17", "-Wall", "-Wextra", "-Werror", "-I", str(ROOT / "src"),
                 str(tmp / "test.cpp"), "-o", str(tmp / "test")], capture_output=True, text=True,
            )
            self.assertEqual(result.returncode, 0, result.stderr)
            run = subprocess.run([str(tmp / "test")], capture_output=True, text=True)
            self.assertEqual(run.returncode, 0, run.stderr)

    def test_real_packet_and_channel_methods_with_radio_doubles(self):
        compiler = shutil.which("g++")
        if not compiler:
            self.skipTest("g++ not installed")
        view = (ROOT / "src/horizon/HorizonView.cpp").read_text(encoding="utf-8")
        methods = []
        for start, end in (("void HorizonView::syncGroupContacts(", "void HorizonView::refreshGroupContacts"),
                           ("void HorizonView::packetReceived(", "#ifndef HORIZON_PACKET_LINK"),
                           ("void HorizonView::updateChannelConfig(", "void HorizonView::updateDeviceConfig"),
                           ("void HorizonView::discardRadioCaches(", "void HorizonView::notifyMessagesRestored"),
                           ("void HorizonView::notePacketTools(", "std::vector<HorizonView::GmNodeStats>")):
            methods.append(start + view.split(start, 1)[1].split(end, 1)[0])
        source = INTEGRATION_PRELUDE + "\n" + "\n".join(methods) + "\n" + INTEGRATION_MAIN
        with tempfile.TemporaryDirectory(prefix="gm-radio-") as directory:
            tmp = Path(directory)
            (tmp / "test.cpp").write_text(source, encoding="utf-8")
            result = subprocess.run([compiler, "-std=c++17", "-Wall", "-Wextra", "-Werror", "-I",
                                     str(ROOT / "src"), str(tmp / "test.cpp"), "-o", str(tmp / "test")],
                                    capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stderr)
            run = subprocess.run([str(tmp / "test")], capture_output=True, text=True)
            self.assertEqual(run.returncode, 0, run.stderr)

    def test_integration_filters_packets_and_refreshes_contacts(self):
        view = (ROOT / "src/horizon/HorizonView.cpp").read_text(encoding="utf-8")
        chat = (ROOT / "src/horizon/HorizonChatUI.cpp").read_text(encoding="utf-8")
        ui = (ROOT / "src/horizon/HorizonUI.cpp").read_text(encoding="utf-8")
        packet = view.split("void HorizonView::packetReceived(", 1)[1].split("void HorizonView::removeNode", 1)[0]
        self.assertIn("syncGroupContacts()", packet)
        self.assertIn("meshtastic_MeshPacket_decoded_tag", packet)
        self.assertIn("p.pki_encrypted", packet)
        self.assertIn("p.from != ownNode", packet)
        self.assertIn("groupContacts.observe", packet)
        sync = view.split("void HorizonView::syncGroupContacts(", 1)[1].split("void HorizonView::refreshGroupContacts", 1)[0]
        for text in ("cfg.groupCh", "cfg.generalCh", "cfg.announceCh", "radioChKnown",
                     "has_settings", "meshtastic_Channel_Role_DISABLED", "settings.id", "settings.psk",
                     "meshtastic_Channel_Role_PRIMARY", "meshtastic_Channel_Role_SECONDARY", "primaryKey", "use_aead"):
            self.assertIn(text, sync)
        update = view.split("void HorizonView::updateChannelConfig(", 1)[1].split("void HorizonView::updateDeviceConfig", 1)[0]
        self.assertIn("syncGroupContacts()", update)
        remove = view.split("void HorizonView::removeNode(", 1)[1].split("#ifndef", 1)[0]
        self.assertIn("onRadioNodeRemoved(nodeNum)", remove)
        self.assertIn("groupContacts.remove(node)", remove)
        self.assertIn("nodeWriter->removeNode(node)", remove)
        self.assertIn('lv_label_set_text(fgl, "Группировка")', chat)
        self.assertIn("LV_FLEX_FLOW_ROW_WRAP", chat)
        self.assertIn("contactsFilter == 2 && !view->isGroupContact", chat)
        self.assertIn("contactsFilter == 3 && !fav", chat)
        self.assertIn("view->refreshGroupContacts()", chat)
        self.assertIn("view->pokeNodesDirty()", ui)


if __name__ == "__main__":
    unittest.main()
