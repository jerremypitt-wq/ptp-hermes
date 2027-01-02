#!/usr/bin/env python3
"""Exercise the production wallet filesystem adapter's missing-vs-I/O boundary."""
from pathlib import Path
import os
import shutil
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[2]


def main():
    compiler = shutil.which("g++")
    if not compiler:
        raise SystemExit("g++ required; refusing an all-skipped wallet FS check")
    source = r"""
#include <cassert>
#include <cstddef>
#include <cstdint>
class File {
public:
    explicit File(bool valid = false) : valid_(valid) {}
    explicit operator bool() const { return valid_; }
    size_t size() const { return 0; }
    size_t read(uint8_t *, size_t) { return 0; }
    size_t write(const uint8_t *, size_t) { return 0; }
    void flush() {}
    void close() {}
private:
    bool valid_;
};
struct FakeLittleFS {
    bool slotExists = true;
    unsigned openCalls = 0;
    unsigned replaceCalls = 0;
    bool exists(const char *) const { return slotExists; }
    size_t totalBytes() const { return 64 * 1024; }
    size_t usedBytes() const { return 0; }
    File open(const char *, const char *) { ++openCalls; return File(false); }
    bool remove(const char *) { ++replaceCalls; return true; }
    bool rename(const char *, const char *) { return true; }
};
FakeLittleFS LittleFS;
#include "horizon/HzWalletRuntime.h"
int main() {
    HzWallet::HorizonWalletRuntime wallet;
    assert(wallet.checkReset() == HzWallet::Result::StorageUncertain);
    assert(LittleFS.replaceCalls == 0);
    LittleFS.openCalls = 0;
    assert(wallet.open(0x12345678u) == HzWallet::BootResult::IoError);
    assert(LittleFS.openCalls == 2);
    assert(LittleFS.replaceCalls == 0); // Never initialize over unreadable existing data.

    HzWallet::HorizonWalletSlots slots;
    uint8_t bytes[HzWallet::kSnapshotBytes]{};
    size_t used = 0;
    LittleFS.slotExists = false;
    assert(wallet.checkReset() == HzWallet::Result::StorageUncertain);
    HzWallet::HorizonWalletRuntime fresh;
    assert(fresh.checkReset() == HzWallet::Result::Ok);
    assert(!fresh.ledger().ready() && LittleFS.replaceCalls == 0);
    assert(slots.read(0, bytes, sizeof(bytes), used) == HzWallet::WalletSlots::Read::Missing);
}
"""
    with tempfile.TemporaryDirectory(prefix="horizon-wallet-fs-") as tmp:
        cpp = Path(tmp) / "wallet_fs.cpp"
        exe = Path(tmp) / "wallet_fs"
        cpp.write_text(source, encoding="utf-8")
        # Runtime's platform include resolves to this empty shim; the fixture
        # deliberately declares its File/LittleFS doubles before including it.
        (Path(tmp) / "LittleFS.h").write_text("#pragma once\n", encoding="utf-8")
        command = [
            compiler, "-std=c++17", "-Wall", "-Wextra", "-Werror",
            "-DARDUINO_ARCH_ESP32", "-DHORIZON_PANEL_35",
            "-I", tmp, "-I", str(ROOT / "src"), "-x", "c++", str(cpp), "-o", str(exe),
        ]
        if os.environ.get("HORIZON_WALLET_FS_SANITIZE") == "1":
            command[1:1] = ["-O1", "-g", "-fno-omit-frame-pointer", "-fsanitize=address,undefined"]
        subprocess.run(command, cwd=ROOT, check=True)
        subprocess.run([str(exe)], cwd=ROOT, check=True)
    print("Wallet filesystem fail-closed adapter PASS")


if __name__ == "__main__":
    main()
