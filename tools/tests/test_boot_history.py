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
