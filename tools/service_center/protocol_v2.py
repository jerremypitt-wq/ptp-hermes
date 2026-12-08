"""Versioned HZSC/2 USB service frame codec.

CRC32 detects accidental corruption; it is not authentication. Firmware and
host must negotiate HZSC/2 before using these frames.
"""
from dataclasses import dataclass
import json
import struct
import time
import zlib

MAGIC = b"HZSC"
VERSION = 2
REQUEST = 1
RESPONSE = 2
EVENT = 3
VALID_KINDS = {REQUEST, RESPONSE, EVENT}
MAX_PAYLOAD = 1024
MAX_FRAME_SIZE = 12 + MAX_PAYLOAD + 4
MAX_PROFILE_BUNDLE_BYTES = 12288
PROFILE_CHUNK_HEADER = struct.Struct("<I")

CMD_HELLO = 0x0001
CMD_IDENTIFY = 0x0002
CMD_GET_STATUS = 0x0003
CMD_GET_DIAGNOSTICS = 0x0004
CMD_GET_PARTITIONS = 0x0005
CMD_GET_LOG_PAGE = 0x0006
CMD_SET_PROFILE_BEGIN = 0x0010
CMD_SET_PROFILE_CHUNK = 0x0011
CMD_SET_PROFILE_COMMIT = 0x0012
# Transitional bridge for the existing four-rank runtime.
CMD_SET_RANK_PERMISSIONS = 0x0013
CMD_OTA_BEGIN = 0x0020
CMD_OTA_DATA = 0x0021
CMD_OTA_FINISH = 0x0022
CMD_REBOOT = 0x0030
CMD_ENTER_ROM_BOOT = 0x0031

STATUS_OK = 0
STATUS_UNSUPPORTED = 1
STATUS_BAD_REQUEST = 2
STATUS_BUSY = 3
STATUS_INVALID_STATE = 4
STATUS_STORAGE_ERROR = 5
STATUS_FLASH_ERROR = 6
STATUS_BOARD_MISMATCH = 7
STATUS_VERSION_MISMATCH = 8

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
    """Incremental parser with a hard memory bound for arbitrary USB chunks."""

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
        frames = []
        # Process input byte-by-byte so large noise chunks never inflate memory.
        for byte in bytes(chunk):
            if len(self._buffer) >= MAX_FRAME_SIZE + 3:
                del self._buffer[0]
            self._buffer.append(byte)
            while True:
                start = self._buffer.find(MAGIC)
                if start < 0:
                    keep = 0
                    for length in range(min(3, len(self._buffer)), 0, -1):
                        if self._buffer[-length:] == MAGIC[:length]:
                            keep = length
                            break
                    if len(self._buffer) > keep:
                        if keep:
                            del self._buffer[:-keep]
                        else:
                            self._buffer.clear()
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
                    del self._buffer[0]
                    continue
                frames.append(frame)
                del self._buffer[:total]
        return frames


class ServiceProtocolError(FrameError):
    """The device rejected a service request or returned an invalid payload."""

    def __init__(self, message, status=None):
        super().__init__(message)
        self.status = status


