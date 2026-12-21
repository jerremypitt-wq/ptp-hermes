"""Exercise real editor widgets and bundled dependencies without a serial device.

Used by the Windows CI test and by the frozen GUI's --self-test. This is a
smoke test, not a visual inspection or a hardware/flash-write test.
"""
import copy
import hashlib
import io
from pathlib import Path
import struct
import tempfile
from tkinter import filedialog, messagebox
from unittest.mock import patch

from PIL import Image
from esptool.loader import StubFlasher
from esptool.targets.esp32s3 import ESP32S3ROM

import editor_data
from service_center.horizon_profiles import export_profile, import_profile
import package
from firmware_catalog import load_catalog


def _require(condition, reason):
    if not condition:
        raise RuntimeError(reason)


def _dialog_error(title, text, **_kwargs):
    # A failing test must not hang on a modal dialog in CI.
    raise RuntimeError(f"{title}: {text}")


def run(app):
    original_dialog = messagebox.showerror
    messagebox.showerror = _dialog_error
    try:
        app.withdraw()
        bundled = load_catalog()  # hash-check firmware resources in the frozen EXE
        panels = {entry["panel"] for entry in bundled}
        _require(not getattr(__import__("sys"), "frozen", False) or panels == {"35", "50"},
                 "frozen Service Center must embed both 3.5-inch and 5-inch firmware packages")
        _require(panels <= {"35", "50"},
                 "embedded catalog contains an unsupported panel target")
        _require(not hasattr(app, "embedded_btn") and not hasattr(app, "browse_btn"),
                 "manual firmware/package pickers must not be present")
        _require(set(("overview", "firmware", "profiles", "device", "maps", "diagnostics")) == set(app.pages),
                 "Service Center must include device setup and diagnostics")
        _require(set(app.profile_source_combo.cget("values")) >= {
                     "Встроенный · Гермес", "Встроенный · Горизонт"},
                 "both built-in Hermes and Horizon profiles must be selectable")
        _require(app.nav_buttons.get("diagnostics") is not None and
                 str(app.nav_buttons["diagnostics"].cget("state")) != "disabled",
                 "diagnostics navigation must be enabled")
        _require("authority" not in app.pages,
                 "obsolete organizer-key and device-grant workflow is still visible")
        app.show_page("firmware")
        _require(app.pages["firmware"].winfo_manager() == "grid",
                 "firmware navigation did not activate its page")
        start = app.log.index("end-1c")
        app.log_line("COM12 · тест копирования\n")
        app.log.tag_add("sel", start, start + " lineend")
        with patch.object(app, "clipboard_clear"), patch.object(app, "clipboard_append") as append:
            app.copylog_btn.invoke()
            append.assert_called_once_with("COM12 · тест копирования")
        app.log.tag_remove("sel", "1.0", "end")
        _require(app.log.cget("state") == "disabled", "operation log must stay read-only")
        _require(set(app.firmware_target_combo.cget("values")) ==
                 {"3.5″ · SPI", "5.0″ · RGB"},
                 "firmware target selector must be independent from profile preview")
        _require(app._firmware_version_key("1.10.0") >
                 app._firmware_version_key("1.9.9"),
                 "firmware version ordering must compare numeric components")
        _require(app.firmware_version_combo.winfo_exists(),
                 "embedded firmware version catalog control was not constructed")
        catalog_versions = app.firmware_version_combo.cget("values")
        if bundled:
            _require(len(catalog_versions) > 0 and app.pkg is not None,
                     "embedded firmware packages did not populate the version selector")
        else:
            _require(len(catalog_versions) == 0,
                     "empty repository catalog should not invent firmware versions")
        app.firmware_target_var.set("5.0″ · RGB")
        app._select_embedded_firmware()
        _require("5.0″ · RGB · 800×480" in app.pkg_info.cget("text"),
                 "firmware summary did not use the selected RGB target")
        app.profile_device_var.set("7″ · альбомная")
        app._profile_device_changed()
        _require(app.firmware_target_var.get() == "5.0″ · RGB" and
                 "5.0″ · RGB · 800×480" in app.pkg_info.cget("text"),
                 "changing the 7-inch preview must not change the firmware target")
        if bundled:
            _require(app.pkg is not None,
                     "embedded firmware catalog was present but no panel package was selected")
        _require(hasattr(app, "flash_btn") and hasattr(app, "first_install_check") and
                 hasattr(app, "boot_mode_var"),
                 "one-click firmware controls or simplified USB update mode are incorrect")
        _require(app.flash_btn.cget("text") == "УСТАНОВИТЬ ПРОШИВКУ",
                 "firmware action is not the single install action")
        app.show_page("diagnostics")
        _require(app.pages["diagnostics"].winfo_manager() == "grid",
                 "diagnostics navigation did not activate its page")
        _require(app.diag_log.winfo_exists() and
                 app.diag_log.cget("state") == "disabled",
                 "diagnostic report must be a read-only, selectable text widget")
        app._diagnostic_append("copy-test")
        _require("copy-test" in app.diag_log.get("1.0", "end-1c") and
                 callable(app.copy_diagnostic_log) and callable(app.save_diagnostic_report),
                 "diagnostic log append/copy/save actions are unavailable")
        app._diagnostic_select_all()
        _require(bool(app.diag_log.tag_ranges("sel")),
                 "diagnostic log select-all shortcut does not select report text")
        app.copy_diagnostic_log()
        _require("copy-test" in app.clipboard_get(),
                 "diagnostic log copy action did not place report text on the clipboard")
        if getattr(__import__("sys"), "frozen", False):
            _require(app.run_diagnostics(),
                     "frozen app full diagnostics did not validate its profiles, firmware and ports")
        app.show_page("overview")
        _require(app.pages["overview"].winfo_manager() == "grid",
                 "overview navigation did not activate its page")
        app.show_page("profiles")
        _require(app.pages["profiles"].winfo_manager() == "grid",
                 "profile designer navigation did not activate its page")
        _require(app.profile_model is not None and app.profile_sections_list.size() > 0,
                 "built-in profile did not load in Profile Designer")
        _require(set(app.profile_permission_vars) == {
            "chat.announcements.send", "map.poi.publish.global",
            "map.poi.edit.any", "map.poi.delete.any"
        }, "rank permissions are not the simplified four-action set")
        commander = next(item for item in app.profile_model["dossier"]["rankOptions"]
                         if item["legacyIndex"] == 3)
        app.profile_rights_rank_var.set(commander["label"])
        app._profile_load_rank_permissions()
        for variable in app.profile_permission_vars.values():
            variable.set(True)
        app._profile_apply_rank_permissions()
        _require(app._profile_rank_permission_masks()[3] == 15,
                 "commander rank permissions did not produce the expected firmware mask")
        _require(len(app.profile_editor_notebook.tabs()) == 6 and
                 app.profile_preview_canvas.winfo_exists(),
                 "Profile Designer tabs or device preview were not constructed")
        _require(set(app.profile_device_combo.cget("values")) ==
                 {"3.5″ · книжная", "3.5″ · альбомная", "5″ · альбомная",
                  "7″ · альбомная"},
                 "device-specific preview choices are incomplete")
        tabs = {app.profile_editor_notebook.tab(tab, "text"): tab
                for tab in app.profile_editor_notebook.tabs()}
        for name in ("Параметры профиля", "Разделы", "Кошелёк"):
            app.profile_editor_notebook.select(tabs[name])
            app._refresh_profile_preview()
            _require(not app.profile_preview_frame.winfo_manager(),
                     f"profile preview must be hidden in {name}")
        app.profile_editor_notebook.select(tabs["Темы"])
        # Exercise every supported screen geometry through the real Tk canvas.
        for form_factor in ("3.5″ · книжная", "3.5″ · альбомная",
                            "5″ · альбомная", "7″ · альбомная"):
            app.profile_device_var.set(form_factor)
            app._refresh_profile_preview()
            app.update_idletasks()
            _require(bool(app.profile_preview_canvas.find_withtag("device-frame")) and
                     bool(app.profile_preview_canvas.find_withtag("device-screen")),
                     f"device-shaped screen preview failed for {form_factor}")
        app.profile_editor_notebook.select(tabs["Темы"])  # «Темы»: live screen renderer, not dossier preview
        app.profile_device_var.set("7″ · альбомная")
        app._profile_device_changed()
        app.update_idletasks()
        _require(app._profile_preview_mode() == "themes" and
                 app.profile_preview_screen_var.get() == "Общий чат",
                 "7-inch landscape preview did not select the live chat workspace")
        preview_7 = "\\n".join(
            app.profile_preview_canvas.itemcget(item, "text")
            for item in app.profile_preview_canvas.find_all()
            if app.profile_preview_canvas.type(item) == "text")
        _require("Общий чат" in preview_7 and "Сообщение..." in preview_7,
                 "7-inch preview is missing the tablet chat/input layout")
        app.profile_device_var.set("5″ · альбомная")
        app.profile_editor_notebook.select(tabs["Темы"])
        app._refresh_profile_preview()
        app.update_idletasks()
        _require(app._profile_preview_mode() == "themes",
                 "theme editor did not select the chat/menu preview")
        preview_text = "\\n".join(
            app.profile_preview_canvas.itemcget(item, "text")
            for item in app.profile_preview_canvas.find_all()
            if app.profile_preview_canvas.type(item) == "text")
        _require("Общий чат" in preview_text and "Сообщение..." in preview_text,
                 "5-inch preview is missing the actual split chat/input layout")
        # Run through the frozen EXE as well. A failure after canvas.delete()
        # previously left the title visible but no menu tiles.
        buttons = app.profile_icon_picker.buttons
        _require(len(buttons) == 4, "missing menu icon choices")
        for style, button in reversed(list(buttons.items())):
            button.invoke()
            app.update_idletasks()
            canvas = app.profile_preview_canvas
            _require(app.profile_model["ui"]["menuIconSet"] == style and
                     len(canvas.find_withtag("tile")) == 8 and
                     len(canvas.find_withtag("tile-label")) == 8 and
                     len(canvas.find_withtag("menu-bitmap")) == (0 if style == "legacy" else 8),
                     f"incomplete menu preview for {style}")
        app.profile_editor_notebook.select(tabs["Права"])
        app.update_idletasks()
        _require(app._profile_preview_mode() == "rights",
                 "rights editor did not select the dossier preview")
        app.profile_editor_notebook.select(tabs["Параметры профиля"])
        app.profile_device_var.set("3.5″ · книжная")
        app._profile_add_theme()
        _require(len(app.profile_model["themes"]) >= 2,
                 "Profile Designer could not add a theme")
        added_theme = app.profile_model["themes"][-1]
        app.profile_model = __import__("service_center.horizon_profiles", fromlist=["remove_theme"]).remove_theme(
            app.profile_model, added_theme["id"])
        app._profile_refresh_theme_controls()
        app.profile_font_var.set("Consolas")
        app._profile_change_font()
        _require(app.profile_model["ui"]["typography"]["fontFamily"] == "consolas",
                 "font choice was not written to the profile")
        app._profile_open_dossier_editor()
        dossier_window = app.profile_dossier_tab
        _require(dossier_window.winfo_exists() and
                 app.profile_editor_notebook.select() == str(dossier_window) and
                 len(dossier_window._profile_dossier_notebook.tabs()) == 3 and
                 dossier_window._profile_dossier_notebook.tab(2, "text") == "Типы точек" and
                 not hasattr(app, "_profile_dossier_editor_window"),
                 "rank/group dossier editor is not embedded in Profile Designer")
        app.override_point_types.set(True)
        app.profile_point_fields[0].set("Smoke HQ")
        _require(app._profile_prepare_for_save()["pointTypes"][0] == "Smoke HQ",
                 "point type edits missing from the profile")
        app.override_point_types.set(False)
        app.show_page("device")
        _require(app.pages["device"].winfo_manager() == "grid" and
                 app.device_apply_btn.winfo_exists(),
                 "individual device setup is unavailable")
        app.profile_callsign_var.set("Smoke Ranger")
        app.profile_character_var.set("Test Character")
        app.profile_rank_var.set(list(app.profile_rank_ids)[1])
        app.profile_group_var.set(list(app.profile_group_ids)[1])
        app.device_balance_var.set("5000")
        edited = app._profile_prepare_for_save()
        _require(not edited["dossier"]["defaults"]["callsign"] and
                 not edited["dossier"]["defaults"]["characterName"] and
                 not edited["wallet"]["applyStartingBalance"],
                 "individual device fields leaked into the exported profile")
        app.show_page("profiles")
        fixed_section = dict(app.profile_model["ui"]["fixedOsSection"])
        initial_count = len(app.profile_model["ui"]["homeSections"])
        app._profile_add_section()
        _require(len(app.profile_model["ui"]["homeSections"]) == initial_count + 1,
                 "Profile Designer could not add a menu section")
        app._profile_remove_section()
        _require(len(app.profile_model["ui"]["homeSections"]) == initial_count,
                 "Profile Designer could not remove a custom menu section")
        _require(app.profile_model["ui"]["fixedOsSection"] == fixed_section,
                 "fixed OS Settings section was modified")

        # Import and export a profile with an actual binary asset. This verifies
        # the GUI's on-disk layout matches the package backend's relative paths.
        with tempfile.TemporaryDirectory(prefix="hz-profile-ui-") as directory:
            root = Path(directory)
            original_custom_dir = app.profile_custom_dir
            app.profile_custom_dir = str(root / "custom-profiles")
            asset_source = root / "asset-source"
            asset_source.mkdir()
            logo = b"service-center-profile-logo-test"
            (asset_source / "logo.bin").write_bytes(logo)
            imported = copy.deepcopy(app.profile_model)
            imported["profileId"] = "custom.import-check"
            imported["assets"] = [{
                "id": "logo.main", "path": "logo.bin",
                "mediaType": "application/octet-stream",
                "sha256": hashlib.sha256(logo).hexdigest(),
            }]
            package_path = export_profile(imported, root / "fixture.hprofile", asset_source)
            with patch.object(filedialog, "askopenfilename", return_value=str(package_path)), \
                 patch.object(messagebox, "showinfo", return_value=""):
                app._profile_import()
            imported_id = "custom.import-check"
            _require(app.profile_model["profileId"] == imported_id,
                     "GUI did not select the imported profile")
            installed_asset = (Path(app.profile_custom_dir) / imported_id / "assets" / "logo.bin")
            _require(installed_asset.read_bytes() == logo,
                     "GUI import did not preserve the profile asset bytes")
            exported_path = root / "roundtrip.hprofile"
            with patch.object(filedialog, "asksaveasfilename", return_value=str(exported_path)), \
                 patch.object(messagebox, "showinfo", return_value=""):
                app._profile_export()
            with tempfile.TemporaryDirectory(prefix="hz-profile-roundtrip-") as verify_dir:
                restored = import_profile(exported_path, Path(verify_dir) / "restored")
                restored_asset = Path(verify_dir) / "restored" / "assets" / "logo.bin"
                _require(restored["profileId"] == imported_id and restored_asset.read_bytes() == logo,
                         "GUI export did not preserve imported profile assets")
            app.profile_custom_dir = original_custom_dir
        app.show_page("maps")
        editor = app.map_editor
        _require(editor is not None and editor.winfo_exists(), "embedded map editor did not open")
        _require(app.pages["maps"].winfo_manager() == "grid",
                 "map editor is not embedded in the main window")
        image = io.BytesIO()
        Image.new("RGB", (480, 320), (30, 50, 70)).save(image, "JPEG")
        project = editor_data.MapSetProject(editor_data.MapProject(image.getvalue()), "Ground", panel="35")
        project.add_tab(3, "Upper", editor_data.MapProject(image.getvalue()))
        with tempfile.TemporaryDirectory(prefix="gm-real-tk-") as directory:
            root = Path(directory)
            project_path = root / "project.hzmap"
            editor._set_project(project, str(project_path))
            app.update_idletasks()
            _require(editor.tabs_combo.current() == 0 and editor.photo is not None, "initial map not displayed")
            _require(not hasattr(editor, "panel_combo"), "redundant panel selector")
            editor.kind.set("Площадь")
            editor._change_kind()
            editor.name.set("Area")
            for vertex in ((20,20),(150,20),(150,140),(20,140)):
                editor._place_vertex(vertex)
            editor.apply_btn.invoke()
            _require(len(project.tab(0).project.points[0]["vertices"]) == 4, "area was not saved")
            editor.tabs_combo.current(1)
            editor.select_tab()
            _require(editor.tab_id == 3, "could not select second map")
            editor.name.set("Door")
            editor.sender.set("Author")
            editor.x.set("42")
            editor.y.set("21")
            editor.apply_btn.invoke()
            _require(project.tab(3).point_ids == [2] and "B002" in editor.listbox.get(0),
                     "point not added to selected map")
            editor.toggle_geo_mode()
            editor.geo_name.set("Main entrance")
            editor.geo_x.set("120")
            editor.geo_y.set("80")
            editor.geo_lat.set("52.52")
            editor.geo_lon.set("13.405")
            editor.geo_apply()
            _require(project.tab(3).anchors == [{
                "name": "Main entrance", "x": 120, "y": 80, "lat": 52.52, "lon": 13.405
            }], "georeference anchor not added")
            editor.toggle_geo_mode()
            editor.preview_var.set(True)
            editor.change_preview()
            editor.tabs_combo.current(0)
            editor.select_tab()
            _require(editor.tab_id == 0 and editor.save_project(), "project not saved")
            restored = editor_data.MapSetProject.load(project_path)
            _require(len(restored.tab(0).project.points[0]["vertices"]) == 4, "area missing after reopening")
            tab = restored.tab(3)
            _require(tab.point_ids == [2] and tab.preview and tab.project.points[0]["name"] == "Door",
                     "saved project did not retain its map and point")
            _require(tab.anchors[0]["name"] == "Main entrance",
                     "saved project did not retain georeference anchor")
            offset, size = 0xC90000, 0x360000
            partition = struct.pack("<HBBII16sI", 0x50AA, 1, 0x82, offset, size, b"spiffs", 0)
            partition += b"\xff" * (4096 - len(partition))
            part_path, zip_path = root / "partitions.bin", root / "maps.zip"
            part_path.write_bytes(partition)
            editor_data.export_project(restored, part_path, zip_path)
            with package.ZipPackage(str(zip_path)) as archive:
                _require(archive.ok, f"exported ZIP invalid: {archive.error}")
                _require({"tabs.csv", "map3.rgb565", "map3_preview.rgb565", "pois.csv"} <=
                         set(archive.manifest["files"]), "exported ZIP missing files")
                _require(not any(b"Main entrance" in path.read_bytes()
                                 for path in Path(archive.pkgdir).iterdir() if path.is_file()),
                         "desktop-only georeference leaked into PDA package")
        # Verify the ESP32-S3 stub is actually bundled, without opening a port.
        _require(bool(StubFlasher(ESP32S3ROM).text), "esptool ESP32-S3 stub missing")
        original_ask = messagebox.askyesno
        try:
            messagebox.askyesno = lambda *_args, **_kwargs: False
            editor.dirty = True
            app.on_close()
            _require(app.winfo_exists() and editor.winfo_exists(),
                     "Service Center closed while Map Studio had unsaved changes")
        finally:
            editor.dirty = False
            messagebox.askyesno = original_ask
    finally:
        messagebox.showerror = original_dialog
