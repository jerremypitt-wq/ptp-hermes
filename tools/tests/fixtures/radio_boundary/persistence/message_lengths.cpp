// Real store, simulated filesystem. No device-ui, flash or radio coverage.
#include "PortduinoFS.h"
#include "germes/GermesStore.h"
#include <cassert>
#include <string>

// This harness validates the built-in fallback mapping only. The profile
// runtime's real persistence/parser path is exercised by its dedicated tests.
namespace HzDossierProfileRuntime {
bool loaded() { return false; }
bool rankIndexForKey(const char *, uint8_t &) { return false; }
const char *rankId(uint8_t) { return nullptr; }
bool groupIndexForKey(const char *, uint8_t &) { return false; }
const char *groupId(uint8_t) { return nullptr; }
}

fs::FS PortduinoFS;
int main()
{
    for (unsigned n = 0; n <= 233; ++n) {
        for (bool direct : {false, true}) {
            PortduinoFS.reset();
            const std::string text(n, 'x');
            GermesStore original;
            original.setMyNode(1);
            original.addMessage(42, direct ? 1 : 0xffffffffu, 1, 123456, text.c_str(), true);
            const std::string encoded = *PortduinoFS.files.at("/germes.msg");
            assert(encoded.size() == 17 + n);
            // Closing/reopening a view does not select which records persist:
            // load a separate store without any UI or active conversation.
            GermesStore restored;
            restored.setMyNode(1);
            restored.loadMessages();
            const auto *c = direct ? restored.findDmConvo(42) : restored.findChannelConvo(1);
            assert(c && c->messages.size() == 1);
            const auto &m = c->messages.front();
            assert(m.text == text && m.time == 123456 && m.from == 42);
            restored.rewriteMessages();
            assert(*PortduinoFS.files.at("/germes.msg") == encoded);
        }
    }
    PortduinoFS.reset();
    GermesStore store;
    GermesMessage oversized;
    oversized.text.assign(234, 'x');
    assert(!store.saveMessage(oversized));
    assert(store.messageSaveFailed());
    assert(!PortduinoFS.files.count("/germes.msg"));
}
