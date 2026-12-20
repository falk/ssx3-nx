"""Summarize Switch CPU present intervals from SSX3NX_PACING_STATS=1."""

import argparse
import re
from pathlib import Path


def intervals(lines, race=False, min_draws=0):
    ready = not race
    crossing = False
    for number, line in enumerate(lines, 1):
        if not ready:
            if "briefing: a:200" in line:
                # The first block emitted after the marker can include menu frames.
                ready = crossing = True
            continue
        prefix, marker, data = line.partition("[PACE] present us")
        if not marker:
            continue
        fields = data.split()
        if len(fields) != 60 or not all(v.isdecimal() and int(v) > 0 for v in fields):
            raise ValueError(f"line {number} requires 60 positive present intervals")
        if crossing:
            crossing = False
            continue
        if min_draws:
            counts = prefix.rpartition("[DRAWS]")[2].split() if "[DRAWS]" in prefix else []
            if len(counts) != 60 or not all(v.isdecimal() for v in counts):
                raise ValueError(f"line {number} requires 60 incoming draw counts")
            yield from (int(us) for us, n in zip(fields, counts) if int(n) >= min_draws)
        else:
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
    spikes = sum(us > 20_000 for us in ordered)
    long = sum(us >= 25_000 for us in ordered)
    return (f"{n} intervals, {fps:.3f} FPS, p50 {percentile(50):.3f} ms, "
            f"p95 {percentile(95):.3f} ms, p99 {percentile(99):.3f} ms, "
            f"worst {ordered[-1] / 1000:.3f} ms, {outside} outside 16.67 ± 1 ms, "
            f"{spikes} over 20 ms, {long} at least 25 ms")


def headroom(lines, race=False):
    """Summarize logged windows. CPU and GPU work can overlap."""
    ready = not race
    cpu, gpu = [], []
    frames = submitted = merged = 0
    for line in lines:
        if not ready:
            ready = "briefing: a:200" in line
            continue
        split = re.search(r"per frame U ([0-9.]+) R ([0-9.]+)", line)
        if split:
            cpu.append(sum(map(float, split.groups())))
        span = re.search(r"GPU span avg ([0-9.]+) max ([0-9.]+) ms", line)
        if span:
            gpu.append(tuple(map(float, span.groups())))
            counts = re.search(r"\[DEKO\] (\d+) frames, .*? (\d+) draws, generic", line)
            if counts:
                frames += int(counts[1])
                submitted += int(counts[2])
                saved = re.search(r" merged (\d+)", line)
                merged += int(saved[1]) if saved else 0
    if not cpu or not gpu:
        raise ValueError("need split and GPU span statistics in this window")
    p90 = sorted(cpu)[(90 * len(cpu) - 1) // 100]
    avg = sum(a for a, _ in gpu) / len(gpu)
    peak = max(m for _, m in gpu)
    spare = 1000 / 60 - p90
    status = "spare" if spare >= 0 else "over budget"
    draws = ""
    if frames and submitted:
        source = submitted + merged
        draws = (f", draws/frame {source / frames:.1f} incoming, {submitted / frames:.1f} submitted "
                 f"({100 * merged / source:.1f}% merged)")
    return (f"update + render p90 {p90:.1f} ms over {len(cpu)} windows "
            f"({abs(spare):.1f} ms {status} at 60 FPS), "
            f"GPU scene mean {avg:.2f} ms over {len(gpu)} windows, peak {peak:.2f} ms{draws}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("logs", nargs="+", type=Path)
    parser.add_argument("--race", action="store_true", help="start after the block spanning the briefing")
    parser.add_argument("--skip", type=int, default=0, help="skip this many intervals")
    parser.add_argument("--frames", type=int, help="require exactly this many intervals after skipping")
    parser.add_argument("--min-draws", type=int, default=0,
                        help="select intervals by incoming draws in the frame ending each interval")
    parser.add_argument("--headroom", action="store_true",
                        help="include CPU and GPU window summaries for the entire selected race or log")
    args = parser.parse_args()
    if args.min_draws < 0:
        parser.error("--min-draws must be nonnegative")
    if args.headroom and (args.skip or args.frames is not None or args.min_draws):
        parser.error("window statistics cannot be filtered by frame number or draw count")
    if args.skip < 0 or (args.frames is not None and args.frames <= 0):
        parser.error("--skip must be nonnegative and --frames must be positive")
    for path in args.logs:
        try:
            with path.open(encoding="utf-8", errors="replace") as log:
                samples = list(intervals(log, args.race, args.min_draws))[args.skip:]
            if args.frames is not None and len(samples) < args.frames:
                raise ValueError(f"only {len(samples)} intervals available, need {args.frames}")
            print(path, report(samples[:args.frames]))
            if args.headroom:
                with path.open(encoding="utf-8", errors="replace") as log:
                    print(headroom(log, args.race))
        except (OSError, ValueError) as error:
            parser.error(f"{path} {error}")


if __name__ == "__main__":
    main()
