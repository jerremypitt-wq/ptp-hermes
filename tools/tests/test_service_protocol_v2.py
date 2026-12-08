#!/usr/bin/env python3
"""Host tests for the HZSC/2 framing codec."""
import os
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from service_center.protocol_v2 import (
    EVENT, REQUEST, RESPONSE, Frame, FrameError, FrameParser,
    decode_frame, encode_frame,
)


class ProtocolFrameTests(unittest.TestCase):
    def test_round_trip_binary_payload(self):
        payload = bytes(range(256)) * 3
        wire = encode_frame(REQUEST, 0x0021, 0x1234, payload)
        self.assertEqual(decode_frame(wire), Frame(REQUEST, 0x0021, 0x1234, payload))

    def test_stream_parser_handles_every_fragment_boundary(self):
        wire = encode_frame(RESPONSE, 0x0002, 7, b'{"panel":"35"}')
        for split in range(len(wire) + 1):
            parser = FrameParser()
            first = parser.feed(wire[:split])
            second = parser.feed(wire[split:])
            self.assertEqual(first + second,
                             [Frame(RESPONSE, 0x0002, 7, b'{"panel":"35"}')])
            self.assertEqual(parser.buffered_bytes, 0)

    def test_parser_handles_noise_concatenation_and_events(self):
        first = encode_frame(RESPONSE, 0x0001, 1, b"hello")
        second = encode_frame(EVENT, 0x0003, 0, b"status")
        parser = FrameParser()
        frames = parser.feed(b"noise" + first[:5])
        self.assertEqual(frames, [])
        frames += parser.feed(first[5:] + b"\x00\xff" + second)
        self.assertEqual(frames, [
            Frame(RESPONSE, 0x0001, 1, b"hello"),
            Frame(EVENT, 0x0003, 0, b"status"),
        ])

    def test_crc_corruption_is_rejected_and_parser_resynchronizes(self):
        broken = bytearray(encode_frame(RESPONSE, 0x0002, 2, b"bad"))
        broken[-1] ^= 0x80
        with self.assertRaisesRegex(FrameError, "CRC32"):
            decode_frame(broken)
        good = encode_frame(RESPONSE, 0x0003, 3, b"good")
        parser = FrameParser()
        self.assertEqual(parser.feed(bytes(broken) + good),
                         [Frame(RESPONSE, 0x0003, 3, b"good")])

    def test_invalid_magic_version_kind_and_length(self):
        wire = bytearray(encode_frame(REQUEST, 1, 1, b"x"))
        wrong_magic = bytearray(wire)
        wrong_magic[0] ^= 1
        with self.assertRaisesRegex(FrameError, "magic"):
            decode_frame(wrong_magic)
        wrong_version = bytearray(wire)
        wrong_version[4] = 9
        with self.assertRaisesRegex(FrameError, "version"):
            decode_frame(wrong_version)
        wrong_kind = bytearray(wire)
        wrong_kind[5] = 9
        with self.assertRaisesRegex(FrameError, "kind"):
            decode_frame(wrong_kind)
        with self.assertRaisesRegex(FrameError, "limit"):
            decode_frame(wire, max_payload=0)
        with self.assertRaisesRegex(FrameError, "length"):
            decode_frame(wire[:-1])

    def test_encoder_rejects_invalid_fields_and_oversize_payload(self):
        with self.assertRaises(FrameError):
            encode_frame(0, 1, 1, b"")
        with self.assertRaises(FrameError):
            encode_frame(REQUEST, 0x10000, 1, b"")
        with self.assertRaises(FrameError):
            encode_frame(REQUEST, 1, 0x10000, b"")
        with self.assertRaisesRegex(FrameError, "sequence zero"):
            encode_frame(REQUEST, 1, 0, b"")
        with self.assertRaisesRegex(FrameError, "sequence zero"):
            encode_frame(EVENT, 1, 1, b"")
        with self.assertRaises(FrameError):
            encode_frame(REQUEST, 1, 1, b"x" * 1025)

    def test_parser_discards_unbounded_noise(self):
        parser = FrameParser()
        self.assertEqual(parser.feed(bytes(4096)), [])
        self.assertLessEqual(parser.buffered_bytes, 3)
        parser.reset()
        self.assertEqual(parser.buffered_bytes, 0)


if __name__ == "__main__":
    unittest.main()
