# Pinned sources for the outgoing-DM audit

These gzip files contain complete, unmodified LF source files, compressed with
`gzip -n`. They are test fixtures, not code linked into the firmware. The
upstream Meshtastic firmware and both device-ui repositories are GPL-3.0;
their original licenses apply to these files.

| Fixture | Source and commit | SHA-256 of uncompressed LF source |
|---|---|---|
| `Router.cpp.gz` | [Meshtastic firmware `8e6a88d`](https://github.com/meshtastic/firmware/blob/8e6a88d06f44cad26f1e8d7cd402939ccacb9b4c/src/mesh/Router.cpp) | `d3b4178cdb1ef81a130d70bbe702e857f7ffddae592e551cc907f580ab165620` |
| `CryptoEngine.cpp.gz` | [Meshtastic firmware `8e6a88d`](https://github.com/meshtastic/firmware/blob/8e6a88d06f44cad26f1e8d7cd402939ccacb9b4c/src/mesh/CryptoEngine.cpp) | `4a4b8385eceef33c647c7cf868a8518218fe20873d01260473271be4d5c4056d` |
| `TextMessageModule.cpp.gz` | [Meshtastic firmware `8e6a88d`](https://github.com/meshtastic/firmware/blob/8e6a88d06f44cad26f1e8d7cd402939ccacb9b4c/src/modules/TextMessageModule.cpp) | `3660600a038958c059ac1069cf172742259b4660bcc1de26daac7399057d9719` |
| `ViewController-upstream.cpp.gz` | [Meshtastic device-ui `f77bb70`](https://github.com/meshtastic/device-ui/blob/f77bb709cd83449467520d14344308c63690b624/source/graphics/common/ViewController.cpp) | `bbfb41161aa4db54f16f035ddd3d2373cba8febe56b963cf8a37fe7951336c58` |
| `ViewController-fork.cpp.gz` | [device-ui fork `9ec70c8`](https://github.com/jerremypitt-wq/device-ui/blob/9ec70c8aedbf23e5ef8accb4246bd4cbcac82c77/source/graphics/common/ViewController.cpp) | `b56b241a2dda6bace7ba371c5f4a5c74af336c27275f74e25911c873d70e4c20` |

`test_meshtastic_pki_path.py` checks hashes and project pins, extracts both
actual device-ui text-send methods and the pinned router's four encode
functions, then compiles them with the real Horizon adapter and pinned nanopb
Data schema from `../overlay/proto_test_sources.tar.gz`. The transport,
NodeDB, channel, crypto, signature and lock are **test doubles**. It exercises
explicit PKI, unknown/bad UI keys, a missing radio key, ham mode, a missing
private key, encryption failure, both PKI/XEdDSA build options, all 0–232-byte
text lengths, and a non-PKI negative control. Successful fake ciphertext is not
encrypted and the fake signature is not valid. The UI-to-radio wire,
actual cryptography, authenticated identity, receipt, external UART radio,
persistence and hardware are not tested.

`test_overlay_storage.py` also validates exact hash, patch, backups and revert
for `CryptoEngine.cpp` and `TextMessageModule.cpp`; the two changes suppress
specific embedded-radio log statements without altering cryptographic code or
stored messages. Other logging paths are not covered. When a pinned dependency
changes, obtain and audit the new full source and update the hashes, fixtures,
tests and overlay deliberately; do not bypass the preflight.
