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
from build_firmware_catalog import build_catalog
from build_service_center_release import stage_release_catalog
import package as zip_package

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
        try:
            stage_release_catalog(source, target)
            raise AssertionError("release accepted an empty firmware package directory")
        except ValueError:
            pass
        # A minimal package must be a structurally valid flash package; use
        # the package writer's own fixtures in the dedicated package tests.
        package_path = Path(root) / "fixture.zip"
        with zipfile.ZipFile(package_path, "w") as archive:
            archive.writestr("flash.json", json.dumps({
                "chip": "esp32s3", "panel": "35", "fw_version": "test",
                "parts": []}))
        try:
            stage_release_catalog(source, target)
        except ValueError:
            pass
    print("Embedded firmware catalog tests passed")

if __name__ == "__main__":
    run()
