"""Execute the firmware reset dispatcher with synthetic device state only."""
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest


class ResetTest(unittest.TestCase):
    def test_reset_dispatcher(self):
        src = (Path(__file__).resolve().parents[2] / "src/horizon/HorizonSetupUI.cpp").read_text(encoding="utf-8")
        start = src.index("bool HorizonUI::canResetWalletDependencies(")
        end = src.index("\n}\n", src.index("void HorizonUI::cbSetReset(", start)) + 3
        usb = (Path(__file__).resolve().parents[2] / "src/horizon/HorizonUsbService.cpp").read_text(encoding="utf-8")
        guard = usb[usb.index("bool walletChangeAllowed("):usb.index("\n}", usb.index("bool walletChangeAllowed(")) + 2]
        compiler = shutil.which("g++") or shutil.which("clang++")
        self.assertIsNotNone(compiler)
        with tempfile.TemporaryDirectory() as td:
            main = Path(td) / "reset.cpp"
            main.write_text(STUB + guard + src[start:end] + TESTS, encoding="utf-8")
            exe = Path(td) / "reset.exe"
            subprocess.run([compiler, "-std=c++17", str(main), "-o", str(exe)], check=True)
            subprocess.run([str(exe)], check=True)


STUB = r"""
#include <cassert>
#include <cstdint>
#include <string>
#include <cstdio>
std::string frame;
void writeLine(const char *text){ frame=text; }
int orientationDefault;
bool storageOk = true, archiveOk = true, dossierOk = true, commitOk = true;
bool writeOk, readError, connected, ready, transportOk, confirmed, pinOk, pending;
int writes, chats, transport, dossiers, factory, nodes, history, prompts, pins;
struct HorizonConfig {
    int orientation = 0;
    bool walletProfilePending = false;
    static HorizonConfig& instance(){ static HorizonConfig config; return config; }
    void resetToDefaults(){ orientation = orientationDefault; }
    enum class ResetResult {PrepareFailed, CleanupFailed, CommitFailed, Ok};
    template<class Cleanup> ResetResult resetAfterCleanup(Cleanup cleanup){
        ++writes;
        if(!writeOk) return ResetResult::PrepareFailed;
        if(!cleanup()) return ResetResult::CleanupFailed;
        if(!commitOk) return ResetResult::CommitFailed;
        resetToDefaults();
        return ResetResult::Ok;
    }
    bool loadFailed() const { return readError; }
    int brightness = 0, timeoutSec = 0;
};
struct DisplayDriver { void setBrightness(int){} void setScreenTimeout(int){} };
unsigned cancellations=0;
struct View {
    void cancelDossierOwner(){ ++cancellations; }
    bool radioConnected(){ return connected; }
    bool canClearHistory(){ return ready; }
    View& getStore(){ return *this; }
    bool clearAll(){ ++chats; return archiveOk; }
    bool clearTransportHistory(){ ++transport; return transportOk; }
    bool clearDossiers(){ ++dossiers; return dossierOk; }
    bool factoryResetNode(){ ++factory; return true; }
    void resetNodeDb(){ ++nodes; }
    DisplayDriver* getDisplayDriver(){ return nullptr; }
};
struct HzWallet {
    enum class Result { Ok, Full, NotReady, StorageUncertain };
    Result checkReset(){ return !storageOk ? Result::StorageUncertain : pending ? Result::NotReady : Result::Ok; }
    static HzWallet& runtime(){ static HzWallet w; return w; }
    HzWallet& ledger(){ return *this; }
    HzWallet& state(){ return *this; }
    bool hasPendingTransfers(){ return pending; }
    Result clearHistory(){ ++history; return Result::Ok; }
};
struct lv_event_t { void* ui; intptr_t id; };
using lv_obj_t = lv_event_t;
void* lv_event_get_user_data(lv_event_t* e){ return e->ui; }
lv_obj_t* lv_event_get_current_target(lv_event_t* e){ return e; }
intptr_t lv_obj_get_user_data(lv_obj_t* e){ return e->id; }
struct HorizonUI {
    View* view;
    int walletHistoryOffset = 9;
    std::string status;
    void toast(const char* msg){ status = msg; }
    void refreshStatus(){} void refreshMenuBadges(){} void showMenu(){}
    template<class F> void askConfirm(const char*,const char*, F f){ ++prompts; if(confirmed) f(); }
    template<class F> void askPin(const char*, F f){ ++pins; if(pinOk) f(); }
    bool canResetWalletDependencies();
    bool wipeLocalData(bool);
    static void cbSetReset(lv_event_t*);
};
"""
TESTS = r"""
int main(){
    View v;
    HorizonUI ui{&v};
    auto run = [&](int id){ lv_event_t e{&ui,id}; ui.cbSetReset(&e); };
    auto& cfg = HorizonConfig::instance();
    pinOk = connected = ready = writeOk = transportOk = true;
    for(int id=0;id<5;++id) run(id);
    assert(!(writes || chats || transport || dossiers || factory || nodes || history));
    confirmed = true;
    for (int fault=0;fault<3;++fault) {
        pending = fault==0;
        storageOk = fault!=1;
        cfg.walletProfilePending = fault==2;
        for(auto group : {"PROFILE","WALLET","DEVICE"}) {
            assert(!walletChangeAllowed(group));
            assert(frame==std::string("HZSC/1 ")+group+(fault==1 ? " WALLET_STORAGE_ERROR\n" : " WALLET_BUSY\n"));
        }
        run(0); run(1); run(2); run(4);
        assert(!(writes || chats || transport || dossiers || factory || nodes || history));
    }
    cfg.walletProfilePending = false;
    assert(walletChangeAllowed("PROFILE"));
    ready = false;
    run(0); run(2); run(3);
    assert(!(writes || chats || transport || factory));
    ready = true; connected = false;
    run(2); assert(!writes && !chats);
    connected = true; readError = true;
    run(0); assert(!writes && !chats);
    readError = false; writeOk = false;
    run(0); assert(writes==1 && !chats);
    assert(ui.status=="Сброс не начат. Проверьте память");
    cfg.orientation=1;
    writeOk = true; transportOk = false;
    run(2); assert(chats==1 && transport==1 && !dossiers && !factory);
    assert(ui.status=="Очистка не завершена. Настройки и PIN сохранены" && cfg.orientation==1);
    archiveOk=false; run(2);
    assert(chats==2 && transport==1 && !dossiers && !factory && cfg.orientation==1);
    archiveOk=true;
    run(3); assert(transport==2 && ui.status=="Журнал сообщений очищен не полностью");
    transportOk = true;
    dossierOk=false; run(2);
    assert(dossiers==1 && !factory && cfg.orientation==1);
    dossierOk=true; commitOk=false;
    run(2); assert(dossiers==2 && !factory && cfg.orientation==1);
    assert(ui.status=="Данные очищены. Настройки и PIN не сброшены");
    assert(!cancellations);
    commitOk=true;
    run(2); assert(cancellations==1); assert(dossiers==3 && factory==1 && cfg.orientation==0);
    for(orientationDefault=0;orientationDefault<=1;++orientationDefault){
        for(int old=0;old<=1;++old){
            cfg.orientation = old;
            prompts = 0;
            run(0);
            assert(prompts == 1 + (old != orientationDefault));
            assert(cfg.orientation == orientationDefault && dossiers==3);
        }
    }
    run(1); assert(nodes==1);
    pins = 0; pinOk = false;
    run(4); assert(pins==1 && !history);
    pinOk = true; pending = true;
    run(4); assert(!history);
    pending = false; cfg.walletProfilePending = true;
    run(4); assert(!history);
    cfg.walletProfilePending = false;
    run(4); assert(history==1 && ui.walletHistoryOffset==0);
}
"""
if __name__ == "__main__":
    unittest.main()
