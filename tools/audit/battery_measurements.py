"""Compare external BAT discharge recordings offline. No SOC-based estimates."""
import argparse
import csv
import json
from decimal import Decimal, InvalidOperation
from math import isfinite
from pathlib import Path


def measure(stream, max_gap_ms):
    """Integrate adjacent samples in acquisition order, with constant memory."""
    if not isfinite(max_gap_ms) or max_gap_ms <= 0:
        raise ValueError("Set a positive maximum sample gap in ms")
    rows = csv.reader(stream, strict=True)
    if next(rows, None) != ["time_ms", "current_ma", "voltage_mv"]:
        raise ValueError("Expected time_ms,current_ma,voltage_mv")
    limit = Decimal(str(max_gap_ms))
    count = 0
    area = energy = peak = longest = Decimal(0)
    minimum = Decimal("Infinity")
    for row in rows:
        try:
            stamp, current, voltage = map(Decimal, row)
        except (ValueError, InvalidOperation):
            raise ValueError(f"Expected three numbers at line {rows.line_num}") from None
        if not all(v.is_finite() and isfinite(v) for v in (stamp, current, voltage)) or stamp < 0 or current < 0 or voltage <= 0:
            raise ValueError(f"Invalid BAT discharge reading at line {rows.line_num}")
        # mA * mV = µW. Integrate simultaneous pairs, including voltage sag.
        power = current * voltage
        if not isfinite(power):
            raise ValueError("Measurement overflow")
        if not count:
            start = stamp
        else:
            gap = stamp - previous
            if not 0 < gap <= limit:
                raise ValueError(f"Timestamp order or sampling gap at line {rows.line_num}")
            longest = max(longest, gap)
            area += (previous_current + current) * gap / 2
            energy += (previous_power + power) * gap / 2
            if not isfinite(area) or not isfinite(energy):
                raise ValueError("Measurement overflow")
        previous, previous_current, previous_power = stamp, current, power
        peak = max(peak, current)
        minimum = min(minimum, voltage)
        count += 1
    if count < 2:
        raise ValueError("Need at least two samples")
    duration = previous - start
    return dict(samples=count, duration_ms=float(duration), max_gap_ms=float(longest),
                mean_ma=float(area / duration), charge_mah=float(area / 3600000),
                energy_mwh=float(energy / 3600000000),
                peak_ma=float(peak), min_mv=float(minimum))


def compare(before, after, error_ma):
    if before["duration_ms"] != after["duration_ms"]:
        raise ValueError("Compare recordings of equal duration")
    if error_ma is not None and (not isfinite(error_ma) or error_ma < 0):
        raise ValueError("Invalid error bound")
    reduction = Decimal(str(before["mean_ma"])) - Decimal(str(after["mean_ma"]))
    # Worst-case opposite errors, one absolute bound per recording.
    return dict(reduction_ma=float(reduction), reduction_mah=before["charge_mah"] - after["charge_mah"],
                reduction_mwh=before["energy_mwh"] - after["energy_mwh"],
                above_error_bound=None if error_ma is None else reduction > 2 * Decimal(str(error_ma)))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("before", type=Path)
    parser.add_argument("after", type=Path, nargs="?")
    parser.add_argument("--max-gap-ms", required=True, type=float, help="Largest allowed sample interval")
    parser.add_argument("--error-ma", type=float, help="Absolute mean current error bound per recording")
    args = parser.parse_args()

    def read(path):
        with path.open(encoding="utf-8-sig", newline="") as stream:
            return measure(stream, args.max_gap_ms)

    try:
        result = dict(before=read(args.before))
        if args.after:
            result["after"] = read(args.after)
            result["comparison"] = compare(result["before"], result["after"], args.error_ma)
        print(json.dumps(result, indent=2, allow_nan=False))
    except (OSError, ValueError, csv.Error) as error:
        parser.error(str(error))


if __name__ == "__main__":
    main()
