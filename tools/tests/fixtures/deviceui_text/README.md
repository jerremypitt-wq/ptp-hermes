# Pinned device-ui journal fixture

`LogMessage.h` and `ILogEntry.h` are unmodified sources from Meshtastic
[device-ui f77bb709cd83449467520d14344308c63690b624](https://github.com/meshtastic/device-ui/tree/f77bb709cd83449467520d14344308c63690b624/include/util),
also identical in the pinned fork 9ec70c8aedbf23e5ef8accb4246bd4cbcac82c77.
Original GPL-3.0 licensing applies. LogMessage SHA-256 is checked by
`fw/deviceui_text.py`; ViewController fixtures live in `../meshtastic_pki`.
`receive.cpp` is the host harness, not upstream code. It executes the patched
text case verbatim with fake view/log transport, and the actual LogMessageEnv
serializer/deserializer. This is not a full controller, filesystem, wire,
cryptography or device test.
