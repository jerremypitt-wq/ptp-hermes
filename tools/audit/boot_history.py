"""Read-only, offline extraction of cold-start timings from Service Center logs."""
import argparse
import hashlib
import json
from pathlib import Path
import re
from statistics import median

ANSI = re.compile(r"\x1b\[[0-9;]{0,20}m")
LINE = re.compile(r"^INFO\s*\|\s*[0-9?:]{8}\s+([0-9]{1,10}) \[DeviceUI\] (.*)$")
START = re.compile(r"Horizon: v([0-9]{1,3}\.[0-9]{1,3}\.[0-9]{1,3}) init,.*")
BUILD = re.compile(r"HZBOOT t=[0-9]{1,10} ELF file SHA256: ([0-9a-f]{64})")
MILESTONE = re.compile(r"HZSTART (ui|link) ms=([0-9]{1,10})")
ARCHIVE = re.compile(r"HZSTART archive ms=([0-9]{1,10})")
DONE = re.compile(r"restoring ([0-9]{1,10}) messages completed in ([0-9]{1,10})ms\.")


def boots(lines):
    """Emit first replay only. Never join separate files or repeated boots."""
    current = None
    previous = 0
    for raw in lines:
        match = LINE.fullmatch(ANSI.sub("", raw).strip())
        if not match:
            continue
        tick, body = int(match[1]), match[2]
        start = START.fullmatch(body)
        if current and (start or tick < previous):
            yield current
            current = None
        previous = tick
        if start:
            current = {"version": start[1], "init_s": tick}
        if not current:
            continue
        milestone = MILESTONE.fullmatch(body)
        if milestone and int(milestone[2]) <= 0xffffffff:
            current.setdefault(milestone[1]+"_ms", int(milestone[2]))
            continue
        if "replay_ms" in current:
            continue
        build = BUILD.fullmatch(body)
        duration = ARCHIVE.fullmatch(body)
        done = DONE.fullmatch(body)
        if build:
            current["elf_sha256"] = build[1]
        elif duration and int(duration[1]) <= 0xffffffff:
            current["archive_ms"] = int(duration[1])
        elif body == "Horizon: init done":
            current["init_done_s"] = tick
        elif body == "loading persistent messages...":
            if "replay_start_s" in current:
                yield current
                current = None
            else:
                current["replay_start_s"] = tick
        elif done and "replay_start_s" in current:
            count, elapsed = map(int, done.groups())
            if max(count, elapsed) <= 0xffffffff:
                current.update(records=count, replay_ms=elapsed, replay_end_s=tick)
            else:
                yield current
                current = None
    if current:
        yield current


SUMMARY_BUILD = re.compile(r"HZBOOT t=([0-9]{1,10}) ELF file SHA256: ([0-9a-f]{64})")
SUMMARY_DONE = re.compile(r"HZSTART replay records=([0-9]{1,10}) ms=([0-9]{1,10})")


def summary_boots(lines):
    """Only explicit build markers establish a boot. A USB poll may report a later version."""
    current = None
    for raw in lines:
        body = raw.rstrip("\r\n")
        if body.startswith("HZBOOT ") or body == "Сервисный Центр «Горизонт»":
            if current is not None:
                yield current
            current = None
            build = SUMMARY_BUILD.fullmatch(body)
            if build and int(build[1]) <= 0xffffffff:
                current = dict(version=None, elf_sha256=build[2], boot_marker_ms=int(build[1]))
            continue
        if current is None or not body.startswith("HZSTART "):
            continue
        milestone = MILESTONE.fullmatch(body)
        if milestone and int(milestone[2]) <= 0xffffffff:
            current.setdefault(milestone[1]+"_ms", int(milestone[2]))
            continue
        if "replay_ms" in current:
            continue
        archive = ARCHIVE.fullmatch(body)
        if archive and "archive_ms" not in current and int(archive[1]) <= 0xffffffff:
            current["archive_ms"] = int(archive[1])
            continue
        replay = SUMMARY_DONE.fullmatch(body)
        if replay and "archive_ms" in current and max(int(replay[1]), int(replay[2])) <= 0xffffffff:
            current.update(records=int(replay[1]), replay_ms=int(replay[2]))
            continue
        yield current
        current = None
    if current is not None:
        yield current


def summarize(rows):
    groups = {}
    incomplete = 0
    for row in rows:
        if "replay_ms" not in row:
            incomplete += 1
            continue
        key = (row["version"], row.get("elf_sha256"), row["records"])
        groups.setdefault(key, []).append(row)
    summary = []
    for (version, digest, count), items in groups.items():
        stats = dict(version=version, elf_sha256=digest, records=count, runs=len(items))
        for field in ("archive_ms", "replay_ms", "ui_ms", "link_ms"):
            values = [r[field] for r in items if field in r]
            if values:
                stats[field] = dict(n=len(values), median=median(values), worst=max(values))
        summary.append(stats)
    return dict(incomplete=incomplete, groups=summary)


def main():
    parser = argparse.ArgumentParser(description="Сравнение журналов одного ПДА при одинаковом наполнении архива")
    parser.add_argument("logs", nargs="+", type=Path)
    parser.add_argument("--summary", action="store_true", help="читать обезличенные сводки Сервисного Центра")
    parser.add_argument("--elf", type=Path, help="требовать совпадения SHA-256 каждого запуска с этим ELF")
    args = parser.parse_args()
    digest = None
    if args.elf is not None:
        try:
            with args.elf.open("rb") as stream:
                digest = hashlib.file_digest(stream, "sha256").hexdigest()
        except OSError:
            parser.error("Не удалось прочитать ELF")
    parse = summary_boots if args.summary else boots
    rows = []
    for path in args.logs:
        try:
            with path.open(encoding="utf-8-sig", errors="replace") as stream:
                batch = list(parse(stream))
                if not batch:
                    parser.error("В одном из файлов нет начала загрузки. Проверьте формат и флаг --summary")
                if digest and any(row.get("elf_sha256") != digest for row in batch):
                    parser.error("Сборка не подтверждена указанным ELF")
                rows.extend(batch)
        except OSError:
            parser.error("Не удалось прочитать файл журнала")
    print(json.dumps(dict(boots=rows, **summarize(rows)), indent=2))
    return 0 if rows and all("replay_ms" in row for row in rows) else 1


if __name__ == "__main__":
    raise SystemExit(main())
