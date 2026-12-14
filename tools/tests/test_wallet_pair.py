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
    def test_explicit_transport_path(self):
        def event(t, source, body):
            return f"DEBUG | ??:??:?? {t} [{source}] {body}"
        tx = event(2, "PacketAPI", "HZTX packet=1234abcd tag=deadbeef type=8")
        full = event(3, "PacketAPI", "HZQ packet=1234abcd result=0 free=0 max=16")
        start = event(7, "RadioIf", "Started Tx (id=0x1234abcd fr=0x11111111 to=0x22222222, transport = 7)")
        end = start.replace("Started Tx", "Completed sending")
        ack = event(9, "Router", "Received a ACK for 0x1234abcd, stopping retransmissions")
        nak = ack.replace(" ACK ", " NAK ")
        raw = "\n".join([tx, full, start, end, nak, ack, ack.replace("1234abcd", "1234abce")])
        summary = anonymous_summary(None, raw)
        for token in ("1234abcd", "11111111", "22222222"):
            self.assertNotIn(token, summary)
        report = compare(summary.splitlines(), [])
        self.assertEqual(report["devices"]["A"]["transport"]["Probe"],
                         dict(full=1, start=1, end=1, nak=1, ack=1, latest_start_s=5))
        self.assertFalse(report["traces"])
        tx_event = packet("tx", 12, 8).replace(TAG, "deadbeef")
        trace = compare([tx_event] + summary.splitlines(), [])["traces"][0]
        self.assertEqual([x["event"] for x in trace["transport"]], ["full", "start", "end", "nak", "ack"])
        for boundary in (tx, BOOT, "ESP-ROM:esp32s3", event(1,"DeviceUI","restart")):
            self.assertNotIn("HZPATH", anonymous_summary({}, "\n".join([tx, boundary, start])))
        for invalid in (tx+" secret", tx.replace("type=8", "type=0"), tx.replace("1234abcd", "00000000")):
            self.assertNotIn("HZPATH", anonymous_summary({}, invalid+"\n"+full))
        self.assertNotIn("HZPATH", anonymous_summary({}, tx+"\n"+start.replace(" 7 [", " 603 [")))
        reject = anonymous_summary({}, tx+"\n"+full.replace("result=0", "result=32"))
        self.assertIn("event=reject32", reject)
        self.assertNotIn("event=full", reject)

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

    def test_queue_correlation_is_bounded_and_one_to_one(self):
        full = "[PacketAPI] TX queue is full, no slot in favour of 0x0000002a"
        rejected = "[DeviceUI] radio TX queue unavailable/full: free=0 max=16 result=32 packet=42"
        for separator, count in (([], 1), ([BOOT], 0), (["noise"]*128, 0)):
            report = anonymous_summary(None, "\n".join([full, *separator, rejected, rejected]))
            self.assertNotIn("0000002a", report)
            radio = compare(report.splitlines(), [])["devices"]["A"]["radio"]
            self.assertEqual(radio["matched_full_32"], count)
            self.assertEqual(radio["rejected_32"], 2)

    def test_queue_and_retry_timing(self):
        prefix = "[DeviceUI] radio TX queue unavailable/full: free=0 max=16 result="
        raw = "\n".join([prefix+"0 packet=12345678", prefix+"32 packet=42",
                         prefix+"0 packet=0", prefix+"32 packet=1 secret",
                         "[Router] Send retransmission fr=private",
                         "[PacketAPI] TX queue is full", "1340 Started Tx (id=0x44)", "[RadioIf] Completed sending (id=0x44)", "[PacketAPI] RadioLib err=-20 from getTimeOnAir, use configured modem", packet("tx", 10, 8),
                         packet("tx", 40, 8), packet("rx", 55, 9),
                         packet("tx", 60, 1), packet("rx", 145, 4)])
        summary = anonymous_summary(None, raw)
        device = compare(summary.splitlines(), [])["devices"]["A"]
        for key in ("accepted_full", "rejected_32", "queue_full", "retries", "other_result", "tx", "completed", "airtime_fallback"):
            self.assertEqual(device["radio"][key], 1)
        self.assertNotIn("private", summary)
        self.assertNotIn("12345678", summary)
        self.assertEqual(device["observed"]["probe_reply"]["p50_ms"], 45)
        self.assertEqual(device["observed"]["prepare_receipt"]["p95_ms"], 85)
        broken = compare([packet("tx", 999, 8), packet("rx", 42, 9), "HZRADIO secret=1"], [])
        self.assertIsNone(broken["devices"]["A"]["radio"])
        self.assertEqual(broken["devices"]["A"]["observed"]["probe_reply"]["n"], 0)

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

    def test_partial_and_repeated_phases_do_not_inflate_sample(self):
        a = [packet("tx", 1, 8, 0), packet("tx", 2, 8), packet("tx", 3, 8),
             packet("rx", 4, 9), packet("tx", 6, 1), packet("tx", 7, 1)]
        report = compare(a, [packet("rx", 88, 8)])
        device = report["devices"]["A"]
        self.assertEqual(device["observed"]["prepare_receipt"]["response_not_observed"], 1)
        self.assertEqual(device["observed"]["probe_reply"]["started"], 1)
        self.assertEqual(device["coverage"], dict(tags=1, both_traces_complete=0, probe_reply_ge_30s=0,
                         sender_queued=4, sender_repeated_frames=2, sender_not_queued=1))
        self.assertEqual(report["traces"][0]["metrics"]["next_unobserved"],
                         {"A": "Ready", "B": "ProbeReply"})
        rejected = compare([packet("tx", 1, 8, 0)], [])["devices"]["A"]
        self.assertEqual(rejected["observed"]["probe_reply"]["started"], 0)

    def test_complete_ordered_exchange_required_on_both_devices(self):
        a, b = [], []
        for i, frame in enumerate([10, 11, 1, 2, 3, 4, 5]):
            a.append(packet("rx" if i%2 else "tx", 500+i, frame))
            b.append(packet("tx" if i%2 else "rx", 10+i, frame))
        self.assertEqual(compare(b, a)["devices"]["B"]["coverage"]["both_traces_complete"], 1)
        for incomplete in (b[:-1], b[:2]+b[3:], []):
            self.assertFalse(compare(a, incomplete)["traces"][0]["metrics"]["both_traces_complete"])
        for conflict in (packet("tx", 100, 1), packet("tx", 100, 9), packet("rx", 100, 4)):
            report = compare(a, b + [conflict])
            self.assertIsNone(report["traces"][0]["metrics"])
            self.assertEqual(report["devices"]["A"]["observed"]["probe_reply"]["n"], 0)

    def test_probe_deadline_uses_first_accepted_send(self):
        for elapsed in (29999, 30000, 30001):
            a = [packet("tx", 1, 8, 0), packet("tx", 100, 8), packet("tx", 10100, 8),
                 packet("rx", elapsed+100, 9)]
            device = compare(a, [])["devices"]["A"]
            self.assertEqual(device["coverage"]["probe_reply_ge_30s"], int(elapsed >= 30000))
            self.assertEqual(device["observed"]["prepare_receipt"]["started"], 0)

    def test_reject_raw_text(self):
        bad = [packet("tx", 1, 8)+" secret", packet("rx", 2**32, 1), packet("rx", 1, 12),
               "HZWP secret "+packet("tx",1,1), "private "+BOOT, "HZKEY request t=3 queued=1"]
        result = compare(bad, [])
        self.assertEqual(result["traces"], [])
        self.assertNotIn("secret", str(result))
        self.assertEqual(result["devices"]["A"]["key_requests"], {"queued":1})


if __name__ == "__main__":
    unittest.main()
