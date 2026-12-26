"""Regression checks for the map screen without a board or the firmware fork.

These are *not* a substitute for building/flashing the firmware: LVGL and the
Elecrow touch controller must still be tested on the device.
"""
from pathlib import Path
import random
import re
import shutil
import subprocess
import unittest

ROOT = Path(__file__).resolve().parents[3]
UI = (ROOT / "src/horizon/HorizonMapUI.cpp").read_text(encoding="utf-8")
CORE = (ROOT / "src/horizon/HorizonUI.cpp").read_text(encoding="utf-8")
DRIVER = (ROOT / "src/horizon/HorizonDisplay.cpp").read_text(encoding="utf-8")
STORE = (ROOT / "src/horizon/HorizonMap.cpp").read_text(encoding="utf-8")
VIEW = (ROOT / "src/horizon/HorizonView.cpp").read_text(encoding="utf-8")
CHAT = (ROOT / "src/horizon/HorizonChatUI.cpp").read_text(encoding="utf-8")
BOARD = (ROOT / "src/horizon/HorizonBoard.cpp").read_text(encoding="utf-8")
PANEL_H = (ROOT / "src/horizon/HorizonBoard.h").read_text(encoding="utf-8")
STC = (ROOT / "src/horizon/HorizonStc.cpp").read_text(encoding="utf-8")
STC_H = (ROOT / "src/horizon/HorizonStc.h").read_text(encoding="utf-8")
CONFIG = (ROOT / "src/horizon/HorizonConfig.cpp").read_text(encoding="utf-8")
SETUP = (ROOT / "src/horizon/HorizonSetupUI.cpp").read_text(encoding="utf-8")
SOUND = (ROOT / "src/horizon/HorizonSound.cpp").read_text(encoding="utf-8")
VIEW_SRC = (ROOT / "src/horizon/HorizonView.cpp").read_text(encoding="utf-8")


