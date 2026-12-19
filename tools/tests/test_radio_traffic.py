"""Public counters for issue 13-11, synthetic packet IDs only."""
from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "audit"))
from radio_traffic import analyze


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

    def test_no_cross_session_or_ambiguous_match(self):
        for rows in ([USER, USER, RETRY], [USER, line("DeviceUI", "HZBOOT t=32"), RETRY],
                     [USER, RETRY.replace("00000000", "00000001")],
                     [USER, RETRY.replace("ffffffff", "00000001")],
                     [USER, RETRY.replace(" 1 [", " 602 [")],
                     [USER.replace(" 1 [", " 2 ["), RETRY],
                     [USER.replace("WantAck=1", "WantAck=0"), RETRY]):
            self.assertEqual(analyze(rows)["matched_broadcast_retries"], {})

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
