"""Versioned HZSC/2 USB service frame codec.

CRC32 detects accidental corruption; it is not authentication. Firmware and
host must negotiate HZSC/2 before using these frames.
"""
from dataclasses import dataclass
import struct
import zlib

MAGIC = b"HZSC"
VERSION = 2
REQUEST = 1
RESPONSE = 2
EVENT = 3
VALID_KINDS = {REQUEST, RESPONSE, EVENT}
MAX_PAYLOAD = 1024

_HEADER = struct.Struct("<4sBBHHH")
_CRC = struct.Struct("<I")


class FrameError(ValueError):
    """Invalid or incomplete HZSC/2 frame."""


@dataclass(frozen=True)
class Frame:
    kind: int
    command: int
    sequence: int
    payload: bytes = b""
    version: int = VERSION


def encode_frame(kind, command, sequence, payload=b""):
    """Encode one complete HZSC/2 frame."""
    payload = bytes(payload)
    if kind not in VALID_KINDS:
        raise FrameError(f"invalid frame kind: {kind}")
    if not 0 <= int(command) <= 0xFFFF:
        raise FrameError("command must fit uint16")
    if not 0 <= int(sequence) <= 0xFFFF:
        raise FrameError("sequence must fit uint16")
    if (kind == EVENT and int(sequence) != 0) or (
            kind != EVENT and int(sequence) == 0):
        raise FrameError("sequence zero is reserved for unsolicited events")
    if len(payload) > MAX_PAYLOAD:
        raise FrameError(f"payload exceeds {MAX_PAYLOAD} bytes")
    header = _HEADER.pack(
        MAGIC, VERSION, int(kind), int(command), int(sequence), len(payload))
    checksum = zlib.crc32(header[4:] + payload) & 0xFFFFFFFF
    return header + payload + _CRC.pack(checksum)


def decode_frame(data, max_payload=MAX_PAYLOAD):
    """Decode exactly one complete frame; reject trailing/truncated bytes."""
    data = bytes(data)
    if len(data) < _HEADER.size + _CRC.size:
        raise FrameError("truncated frame header")
    magic, version, kind, command, sequence, length = _HEADER.unpack_from(data)
    if magic != MAGIC:
        raise FrameError("bad frame magic")
    if version != VERSION:
        raise FrameError(f"unsupported protocol version: {version}")
    if kind not in VALID_KINDS:
        raise FrameError(f"invalid frame kind: {kind}")
    if (kind == EVENT and sequence != 0) or (
            kind != EVENT and sequence == 0):
        raise FrameError("invalid sequence for frame kind")
    if length > max_payload:
        raise FrameError(f"payload exceeds negotiated limit: {length}")
    expected = _HEADER.size + length + _CRC.size
    if len(data) != expected:
        raise FrameError("frame length does not match payload length")
    payload = data[_HEADER.size:_HEADER.size + length]
    actual_crc, = _CRC.unpack_from(data, _HEADER.size + length)
    expected_crc = zlib.crc32(data[4:_HEADER.size] + payload) & 0xFFFFFFFF
    if actual_crc != expected_crc:
        raise FrameError("frame CRC32 mismatch")
    return Frame(kind, command, sequence, payload, version)


class FrameParser:
    """Incremental parser for arbitrary USB serial read boundaries.

    Noise before a magic word and malformed frames are discarded. Incomplete
    frames remain buffered until the next feed() call. The parser retains at
    most one maximum-sized frame plus the magic-prefix tail.
    """

    def __init__(self, max_payload=MAX_PAYLOAD):
        if not 0 <= int(max_payload) <= MAX_PAYLOAD:
            raise ValueError(f"max_payload must be 0..{MAX_PAYLOAD}")
        self.max_payload = int(max_payload)
        self._buffer = bytearray()

    @property
    def buffered_bytes(self):
        return len(self._buffer)

    def reset(self):
        self._buffer.clear()

    def feed(self, chunk):
        self._buffer.extend(bytes(chunk))
        frames = []
        while True:
            start = self._buffer.find(MAGIC)
            if start < 0:
                # Keep only a suffix that could be the start of split MAGIC.
                keep = len(MAGIC) - 1
                if len(self._buffer) > keep:
                    del self._buffer[:-keep]
                break
            if start:
                del self._buffer[:start]
            if len(self._buffer) < _HEADER.size:
                break
            try:
                _magic, _version, _kind, _command, _sequence, length = (
                    _HEADER.unpack_from(self._buffer))
                if length > self.max_payload:
                    raise FrameError("oversized payload")
                total = _HEADER.size + length + _CRC.size
                if len(self._buffer) < total:
                    break
                frame = decode_frame(self._buffer[:total], self.max_payload)
            except FrameError:
                # Drop one byte and rescan; this recovers after a corrupted
                # frame without discarding a subsequent valid frame.
                del self._buffer[0]
                continue
            frames.append(frame)
            del self._buffer[:total]
        return frames
