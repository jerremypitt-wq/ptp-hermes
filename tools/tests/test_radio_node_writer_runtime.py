"""Run real node callbacks and adapter with doubles, then optionally emit the
same harness for the pinned-header script's two actual NodeStore builds.

No radio, filesystem, encryption, firmware build or ESP32 is involved.
"""
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
FIXTURES = ROOT / "tools/tests/fixtures/radio_boundary"
VIEW = (ROOT / "src/horizon/HorizonView.cpp").read_text(encoding="utf-8")
STORE = (ROOT / "src/horizon/HorizonStore.cpp").read_text(encoding="utf-8")


def function(name, source=VIEW):
    start = source.index(name + "(")
    start = source.rfind("\n", 0, start) + 1
    return source[start:source.index("\n}\n", start) + 3]


def harness():
    # Contiguous chunks retain #ifdefs and both overloads; individual methods
    # are taken verbatim. The surrounding View/controller are host doubles.
    receive = VIEW[VIEW.index("void HorizonView::addOrUpdateNode("):VIEW.index("void HorizonView::syncGroupContacts(")]
    removal = VIEW[VIEW.index("void HorizonView::removeNode("):VIEW.index("void HorizonView::newMessage(")]
    methods = "\n".join((receive, removal, function("HorizonView::cancelDossierOwner"),
                          function("HorizonView::syncDossierOwner"),
                          function("HorizonView::flushDossierOwner"),
                          function("HorizonView::pushOwnerFromDossier"), function("HorizonView::resetNodeDb"),
                          function("HorizonView::discardRadioCaches"), function("HorizonView::factoryResetNode")))
    template = (FIXTURES / "node_writer_harness.cpp").read_text(encoding="utf-8")
    if template.count("// @ACTUAL_METHODS@") != 1 or template.count("// @ACTUAL_STORE_METHODS@") != 1:
        raise ValueError("node writer harness must have exactly one insertion point for each source")
    store_methods = "\n".join((function("HorizonStore::dmConvo", STORE), function("HorizonStore::findDmConvo", STORE)))
    return template.replace("// @ACTUAL_METHODS@", methods).replace("// @ACTUAL_STORE_METHODS@", store_methods)


class NodeWriterRuntime(unittest.TestCase):
    def test_callbacks_and_writer_across_profiles(self):
        compiler = shutil.which("g++")
        if not compiler:
            self.skipTest("g++ unavailable")
        with tempfile.TemporaryDirectory(prefix="gm-node-writer-") as directory:
            temp = Path(directory)
            source = temp / "view.cpp"
            source.write_text(harness(), encoding="utf-8")
            for panel in ("35", "50", "70"):
                for firmware in (False, True):
                    with self.subTest(panel=panel, firmware=firmware):
                        binary = temp / f"writer-{panel}-{int(firmware)}"
                        cmd = [compiler, "-std=c++17", "-fno-exceptions", "-fno-rtti", "-Wall", "-Wextra", "-Werror",
                               "-DARDUINO_ARCH_ESP32", f"-DHORIZON_PANEL_{panel}",
                               "-DHORIZON_PACKET_LINK" if firmware else "-DARCH_ESP32",
                               "-I", str(FIXTURES), "-I", str(ROOT / "src"),
                               str(ROOT / "src/horizon/HorizonMeshtasticRadio.cpp"),
                               str(ROOT / "src/horizon/HorizonMeshtasticRx.cpp"),
                               str(ROOT / "src/horizon/HzMemoryNodeCache.cpp"),
                               str(ROOT / "src/horizon/HzNodeRetentionAdvisor.cpp"), str(source), "-o", str(binary)]
                        built = subprocess.run(cmd, capture_output=True, text=True)
                        self.assertEqual(built.returncode, 0, built.stderr)
                        run = subprocess.run([str(binary)], capture_output=True, text=True)
                        self.assertEqual(run.returncode, 0, run.stderr)

    def test_mutations_go_through_neutral_boundary(self):
        header = (ROOT / "src/horizon/HorizonView.h").read_text(encoding="utf-8")
        self.assertIn("nodeWriter = adapter", VIEW)
        self.assertNotIn("nodeStore", VIEW)
        self.assertNotIn("NodeRecord", VIEW + header)
        self.assertNotIn("NodeStore", header)
        self.assertIn("IHzNodeWriter *nodeWriter", header)
        for name in ("IHzNodeWriter.h", "IHzRadioRx.h"):
            interface = (ROOT / "src/horizon" / name).read_text(encoding="utf-8")
            self.assertNotIn("meshtastic_", interface)
            self.assertNotIn('"graphics/', interface)
        self.assertIn("nodeWriter->upsertNode(", VIEW)
        self.assertIn("onRadioNodeRemoved(nodeNum)", VIEW)
        self.assertIn("radioTx->configureOwnerNames(", VIEW)  # явное действие пользователя
        owner = function("HorizonView::pushOwnerFromDossier")
        self.assertNotIn("hasContactName", owner)
        self.assertNotIn("findNode(", owner)  # отображаемая база не разрешает set_owner
        self.assertIn("radioTx->autoOwnerState(ownNode)", owner)
        self.assertIn("radioTx->tryAutoOwnerNames(ownNode", owner)
        adapter = (ROOT / "src/horizon/HorizonMeshtasticRadio.cpp").read_text(encoding="utf-8")
        self.assertIn("GmMeshtasticController::autoOwnerState(node)", adapter)  # перепроверка в транспорте
        self.assertIn("controller->requestReset(false, ownNode)", VIEW)


if __name__ == "__main__":
    if len(sys.argv) == 3 and sys.argv[1] == "--generate":
        Path(sys.argv[2]).write_text(harness(), encoding="utf-8")
    else:
        unittest.main()
