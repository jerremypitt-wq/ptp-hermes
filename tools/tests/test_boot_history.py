"""Anonymous cold-boot measurements for issue 13-02."""
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "audit"))
from boot_history import boots, summarize


def line(seconds, text):
    return f"\x1b[32mINFO  | ??:??:?? {seconds} [DeviceUI] {text}\x1b[0m\r\n"


INIT = line(1, "Horizon: v2.11.4 init, private")
BEGIN = line(4, "loading persistent messages...")


def replay(n, ms):
    return line(9, f"restoring {n} messages completed in {ms}ms.")


class BootHistory(unittest.TestCase):
    def test_baseline_no_elf_or_archive_time(self):
        rows = list(boots([INIT, line(2, "Horizon: init done"), BEGIN, replay(77, 5378),
                           BEGIN, replay(77, 123)]))
        self.assertEqual(rows, [dict(version="2.11.4", init_s=1, init_done_s=2,
                                    replay_start_s=4, replay_end_s=9, records=77, replay_ms=5378)])

    def test_incomplete_reset_and_invalid_lines(self):
        rows = list(boots([INIT, BEGIN, INIT, BEGIN, line(1, "reset"), replay(15, 123),
                           INIT, BEGIN, BEGIN, replay(7, 42), INIT,
                           line(2, "HZSTART archive ms=100 secret"),
                           line(2, "HZSTART archive ms=4294967296"),
                           line(2, "received text " + line(2, "HZSTART archive ms=3")),
                           BEGIN, replay(1, 4294967296)]))
        self.assertEqual(summarize(rows), dict(incomplete=4, groups=[]))
        for word in ("secret", "private", "archive_ms"):
            self.assertNotIn(word, str(rows))

    def test_summary_from_service_center_and_matching_elf(self):
        import hashlib
        import json
        import subprocess
        import tempfile
        sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
        from service_center.usb_diagnostics import anonymous_summary
        digest = hashlib.sha256(b"fixture").hexdigest()
        log = "".join([INIT, line(1, "HZBOOT t=77 ELF file SHA256: " + digest),
                       line(2, "HZSTART archive ms=52"), BEGIN, replay(77, 5378), replay(77, 2)])
        with tempfile.TemporaryDirectory() as td:
            elf = Path(td)/"test.elf"
            report = Path(td)/"report.txt"
            elf.write_bytes(b"fixture")
            report.write_text(anonymous_summary({"version": "9.9.9"}, log), encoding="utf-8")
            cmd = [sys.executable, str(Path(__file__).resolve().parents[1]/"audit/boot_history.py"),
                   "--summary", "--elf", str(elf), str(report)]
            result = json.loads(subprocess.check_output(cmd))
            self.assertEqual(result["boots"], [dict(version=None, elf_sha256=digest, boot_marker_ms=77,
                                                    archive_ms=52, replay_ms=5378, records=77)])
            elf.write_bytes(b"wrong")
            self.assertNotEqual(subprocess.run(cmd, capture_output=True).returncode, 0)
            elf.write_bytes(b"fixture")
            empty = Path(td)/"empty.txt"
            empty.write_bytes(b"")
            self.assertNotEqual(subprocess.run(cmd+[str(empty)], capture_output=True).returncode, 0)

    def test_summary_boundaries_and_partial_timings(self):
        from boot_history import summary_boots
        start = "HZBOOT t=9 ELF file SHA256: " + "1"*64
        archive = "HZSTART archive ms=100"
        done = "HZSTART replay records=23 ms=50"
        rows = list(summary_boots([done, start, archive, start, done, start, archive, archive, done,
                                   start, archive, "HZBOOT invalid", done, start, archive, done+" private"]))
        self.assertEqual(len(rows), 5)
        self.assertEqual(summarize(rows), dict(incomplete=5, groups=[]))
        self.assertNotIn("private", str(rows))

    def test_ui_and_link_can_straddle_replay(self):
        from boot_history import summary_boots
        sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
        from service_center.usb_diagnostics import anonymous_summary
        rows = [INIT, line(1, "HZBOOT t=32 ELF file SHA256: " + "ab"*32),
                line(2, "HZSTART archive ms=10"), line(3, "HZSTART link ms=3100"),
                BEGIN, replay(77, 5378), line(10, "HZSTART ui ms=10030"),
                line(11, "HZSTART ui ms=12000"), line(12, "HZSTART ui ms=13000 secret")]
        summary = anonymous_summary({}, "".join(rows))
        self.assertNotIn("secret", summary)
        for data in (list(boots(rows)), list(summary_boots(summary.splitlines()))):
            self.assertEqual(len(data), 1)
            self.assertEqual(data[0]["ui_ms"], 10030)
            self.assertEqual(data[0]["link_ms"], 3100)
            self.assertEqual(summarize(data)["groups"][0]["ui_ms"]["n"], 1)

    def test_group_by_build_and_count(self):
        rows = []
        for sha, n, ms in [('a', 0, 0), ('a', 0, 2), ('b', 0, 4), ('a', 1, 6)]:
            rows.extend(boots([INIT, line(1, "HZBOOT t=32 ELF file SHA256: " + sha*64),
                               line(2, "HZSTART archive ms=0"), BEGIN, replay(n, ms)]))
        groups = summarize(rows)["groups"]
        self.assertEqual(len(groups), 3)
        self.assertEqual(groups[0]["replay_ms"], dict(n=2, median=1, worst=2))
        self.assertEqual(groups[0]["archive_ms"], dict(n=2, median=0, worst=0))


if __name__ == "__main__":
    unittest.main()
