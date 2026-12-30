"""Pinned, reversible device-ui receive/log patch shared by both build paths.

No cryptography or history migration. Enlarges the RAM buffer only; the
serialized header and length-delimited record format remain unchanged.
"""
from pathlib import Path

VIEW_HASHES = (
    'bbfb41161aa4db54f16f035ddd3d2373cba8febe56b963cf8a37fe7951336c58',
    'b56b241a2dda6bace7ba371c5f4a5c74af336c27275f74e25911c873d70e4c20',
)
LOG_HASH = 'ccdf8759ec145fc45d2b306f0ae3fd26d23e1f4650775fd457bb803bbb5b7416'


def patch(old, new):
    return (old.encode(), new.encode(), 1)


# The 3.5" Horizon panel has no physical keyboard. Wire(0) has already
# been relinquished at this point. Touch, RTC and J13 use LGFX on port 1.
GUI_HASH = "1a50fbfc3f3dc51246782c13f8aa5c46d22a64e989e5819f21262b9720a9d20a"
GUI_PATCHES = (
    patch("""    I2CKeyboardScanner scanner;
    keyboardDriver = scanner.scan();""",
          """#if defined(HORIZON_PANEL_35)
    keyboardDriver = nullptr;
#else
    I2CKeyboardScanner scanner;
    keyboardDriver = scanner.scan();
#endif"""),
)


VIEW_PATCHES = (
    patch('        ILOG_INFO("received text message \'%s\'", (const char *)p.decoded.payload.bytes);',
          '''        // Horizon: protobuf bytes are not a C string. Reject ambiguous
        // embedded NUL instead of displaying/logging different messages.
        const size_t textSize = p.decoded.payload.size;
        if (textSize > sizeof(p.decoded.payload.bytes) || textSize > messagePayloadSize) {
            ILOG_WARN("text rejected: invalid payload length");
            return false;
        }
        char text[messagePayloadSize + 1];
        for (size_t i = 0; i < textSize; ++i) {
            if (p.decoded.payload.bytes[i] == 0) {
                ILOG_WARN("text rejected: embedded NUL");
                return false;
            }
            text[i] = (char)p.decoded.payload.bytes[i];
        }
        text[textSize] = 0;'''),
    patch('view->newMessage(p.from, p.to, p.channel, (const char *)p.decoded.payload.bytes, time);',
          'view->newMessage(p.from, p.to, p.channel, text, time);'),
)
# Keep the exact 2.8.4 transformation accepted for in-place upgrades.
PREVIOUS_VIEW_PATCHES = VIEW_PATCHES
VIEW_PATCHES = VIEW_PATCHES + (
    patch('''                default:
                    ILOG_ERROR("unsupported module config variant: %u", module.which_payload_variant);''',
          '''                case meshtastic_ModuleConfig_statusmessage_tag:
                case meshtastic_ModuleConfig_traffic_management_tag:
                case meshtastic_ModuleConfig_tak_tag:
                case meshtastic_ModuleConfig_mesh_beacon_tag:
                    // Known firmware settings without a Hermes editor. Do not
                    // overwrite them or fail the rest of configuration sync.
                    ILOG_DEBUG("module config has no local editor: %u", module.which_payload_variant);
                    break;
                default:
                    ILOG_WARN("unsupported module config variant: %u", module.which_payload_variant);'''),
    patch('ILOG_CRIT("meshqueue full!?");',
          'ILOG_WARN("radio TX queue unavailable/full: free=%u max=%u result=%d packet=%u", (unsigned)q.free, (unsigned)q.maxlen, (int)q.res, (unsigned)q.mesh_packet_id);'),
    patch('''            default: {
                ILOG_ERROR("unhandled fromRadio packet variant: %u", from.which_payload_variant);''',
          '''            case meshtastic_FromRadio_region_presets_tag:
                // Firmware catalog, not an error and not user configuration.
                ILOG_DEBUG("region preset catalog received (no local editor)");
                break;
            default: {
                ILOG_WARN("unhandled fromRadio packet variant: %u", from.which_payload_variant);'''),
)

PREVIOUS_DIAGNOSTIC_PATCHES = VIEW_PATCHES
VIEW_PATCHES = VIEW_PATCHES + (
    patch('    requestRingtone(myNodeNum);',
          '''#if !MESHTASTIC_EXCLUDE_EXTERNALNOTIFICATION
    requestRingtone(myNodeNum);
#endif'''),
)

PREVIOUS_REPLAY_PATCHES = VIEW_PATCHES
VIEW_PATCHES += (
    patch('''        if (configCompleted && !messagesRestored)
            restoreTextMessages();
        else {''', '''        if (configCompleted && !messagesRestored) {
            // Horizon 13-02. Keep one log reader and original callback order.
            // Yield between batches, also when a single FS operation is slow.
            const uint32_t started = millis();
            for (unsigned i = 0; i < 8 && !messagesRestored && configCompleted; ++i) {
                restoreTextMessages();
                if (uint32_t(millis() - started) >= 4u)
                    break;
            }
        } else {'''),
    patch('        view->notifyRestoreMessages(msgTotalSize * 100 / log.size());',
          '''        const auto total = log.size();
        if (total)
            view->notifyRestoreMessages(uint64_t(msgTotalSize) * 100 / total);'''),
)

