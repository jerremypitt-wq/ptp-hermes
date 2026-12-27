"""Public counters for issue 13-11, synthetic packet IDs only."""
from pathlib import Path
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "audit"))
from radio_traffic import analyze
from uart_log_replay import replay


def line(source, body, t=1):
    return f"\x1b[34mDEBUG | ??:??:?? {t} [{source}] {body}\x1b[0m"


PACKET = "(id=0x1234abcd fr=0x00000000 to=0xffffffff, transport = 7, WantAck=1, HopLim=3 Ch=0 Portnum=256)"
USER = line("PacketAPI", "handleReceived(USER) " + PACKET)
RETRY = line("Router", "Send retransmission fr=0x00000000,to=0xffffffff,id=0x1234abcd, tries left=1")
FAIL = line("Router", "Reliable send failed, return nak fr=0x00000000,to=0xffffffff,id=0x1234abcd")


class RadioTraffic(unittest.TestCase):
    def test_ack_requested_before_router_only(self):
        tx = line("RadioIf", "Started Tx " + PACKET.replace("WantAck=1", "WantAck=0")[:-1])
        result = analyze([USER, RETRY, RETRY, tx, FAIL, FAIL])
        self.assertEqual(result["events"]["broadcast_tx_want_ack"], 0)
        self.assertEqual(result["matched_broadcast_retries"], {"private": 2})
        self.assertEqual(result["matched_broadcast_failures"], {"private": 1})
        self.assertNotIn("1234abcd", str(result))

    def test_text_broadcast_delay_keeps_the_first_visible_start_only(self):
        begin = "[2026-12-21T23:59:59.100Z] "
        end = "[2026-12-22T00:00:51.961Z] "
        request = begin + USER.replace("Portnum=256", "Portnum=1")
        tx = end + line("RadioIf", "Started Tx " + PACKET.replace("fr=0x00000000", "fr=0x87654321"), 54)
        key = "broadcast_text_host_ms"
        for row in (request, request.replace("WantAck=1", "WantAck=0")):
            self.assertEqual(analyze([row, tx, tx])[key],
                             dict(samples=1, median_low=52861, p95=52861, maximum=52861))
        for rows in ([request, request, tx], [request, "HZCAP gap disconnected", tx],
                     [request, tx.replace('transport = 7', 'transport = 1')], [USER, tx],
                     [request, tx.replace('ffffffff', 'aaaa0000')], [request, tx.replace(end, ''), tx],
                     [request, tx.replace('2026-12-22', '2026-12-21')]):
            self.assertNotIn(key, analyze(rows))

    def test_repeat_needs_a_second_visible_start_and_consistent_sender(self):
        actual = PACKET.replace('fr=0x00000000', 'fr=0x87654321').replace('WantAck=1', 'WantAck=0')
        tx = line('RadioIf', 'Started Tx ' + actual)
        report = analyze([USER, tx, RETRY, tx, tx, RETRY, tx, FAIL, tx])
        self.assertEqual(report['events']['repeated_tx'], 4)
        self.assertEqual(report['events']['repeated_broadcast_tx'], 4)
        self.assertEqual(report['broadcast_restarts_after_retry'], {'private': 2})
        for token in ('87654321', '1234abcd', 'ffffffff'):
            self.assertNotIn(token, str(report))
        for changed in (tx.replace('87654321','12345678'), tx.replace('transport = 7','transport = 1'),
                        tx.replace('ffffffff','11111111'), tx.replace('1234abcd','00000000'),
                        tx.replace(' 1 [', ' 602 [')):
            result = analyze([USER, tx, RETRY, changed])
            self.assertNotIn('repeated_tx', result['events'])
            self.assertFalse(result['broadcast_restarts_after_retry'])
        for middle in ('HZCAP gap disconnected', 'ESP-ROM:boot', 'HZCAP run=00000001',
                       line('DeviceUI', 'HZBOOT t=100')):
            self.assertNotIn('repeated_tx', analyze([USER, tx, RETRY, middle, tx])['events'])
        for rows in ([USER, USER, tx, RETRY, tx], [USER, RETRY, tx, tx], [USER, tx, RETRY],
                     [USER, tx, RETRY, FAIL, tx], [tx, RETRY, tx],
                     [USER, tx, RETRY, tx.replace('87654321', '12345678'), tx]):
            self.assertFalse(analyze(rows)['broadcast_restarts_after_retry'])

    def test_no_cross_session_or_ambiguous_match(self):
        for rows in ([USER, USER, RETRY], [USER, line("DeviceUI", "HZBOOT t=32"), RETRY],
                     [USER, RETRY.replace("00000000", "00000001")],
                     [USER, RETRY.replace("ffffffff", "00000001")],
                     [USER, RETRY.replace(" 1 [", " 602 [")],
                     [USER.replace(" 1 [", " 2 ["), RETRY],
                     [USER.replace("WantAck=1", "WantAck=0"), RETRY]):
            self.assertEqual(analyze(rows)["matched_broadcast_retries"], {})

    def test_service_center_utc_and_untagged_tx(self):
        prefix = "[2026-12-21T17:44:46.772Z] "
        tx = line("RadioIf", "Started Tx " + PACKET).replace("[RadioIf] ", "")
        result = analyze([prefix + USER, prefix + RETRY, prefix + tx])
        self.assertEqual(result["events"]["tx"], 1)
        self.assertEqual(result["matched_broadcast_retries"], {"private": 1})
        for gap in ("HZCAP gap partial_line", "HZCAP run=1234abcd", "HZCAP connected port=COM5", "ESP-ROM:boot"):
            self.assertFalse(analyze([prefix + USER, prefix + gap, prefix + RETRY])["matched_broadcast_retries"])
        self.assertEqual(analyze(["[not a stamp] " + tx, prefix + "chat " + tx])["events"], {})

    def test_probe_reply_delays_match_once_and_only_after_admission(self):
        start = "[2026-12-21T17:49:39.592Z] "
        end = "[2026-12-21T17:50:09.252Z] "
        tx = start + line("PacketAPI", "HZTX packet=1234abcd tag=deadbeef type=9")
        queue = start + line("PacketAPI", "HZQ packet=1234abcd result=0 free=10 max=16")
        air = end + line("RadioIf", "Started Tx " + PACKET.replace("ffffffff", "98765432"), 31)
        key = "probe_reply_queue_host_ms"
        for kind in (9, 11):
            out = analyze([tx.replace("type=9", f"type={kind}"), queue, air, air])
            self.assertEqual(out[key], dict(samples=1, median_low=29660, p95=29660, maximum=29660))
            for token in ("1234abcd", "deadbeef", "98765432", "2026-"):
                self.assertNotIn(token, str(out))
        for invalid in ([tx, air], [queue, air], [tx, queue, "HZCAP gap disconnected", air],
                        [tx, tx, queue, air], [tx, queue, queue, air], [tx, queue, tx.replace("type=9","type=4"), air],
                        [tx, queue.replace("result=0", "result=32"), air], [tx, queue, air.replace("1234abcd", "22222222")],
                        [tx, queue, air.replace("98765432","ffffffff")], [tx, queue, air.replace("17:50","17:48")],
                        [tx, queue, air.replace(" 31 ["," 0 [")], [tx, queue, air.replace(end, "")]):
            self.assertNotIn(key, analyze(invalid))

    def test_uart_replay_exports_only_aggregate_counts(self):
        prefix = "[2026-12-21T17:44:46.772Z] "
        rows = ["INFO | HZLEDGER change=credit", "INFO | HZWP rx t=10 tag=deadbeef type=5",
                "ERROR | fault", "INFO | HZLEDGER change=debit"] + ["DEBUG | noise"] * 500
        rows.extend(["DEBUG | " + "a"*300, "HZSC/1 INFO SECRET", "DEBUG | PIN=HIDDEN"])
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "capture.txt"
            path.write_text("".join(prefix + row + "\n" for row in rows), encoding="utf-8")
            report = replay(path, 16)
        self.assertEqual(report["source"]["rows"], 506)
        for field in ("credit", "debit", "final_ack", "errors", "cut"):
            self.assertEqual(report["current"][field], 1)
        self.assertLess(report["current"]["lost"], report["original_fifo"]["lost"])
        for token in ("HIDDEN", "deadbeef", "SECRET"):
            self.assertNotIn(token, str(report))

    def test_port_observations_do_not_imply_transmission(self):
        rows = [line("PacketAPI", "PACKET FROM QUEUE " + PACKET.replace("256", str(n))) for n in (3, 4, 67)]
        rows += [line("Router", "decoded message " + PACKET), line("DeviceUI", "secret " + USER)]
        result = analyze(rows)
        self.assertEqual(result["api_requests"], {"position": 1, "nodeinfo": 1, "telemetry": 1})
        self.assertEqual(result["decoded_rx"], {"private": 1})
        self.assertEqual(result["events"], {})
        self.assertEqual(result["local_broadcast_ack"], {})


if __name__ == "__main__":
    unittest.main()
