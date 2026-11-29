#!/usr/bin/env python3
"""Measure injected Android keydown to the first matching screenrecord frame."""
import argparse
from bisect import bisect_right
from collections import Counter
from pathlib import Path
import math
import re
import statistics
import struct
import subprocess

COLUMNS = 48
ROWS = 32
FRAME_BYTES = COLUMNS * ROWS * 3
# Android screenrecord embeds elapsed-realtime frame timestamps in MP4 metadata.
V2 = b"#VV1NSC0PET1ME2#"
V1 = b"#VV1NSC0PET1ME!#"

def clock_times(path):
    recording = path.read_bytes()
    for magic, metadata, ns_factor in ((V2, "<IqI", 1), (V1, "<I", 1000)):
        offset = recording.rfind(magic)
        if offset < 0:
            continue
        offset += len(magic)
        header = struct.unpack_from(metadata, recording, offset)
        if magic == V2 and header[0] != 2:
            raise ValueError(f"Unsupported Winscope metadata version {header[0]}")
        count = header[-1]
        offset += struct.calcsize(metadata)
        if count == 0 or count > (len(recording) - offset) // 8:
            raise ValueError(f"Invalid Winscope frame count {count}")
        times = tuple(value * ns_factor for value in struct.unpack_from(f"<{count}Q", recording, offset))
        if any(current <= previous for previous, current in zip(times, times[1:])):
            raise ValueError("Recording timestamps are not strictly increasing")
        return times
    raise ValueError("Screen recording has no Winscope absolute frame timestamps")

def pixel_colors(raw):
    for r, g, b in zip(raw[::3], raw[1::3], raw[2::3]):
        if g >= 185 and r <= 75 and b <= 140:
            yield 1
        elif 115 <= r <= 215 and g <= 55 and b <= 140:
            yield 2
        else:
            yield 0

def sample_video(path, timestamps):
    raw = subprocess.check_output([
        "ffmpeg", "-nostdin", "-v", "error", "-i", str(path), "-map", "0:v:0",
        "-vf", f"scale={COLUMNS}:{ROWS}:flags=area,settb=1/60,setpts=N", "-fps_mode", "passthrough", "-enc_time_base", "1:60",
        "-vcodec", "rawvideo", "-threads:v", "1", "-pixel_format", "rgb24",
        "-pix_fmt", "rgb24", "-f", "rawvideo", "pipe:1",
    ])
    if len(raw) != FRAME_BYTES * len(timestamps):
        raise ValueError(f"Decoded {len(raw) // FRAME_BYTES} frames but metadata describes {len(timestamps)}")
    frames = [bytes(pixel_colors(raw[start:start+FRAME_BYTES]))
              for start in range(0, len(raw), FRAME_BYTES)]
    return frames

def summarize(values):
    return (
        f"median {statistics.median(values):.2f} ms, "
        f"p95 {sorted(values)[math.ceil(len(values) * 0.95) - 1]:.2f} ms, "
        f"max {max(values):.2f} ms"
    )

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("mp4", type=Path)
    parser.add_argument("actions", type=Path)
    args = parser.parse_args()
    timestamps = clock_times(args.mp4)
    actions = [tuple(map(int, fields))
               for fields in re.findall(r"^inject\s+(\d+)\s+(\d+)\s+(\d+)$", args.actions.read_text(), re.M)]
    if not actions or [n for n, _, _ in actions] != list(range(1, len(actions) + 1)):
        raise ValueError("Expected sequential timestamped 'inject' lines")
    if actions[0][1] <= timestamps[0] or actions[-1][1] >= timestamps[-1]:
        raise ValueError("Screenrecord does not cover the entire action timeline")
    frames = sample_video(args.mp4, timestamps)
    score = Counter()
    hits = {}
    for action_index, (number, before, after) in enumerate(actions):
        if not 0 <= after - before <= 250_000_000:
            raise ValueError(f"Invalid injection duration for action {number}")
        first = bisect_right(timestamps, before)
        next_action = actions[action_index + 1][1] if action_index + 1 < len(actions) else timestamps[-1]
        end = bisect_right(timestamps, min(before + 500_000_000, next_action - 1))
        expected = 1 if number % 2 else 2
        observed = {}
        for frame_index in range(first, end):
            old, new = frames[frame_index - 1], frames[frame_index]
            for pixel, (old_color, new_color) in enumerate(zip(old, new)):
                if old_color != expected and new_color == expected:
                    observed.setdefault(pixel, (timestamps[frame_index] - before) / 1e6)
        for pixel, latency in observed.items():
            score[pixel] += 1
            hits.setdefault(pixel, []).append((number, latency))
    if not score:
        raise ValueError("No color toggles found. Ensure a fresh probe had keyboard focus during recording.")
    pixel = max(score, key=lambda p: (score[p],
                    -abs(p % COLUMNS - COLUMNS / 2), -abs(p // COLUMNS - ROWS / 2)))
    print(f"Color sample at ({pixel % COLUMNS}/{COLUMNS}, {pixel // COLUMNS}/{ROWS})")
    latencies = [latency for _, latency in hits[pixel]]
    print(f"Injected Android action to visible virtual-display capture: {summarize(latencies)}")
    print(f"Matched actions {len(hits[pixel])}/{len(actions)}; capture frames {len(timestamps)}")
    print(f"Capture frame interval: {summarize([(b-a)/1e6 for a,b in zip(timestamps,timestamps[1:])])}")
    print(f"InputDispatcher call time: {summarize([(after-before)/1e6 for _,before,after in actions])}")
    for number, latency in hits[pixel]:
        print(f"action {number:2}: {latency:6.2f} ms")

if __name__ == "__main__":
    try:
        main()
    except (OSError, ValueError, struct.error, subprocess.CalledProcessError) as error:
        raise SystemExit(str(error)) from error