PREVIOUS_QUEUE_PATCHES = VIEW_PATCHES
VIEW_PATCHES += (
    patch('    view->packetReceived(p);',
          '    view->packetReceived(p);\n'
          '    extern bool horizonUiConsumedPrivate(const void *);\n'
          '    const bool horizonHandled = horizonUiConsumedPrivate(view);'),
    patch('        ILOG_ERROR("unhandled meshpacket portnum: %u", p.decoded.portnum);',
          '        if (p.decoded.portnum == meshtastic_PortNum_PRIVATE_APP && horizonHandled) return true;\n'
          '        ILOG_ERROR("unhandled meshpacket portnum: %u", p.decoded.portnum);'),
    patch('                const meshtastic_QueueStatus &q = from.queueStatus;',
          '                const meshtastic_QueueStatus &q = from.queueStatus;\n'
          '                extern void horizonUiQueueStatus(unsigned, unsigned);\n'
          '                horizonUiQueueStatus(q.free, q.maxlen);'),
)

PREVIOUS_RECONNECT_PATCHES = VIEW_PATCHES
VIEW_PATCHES += (
    patch('        myNodeNum = info.my_node_num;',
          '        if (info.my_node_num && info.my_node_num != UINT32_MAX) myNodeNum = info.my_node_num;'),
    patch('                view->notifyDisconnected(info);',
          '''                view->notifyDisconnected(info);
                // Wait for the new connection's MyInfo even after boot.
                myNodeNum = 0;
                setConfigRequested(true);'''),
    patch('''            if (client->isConnected() && view->getState() == MeshtasticView::eBootScreenDone) {''',
          '''            // A rejected request or missing reply after reconnect must
            // not strand the radio. Reuse the existing ten-second check.
            const auto hzState = view->getState();
            if (client->isConnected() &&
                (hzState == MeshtasticView::eBootScreenDone ||
                 (!myNodeNum && hzState > MeshtasticView::eBootScreenDone &&
                  hzState != MeshtasticView::eProgrammingMode && hzState != MeshtasticView::eEnterProgrammingMode))) {'''),
    patch('''        client->send(
            meshtastic_ToRadio{.which_payload_variant = meshtastic_ToRadio_want_config_id_tag, .want_config_id = configId++});
        requestConfigRequired = false;''',
          '''        // Measure the retry interval from this request, not the previous poll.
        if (!myNodeNum) time(&lastrun10);
        // send() may itself report a disconnect and re-arm the flag.
        requestConfigRequired = false;
        client->send(
            meshtastic_ToRadio{.which_payload_variant = meshtastic_ToRadio_want_config_id_tag, .want_config_id = configId++});'''),
)

# Identical in device-ui f77bb70 and the pinned standalone fork 9ec70c8.
# LogRotate::clear returns an error flag (true on failure).
ROTATE_HASH = '21ee85a4017a68a08e1b5a025d44dbbe8bf5dc8af2cad2f0fc088221809d14de'
ROTATE_PATCHES = (
    patch('    File root = _fs.open(rootDirName);\n\n    int count = 0;',
          '    currentFile.close();\n'
          '    rootDir.close();\n'
          '    File root = _fs.open(rootDirName);\n'
          '    if (!root || !root.isDirectory()) return true;\n\n    int count = 0;'),
    patch('    ILOG_DEBUG("removed %d logs in %d ms", count, millis() - start);',
          '    root.close();\n'
          '    if (error) return true;\n'
          '    File check = _fs.open(rootDirName);\n'
          '    if (!check || !check.isDirectory()) return true;\n'
          '    File remaining = check.openNextFile();\n'
          '    if (remaining) return true;\n'
          '    check.close();\n'
          '    currentLogRead = maxLogNum = 0;\n'
          '    ILOG_DEBUG("removed %d logs in %d ms", count, millis() - start);'),
)

LOG_PATCHES = (
    patch('uint8_t bytes[messagePayloadSize];', 'uint8_t bytes[messagePayloadSize + 1]; // RAM terminator, not serialized'),
    patch('assert(_len < messagePayloadSize);', 'assert(_len <= messagePayloadSize);'),
    patch('        memcpy(bytes, msg, _len);',
          '''        if (_len)
            memcpy(bytes, msg, _len);
        bytes[_len] = 0;'''),
    patch('if (len && _size < messagePayloadSize)', 'if (len && _size <= messagePayloadSize)'),
)


