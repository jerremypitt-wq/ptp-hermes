from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "audit"))
from wallet_pair import compare
from service_center.usb_diagnostics import anonymous_summary

BOOT = "HZBOOT t=32 ELF file SHA256: " + "ab"*32
TAG = "1234abcd"


def packet(kind, tick, frame, queued=1):
    return f"HZWP {kind} t={tick} tag={TAG} type={frame}" + (f" queued={queued}" if kind == "tx" else "")


class Pair(unittest.TestCase):
    def test_roundtrip(self):
        for probe in (8, 10):
            a, b = [BOOT], [BOOT]
            for i, frame in enumerate([probe, probe+1, 1, 2, 3, 4, 5]):
                a.append(packet("rx" if i%2 else "tx", 10000+i, frame))
                b.append(packet("tx" if i%2 else "rx", 60+i, frame))
            report = compare(*(anonymous_summary(None, "\n".join(x)).splitlines() for x in (a,b)))
            trace, = report["traces"]
            self.assertEqual(trace["flags"], [])
            self.assertEqual(len(trace["counts"]), 7)
            self.assertNotIn("success", trace)

    def test_failures(self):
        a = ["HZKEY request t=1 queued=0", packet("tx", 2, 8, 0), packet("tx", 3, 8), packet("tx", 4, 8)]
        b = [packet("rx", 1, 8), f"HZWP ledger t=2 tag={TAG} result=4 reply=0", packet("tx", 3, 9)]
        report = compare(a,b)
        self.assertEqual(report["devices"]["A"]["key_requests"], {"not_queued":1})
        self.assertEqual(report["traces"][0]["flags"],
                         ["A:Probe:not_queued", "B:ProbeReply:rx_not_observed", "B:StorageUncertain"])
        self.assertEqual(report["traces"][0]["counts"][0]["queued"], 2)

    def test_ambiguity(self):
        for other in ([BOOT], [], [packet("tx", 41, 10)]):
            a = [packet("tx", 40, 8)] + other + [packet("tx", 42 if other else 2, 8)]
            self.assertEqual(compare(a,[])["traces"][0]["flags"], ["ambiguous_tag_or_restart"])
        self.assertEqual(compare([packet("tx", 1, 8)], [packet("tx", 2, 8)])["traces"][0]["flags"],
                         ["ambiguous_tag_or_restart"])

    def test_reject_raw_text(self):
        bad = [packet("tx", 1, 8)+" secret", packet("rx", 2**32, 1), packet("rx", 1, 12),
               "HZWP secret "+packet("tx",1,1), "private "+BOOT, "HZKEY request t=3 queued=1"]
        result = compare(bad, [])
        self.assertEqual(result["traces"], [])
        self.assertNotIn("secret", str(result))
        self.assertEqual(result["devices"]["A"]["key_requests"], {"queued":1})


if __name__ == "__main__":
    unittest.main()