class ServiceClient:
    """Synchronous request/response client over an already-open serial link.

    The caller owns opening/closing the port and must use one client per
    exclusive DeviceWorker operation. Unmatched or stale responses are ignored.
    """

    def __init__(self, link, timeout=1.5, max_payload=MAX_PAYLOAD):
        self.link = link
        self.timeout = max(0.01, float(timeout))
        self.max_payload = min(MAX_PAYLOAD, max(1, int(max_payload)))
        self.parser = FrameParser(self.max_payload)
        self._sequence = 0
        self.negotiated = False

    def _next_sequence(self):
        self._sequence = (self._sequence % 0xFFFF) + 1
        return self._sequence

    def request(self, command, payload=b"", timeout=None):
        payload = bytes(payload)
        if command == CMD_HELLO:
            self.negotiated = False
        elif not self.negotiated:
            raise ServiceProtocolError(
                "HELLO negotiation must succeed before service commands",
                status=STATUS_INVALID_STATE,
            )
        if len(payload) > self.max_payload:
            raise FrameError(f"request payload exceeds negotiated limit: {len(payload)}")
        sequence = self._next_sequence()
        wire = encode_frame(REQUEST, command, sequence, payload)
        written = self.link.write(wire)
        if written is not None and written != len(wire):
            raise OSError(f"short USB service write: {written}/{len(wire)} bytes")
        self.link.flush()
        wait = self.timeout if timeout is None else max(0.01, float(timeout))
        deadline = time.monotonic() + wait
        while time.monotonic() < deadline:
            available = int(getattr(self.link, "in_waiting", 0) or 0)
            chunk = self.link.read(min(max(available, 1), 256))
            if not chunk:
                time.sleep(0.001)
                continue
            for frame in self.parser.feed(chunk):
                if frame.kind != RESPONSE:
                    continue
                if frame.sequence != sequence or frame.command != command:
                    continue
                if len(frame.payload) < 2:
                    raise ServiceProtocolError("response is missing its status code")
                status, = struct.unpack_from("<H", frame.payload)
                if status != STATUS_OK:
                    raise ServiceProtocolError(
                        f"device rejected command 0x{command:04x} with status {status}",
                        status=status,
                    )
                return frame.payload[2:]
        raise TimeoutError(f"timeout waiting for HZSC/2 command 0x{command:04x}")

    def negotiate(self):
        self.negotiated = False
        self.parser.reset()
        response = self.request(CMD_HELLO, struct.pack("<BH", VERSION, self.max_payload))
        if len(response) != 3:
            raise ServiceProtocolError("HELLO response has an invalid length")
        version, remote_limit = struct.unpack("<BH", response)
        if version != VERSION:
            raise ServiceProtocolError(f"device negotiated unsupported version {version}")
        if not 1 <= remote_limit <= MAX_PAYLOAD:
            raise ServiceProtocolError(f"device advertised invalid payload limit {remote_limit}")
        self.max_payload = min(self.max_payload, remote_limit)
        self.parser.max_payload = self.max_payload
        self.negotiated = True
        return {"version": version, "max_payload": self.max_payload}

    def _ensure_negotiated(self):
        if not self.negotiated:
            self.negotiate()

    def identify(self):
        self._ensure_negotiated()
        try:
            identity = json.loads(self.request(CMD_IDENTIFY).decode("utf-8"))
        except (UnicodeDecodeError, json.JSONDecodeError) as error:
            raise ServiceProtocolError("IDENTIFY returned malformed JSON") from error
        if not isinstance(identity, dict):
            raise ServiceProtocolError("IDENTIFY response must be a JSON object")
        if identity.get("panel") not in {"35", "50"}:
            raise ServiceProtocolError("device reports an unsupported panel")
        if not isinstance(identity.get("version"), str) or not identity["version"]:
            raise ServiceProtocolError("device did not report a firmware version")
        if identity.get("chip") != "esp32s3":
            raise ServiceProtocolError("device reports an unsupported chip")
        expected_board = f"elecrow-adv-{identity['panel']}"
        if identity.get("board") != expected_board:
            raise ServiceProtocolError("device panel and board identity do not match")
        return identity

    def get_status(self):
        self._ensure_negotiated()
        try:
            value = json.loads(self.request(CMD_GET_STATUS).decode("utf-8"))
        except (UnicodeDecodeError, json.JSONDecodeError) as error:
            raise ServiceProtocolError("GET_STATUS returned malformed JSON") from error
        if not isinstance(value, dict):
            raise ServiceProtocolError("GET_STATUS response must be a JSON object")
        return value

    def set_rank_permissions(self, masks):
        self._ensure_negotiated()
        if not isinstance(masks, (tuple, list)) or len(masks) != 4:
            raise ValueError("Для игровых прав нужны четыре маски 0..15")
        values = []
        for value in masks:
            if isinstance(value, bool) or not isinstance(value, int) or not 0 <= value <= 0x0F:
                raise ValueError("Для игровых прав нужны четыре маски 0..15")
            values.append(value)
        self.request(CMD_SET_RANK_PERMISSIONS, bytes(values))

    def set_profile_bundle(self, bundle, chunk_size=768):
        """Transfer one bounded dossier bundle; device activation is commit-only."""
        self._ensure_negotiated()
        bundle = bytes(bundle)
        if not 10 <= len(bundle) <= MAX_PROFILE_BUNDLE_BYTES or bundle[:4] != b"HZDP":
            raise ValueError("Некорректный пакет профиля или превышен лимит 8192 байта")
        if isinstance(chunk_size, bool) or not isinstance(chunk_size, int):
            raise ValueError("Размер блока должен быть целым числом")
        chunk_size = min(chunk_size, self.max_payload - PROFILE_CHUNK_HEADER.size)
        if chunk_size < 1:
            raise ValueError("Согласованный размер HZSC/2 не позволяет передать блок профиля")

        checksum = zlib.crc32(bundle) & 0xFFFFFFFF
        self.request(CMD_SET_PROFILE_BEGIN, struct.pack("<II", len(bundle), checksum))
        offset = 0
        while offset < len(bundle):
            chunk = bundle[offset:offset + chunk_size]
            self.request(CMD_SET_PROFILE_CHUNK,
                         PROFILE_CHUNK_HEADER.pack(offset) + chunk)
            offset += len(chunk)
        self.request(CMD_SET_PROFILE_COMMIT)
        return {"bytes": len(bundle), "crc32": checksum, "chunks": (len(bundle) + chunk_size - 1) // chunk_size}

    def enter_rom_boot(self, timeout=2.5):
        self._ensure_negotiated()
        self.request(CMD_ENTER_ROM_BOOT, timeout=timeout)
        return True
