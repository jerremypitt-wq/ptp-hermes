"""Reproduce the two sequential read patterns on a synthetic in-memory LittleFS."""
import hashlib
import json
import struct
from littlefs import LittleFS, UserContext


class Counter(UserContext):
    calls = 0
    transferred = 0

    def read(self, cfg, block, off, size):
        self.calls += 1
        self.transferred += size
        return super().read(cfg, block, off, size)


def measure(count, chunk):
    ctx = Counter(0x360000)
    fs = LittleFS(context=ctx, mount=False, block_size=4096, block_count=0x360,
                  read_size=16, prog_size=16, cache_size=512, lookahead_size=128)
    fs.format()  # new RAM buffer only, no input device or path
    fs.mount()
    try:
        payload = struct.pack("<cHIIBIB", b"M", 62, 2, 1, 0, 100, 0) + b"x"*48
        data = payload*count
        with fs.open("/horizon.msg", "wb") as stream:
            stream.write(data)
        fs.unmount()
        fs.mount()
        digest = hashlib.sha256()
        calls = 0
        with fs.open("/horizon.msg", "rb", buffering=0) as stream:
            ctx.calls = ctx.transferred = 0

            def read(n):
                nonlocal calls
                part = stream.read(n)
                if len(part) != n:
                    raise IOError("short read")
                digest.update(part)
                calls += 1
                return part

            if chunk:
                for pos in range(0, len(data), chunk):
                    read(min(chunk, len(data)-pos))
            else:
                for _ in range(count):
                    header = read(3)
                    read(int.from_bytes(header[1:], "little"))
            if digest.digest() != hashlib.sha256(data).digest():
                raise ValueError("archive changed")
            return dict(records=count, chunk=chunk, file_calls=calls,
                        block_reads=ctx.calls, block_bytes=ctx.transferred)
    finally:
        fs.unmount()


if __name__ == "__main__":
    for length in (0, 600, 12000):
        for size in (0, 1024):
            print(json.dumps(measure(length, size)))
