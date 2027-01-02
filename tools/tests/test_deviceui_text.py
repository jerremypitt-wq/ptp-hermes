"""Pinned receive fragment + real journal on host; not firmware/flash/radio."""
from pathlib import Path
import gzip
import importlib.util
import os
import shutil
import subprocess
import sys
import tempfile
import unittest
ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'fw'))
import deviceui_text as patch
spec = importlib.util.spec_from_file_location('text_overlay_test', ROOT / 'fw/overlay.py')
manager = importlib.util.module_from_spec(spec)
spec.loader.exec_module(manager)
FIX = ROOT / 'tools/tests/fixtures/deviceui_text'


class TextPatch(unittest.TestCase):
    def test_crowpanel35_skips_only_external_keyboard_scan(self):
        old, new, count = patch.GUI_PATCHES[0]
        self.assertEqual(count, 1)
        self.assertIn(b"scanner.scan()", old)
        for board, expected in (("HORIZON_PANEL_35", 0), ("HORIZON_PANEL_50", 1), ("OTHER", 1)):
            with self.subTest(board=board), tempfile.TemporaryDirectory() as d:
                src = b"""
#include <cassert>
int scans=0;
struct I2CKeyboardScanner { int *scan() { ++scans; return &scans; } };
int main() {
    int *keyboardDriver = nullptr;
""" + new + b"""
    assert(scans == EXPECTED);
    assert(bool(keyboardDriver) == bool(EXPECTED));
}"""
                out = Path(d) / 'test'
                subprocess.run(['g++', '-std=c++17', '-Wall', '-Werror', '-x', 'c++',
                                '-D' + board, '-DEXPECTED=' + str(expected), '-', '-o', str(out)],
                               input=src, check=True)
                subprocess.run([str(out)], check=True)

    def test_log_clear_checks_directory_before_and_after_removal(self):
        before, after = [item[1].decode() for item in patch.ROTATE_PATCHES]
        source = r"""
#include <cassert>
#define ILOG_DEBUG(...) ((void)count)
struct File {
    bool valid = true, left = false;
    bool isDirectory() const { return valid; }
    void close() { valid=false; }
    explicit operator bool() const { return valid; }
    File openNextFile() const { return {left,false}; }
};
struct FS {
    unsigned opens=0, failAt=0;
    bool left=false;
    File open(const char*) { return {++opens!=failAt,left}; }
} _fs;
File currentFile, rootDir;
const char *rootDirName="/messages";
unsigned currentLogRead=7, maxLogNum=8;
bool clear(bool error) {
""" + before + "\n" + after + r"""
    return false;
}
int main() {
    _fs.failAt=1;
    assert(clear(false) && !currentFile && !rootDir);
    _fs.opens=0; _fs.failAt=2;
    assert(clear(false));
    _fs.failAt=0;
    assert(clear(true));
    _fs.left=true;
    assert(clear(false));
    assert(currentLogRead==7 && maxLogNum==8);
    _fs.left=false;
    assert(!clear(false) && !currentLogRead && !maxLogNum);
    assert(!clear(false));
}
"""
        with tempfile.TemporaryDirectory() as tmp:
            binary = Path(tmp) / 'clear'
            subprocess.run([os.environ.get('CXX', 'g++'), '-std=c++17', '-Wall', '-Wextra', '-Werror',
                            '-x', 'c++', '-', '-o', str(binary)], input=source, text=True, check=True)
            subprocess.run([binary], check=True)

    def test_replay_budget_and_completion(self):
        branch = patch.PREVIOUS_QUEUE_PATCHES[-2][1].decode()
        source = """
#include <cstdint>
#include <cassert>
uint32_t now, cost;
uint32_t millis() { return now; }
bool configCompleted=true, messagesRestored=false;
unsigned reads=0, receives=0;
void restoreTextMessages() {
    assert(!messagesRestored);
    now += cost;
    if (++reads == 78) messagesRestored=true;
}
void tick() {
""" + branch + """
            ++receives;
        }
}
int main() {
    for (int i=0;i<10;++i) tick();
    assert(reads==78 && messagesRestored && !receives);
    tick();
    assert(reads==78 && receives==1);
    messagesRestored=false;
    reads=0;
    now=UINT32_MAX-1;
    cost=2;
    tick();
    assert(reads==2);
    cost=5;
    tick();
    assert(reads==3);
}
"""
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / 'boot'
            subprocess.run([os.environ.get('CXX', 'g++'), '-std=c++11', '-x', 'c++', '-', '-o', str(exe)],
                           input=source, text=True, check=True)
            subprocess.run([str(exe)], check=True)

    def populate(self, root, flavor, crlf=False):
        source = gzip.decompress((ROOT / f'tools/tests/fixtures/meshtastic_pki/ViewController-{flavor}.cpp.gz').read_bytes())
        for path, content in [('source/graphics/common/ViewController.cpp', source),
                              ('include/util/LogMessage.h', (FIX / 'LogMessage.h').read_bytes())]:
            dest = root / path
            dest.parent.mkdir(parents=True, exist_ok=True)
            dest.write_bytes(content.replace(b'\n', b'\r\n') if crlf else content)

    def test_patch_reapply_reinstall_revert_and_refusal(self):
        for flavor in ('upstream', 'fork'):
            for crlf in (False, True):
                with tempfile.TemporaryDirectory() as tmp:
                    root = Path(tmp)
                    self.populate(root, flavor, crlf)
                    originals = {p: p.read_bytes() for p in root.rglob('*') if p.is_file()}
                    for _ in range(2):
                        for item in patch.prepare(root, manager):
                            manager.apply_managed(item, False)
                    for item in patch.prepare(root, manager, revert=True):
                        manager.revert_managed(item, False)
                    for p, content in originals.items():
                        self.assertEqual(p.read_bytes(), content)
                    # Package reinstall with a retained verified backup.
                    for item in patch.prepare(root, manager):
                        manager.apply_managed(item, False)
                    for p, content in originals.items():
                        p.write_bytes(content)
                    for item in patch.prepare(root, manager):
                        manager.apply_managed(item, False)
                    header = root / 'include/util/LogMessage.h'
                    good = header.read_bytes()
                    header.write_bytes(good + b'// unknown edit\n')
                    with self.assertRaises(ValueError):
                        patch.prepare(root, manager)
                    header.write_bytes(good)
                    backup = Path(str(header) + '.stock-horizon')
                    backup.write_bytes(b'corrupt')
                    with self.assertRaises(ValueError):
                        patch.prepare(root, manager, revert=True)

    def test_upgrade_from_284_and_known_api_diagnostics(self):
        for flavor in ('upstream', 'fork'):
            with tempfile.TemporaryDirectory() as tmp:
                root = Path(tmp)
                self.populate(root, flavor)
                view = root / 'source/graphics/common/ViewController.cpp'
                original = view.read_bytes()
                old = manager.prepare_managed(str(view), patch.VIEW_HASHES[0 if flavor == 'upstream' else 1],
                                              patch.PREVIOUS_VIEW_PATCHES)
                manager.apply_managed(old, False)
                for item in patch.prepare(root, manager):
                    manager.apply_managed(item, False)
                text = view.read_text()
                for tag in ('statusmessage', 'traffic_management', 'tak', 'mesh_beacon'):
                    self.assertIn('case meshtastic_ModuleConfig_' + tag + '_tag:', text)
                self.assertIn('case meshtastic_FromRadio_region_presets_tag:', text)
                self.assertIn('q.mesh_packet_id', text)
                self.assertEqual(text.count('horizonUiQueueStatus(q.free, q.maxlen);'), 1)
                self.assertEqual(text.count('view->packetReceived(p);'), 1)
                self.assertLess(text.index('view->packetReceived(p);'), text.index('horizonUiConsumedPrivate(view)'))
                self.assertLess(text.index('meshtastic_PortNum_PRIVATE_APP && horizonHandled'),
                                text.index('ILOG_ERROR("unhandled meshpacket portnum'))
                # Compile and execute the actual inserted switch branches,
                # including fallthrough guards and queue-status field names.
                module = text[text.index('                case meshtastic_ModuleConfig_statusmessage_tag:'):text.index('                default:', text.index('                case meshtastic_ModuleConfig_statusmessage_tag:'))]
                region = text[text.index('            case meshtastic_FromRadio_region_presets_tag:'):text.index('            default:', text.index('            case meshtastic_FromRadio_region_presets_tag:'))]
                harness = r'''#include <cassert>
#define ILOG_DEBUG(...) ++hits
int main(){
 int hits=0;
 enum {meshtastic_ModuleConfig_statusmessage_tag=14,meshtastic_ModuleConfig_traffic_management_tag=15,
 meshtastic_ModuleConfig_tak_tag=16,meshtastic_ModuleConfig_mesh_beacon_tag=17,
 meshtastic_FromRadio_region_presets_tag=19};
 for(int tag=14;tag<=17;++tag){switch(tag){MODULE default: assert(false);}}
 switch(19){REGION default: assert(false);}
 assert(hits==5);
}
'''.replace('MODULE', module).replace('REGION', region)
                cpp = root / 'api.cpp'
                cpp.write_text(harness)
                subprocess.run(['g++', '-std=c++17', '-Wall', '-Wextra', '-Werror', str(cpp), '-o', str(root/'api')], check=True)
                subprocess.run([str(root/'api')], check=True)
                self.assertNotIn('meshqueue full!?', text)
                self.assertIn('unsupported module config variant', text)  # unknown stays visible
                for item in patch.prepare(root, manager, revert=True):
                    manager.revert_managed(item, False)
                self.assertEqual(view.read_bytes(), original)

    def test_build_entry_points(self):
        import runpy
        sys.path.insert(0, str(ROOT / 'tools/tests'))
        from test_overlay_storage import make_fw, run_overlay, snapshot
        with tempfile.TemporaryDirectory() as tmp:
            fw = make_fw(Path(tmp) / 'fw')
            dep = fw / '.pio/libdeps/elecrow-adv-35-tft/device-ui'
            self.populate(dep, 'upstream')
            result = run_overlay(fw)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            header = dep / 'include/util/LogMessage.h'
            self.assertIn(b'bytes[messagePayloadSize + 1]', header.read_bytes())
            result = run_overlay(fw, '--revert')
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertEqual(header.read_bytes(), (FIX / 'LogMessage.h').read_bytes())
            # Unknown UI dependency must stop overlay before firmware changes.
            header.write_bytes(header.read_bytes() + b'// unknown edit\n')
            before = snapshot(fw)
            self.assertNotEqual(run_overlay(fw).returncode, 0)
            self.assertEqual(snapshot(fw), before)
        with tempfile.TemporaryDirectory() as tmp:
            libdeps = Path(tmp) / 'libdeps'
            dep = libdeps / 'test-env/device-ui'
            self.populate(dep, 'fork')
            class Env:
                def subst(self, value):
                    return value.replace('$PROJECT_DIR', str(ROOT)).replace(
                        '$PROJECT_LIBDEPS_DIR', str(libdeps)).replace('$PIOENV', 'test-env')
            script = ROOT / 'bin/patch_deviceui_text.py'
            for _ in range(2):
                runpy.run_path(str(script), init_globals={'env': Env(), 'Import': lambda _: None})
            self.assertIn(b'bytes[messagePayloadSize + 1]', (dep / 'include/util/LogMessage.h').read_bytes())
            shutil.rmtree(dep)
            with self.assertRaises(RuntimeError):
                runpy.run_path(str(script), init_globals={'env': Env(), 'Import': lambda _: None})

    def test_reconnect_requests_fresh_identity_once(self):
        for flavor in ('upstream', 'fork'):
            with self.subTest(flavor=flavor), tempfile.TemporaryDirectory() as tmp:
                root = Path(tmp)
                self.populate(root, flavor)
                view = root / 'source/graphics/common/ViewController.cpp'
                digest = patch.VIEW_HASHES[0 if flavor == 'upstream' else 1]
                old = manager.prepare_managed(str(view), digest, patch.PREVIOUS_RECONNECT_PATCHES)
                manager.apply_managed(old, False)
                for item in patch.prepare(root, manager):
                    manager.apply_managed(item, False)
                source = view.read_text()
                start = source.index('client->setNotifyCallback(')
                callback = source[start:source.index('client->init();', start)]
                info_start = source.index('view->setMyInfo(info.my_node_num')
                info = source[info_start:source.index('\n    } else {', info_start)]
                once = source.index('void ViewController::runOnce(void)')
                config = source.index('void ViewController::requestConfig(void)')
                methods = ''.join(source[i:source.index('\n}', i)+2]+'\n' for i in (once, config))
                fixture = r"""
#include <cassert>
#include <cstdint>
#include <ctime>
#include <functional>
struct MeshtasticView {
    enum State {eEnterProgrammingMode,eProgrammingMode,eBootScreenDone,eReady};
    State getState() const {return eReady;}
    void notifyConnected(const char*) {}
    void notifyDisconnected(const char*) {}
    void setMyInfo(uint32_t,int=0) {}
};
enum {meshtastic_ToRadio_want_config_id_tag};
struct meshtastic_ToRadio {int which_payload_variant; uint32_t want_config_id;};
struct IClientBase {
    enum ConnectionStatus {eConnected,eDisconnected};
    std::function<void(ConnectionStatus,const char*)> callback;
    bool online=true,accept=true,drop=false;
    unsigned requests=0;
    void setNotifyCallback(decltype(callback) fn){callback=fn;}
    bool isConnected(){return online;}
    void connect(){}
    void task_handler(){}
    bool send(meshtastic_ToRadio packet){
        assert(online && packet.want_config_id);
        ++requests;
        if(drop){
            online=false;
            callback(eDisconnected,"dropped inside send");
        }
        return accept;
    }
};
uint32_t millis(){return 0;}
struct ViewController {
    MeshtasticView gui,*view=&gui;
    IClientBase link,*client=&link;
    bool configCompleted=true,messagesRestored=true,requestConfigRequired=false;
    uint32_t myNodeNum=42;
    time_t lastrun10=0,lastrun1=0;
    void receive(){}
    void restoreTextMessages(){}
    void setConfigRequested(bool required){requestConfigRequired=required;}
    void runOnce();
    void requestConfig();
    void onIdentity(uint32_t node){
        struct {uint32_t my_node_num;int device_id;} info{node,0};
""" + info + r"""
    }
    void init(){
""" + callback + r"""
    }
};
""" + methods + r"""
int main(){
    ViewController vc;
    vc.init();
    auto &link=vc.link;
    link.callback(IClientBase::eConnected,"duplicate");
    vc.runOnce();
    assert(!link.requests);
    link.online=false;
    link.callback(IClientBase::eDisconnected,"lost");
    vc.runOnce();
    assert(!link.requests);
    link.online=true;
    link.callback(IClientBase::eConnected,"again");
    vc.runOnce();
    assert(link.requests==1);
    link.callback(IClientBase::eConnected,"duplicate");
    for(int i=0;i<100;i++)vc.runOnce();
    assert(link.requests==1);
    vc.onIdentity(43); // a valid MyInfo stops retries
    vc.lastrun10-=11;
    vc.runOnce();
    assert(link.requests==1);

    link.callback(IClientBase::eDisconnected,"lost");
    link.callback(IClientBase::eConnected,"again");
    link.accept=false;
    vc.lastrun10-=9; // nearly due when this request is sent
    for(int i=0;i<100;i++)vc.runOnce();
    assert(link.requests==2);
    vc.lastrun10-=2; // two seconds since sending, not eleven
    vc.runOnce();
    assert(link.requests==2);
    link.accept=true;
    vc.lastrun10-=11;
    vc.runOnce();
    assert(link.requests==3);
    vc.onIdentity(44);
    vc.lastrun10-=11;
    vc.runOnce();
    assert(link.requests==3);

    link.callback(IClientBase::eDisconnected,"lost");
    link.callback(IClientBase::eConnected,"again");
    link.drop=true;
    vc.runOnce();
    assert(link.requests==4 && vc.requestConfigRequired);
    link.drop=false;
    link.online=true;
    link.callback(IClientBase::eConnected,"again");
    vc.runOnce();
    assert(link.requests==5);
    vc.onIdentity(UINT32_MAX);
    vc.lastrun10-=11;
    vc.runOnce();
    assert(link.requests==6);
    vc.onIdentity(45);
    vc.onIdentity(0);
    vc.lastrun10-=11;
    vc.runOnce();
    assert(vc.myNodeNum==45 && link.requests==6);
}
"""
                binary = str(root/'reconnect')
                subprocess.run(['g++','-std=c++17','-Wall','-Wextra','-Werror','-x','c++','-','-o',binary],
                               text=True, input=fixture, check=True)
                subprocess.run([binary], check=True)

    def test_actual_receive_and_journal(self):
        cxx = shutil.which('g++')
        if not cxx:
            self.skipTest('g++ unavailable')
        for flavor in ('upstream', 'fork'):
            with tempfile.TemporaryDirectory() as tmp:
                root = Path(tmp)
                self.populate(root, flavor)
                for item in patch.prepare(root, manager):
                    manager.apply_managed(item, False)
                shutil.copy(FIX / 'ILogEntry.h', root / 'include/util/ILogEntry.h')
                source = (root / 'source/graphics/common/ViewController.cpp').read_text()
                start = source.index('        // Horizon: protobuf bytes')
                end = source.index('        break;', start)
                # Include invalid-channel break in a real switch, stop after log write.
                end = source.index('        break;\n    }\n    case meshtastic_PortNum_POSITION_APP', start)
                body = source[start:end]
                harness = (FIX / 'receive.cpp').read_text().replace('// @RECEIVE@', body)
                cpp = root / 'test.cpp'
                cpp.write_text(harness)
                flags = ['-std=c++17', '-Wall', '-Wextra', '-Werror']
                if os.environ.get('HORIZON_CHAT_SANITIZE') == '1':
                    flags += ['-g', '-O1', '-fno-pie', '-no-pie', '-fsanitize=address,undefined']
                binary = str(root / 'test')
                subprocess.run([cxx, *flags, '-I', str(root / 'include/util'), str(cpp), '-o', binary], check=True)
                subprocess.run([binary], check=True)


if __name__ == '__main__':
    unittest.main()
