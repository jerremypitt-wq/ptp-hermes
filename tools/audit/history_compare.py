"""Compare the append-only portion of two local LittleFS backups without exporting text."""
import argparse
import getpass
from cryptography.exceptions import InvalidTag
from contextlib import contextmanager, ExitStack
from itertools import zip_longest
import json
from pathlib import Path
import sys

from littlefs import LittleFSError
from protect_backup import _open, _prompt, LIMIT, HEADER, TAG
import data_update

ARCHIVE = "/horizon.msg"


@contextmanager
def archive(path):
    if not path.is_file():
        raise ValueError("Expected local image")
    with path.open("rb") as source:
        image = source.read(LIMIT + HEADER.size + TAG + 1)
    if path.suffix.lower() == ".hzb":
        image = _open(image, _prompt(False))
    size = len(image)
    if not 4 * data_update.BLOCK <= size <= LIMIT or size % data_update.BLOCK:
        raise ValueError("Invalid image size")
    fs, _ = data_update.mount_existing(image, size)
    try:
        try:
            length = fs.stat(ARCHIVE).size
        except LittleFSError as error:
            if error.code != LittleFSError.Error.LFS_ERR_NOENT:
                raise
            yield None, 0
            return
        with fs.open(ARCHIVE, "rb") as stream:
            yield stream, length
    finally:
        fs.unmount()


def records(stream, size, state):
    offset = 0
    while offset < size:
        head = stream.read(3)
        length = int.from_bytes(head[1:], "little")
        if (len(head) != 3 or head[:1] != b"M" or not 14 <= length <= 247 or
                offset + 3 + length > size):
            state["error_offset"] = offset
            return
        body = stream.read(length)
        if len(body) != length:
            state["error_offset"] = offset
            return
        state["records"] += 1
        if body[13] not in (0, 2, 3, 0x40, 0x80, 0xC0):  # local notice and unread variants
            state["unexpected_status"] += 1
        yield body
        offset += length + 3


def compare(before, after):
    result = {"matching_prefix": 0, "status_changes": 0, "first_difference": None}
    streams = []
    for side, (stream, size) in (("before", before), ("after", after)):
        state = result[side] = dict(present=stream is not None, size=size, records=0, unexpected_status=0)
        streams.append(records(stream, size, state))
    for index, (old, new) in enumerate(zip_longest(*streams), 1):
        if old is None or new is None or result["first_difference"] is not None:
            continue
        if old[:13] != new[:13] or old[14:] != new[14:]:
            result["first_difference"] = index
        else:
            result["matching_prefix"] += 1
            if old[13] != new[13]:
                result["status_changes"] += 1
    old, new = result["before"], result["after"]
    if any("error_offset" in state for state in (old, new)):
        outcome = "damaged"
    elif not old["present"]:
        outcome = "no_baseline"
    elif not new["present"]:
        outcome = "missing"
    elif result["first_difference"] is not None:
        outcome = "changed_or_reordered"
    elif new["records"] < old["records"]:
        outcome = "shorter"
    elif new["records"] > old["records"]:
        outcome = "appended"
    elif result["status_changes"]:
        outcome = "status_only"
    else:
        outcome = "identical"
    result["outcome"] = outcome
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("before", type=Path)
    parser.add_argument("after", type=Path)
    args = parser.parse_args()
    try:
        if args.before.samefile(args.after):
            parser.error("Нужны два независимых файла")
        with ExitStack() as stack:
            images = []
            for side, path in (("before", args.before), ("after", args.after)):
                if path.suffix.lower() == ".hzb":
                    print(side, file=sys.stderr)
                images.append(stack.enter_context(archive(path)))
            result = compare(*images)
    except (OSError, EOFError, ValueError, LittleFSError, InvalidTag, MemoryError,
            getpass.GetPassWarning, KeyboardInterrupt):
        parser.exit(2, "Не удалось открыть и проверить одну из копий.\n")
    print(json.dumps(result, indent=2))
    if result["before"]["unexpected_status"] or result["after"]["unexpected_status"]:
        return 1
    return 0 if result["outcome"] == "identical" else 1


if __name__ == "__main__":
    raise SystemExit(main())
