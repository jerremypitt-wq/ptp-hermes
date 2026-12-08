#!/usr/bin/env python3
"""Host tests for the HZSC/2 framing codec."""
import os
import sys
import struct
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from service_center.protocol_v2 import (
    EVENT, REQUEST, RESPONSE, Frame, FrameError, FrameParser,
    decode_frame, encode_frame, ServiceClient, ServiceProtocolError,
    CMD_HELLO, CMD_IDENTIFY, CMD_SET_RANK_PERMISSIONS, STATUS_INVALID_STATE,
    CMD_SET_PROFILE_BEGIN, CMD_SET_PROFILE_CHUNK, CMD_SET_PROFILE_COMMIT,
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



class FakeSerial:
    """In-memory serial peer exercising the real framed client."""
    def __init__(self, panel="35", status=0, wrong_sequence_first=False,
                 hello_version=2, chip="esp32s3", board=None):
        self.panel = panel
        self.status = status
        self.wrong_sequence_first = wrong_sequence_first
        self.hello_version = hello_version
        self.chip = chip
        self.board = board or ("elecrow-adv-" + panel)
        self.incoming = bytearray()
        self.requests = []

    @property
    def in_waiting(self):
        return len(self.incoming)

    def write(self, data):
        request = decode_frame(data)
        self.requests.append(request)
        payload = struct.pack("<H", self.status)
        if self.status == 0:
            if request.command == CMD_HELLO:
                payload += struct.pack("<BH", self.hello_version, 1024)
            elif request.command == CMD_IDENTIFY:
                import json
                payload += json.dumps({
                    "panel": self.panel,
                    "version": "2.9.4",
                    "chip": self.chip,
                    "board": self.board,
                }).encode("utf-8")
            elif request.command == CMD_SET_RANK_PERMISSIONS:
                pass
        response = encode_frame(RESPONSE, request.command, request.sequence, payload)
        if self.wrong_sequence_first:
            self.wrong_sequence_first = False
            stale = encode_frame(RESPONSE, request.command,
                                 (request.sequence % 65535) + 1, payload)
            self.incoming.extend(stale)
        self.incoming.extend(response)
        return len(data)

    def read(self, size=1):
        size = max(1, int(size))
        data = bytes(self.incoming[:size])
        del self.incoming[:size]
        return data

    def flush(self):
        pass


class ServiceClientTests(unittest.TestCase):
    def test_negotiates_and_identifies_supported_panel(self):
        link = FakeSerial(panel="35")
        client = ServiceClient(link, timeout=0.1)
        client.negotiate()
        identity = client.identify()
        self.assertEqual(identity["panel"], "35")
        self.assertEqual(identity["version"], "2.9.4")
        self.assertEqual([item.command for item in link.requests],
                         [CMD_HELLO, CMD_IDENTIFY])

    def test_ignores_stale_sequence_and_uses_matching_response(self):
        link = FakeSerial(wrong_sequence_first=True)
        client = ServiceClient(link, timeout=0.1)
        client.negotiate()
        self.assertEqual(link.requests[0].command, CMD_HELLO)

    def test_rejects_nonzero_device_status(self):
        client = ServiceClient(FakeSerial(status=3), timeout=0.1)
        with self.assertRaises(ServiceProtocolError):
            client.negotiate()

    def test_identify_rejects_unsupported_panel(self):
        client = ServiceClient(FakeSerial(panel="70"), timeout=0.1)
        client.negotiate()
        with self.assertRaises(ServiceProtocolError):
            client.identify()

    def test_rank_permission_payload_is_exact_and_validated(self):
        link = FakeSerial()
        client = ServiceClient(link, timeout=0.1)
        client.negotiate()
        client.set_rank_permissions((0, 1, 3, 15))
        self.assertEqual(link.requests[-1].command, CMD_SET_RANK_PERMISSIONS)
        self.assertEqual(link.requests[-1].payload, bytes((0, 1, 3, 15)))
        with self.assertRaises(ValueError):
            client.set_rank_permissions((0, 1, 16, 15))
        with self.assertRaises(ValueError):
            client.set_rank_permissions((0, 1, 2))

    def test_mutating_command_requires_successful_hello(self):
        link = FakeSerial()
        client = ServiceClient(link, timeout=0.1)
        with self.assertRaises(ServiceProtocolError) as raised:
            client.request(CMD_SET_RANK_PERMISSIONS, bytes((0, 1, 2, 3)))
        self.assertEqual(raised.exception.status, STATUS_INVALID_STATE)
        self.assertEqual(link.requests, [])

    def test_failed_renegotiation_clears_previous_session(self):
        link = FakeSerial()
        client = ServiceClient(link, timeout=0.1)
        client.negotiate()
        self.assertTrue(client.negotiated)
        link.hello_version = 1
        with self.assertRaises(ServiceProtocolError):
            client.negotiate()
        self.assertFalse(client.negotiated)

    def test_identify_rejects_wrong_chip(self):
        client = ServiceClient(FakeSerial(chip="esp32"), timeout=0.1)
        client.negotiate()
        with self.assertRaises(ServiceProtocolError):
            client.identify()

    def test_identify_rejects_panel_board_mismatch(self):
        client = ServiceClient(
            FakeSerial(panel="35", board="elecrow-adv-50"), timeout=0.1)
        client.negotiate()
        with self.assertRaises(ServiceProtocolError):
            client.identify()

    def test_profile_bundle_transfer_uses_ordered_bounded_chunks(self):
        link = FakeSerial()
        client = ServiceClient(link, timeout=0.1)
        client.negotiate()
        bundle = b"HZDP" + bytes((1,)) + bytes(range(256)) * 7
        result = client.set_profile_bundle(bundle, chunk_size=512)
        frames = link.requests[1:]
        self.assertEqual(frames[0].command, CMD_SET_PROFILE_BEGIN)
        size, checksum = struct.unpack("<II", frames[0].payload)
        self.assertEqual(size, len(bundle))
        import zlib
        self.assertEqual(checksum, zlib.crc32(bundle) & 0xFFFFFFFF)
        chunks = [frame for frame in frames if frame.command == CMD_SET_PROFILE_CHUNK]
        rebuilt = bytearray()
        for frame in chunks:
            offset, = struct.unpack_from("<I", frame.payload)
            self.assertEqual(offset, len(rebuilt))
            rebuilt.extend(frame.payload[4:])
            self.assertLessEqual(len(frame.payload), 1024)
        self.assertEqual(bytes(rebuilt), bundle)
        self.assertEqual(frames[-1].command, CMD_SET_PROFILE_COMMIT)
        self.assertEqual(result["bytes"], len(bundle))
        self.assertEqual(result["chunks"], len(chunks))

    def test_profile_bundle_respects_smaller_negotiated_payload_limit(self):
        link = FakeSerial()
        client = ServiceClient(link, timeout=0.1)
        client.negotiate()
        client.max_payload = 64
        bundle = b"HZDP" + bytes((1,)) + bytes(range(256)) * 2
        client.set_profile_bundle(bundle)
        chunks = [frame for frame in link.requests if frame.command == CMD_SET_PROFILE_CHUNK]
        self.assertGreater(len(chunks), 1)
        self.assertTrue(all(len(frame.payload) <= 64 for frame in chunks))

    def test_profile_bundle_rejects_bad_magic_and_oversize_before_io(self):
        link = FakeSerial()
        client = ServiceClient(link, timeout=0.1)
        client.negotiate()
        before = len(link.requests)
        with self.assertRaises(ValueError):
            client.set_profile_bundle(b"NOPE" + bytes(8))
        with self.assertRaises(ValueError):
            client.set_profile_bundle(b"HZDP" + bytes(13000))
        self.assertEqual(len(link.requests), before)
    def test_request_times_out_without_a_response(self):
        class SilentSerial(FakeSerial):
            def write(self, data):
                self.requests.append(decode_frame(data))
                return len(data)
        client = ServiceClient(SilentSerial(), timeout=0.01)
        with self.assertRaises(TimeoutError):
            client.negotiate()


if __name__ == "__main__":
    unittest.main()