# The RGB scanout and the LVGL arena otherwise compete for the same PSRAM bus.
# This is a task-context draw buffer, NOT an ISR allocation or the retired RGB patch.
DRAW_HASH = '4a7086832dfd392fe6388f5374c0566291b1e9b8588ae7fe32847a7283adc0a0'
DRAW_PATCHES = (patch('#elif defined(BOARD_HAS_PSRAM)\n    assert(ESP.getFreePsram());',
'''#elif defined(HORIZON_PANEL_50)
    // RGB565: ten lines in SRAM, one synchronous flush into the PSRAM framebuffer.
    // Do not fall back to PSRAM: that silently restores the bandwidth contention.
    static_assert(LV_COLOR_DEPTH == 16, "Horizon RGB draw buffer requires RGB565");
    bufsize = lgfx->screenWidth * 10u * sizeof(uint16_t);
    buf1 = (lv_color_t *)heap_caps_aligned_alloc(64, bufsize, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    if (buf1 == nullptr) {
        ILOG_CRIT("Horizon: cannot allocate %u-byte internal RGB draw buffer", (unsigned)bufsize);
        abort();
    }
    ILOG_INFO("Horizon: RGB draw buffer SRAM=%u bytes; scanout remains PSRAM", (unsigned)bufsize);
    lv_display_set_buffers(this->display, buf1, nullptr, bufsize, LV_DISPLAY_RENDER_MODE_PARTIAL);
#elif defined(BOARD_HAS_PSRAM)
    assert(ESP.getFreePsram());'''),)

# The historical boot patch edited this header before draw-buffer management
# existed, without a backup. Accept only the exact black-fill variant as a
# second stock input. It becomes its own verified rollback baseline.
DRAW_BLACK_HASH = '0ada484a29d23e3ee4665c3b5cc41f0ed317f57331d31bc7b5f92c2fce7cf2f9'
DRAW_BOOT_PATCHES = (patch('color565(0x3D, 0xDA, 0x83)',
                           'color565(0x00, 0x00, 0x00)'),)


def prepare_draw(path, manager, revert=False):
    errors = []
    for digest, patches, previous in (
        (DRAW_HASH, DRAW_PATCHES + DRAW_BOOT_PATCHES, (DRAW_PATCHES,)),
        (DRAW_BLACK_HASH, DRAW_PATCHES, ()),
    ):
        try:
            return manager.prepare_managed(str(path), digest, patches,
                                           revert=revert, previous=previous)
        except ValueError as exc:
            errors.append(str(exc))
    raise ValueError('; '.join(errors))


def prepare(root, manager, revert=False):
    """Preflight both files before changing either; unknown sources fail closed."""
    root = Path(root)
    view = str(root / 'source/graphics/common/ViewController.cpp')
    errors = []
    for digest in VIEW_HASHES:
        try:
            item = manager.prepare_managed(view, digest, VIEW_PATCHES, revert=revert,
                                           previous=(PREVIOUS_RECONNECT_PATCHES, PREVIOUS_QUEUE_PATCHES,
                                                     PREVIOUS_REPLAY_PATCHES, PREVIOUS_DIAGNOSTIC_PATCHES,
                                                     PREVIOUS_VIEW_PATCHES))
            break
        except ValueError as exc:
            errors.append(str(exc))
    else:
        raise ValueError('; '.join(errors))
    items = [item, manager.prepare_managed(str(root / 'include/util/LogMessage.h'),
                                          LOG_HASH, LOG_PATCHES, revert=revert)]
    gui = root / 'source/graphics/DeviceGUI.cpp'
    if digest == VIEW_HASHES[0] and (gui.exists() or Path(str(gui) + '.stock-horizon').exists()):
        items.append(manager.prepare_managed(str(gui), GUI_HASH, GUI_PATCHES, revert=revert))
    rotate = root / 'source/util/LogRotate.cpp'
    if rotate.exists() or Path(str(rotate) + '.stock-horizon').exists():
        items.append(manager.prepare_managed(str(rotate), ROTATE_HASH, ROTATE_PATCHES, revert=revert))
    draw = root / 'include/graphics/driver/LGFXDriver.h'
    # Minimal historical fixtures may omit the graphics driver entirely.
    if draw.exists() or Path(str(draw) + '.stock-horizon').exists():
        items.append(prepare_draw(draw, manager, revert=revert))
    return items


def installed(libdeps):
    return sorted(p.parent.parent.parent.parent for p in
                  Path(libdeps).glob('*/source/graphics/common/ViewController.cpp'))

if __name__ == '__main__':
    import argparse
    import importlib.util
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('root', help='installed device-ui root')
    parser.add_argument('--revert', action='store_true')
    args = parser.parse_args()
    spec = importlib.util.spec_from_file_location('horizon_text_manager', Path(__file__).with_name('overlay.py'))
    manager = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(manager)
    items = prepare(args.root, manager, revert=args.revert)
    for item in items:
        (manager.revert_managed if args.revert else manager.apply_managed)(item, False)
