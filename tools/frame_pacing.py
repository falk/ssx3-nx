"""Summarize Switch CPU present intervals from SSX3NX_PACING_STATS=1."""

import argparse
from pathlib import Path


def intervals(lines, race=False):
    ready = not race
    crossing = False
    for number, line in enumerate(lines, 1):
        if not ready:
            if "briefing: a:200" in line:
                # The first block emitted after the marker can include menu frames.
                ready = crossing = True
            continue
        _, marker, data = line.partition("[PACE] present us")
        if not marker:
            continue
        fields = data.split()
        if len(fields) != 60 or not all(v.isdecimal() and int(v) > 0 for v in fields):
            raise ValueError(f"line {number} requires 60 positive present intervals")
        if crossing:
            crossing = False
            continue
        yield from map(int, fields)
    if not ready:
        raise ValueError("missing autonav briefing marker")


def report(samples):
    ordered = sorted(samples)
    n = len(ordered)
    if not n:
        raise ValueError("no complete pacing samples in this window")

    def percentile(p):
        return ordered[(n * p - 1) // 100] / 1000

    fps = 1_000_000 * n / sum(ordered)
    outside = sum(abs(us - 1_000_000 / 60) > 1000 for us in ordered)
    long = sum(us >= 25_000 for us in ordered)
    return (f"{n} intervals, {fps:.3f} FPS, p50 {percentile(50):.3f} ms, "
            f"p95 {percentile(95):.3f} ms, p99 {percentile(99):.3f} ms, "
            f"worst {ordered[-1] / 1000:.3f} ms, {outside} outside 16.67 ± 1 ms, "
            f"{long} at least 25 ms")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("logs", nargs="+", type=Path)
    parser.add_argument("--race", action="store_true", help="start after the block spanning the briefing")
    parser.add_argument("--skip", type=int, default=0, help="skip this many intervals")
    parser.add_argument("--frames", type=int, help="require exactly this many intervals after skipping")
    args = parser.parse_args()
    if args.skip < 0 or (args.frames is not None and args.frames <= 0):
        parser.error("--skip must be nonnegative and --frames must be positive")
    for path in args.logs:
        try:
            with path.open(encoding="utf-8", errors="replace") as log:
                samples = list(intervals(log, args.race))[args.skip:]
            if args.frames is not None and len(samples) < args.frames:
                raise ValueError(f"only {len(samples)} intervals available, need {args.frames}")
            print(path, report(samples[:args.frames]))
        except (OSError, ValueError) as error:
            parser.error(f"{path} {error}")


if __name__ == "__main__":
    main()
