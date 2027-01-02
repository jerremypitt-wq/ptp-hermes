#!/usr/bin/env python3
"""Compile and exercise the firmware's stable-key dossier envelope."""
import os, shutil, subprocess, tempfile
ROOT=os.path.abspath(os.path.join(os.path.dirname(__file__),"..",".."))
COMPILER=shutil.which("g++") or shutil.which("clang++")
if not COMPILER:
    print("SKIP: no C++ compiler available")
    raise SystemExit(0)
source=r"""
#include <cassert>
#include <cstring>
#include "src/horizon/HzDossierIdentity.h"
#include "src/horizon/HzDossierProfileMap.h"
int main() {
  using namespace HzDossierIdentity;
  char wire[221]{};
  assert(encode(wire,sizeof(wire),"rank.0","group.hermes.3",0,"callsign"));
  Beacon b;
  assert(decode(wire,b));
  assert(!strcmp(b.rankId,"rank.0") && !strcmp(b.groupId,"group.hermes.3"));
  assert(b.epoch==0 && !strcmp(b.callsign,"callsign"));
  assert(!decode("GM:DOSSIER2:rank.0:group.x:4294967296:name",b));
  assert(!decode("GM:DOSSIER2:rank.0:bad/key:0:name",b));
  assert(!decode("GM:DOSSIER2:rank.0:group.x:-1:name",b));
  assert(!encode(wire,sizeof(wire),"rank.0","group.x",0,""));
  assert(decode("GM:DOSSIER2:rank.0:group.horizon.7:1700000000:with:colon",b));
  assert(!strcmp(b.callsign,"with:colon"));
  // Failed decodes must not partially overwrite the caller's last good record.
  Beacon preserved = b;
  assert(!decode("GM:DOSSIER2:rank.0:group.x:4294967296:bad", b));
  assert(!strcmp(b.rankId, preserved.rankId) && !strcmp(b.groupId, preserved.groupId));
  assert(!strcmp(b.callsign, preserved.callsign) && b.epoch == preserved.epoch);
  assert(!decode("GM:DOSSIER2::group.x:0:name", b));
  assert(!decode("GM:DOSSIER2:rank.0:group.x::name", b));
  assert(!decode("GM:DOSSIER2:rank.0:group.x:0:", b));
  assert(!decode("GM:DOSSIER2:rank.0:group.x:0:name\rforged", b));
  char longCall[40]; memset(longCall, 'x', sizeof(longCall)); longCall[39] = 0;
  assert(encode(wire, sizeof(wire), "rank.0", "group.x", 0, longCall));
  char tooLongCall[41]; memset(tooLongCall, 'x', 40); tooLongCall[40] = 0;
  assert(!encode(wire, sizeof(wire), "rank.0", "group.x", 0, tooLongCall));
  assert(!encode(wire, sizeof(wire), "rank.0", "group.x", 0, "bad\ncall"));
  assert(!encode(wire, 12, "rank.0", "group.x", 0, "callsign"));
  assert(!encode(wire, sizeof(wire), "Rank.0", "group.x", 0, "callsign"));
  assert(!encode(wire, sizeof(wire), "rank.0", "group.x/evil", 0, "callsign"));
  uint8_t invalidGroup = 77;
  assert(!HzDossierProfileMap::groupIndex("group.hermes.10", invalidGroup) && invalidGroup == 77);
  assert(!HzDossierProfileMap::groupIndex("group.hermes.00", invalidGroup) && invalidGroup == 77);
  assert(!HzDossierProfileMap::groupIndex("group.hermes.04", invalidGroup) && invalidGroup == 77);
  assert(!HzDossierProfileMap::groupIndex("group.hermes.00000000000000000001", invalidGroup) && invalidGroup == 77);
  char rankKey[64], groupKey[64];
  assert(HzDossierProfileMap::rankKey(3, rankKey, sizeof(rankKey)) && !strcmp(rankKey,"rank.3"));
  assert(HzDossierProfileMap::groupKey(9, groupKey, sizeof(groupKey)) && !strcmp(groupKey,"group.hermes.9"));
  assert(!HzDossierProfileMap::rankKey(4, rankKey, sizeof(rankKey)));
  assert(!HzDossierProfileMap::groupKey(10, groupKey, sizeof(groupKey)));
  assert(HzDossierProfileMap::rankIndex("rank.0")==0);
  assert(HzDossierProfileMap::rankIndex("rank.3")==3);
  assert(HzDossierProfileMap::rankIndex("rank.unknown")==0);
  uint8_t rankValue=77;
  assert(!HzDossierProfileMap::rankKnown("rank.unknown",rankValue) && rankValue==77);
  assert(HzDossierProfileMap::rankKnown("rank.1",rankValue) && rankValue==1);
  uint8_t localGroup=99;
  assert(HzDossierProfileMap::groupIndex("group.hermes.4",localGroup) && localGroup==4);
  localGroup=99;
  assert(!HzDossierProfileMap::groupIndex("group.horizon.4",localGroup));
  using HzDossierProfileMap::GroupCatalog;
  assert(HzDossierProfileMap::groupKey(4, groupKey, sizeof(groupKey), GroupCatalog::Horizon));
  assert(!strcmp(groupKey, "group.horizon.4"));
  assert(HzDossierProfileMap::groupIndex(groupKey, localGroup, GroupCatalog::Horizon) && localGroup == 4);
  localGroup = 99;
  assert(!HzDossierProfileMap::groupIndex("group.hermes.4", localGroup, GroupCatalog::Horizon));
  assert(localGroup==99); // failed resolution does not overwrite caller state
}
"""
with tempfile.TemporaryDirectory() as d:
    cpp=os.path.join(d,"identity.cpp")
    exe=os.path.join(d,"identity")
    open(cpp,"w",encoding="utf-8").write(source)
    subprocess.run([COMPILER,"-std=c++11","-Wall","-Wextra","-Werror","-I",ROOT,"-I",os.path.join(ROOT,"src"),cpp,"-o",exe],check=True)
    subprocess.run([exe],check=True)
print("Stable dossier key envelope tests passed")