class MapUiContracts(unittest.TestCase):
    def test_map_navigation_and_contact_picker(self):
        self.assertNotIn("addHomeButton(", UI)
        self.assertIn("if (current != Screen::MAP)", CORE)
        self.assertIn("m->drawing ? cbAreaTool : cbBack", UI)
        self.assertIn("lv_obj_add_event_cb(flt, cbMapFilter,", UI)
        self.assertIn('mapPickMode ? "Кому отправить точку" : nullptr', CHAT)

    def test_cover_cannot_expose_background(self):
        for map_w, map_h in ((480, 320), (624, 416), (720, 480), (800, 480), (960, 640)):
            for w, h in ((480, 298), (480, 320), (320, 458), (320, 480), (800, 450), (800, 480)):
                for zoom in (1, 1.5, 2, 3):
                    scale = max(w / map_w, h / map_h) * zoom
                    self.assertGreaterEqual(map_w - w / scale, -1e-6)
                    self.assertGreaterEqual(map_h - h / scale, -1e-6)
                    for ox, oy in ((0, 0), (map_w - w / scale, map_h - h / scale)):
                        for x, y in ((0, 0), (w - 1, h - 1)):
                            self.assertTrue(0 <= int(ox + x / scale) < map_w)
                            self.assertTrue(0 <= int(oy + y / scale) < map_h)

    def test_visible_markers_roundtrip(self):
        rng = random.Random(42)
        for map_w, map_h in ((480, 320), (624, 416), (720, 480), (800, 480), (960, 640)):
            for w, h in ((480, 298), (320, 458), (800, 450)):
                for zoom in (1, 1.5, 2, 3):
                    scale = max(w / map_w, h / map_h) * zoom
                    for _ in range(3000):
                        ox = rng.uniform(0, map_w - w / scale)
                        oy = rng.uniform(0, map_h - h / scale)
                        xpm, ypm = rng.randrange(1001), rng.randrange(1001)
                        dx = (xpm * (map_w - 1) / 1000 - ox) * scale
                        dy = (ypm * (map_h - 1) / 1000 - oy) * scale
                        sx = int(dx + (0.5 if dx >= 0 else -0.5))
                        sy = int(dy + (0.5 if dy >= 0 else -0.5))
                        if 0 <= sx < w and 0 <= sy < h:
                            gotx = int((ox + sx / scale) * 1000 / (map_w - 1) + 0.5)
                            goty = int((oy + sy / scale) * 1000 / (map_h - 1) + 0.5)
                            self.assertLessEqual(abs(gotx - xpm), 2)
                            self.assertLessEqual(abs(goty - ypm), 2)

    def test_new_image_and_pan_cache_contract(self):
        self.assertIn("constexpr int kMinMapUnit = 160", UI)
        self.assertIn("constexpr int kMaxMapUnit = 320", UI)
        self.assertIn("bytes == (size_t)12 * unit * unit", UI)
        self.assertIn("m->mapW = 3 * unit;", UI)
        self.assertIn("m->mapH = 2 * unit;", UI)
        # 800x480 имеет пропорции 5:3, поэтому X и Y масштабируются раздельно.
        self.assertIn("float factorX = preview ? m->previewW / (float)m->mapW : 1.0f;", UI)
        self.assertIn("float factorY = preview ? m->previewH / (float)m->mapH : 1.0f;", UI)
        self.assertIn("constexpr int kOldMapW = 480", UI)
        self.assertIn("constexpr int kPrevMapW = 800", UI)
        self.assertIn("constexpr int kPrevMapH = 480", UI)
        self.assertIn("m->previewW = kPrevMapW;", UI)
        self.assertIn("m->previewW = kOldMapW;", UI)
        self.assertIn("m->mapW == kOldMapW", UI)
        self.assertIn("gmMapFilePath(previewPath, sizeof(previewPath), m->tab, true)", UI)
        self.assertIn("m->sampleX.resize(m->viewW)", UI)
        self.assertIn("m->mapReady = true;", UI)
        self.assertIn("m->mapLoadTried = true;", UI)
        self.assertIn("bool stream = !preview && !m->mapBuf;", UI)
        self.assertIn("m->rowCache.resize(srcW);", UI)
        self.assertIn("file.seek(offset)", UI)
        build = UI.split("void HorizonUI::buildMap(void)", 1)[1].split("void HorizonUI::mapRefreshMarkers(void)", 1)[0]
        start = build.split("if (m->mapW > kOldMapW)", 1)[1].split("// Старый файл маленький", 1)[0]
        self.assertIn("readMapFile(previewPath", start)
        self.assertNotIn("HZMAP_ALLOC(bytes)", start)  # не просить 1.2 МБ для открытия
        self.assertLess(build.index("if (!m->mapReady)"), build.index("horizonSetMapLandscape"))
        self.assertIn('showMenu();\n            toast("Карта: неверный размер файла', build)
        self.assertIn('showMenu(); // сам освободит карту и вернёт ориентацию\n            toast("Карта: не хватает памяти', build)
        self.assertIn('&& !renderView(m)', build)
        self.assertIn('m->frameReady || m->framePending', build)
        self.assertIn('if (!m->viewBuf && m->previewBuf)', build)
        self.assertIn('if (!m->viewBuf && m->mapBuf)', build)
        self.assertIn("constexpr uint32_t kPanFrameMs = 40", UI)
        self.assertIn("if (m->framePending)", UI)
        self.assertIn("moveMarkers(m);", UI)
        pressing = UI.split("} else if (code == LV_EVENT_PRESSING)", 1)[1].split("} else if (code == LV_EVENT_RELEASED)", 1)[0]
        self.assertNotIn("mapRefreshMarkers", pressing)
        self.assertIn("clampView(m)", pressing)

    def test_two_pane_layouts_follow_metrics(self):
        """Планшетные экраны «список + содержимое»: чаты и контакты.

        800x480 - альбом, поэтому делим ширину (paneSplit), а не высоту.
        На 3.5" режим выключен (twoPane=false) и всё остаётся однопанельным.
        """
        self.assertIn("m.twoPane = (w > h);", BOARD)
        self.assertIn("m.paneSplit = (int16_t)(w * 30 / 100);", BOARD)
        self.assertIn("bool twoPane;", PANEL_H)
        # Чаты: навигация слева, переписка и строка ввода - справа от шва.
        self.assertIn("if (chatPaneX() > 0)\n        buildChatNav(top);", CHAT)
        self.assertIn("const int16_t cx = chatPaneX();", CHAT)
        self.assertIn("lv_obj_set_size(nav, m.paneSplit, H() - top - 2);", CHAT)
        # Контакты: список слева, карточка справа, обе в одном экране.
        self.assertIn("const int16_t listW = m.twoPane ? m.paneSplit + 74 : W();", CHAT)
        self.assertIn("contactPane = lv_obj_create(scr);", CHAT)
        self.assertIn("buildContactCardInto(contactPane, cardNode);", CHAT)
        # Карточка одна на оба режима: отдельный экран 3.5" и панель планшета.
        self.assertIn("void HorizonUI::buildContactCardInto(lv_obj_t *parent, uint32_t node)", CHAT)
        self.assertIn('if (HorizonBoard::ui().twoPane) {', CHAT)
        # Выбор контакта обновляет только правую панель - без пересборки
        # экрана (иначе мигает статусбар и сбрасывается скролл списка).
        self.assertIn("if (current == Screen::CONTACTS && contactPane && lv_obj_is_valid(contactPane)) {", CHAT)
        self.assertIn("lv_obj_clean(contactPane);", CHAT)
        # Выбранный контакт подсвечен - иначе непонятно, чья карточка справа.
        self.assertIn("HorizonTheme::styleButton(b, cardInline && cardNode == r.id);", CHAT)
        # Панель умирает вместе с экраном (clearScreen), иначе висячий указатель.
        self.assertRegex(CORE, r"contactPane = nullptr;")

    def test_tool_panes_share_one_screen(self):
        """Инструменты Mesh на планшете: меню слева, содержимое справа."""
        tools = (ROOT / "src/horizon/HorizonToolsUI.cpp").read_text(encoding="utf-8")
        self.assertIn("lv_obj_t *HorizonUI::ensureToolNav(void)", tools)
        self.assertIn("host = ensureToolNav();", tools)
        self.assertIn("lv_obj_set_size(toolNav, m.paneSplit, h);", tools)
        self.assertIn("lv_obj_set_size(toolPane, W() - m.paneSplit, h);", tools)
        self.assertIn("lv_obj_clean(toolPane);", tools)
        # Подсветка выбранного пункта обновляется при переключении инструмента.
        self.assertIn("HorizonTheme::styleButton(b, (int)i == (int)toolSel);", tools)
        self.assertIn("self->toolSel = (uint8_t)(id >= 0 && id < 5 ? id : 0);", tools)
        # Указатели панелей зануляются при смене экрана (иначе висячий доступ).
        self.assertIn("toolNav = toolPane = nullptr;", CORE)

    def test_about_screen_reports_real_panel(self):
        """«О ПТП» показывает профиль сборки, а не зашитую строку про 3.5"."""
        setup = (ROOT / "src/horizon/HorizonSetupUI.cpp").read_text(encoding="utf-8")
        self.assertIn('"Плата: %s", HorizonBoard::profileName()', setup)
        self.assertNotIn('"Плата: Elecrow CrowPanel Advance 3.5', setup)
        self.assertIn('"CrowPanel Advance 5.0\\"', BOARD)
        self.assertIn('"CrowPanel Advance 7.0\\"', BOARD)

    def test_about_uses_build_version_and_only_public_device_fields(self):
        about = SETUP.split("void HorizonUI::buildSetAbout(void)", 1)[1].split("\n}", 1)[0]
        self.assertIn('"Horizon OS v.%s", HorizonStrings::kFirmwareVersion', about)
        self.assertIn("HorizonRtc::instance()", about)
        self.assertIn("used <= total", about)
        self.assertIn("LV_LABEL_LONG_WRAP", about)
        self.assertIn("LV_OBJ_FLAG_HIDDEN", about)
        self.assertNotIn("HorizonBrand::meaning", about)
        self.assertEqual(set(re.findall(r"cfg\.(\w+)", about)),
                         {"callsign", "generalCh", "groupCh", "announceCh", "lang"})

    def test_fs_mount_must_not_format_user_data_on_error(self):
        main = (ROOT / "src/main.cpp").read_text(encoding="utf-8")
        self.assertIn("#if defined(HORIZON_UI)\n#define FSBegin() LittleFS.begin(false)", main)

    def test_rotation_and_touch_share_coordinates(self):
        self.assertIn("this->tft->setRotation(enabled ? 3 : 0)", DRIVER)
        self.assertIn("lv_display_set_resolution(this->getDisplay(), enabled ? 480 : 320, enabled ? 320 : 480)", DRIVER)
        self.assertIn("horizonSetMapLandscape(view->getDisplayDriver(), true)", UI)
        self.assertIn("horizonSetMapLandscape(view->getDisplayDriver(), false)", CORE)
        self.assertIn("lv_obj_get_coords(m->img, &crd)", UI)
        self.assertIn("int lx = pt.x - crd.x1", UI)
        self.assertIn("int ly = pt.y - crd.y1", UI)
        self.assertIn("lv_obj_set_style_pad_all(box, 0, LV_PART_MAIN)", UI)
        self.assertIn("lv_obj_set_style_pad_all(m->markers, 0, LV_PART_MAIN)", UI)
        self.assertIn("addStatusBar(scr);", UI)

    def test_fullscreen_map_dimmed_status_and_filter_groups(self):
        build = UI.split("void HorizonUI::buildMap(void)", 1)[1].split("void HorizonUI::mapRefreshMarkers(void)", 1)[0]
        self.assertIn("m->viewY = 0;", build)
        self.assertIn("m->viewH = H();", build)
        self.assertLess(build.index("lv_obj_t *box = lv_obj_create(scr);"), build.index("addStatusBar(scr);"))
        self.assertIn("lv_obj_set_style_bg_color(bar, gmColor(0x0A0D0C), LV_PART_MAIN);", build)
        self.assertIn("lv_obj_set_style_bg_opa(bar, LV_OPA_60, LV_PART_MAIN);", build)
        self.assertNotIn("lv_obj_set_style_bg_opa(bar, LV_OPA_TRANSP", build)
        self.assertIn("lv_obj_set_style_border_width(bar, 0, LV_PART_MAIN);", build)
        self.assertIn("lv_obj_set_style_text_color(bar, gmColor(0xFFFFFF), LV_PART_MAIN);", build)
        self.assertIn("lv_obj_remove_flag(bar, LV_OBJ_FLAG_CLICKABLE);", build)
        self.assertIn('lv_label_set_text(bl, "<");', build)
        # Кнопки карты привязаны к статусбару, а их размеры - к метрикам
        # (на 5"/7" крупнее: карту листают в перчатках).
        self.assertIn("gStatusH() + (mm.compact ? 4 : mm.gap)", build)
        self.assertIn("const int16_t ctrlH = mm.compact ? 32 : 48;", build)
        self.assertIn("lv_obj_set_pos(flt, W() - ctrlW - ctrlX, gStatusH()", build)
        self.assertIn("lv_image_set_src(fl, &kFilterIcon);", build)
        self.assertNotIn('lv_label_set_text(fl, "Фильтры")', build)
        panel = UI.split("void HorizonUI::mapBuildFilterPanel(void)", 1)[1].split("void HorizonUI::cbMapFilter(lv_event_t *e)", 1)[0]
        self.assertIn('sectionLabel(panel, "По типу");', panel)
        self.assertIn('sectionLabel(panel, "По доступу");', panel)
        self.assertLess(panel.index('sectionLabel(panel, "По типу");'), panel.index("for (int i = 0; i < 7; i++)"))
        self.assertIn("if (i == 5)\n            sectionLabel(panel, \"По доступу\");", panel)
        self.assertNotIn('lv_label_set_text(title, profileSectionTitle("maps"', build)
        self.assertNotIn('"[x]"', UI)
        self.assertIn("styleMapFilter(b, on);", panel)
        self.assertIn("styleMapFilter(btn, on);", UI)
        self.assertIn("styleMapFilter(btn, true);", UI)
        self.assertIn("m->filterRows[i] = b;", panel)
        reset = UI.split("void HorizonUI::cbMapFilterReset(lv_event_t *e)", 1)[1]
        self.assertIn("m->filterRows[i]", reset)
        self.assertNotIn("self->mapBuildFilterPanel()", reset)  # не удалять кнопку во время тапа

    def test_filter_bitmap_descriptor_compiles_as_cpp17(self):
        """Битмап-дескриптор значка должен собираться как C++17 (как MapUI.cpp)."""
        bitmap = UI.split("// 20x20 alpha-mask triangle", 1)[1].split("// Карта 3:2 от 480×320", 1)[0]
        self.assertNotIn("\n    .header.magic =", bitmap)  # not a C++17 initializer
        self.assertIn("icon.header.magic = LV_IMAGE_HEADER_MAGIC;", bitmap)
        self.assertIn("icon.data = kFilterPixels;", bitmap)
        rows = [line.count("0xFF") for line in bitmap.splitlines() if "0x" in line]
        self.assertEqual(rows, [0]*5 + list(range(18, 0, -2)) + [0]*6)
        compiler = shutil.which("g++")
        if not compiler:
            self.skipTest("g++ is not installed; run the firmware compiler too")
        stub = """#include <stdint.h>
#define LV_ATTRIBUTE_MEM_ALIGN
#define LV_IMAGE_HEADER_MAGIC 0x19
#define LV_COLOR_FORMAT_A8 1
struct image_header { unsigned magic, cf, flags, w, h, stride; };
struct lv_image_dsc_t { image_header header; unsigned data_size; const uint8_t *data; };
// 20x20 alpha-mask triangle""" + bitmap
        result = subprocess.run([compiler, "-std=gnu++17", "-fsyntax-only", "-x", "c++", "-"],
                                input=stub, text=True, capture_output=True)
        self.assertEqual(result.returncode, 0, result.stderr)

    def test_form_draft_survives_contact_picker(self):
        self.assertIn("s == Screen::CONTACTS && mapPickMode", CORE)
        self.assertIn("m->formDraft = true", UI)
        self.assertIn("self->mapPickMode = true", UI)
        self.assertIn("self->mapPickPeer = id", (ROOT / "src/horizon/HorizonChatUI.cpp").read_text(encoding="utf-8"))
        self.assertIn("m->draftName", UI)
        self.assertIn("m->draftComment", UI)
        self.assertIn('"Публичная\\nЧастная\\nПоделиться"', UI)
        self.assertIn('std::string group = chatSectionTitle(1);', UI)
        self.assertIn(r'canSelectGlobal ? "Общая\n" + group : group', UI)
        self.assertIn("vDest - (canSelectGlobal ? 0 : 1)", UI)

    def test_wallet_controls_outside_scroller(self):
        wallet = SETUP.split("void HorizonUI::buildWallet()", 1)[1].split("void HorizonUI::buildWalletSettings", 1)[0]
        self.assertIn("walletHistoryRows = lv_obj_create(body)", wallet)
        self.assertIn("pageControls = lv_obj_create(scr)", wallet)
        self.assertIn("lv_obj_align(pageControls, LV_ALIGN_BOTTOM_MID", wallet)
        self.assertIn("lv_obj_set_height(body, H() - gStatusH() - gHeaderH() - 4 - footer)", wallet)


    def test_keyboard_editors_except_chat(self):
        self.assertIn("bool hasOk = (current != Screen::CHAT);", CORE)
        self.assertIn("bool mapMode = (current == Screen::MAP_FORM);", CORE)
        self.assertIn('if (i == 39)\n            keys[i] = "OK";', CORE)
        self.assertIn('else if (i == 38)\n            keys[i] = "<<";', CORE)
        self.assertIn('kbdLayout == 1 && !mapMode && i == 36', CORE)
        self.assertIn('kbdLayout == 2 && i == 37', CORE)
        self.assertIn("keys[j]", CORE)  # wide space uses transformed keys
        self.assertIn('if (!strcmp(txt, "OK")) {\n        kbdHide();', CORE)
        self.assertIn('"ь", "OK", "<<"', CORE)  # map Cyrillic keeps comma absent
        self.assertIn('lv_label_set_text(pinDots, "----");', CORE)
        self.assertIn("dots[i] = (i < n) ? '*' : '-';", CORE)

    def test_profile_map_destination_guard_including_old_points(self):
        self.assertIn("canCreateGlobal || canKeepThisGlobal", UI)
        self.assertIn("if (!canSelectGlobal && vDest == 0)", UI)
        self.assertIn("m->formDestFirst = canSelectGlobal ? 0 : 1;", UI)
        self.assertIn("lv_dropdown_set_selected(m->formDest, vDest - (canSelectGlobal ? 0 : 1))", UI)
        self.assertIn("m->draftDest = mapFormDestination(m, m->formDest);", UI)
        self.assertIn("bool wantPeer = (vis == 2);", UI)
        self.assertIn("dest == 0 || (dest == 1 && cfg.groupCh == cfg.generalCh)", UI)
        self.assertIn("if (to == 0xFFFFFFFFu && ch == cfg.generalCh)", VIEW)
        for permission in ("kPermPoiCreateGlobal", "kPermPoiEditAny"):
            self.assertIn(f"cfg.hasRankPermission(HorizonProfileRuntime::characterPermissionRank(), HorizonConfig::{permission})", VIEW)

    def test_theme_version_battery_reboot_contract(self):
        setup = (ROOT / "src/horizon/HorizonSetupUI.cpp").read_text(encoding="utf-8")
        theme = (ROOT / "src/horizon/HorizonTheme.cpp").read_text(encoding="utf-8")
        strings = (ROOT / "src/horizon/HorizonStrings.h").read_text(encoding="utf-8")
        settings = setup.split("void HorizonUI::buildSettings(void)", 1)[1].split("// ---------------- настройки: раздел мастера", 1)[0]
        master = setup.split("void HorizonUI::buildSetMaster(void)", 1)[1].split("// ---------------- настройки: время", 1)[0]
        self.assertNotIn('rowButton(body, "Батарея"', settings)
        self.assertIn('{"Батарея", vbsub, 6}', master)
        self.assertIn('case 6:\n        self->settingsOpen(SetSel::BATTERY);', setup)
        self.assertIn('case Screen::SET_BATTERY:\n        self->showMaster();', CORE)
        self.assertIn("displayThemeName(selectedTheme)", setup)
        self.assertIn("cfg.profileTheme", setup)
        self.assertNotIn("setThemeFamily", setup)
        self.assertNotIn('sectionLabel(body, "Цвет")', setup)
        self.assertNotIn('// LIGHT', theme)
        # MAJOR.MINOR.PATCH: 2.0.0 - переезд на планшет и милсим (см. шапку
        # HorizonStrings.h: бампить каждым функциональным изменением).
        self.assertRegex(strings, r'kFirmwareVersion = "\d+\.\d+\.\d+"')
        # Название берётся из бренда, а не вписано в экран:
        # одна точка правды на оба бренда - ПТК «Горизонт» и CFT "Hermes".
        self.assertIn('HorizonBrand::footer((HorizonBrand::Id)cfg.brand, kFirmwareVersion', CORE)
        # И в самом бренде подпись собирается одинаково для обеих сторон.
        brand = (ROOT / "src/horizon/HorizonBrand.cpp").read_text(encoding="utf-8")
        self.assertIn('"%s v.%s", title(id)', brand)
        reboot = VIEW.split('void HorizonView::rebootNode(void)', 1)[1].split('void HorizonView::resetNodeDb(void)', 1)[0]
        self.assertIn('controller->requestReboot(0, ownNode);', reboot)
        self.assertIn('controller->requestReboot(3, ownNode);', reboot)
        self.assertLess(reboot.index('controller->requestReboot(0, ownNode);'), reboot.index('controller->requestReboot(3, ownNode);'))

    def test_touch_reset_runs_before_panel(self):
        """GT911 после холодного старта молчит без импульса на линии сброса.

        Порядок взят из официального урока Elecrow (4.3/5.0/7.0 PlatformIO):
        sendI2CCommand(250) -> GPIO1 LOW 120 мс -> INPUT 100 мс -> сканирование
        0x5D. Если цикл уехал ПОСЛЕ создания класса панели, тач не поднимется:
        драйвер читает GT911 в момент init().
        """
        factory = DRIVER.split("horizonCreateDisplayDriver(uint16_t width", 1)[1]
        self.assertLess(factory.index("touchResetCycle"), factory.index("new HorizonLGFXDriver"))
        self.assertIn("stc.setAutoFamily(HorizonConfig::instance().stcFamily)", factory)
        self.assertIn("send(k13Touch)", STC)
        self.assertIn("constexpr uint8_t kTouchResetPin = 1", STC)
        self.assertIn("delay(120)", STC)
        self.assertIn("delay(100)", STC)
        # Сбросить чип, но не отбирать шину у общего backend.
        self.assertNotIn("Wire.end()", STC)
        self.assertIn("HorizonI2cBus::probe", STC)
        self.assertIn("i2cAck(0x5D)", STC)

    def test_stc_family_is_overridable(self):
        """Промах семейства = команда 0 = погасшая подсветка, поэтому нужен ручной выбор."""
        self.assertIn("void setAutoFamily(uint8_t mode)", STC_H)
        self.assertIn('"stcFamily"', CONFIG)
        self.assertIn('f.printf("stcFamily=%u\\n", stcFamily)', CONFIG)
        self.assertNotIn("Ревизия платы", SETUP)
        self.assertNotIn("setStcFamily", SETUP)
        self.assertNotIn("cfg.stcFamily =", SETUP)
        # 3 = без STC: зуммер обязан уйти на GPIO8, иначе тишина.
        self.assertIn("FAMILY_GPIO", SOUND)
        self.assertIn("tone(", SOUND)

    def test_portrait_only_on_35(self):
        """Книжная ориентация - только 3.5" (SPI). На 5"/7" её быть не должно.

        У планшета RGB-панель с кадром в PSRAM: поворот ломает тайминги шины,
        а у 7.0" экран физически шире, чем выше. Пользователь не должен иметь
        возможности выбрать заведомо нерабочий режим, а старый /horizon.cfg
        с orientation=1 (перенесли с 3.5") не должен ронять экран в книжную.
        """
        fn = VIEW_SRC.split("bool horizonIsPortrait(void)", 1)[1].split("\n}", 1)[0]
        # На RGB - жёсткий false, до чтения конфига.
        self.assertIn("#if HORIZON_PANEL_RGB", fn)
        self.assertIn("return false;", fn.split("#else")[0])
        self.assertLess(fn.index("return false;"), fn.index("orientation == 1"))
        # Экран настроек: пункт скрыт на 5"/7" (guard стоит непосредственно
        # перед sectionLabel, а не где-то раньше в файле).
        before = SETUP.split('sectionLabel(body, "Orientation");', 1)[0] \
            if 'sectionLabel(body, "Orientation");' in SETUP else \
            SETUP.split('sectionLabel(body, "\u041e\u0440\u0438\u0435\u043d\u0442\u0430\u0446\u0438\u044f");', 1)[0]
        tail = [ln for ln in before.rstrip().split("\n") if ln.strip()]
        # Ближайший вышестоящий #if в этом же экране - это guard ориентации.
        opens = [i for i, ln in enumerate(tail)
                 if ln.lstrip().startswith("#if") and not ln.lstrip().startswith("#endif")]
        last_if = max(opens)
        self.assertEqual(tail[last_if].strip(), "#if !HORIZON_PANEL_RGB", tail[last_if])
        self.assertLess(len(tail) - last_if, 8, "guard слишком далеко от пункта")
        # Применение настроек не предлагает перезагрузку ради ориентации.
        apply_fn = SETUP.split("void HorizonUI::cbSetApplyDisplay", 1)[1]
        guard = apply_fn.split("if (target == self->setOrientation)")[0]
        lines = [ln for ln in guard.rstrip().split("\n") if ln.strip()]
        opens = [i for i, ln in enumerate(lines)
                 if ln.lstrip().startswith("#if") and not ln.lstrip().startswith("#endif")]
        self.assertEqual(lines[max(opens)].strip(), "#if !HORIZON_PANEL_RGB",
                         lines[max(opens)])
        # А на 3.5" переключение ОСТАЁТСЯ - это осознанное решение: там панель
        # SPI, поворот делается средствами LovyanGFX, и режим проверен в поле.
        self.assertIn('lv_dropdown_set_options(setOrientation, "Альбомная\\nКнижная")',
                      SETUP)
        self.assertIn("setOrientation, cfg.orientation", SETUP)
        # Метрики книжного 320x480: плитки в 2 колонки x 4 ряда (не 4x2).
        board = (ROOT / "src/horizon/HorizonBoard.cpp").read_text(encoding="utf-8")
        self.assertIn("m.menuCols = (w > h) ? 4 : 2;", board)
        self.assertIn("m.menuRows = (w > h) ? 2 : 4;", board)

        # Батарея сохраняется кнопкой, экран — событиями контролов.
        display = SETUP.split("void HorizonUI::buildSetDisplay", 1)[1].split("\nvoid HorizonUI::", 1)[0]
        self.assertNotIn('lv_label_set_text(al, "Применить");', display)
        self.assertIn("cbSetApplyDisplay, LV_EVENT_RELEASED", display)
        self.assertIn("setTimeout, cbSetApplyDisplay, LV_EVENT_VALUE_CHANGED", display)
        for builder in ("buildSetBattery",):
            body = SETUP.split(f"void HorizonUI::{builder}", 1)[1]
            body = body.split("\nvoid HorizonUI::", 1)[0]
            self.assertIn('lv_label_set_text(al, "Применить");', body)

    def test_own_points_older_csv_and_direct_delivery(self):
        self.assertIn("nf < 9 || nf > 12", STORE)  # 9–11 старые, 12-е поле — tab
        self.assertIn("p.dmPeer = mode == 1 ? peer : 0", STORE)
        self.assertIn('f.printf("|%u|%u|%u|%s"', STORE)  # shared|ch|peer|sourceId
        self.assertIn("mapSendDmRaw(to, ch, buf)", VIEW)
        self.assertIn("mapSendDeleteDm(id, peer)", VIEW)
        self.assertIn("p.ch = ch", UI)
        self.assertIn("ch = view->mapDmChannel(peer)", UI)


if __name__ == "__main__":
    unittest.main()
