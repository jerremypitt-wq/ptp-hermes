"""Compile the firmware's allocation-free HZDP v4 parser against host vectors."""
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


class ProfileBundleWireTests(unittest.TestCase):
    def test_firmware_parser_accepts_branding_and_rejects_bad_lengths(self):
        cxx = shutil.which("g++")
        if not cxx:
            self.skipTest("g++ is not installed")
        import sys
        sys.path.insert(0, str(ROOT / "tools"))
        from service_center.horizon_profiles import builtin_profiles
        from service_center.profile_bundle import encode_dossier_bundle

        bundle = encode_dossier_bundle(builtin_profiles()[0])
        from service_center.profile_bundle import decode_dossier_bundle
        from service_center.horizon_profiles import ProfileError
        custom = builtin_profiles()[0]
        for invalid in ([], ["A"]*5, [None]*5, ["A|B",None,None,None,None], ["X"*49,None,None,None,None]):
            with self.assertRaises(ProfileError):
                encode_dossier_bundle(dict(custom, pointTypes=invalid))
        custom["pointTypes"] = ["Штаб", None, "Пост", "Портал", "База"]
        area = encode_dossier_bundle(custom)
        self.assertEqual(area[4], 8)
        self.assertEqual(decode_dossier_bundle(area)["pointTypes"], custom["pointTypes"])
        area_bytes = ", ".join(map(str, area))
        values = ", ".join(f"0x{byte:02x}" for byte in bundle)
        tactical = builtin_profiles()[0]
        tactical["ui"]["menuIconSet"] = "tactical-solid"
        tactical["boot"]["logoEnabled"] = True
        tactical["boot"]["logoAsset"] = None
        tactical_values = ", ".join(f"0x{byte:02x}" for byte in encode_dossier_bundle(tactical))
        source = f'''#include "horizon/HzDossierProfileBundle.h"
#include <cassert>
#include <cstdint>
#include <cstring>
int main() {{
    const uint8_t data[] = {{{values}}};
    HzDossierProfileBundle::Bundle parsed;
    assert(HzDossierProfileBundle::parse(data, sizeof(data), parsed));
    assert(parsed.appTitle[0] != '\\0');
    assert(parsed.subtitle[0] != '\\0');
    assert(parsed.rankCount > 0 && parsed.groupCount > 0);
    assert(parsed.menuIconSet == 0);
    assert(!parsed.hasPointTypes);
    const uint8_t types[] = {{{area_bytes}}};
    assert(HzDossierProfileBundle::parse(types, sizeof(types), parsed));
    assert(parsed.hasPointTypes && !strcmp(parsed.pointTypes[0], "Штаб") && !parsed.pointTypes[1][0]);
    assert(!strcmp(parsed.pointTypes[4], "База"));
    assert(!HzDossierProfileBundle::parse(types, sizeof(types)-1, parsed));
    uint8_t tactical[] = {{{tactical_values}}};
    assert(HzDossierProfileBundle::parse(tactical, sizeof(tactical), parsed));
    assert(parsed.menuIconSet == 3 && parsed.logoMode == HzDossierProfileBundle::LogoMode::Horizon);
    assert(!HzDossierProfileBundle::parse(tactical, sizeof(tactical) - 1, parsed));
    tactical[sizeof(tactical) - 1] = 4;
    assert(!HzDossierProfileBundle::parse(tactical, sizeof(tactical), parsed));
    assert(HzDossierProfileBundle::parse(data, sizeof(data), parsed));
    assert(parsed.menuIconSet == 0);

    uint8_t bad[sizeof(data)];
    memcpy(bad, data, sizeof(data));
    bad[8] = 81;
    assert(!HzDossierProfileBundle::parse(bad, sizeof(bad), parsed));
    memcpy(bad, data, sizeof(data));
    bad[9] = 121;
    assert(!HzDossierProfileBundle::parse(bad, sizeof(bad), parsed));
    memcpy(bad, data, sizeof(data));
    bad[4] = 1;
    assert(!HzDossierProfileBundle::parse(bad, sizeof(bad), parsed));

    // The host decoder and device parser must reject the same catalog bytes.
    size_t firstMenuOffset = 11 + data[7] + data[8] + data[9];
    size_t menuOffset = firstMenuOffset;
    for (uint8_t i = 0; i < data[10]; ++i)
        menuOffset += 4 + data[menuOffset + 1] + data[menuOffset + 2] + data[menuOffset + 3];
    size_t rankOffset = menuOffset + 2 + data[menuOffset] + data[menuOffset + 1] + 48 + 2;
    assert(parsed.menuCount == data[10]);
    assert(parsed.menuCount > 0 && parsed.menu[0].idLength > 0);
        assert(parsed.hasPalette && parsed.paletteThemeId[0] && parsed.paletteVariant[0]);
        assert(parsed.palette[4] != 0);
    memcpy(bad, data, sizeof(data));
    bad[firstMenuOffset + 4] = 'x'; // valid ASCII syntax, but unknown navigation action
    assert(!HzDossierProfileBundle::parse(bad, sizeof(bad), parsed));
    const size_t rankIdLength = data[rankOffset + 2];
    memcpy(bad, data, sizeof(data));
    bad[rankOffset + 2] = 64;
    assert(!HzDossierProfileBundle::parse(bad, sizeof(bad), parsed));
    memcpy(bad, data, sizeof(data));
    bad[rankOffset + 4 + rankIdLength] = 0x01;
    assert(!HzDossierProfileBundle::parse(bad, sizeof(bad), parsed));

    size_t groupOffset = rankOffset;
    for (uint8_t i = 0; i < data[5]; ++i)
        groupOffset += 4 + data[groupOffset + 2] + data[groupOffset + 3];
    memcpy(bad, data, sizeof(data));
    bad[groupOffset + 1] = 64;
    assert(!HzDossierProfileBundle::parse(bad, sizeof(bad), parsed));
    memcpy(bad, data, sizeof(data));
    bad[groupOffset + 4 + data[groupOffset + 1] +
        data[groupOffset + 2]] = 0x7f;
    assert(!HzDossierProfileBundle::parse(bad, sizeof(bad), parsed));
}}
'''
        with tempfile.TemporaryDirectory(prefix="hzdp-v4-") as directory:
            tmp = Path(directory)
            cpp = tmp / "bundle.cpp"
            binary = tmp / "bundle-test"
            cpp.write_text(source, encoding="utf-8")
            subprocess.run(
                [cxx, "-std=c++17", "-Wall", "-Wextra", "-Werror",
                 "-I", str(ROOT / "src"), str(cpp), "-o", str(binary)],
                check=True,
            )
            subprocess.run([str(binary)], check=True)


if __name__ == "__main__":
    unittest.main()
