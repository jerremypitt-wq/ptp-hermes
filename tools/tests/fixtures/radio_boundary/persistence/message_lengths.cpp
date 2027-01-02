// Real store, simulated filesystem. No device-ui, flash or radio coverage.
#include "PortduinoFS.h"
#include "horizon/HorizonStore.h"
#include <cassert>
#include <string>
fs::FS PortduinoFS;
int main()
{
    for (unsigned n = 0; n <= 233; ++n) {
        for (bool direct : {false, true}) {
            PortduinoFS.reset();
            const std::string text(n, 'x');
            HorizonStore original;
            original.setMyNode(1);
            original.addMessage(42, direct ? 1 : 0xffffffffu, 1, 123456, text.c_str(), true);
            const std::string encoded = *PortduinoFS.files.at("/horizon.msg");
            assert(encoded.size() == 17 + n);
            // Closing/reopening a view does not select which records persist:
            // load a separate store without any UI or active conversation.
            HorizonStore restored;
            restored.setMyNode(1);
            restored.loadMessages();
            const auto *c = direct ? restored.findDmConvo(42) : restored.findChannelConvo(1);
            assert(c && c->messages.size() == 1);
            const auto &m = c->messages.front();
            assert(m.text == text && m.time == 123456 && m.from == 42);
            restored.rewriteMessages();
            assert(*PortduinoFS.files.at("/horizon.msg") == encoded);
        }
    }
    PortduinoFS.reset();
    HorizonStore store;
    HorizonMessage oversized;
    oversized.text.assign(234, 'x');
    assert(!store.saveMessage(oversized));
    assert(store.messageSaveFailed());
    assert(!PortduinoFS.files.count("/horizon.msg"));
}
