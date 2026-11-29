#!/usr/bin/env python3
"""Measure presented frames using Android SurfaceFlinger layer history."""

import argparse
import math
import re
import shlex
import subprocess
import time
from pathlib import Path


def capture(args):
    if args.seconds <= 0 or not math.isfinite(args.seconds):
        raise ValueError("Capture duration must be positive and finite")
    adb = ["adb", "-s", args.serial] if args.serial else ["adb"]
    command = f"dumpsys SurfaceFlinger --latency {shlex.quote(args.layer)}"
    presents = set()
    last_poll = time.monotonic()
    deadline = last_poll + args.seconds
    while True:
        output = subprocess.run(
            [*adb, "shell", command], check=True, capture_output=True, text=True, timeout=5
        ).stdout.splitlines()
        if output and output[0].strip().isdecimal():
            refresh_ns = int(output[0])
            for row in output[1:]:
                fields = row.split()
                if len(fields) == 3 and all(field.isdecimal() for field in fields):
                    actual_ns = int(fields[1])
                    if 0 < actual_ns < (1 << 63) - 1:
                        presents.add(actual_ns)
            now = time.monotonic()
            if refresh_ns and now - last_poll >= 127 * refresh_ns / 1e9:
                raise ValueError("ADB sampling fell behind the SurfaceFlinger history. Repeat over USB.")
            last_poll = now
        remaining = deadline - time.monotonic()
        if remaining <= 0:
            break
        time.sleep(min(0.4, remaining))

    if not presents:
        raise ValueError(f"No valid presentation timestamps for layer {args.layer!r}")
    args.output.write_text("".join(f"{timestamp}\n" for timestamp in sorted(presents)))
    print(f"Captured {len(presents)} presentation timestamps in {args.output}")


def report(args):
    window = re.search(r"^window_ns (\d+) (\d+)\s*$", args.probe_log.read_text(), re.MULTILINE)
    if window is None:
        raise ValueError("The Wayland probe log has no measurement window")
    start_ns, end_ns = map(int, window.groups())
    if start_ns >= end_ns:
        raise ValueError("The Wayland probe measurement window is empty")
    timestamps = {int(line) for line in args.capture.read_text().splitlines()}
    presents = sorted(timestamp for timestamp in timestamps if start_ns <= timestamp <= end_ns)
    if len(presents) < 2:
        raise ValueError("Fewer than two presentation timestamps in the Wayland probe window")
    intervals = sorted((second - first) / 1e6 for first, second in zip(presents, presents[1:]))
    p95, p99 = (intervals[math.ceil(len(intervals) * percentile) - 1] for percentile in (0.95, 0.99))
    seconds = (end_ns - start_ns) / 1e9
    print(f"Presented FPS: {len(presents) / seconds:.2f} ({len(presents)} frames in {seconds:.3f} s)")
    print(f"Frame interval: p95 {p95:.2f} ms, p99 {p99:.2f} ms, max {intervals[-1]:.2f} ms")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    modes = parser.add_subparsers(required=True)
    capture_args = modes.add_parser("capture", help="sample ADB during the Wayland probe")
    capture_args.add_argument("layer", help="exact name from adb shell dumpsys SurfaceFlinger --list")
    capture_args.add_argument("output", type=Path)
    capture_args.add_argument("--seconds", type=float, default=20)
    capture_args.add_argument("--serial", help="ADB device serial")
    capture_args.set_defaults(run=capture)
    report_args = modes.add_parser("report", help="summarize the Wayland probe's measured interval")
    report_args.add_argument("capture", type=Path)
    report_args.add_argument("probe_log", type=Path)
    report_args.set_defaults(run=report)
    args = parser.parse_args()
    try:
        args.run(args)
    except subprocess.CalledProcessError as error:
        parser.exit(1, f"{error.stderr.strip() or error}\n")
    except (OSError, ValueError, subprocess.TimeoutExpired) as error:
        parser.exit(1, f"{error}\n")


if __name__ == "__main__":
    main()
