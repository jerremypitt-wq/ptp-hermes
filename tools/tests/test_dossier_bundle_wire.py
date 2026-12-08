"""Compile the allocation-free firmware HZDP parser against host-built bundles."""
import subprocess
import copy
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))
from service_center.horizon_profiles import builtin_profiles
from service_center.profile_bundle import encode_dossier_bundle

profile = copy.deepcopy(next(item for item in builtin_profiles() if item["profileId"] == "builtin.hermes"))
old_index = profile["dossier"]["rankOptions"][2]["legacyIndex"]
profile["dossier"]["rankOptions"][2]["legacyIndex"] = 255
for access in profile["dossier"]["accessProfiles"]:
    if access["legacyRankIndex"] == old_index:
        access["legacyRankIndex"] = 255
bundle = encode_dossier_bundle(profile)
values = ", ".join(f"0x{byte:02X}" for byte in bundle)
first_rank_offset = 8 + bundle[7] + 2
second_rank_offset = first_rank_offset + 4 + bundle[first_rank_offset + 2] + bundle[first_rank_offset + 3]
first_rank_label_offset = first_rank_offset + 4 + bundle[first_rank_offset + 2]
source = r"""
#include <cassert>
#include <cstddef>
#include <cstdint>
#include "src/germes/HzDossierProfileBundle.h"
using namespace HzDossierProfileBundle;
static const uint8_t bytes[] = { """ + values + r""" };
int main() {
    Bundle parsed;
    assert(parse(bytes, sizeof(bytes), parsed));
    assert(parsed.rankCount == 4);
    assert(parsed.groupCount == 10);
    assert(parsed.defaultRankIndex == 0);
    assert(parsed.defaultGroupIndex == 0);
    assert(parsed.ranks[0].permissions == 0);
    assert(parsed.ranks[2].permissions == 3);
    assert(parsed.ranks[2].legacyIndex == 255);
    assert(parsed.ranks[3].permissions == 15);
    assert(parsed.ranks[2].label[0] != '\0');
    assert(parsed.ranks[2].id[0] == 'r');
    assert(parsed.groups[0].tag[0] != '\0');

    assert(!parse(bytes, sizeof(bytes) - 1, parsed));
    uint8_t trailing[sizeof(bytes) + 1];
    for (size_t i = 0; i < sizeof(bytes); ++i) trailing[i] = bytes[i];
    trailing[sizeof(bytes)] = 0;
    assert(!parse(trailing, sizeof(trailing), parsed));

    uint8_t badMask[sizeof(bytes)];
    for (size_t i = 0; i < sizeof(bytes); ++i) badMask[i] = bytes[i];
    // Offsets are calculated from the length-delimited first rank record.
    const size_t secondRank = {second_rank_offset};
    badMask[secondRank + 1] = 0x80;
    assert(!parse(badMask, sizeof(badMask), parsed));

    uint8_t badUtf8[sizeof(bytes)];
    for (size_t i = 0; i < sizeof(bytes); ++i) badUtf8[i] = bytes[i];
    badUtf8[{first_rank_label_offset}] = 0xFF;
    assert(!parse(badUtf8, sizeof(badUtf8), parsed));
}
""".replace("{second_rank_offset}", str(second_rank_offset)).replace(
    "{first_rank_label_offset}", str(first_rank_label_offset))
with tempfile.TemporaryDirectory(prefix="hzdp-wire-") as directory:
    cpp = Path(directory) / "bundle.cpp"
    exe = Path(directory) / "bundle"
    cpp.write_text(source, encoding="utf-8")
    subprocess.run(
        ["g++", "-std=c++11", "-Wall", "-Wextra", "-Werror",
         "-I", str(ROOT), str(cpp), "-o", str(exe)],
        check=True,
    )
    subprocess.run([str(exe)], check=True)
print("Firmware HZDP bundle parser tests passed")
