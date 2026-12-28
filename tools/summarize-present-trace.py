#!/usr/bin/env python3
"""Summarize display flip intervals from Duskdega's presenttrace CSV."""

import argparse
import csv
import math
from collections import Counter


def percentile(ordered, fraction):
    return ordered[math.ceil(len(ordered) * fraction) - 1]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("trace", help="presenttrace CSV from the console")
    parser.add_argument("--from-s", type=float, default=0, help="start of segment, seconds since capture began")
    parser.add_argument("--to-s", type=float, default=None, help="exclusive end of segment, seconds since capture began")
    parser.add_argument("--hz", type=float, default=59.94, help="display refresh rate (default: 59.94)")
    args = parser.parse_args()
    if not math.isfinite(args.hz) or args.hz <= 0:
        parser.error("--hz must be positive and finite")
    if not math.isfinite(args.from_s) or args.from_s < 0:
        parser.error("--from-s must be nonnegative and finite")
    if args.to_s is not None and (not math.isfinite(args.to_s) or args.to_s <= args.from_s):
        parser.error("--to-s must be finite and greater than --from-s")

    start = args.from_s * 1_000_000
    end = args.to_s * 1_000_000 if args.to_s is not None else math.inf
    try:
        with open(args.trace, newline="", encoding="utf-8") as trace:
            samples = csv.DictReader(trace)
            flips = [(int(row["shown_us"]), row) for row in samples if row["shown_us"]]
    except (OSError, KeyError, ValueError) as error:
        parser.error(f"could not read trace: {error}")

    window = [(time, row) for time, row in flips if start <= time < end]
    if len(window) < 2:
        parser.error("the segment needs at least two completed flips")

    gaps = []
    vsync_gaps = []
    for (prev_time, prev), (time, row) in zip(window, window[1:]):
        gap = time - prev_time
        if gap < 0:
            parser.error("flip timestamps are out of order")
        gaps.append(gap)
        if prev["vsync"] == row["vsync"] == "1":
            vsync_gaps.append(gap)

    gaps.sort()
    median_ms = (gaps[(len(gaps) - 1) // 2] + gaps[len(gaps) // 2]) / 2000
    print(f"{len(window)} completed flips, {len(gaps)} intervals")
    print(f"Median {median_ms:.3f} ms, p95 {percentile(gaps, 0.95) / 1000:.3f} ms, "
          f"p99 {percentile(gaps, 0.99) / 1000:.3f} ms")
    if vsync_gaps:
        missed = sum(max(0, math.floor(gap * args.hz / 1_000_000 + 0.5) - 1) for gap in vsync_gaps)
        print(f"{missed} estimated repeated refreshes across {len(vsync_gaps)} V-sync intervals at {args.hz:g} Hz")
    else:
        print("No intervals with V-sync metadata for both flips")

    matched = [row for _, row in window if row["queued_us"]]
    original = [row for row in matched if row["kind"] == "2"]
    reasons = Counter(int(row["twin_reason"]) for row in original if int(row["twin_reason"]) >= 0)
    print(f"{len(matched)} matched submissions, {sum(row['direct'] == '1' for row in matched)} direct scanout, "
          f"{sum(row['scene_hold'] == '1' for row in matched)} during scene hold, "
          f"{sum(row['kind'] == '1' for row in matched)} intermediate pictures")
    if reasons:
        counts = ", ".join(f"{reason}={count}" for reason, count in sorted(reasons.items()))
        print(f"Twin reason counts for original pictures: {counts}")


if __name__ == "__main__":
    main()
