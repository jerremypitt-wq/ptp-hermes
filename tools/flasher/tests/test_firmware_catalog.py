#!/usr/bin/env python3
"""Offline embedded catalog validation tests."""
import hashlib
import json
import os
import sys
import tempfile
import zipfile
from pathlib import Path

sys.path.insert(0, os.path.abspath(os.path.join(os.path.dirname(__file__), "..")))
import firmware_catalog as catalog
sys.path.insert(0, os.path.abspath(os.path.dirname(__file__) + "/.."))
from build_service_center_release import stage_release_catalog

def run():
    with tempfile.TemporaryDirectory() as root:
        package = os.path.join(root, "os-35.zip")
        with zipfile.ZipFile(package, "w") as archive:
            archive.writestr("payload.bin", b"fixture")
        digest = hashlib.sha256(open(package, "rb").read()).hexdigest()
        data = {"schemaVersion": 1, "packages": [{
            "file": "os-35.zip", "label": "Horizon OS · 3.5", "panel": "35",
            "version": "test", "sha256": digest}]}
        with open(os.path.join(root, "catalog.json"), "w", encoding="utf-8") as f:
            json.dump(data, f)
        entries = catalog.load_catalog(root)
        assert len(entries) == 1 and entries[0]["panel"] == "35"
        data["packages"][0]["sha256"] = "0" * 64
        with open(os.path.join(root, "catalog.json"), "w", encoding="utf-8") as f:
            json.dump(data, f)
        try:
            catalog.load_catalog(root)
            raise AssertionError("digest mismatch accepted")
        except catalog.CatalogError:
            pass
        data["packages"][0]["file"] = "../outside.zip"
        with open(os.path.join(root, "catalog.json"), "w", encoding="utf-8") as f:
            json.dump(data, f)
        try:
            catalog.load_catalog(root)
            raise AssertionError("traversal path accepted")
        except catalog.CatalogError:
            pass
    with tempfile.TemporaryDirectory() as root:
        source = Path(root) / "packages"
        target = Path(root) / "embedded"
        source.mkdir()
        target.mkdir()
        sentinel = target / "catalog.json"
        sentinel.write_text("previous-good-catalog", encoding="utf-8")
        try:
            stage_release_catalog(source, target)
            raise AssertionError("release accepted an empty firmware package directory")
        except ValueError:
            pass
        assert sentinel.read_text(encoding="utf-8") == "previous-good-catalog"
        invalid = source / "germes-invalid.zip"
        with zipfile.ZipFile(invalid, "w") as archive:
            archive.writestr("not-a-firmware-package.txt", "invalid")
        try:
            stage_release_catalog(source, target)
            raise AssertionError("release accepted an invalid firmware package")
        except ValueError:
            pass
        assert sentinel.read_text(encoding="utf-8") == "previous-good-catalog"
    print("Embedded firmware catalog tests passed")

if __name__ == "__main__":
    run()
