"""Normalize RGB arena flags before the hybrid IDF/Arduino framework clones them.

BUILD_UNFLAGS alone is not enough: the hybrid pass clears it before building
IDF components. Keep the resolved project option and BUILD_FLAGS consistent.
"""
import re


def configure(env):
    if env["PIOENV"] not in ("elecrow-adv-50-horizon", "elecrow-adv-70-horizon"):
        return
    raw = env.GetProjectOption("build_flags")
    flags = "\n".join(raw) if isinstance(raw, (list, tuple)) else raw
    # WM and SD share the RGB slot's SPI wiring. This is a radio profile,
    # not an SD/audio auto-detection profile. STC, not GPIO8, owns its sound.
    flags = re.sub(r"(?<!\S)-D\s*(?:HAS_SDCARD|USE_PIN_BUZZER|PIN_BUZZER)(?:=\S+)?(?=\s|$)", "", flags)
    flags = re.sub(r"(?<!\S)-D\s*RAM_SIZE=6144(?=\s|$)", "", flags)
    values = re.findall(r"(?<!\S)-D\s*RAM_SIZE(?:=|\s+)(\S+)", flags)
    expected = "2048" if env["PIOENV"] == "elecrow-adv-50-horizon" else "3072"
    if values != [expected]:
        raise RuntimeError("Horizon: expected exactly one RAM_SIZE=" + expected + ", got " + repr(values))
    if env["PIOENV"] == "elecrow-adv-50-horizon":
        # PlatformIO injects board flags separately, before the hybrid
        # Arduino/IDF build. Replace that definition at its source.
        cdc_flag = r"(?<!\S)-D\s*ARDUINO_USB_CDC_ON_BOOT(?:=\S+)?(?=\s|$)"
        flags = re.sub(cdc_flag, "", flags)
        board = env.BoardConfig()
        extra_flags = board.get("build.extra_flags", "")
        if isinstance(extra_flags, (list, tuple)):
            extra_flags = "\n".join(extra_flags)
        extra_flags = re.sub(cdc_flag, "", extra_flags).strip()
        # HZSC owns UART0 on the CH340. The upstream console uses native USB.
        board.update("build.extra_flags", extra_flags + "\n-DARDUINO_USB_CDC_ON_BOOT=1")
    env.Replace(BUILD_FLAGS=flags)
    env.GetProjectConfig().set("env:" + env["PIOENV"], "build_flags", flags)


if "Import" in globals():
    Import("env")
    configure(env)
