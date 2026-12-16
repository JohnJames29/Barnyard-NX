#!/usr/bin/env python3
"""Summarise a deko3d benchmark run (bench=1), or compare two.

Reads the run folder's Barnyard-NX.log and deko3d-bench.csv (the files the build writes to its data root, or to
BNX_DEV_ROOT in a development build) and prints:

- frame time over the CSV's frames after --skip: average, median, p95, p99, worst, and the share later than 18.3 ms
  (a missed refresh; the GPU and CPU columns: the share over 16.67 ms);
  CPU recording, GPU wait, GPU frame and GPU scene the same way;
- the clocks the run logged ([clocks]) and whether they are the stock docked ones (CPU 1020, GPU 768 MHz);
- the last [gpupass], [renderbench], [flushbench], [memcensus] and [dkstats] lines, averaged over the windows kept.

Usage:
    python tools/dk_bench_report.py RUN_DIR [--skip FRAMES] [--windows N]
    python tools/dk_bench_report.py RUN_A RUN_B          (A/B: B's change against A for every figure)
"""
import argparse
import csv
import os
import re
import statistics

BUDGET_MS = 1000.0 / 60.0
LATE_MS = 18.3  # a frame later than this missed its 60 Hz refresh (as [dkbench] counts)
STOCK_DOCKED = {"CPU": 1020.0, "GPU": 768.0}


def percentile(values, p):
    ordered = sorted(values)
    if not ordered:
        return 0.0
    k = (len(ordered) - 1) * p / 100.0
    lo, hi = int(k), min(int(k) + 1, len(ordered) - 1)
    return ordered[lo] + (ordered[hi] - ordered[lo]) * (k - lo)


def frame_stats(path, skip, last=0):
    # a row cut short (the console was switched off while writing) is left out
    rows = [r for r in list(csv.DictReader(open(path, newline="")))[skip:] if None not in r and all(r.values())]
    if last:
        rows = rows[-last:]
    out = {}
    for column in ("frame_ms", "cpu_record_ms", "gpu_wait_ms", "gpu_frame_ms", "gpu_scene_ms"):
        values = [float(r[column]) for r in rows if r.get(column)]
        if values:
            out[column] = {"avg": statistics.fmean(values), "median": statistics.median(values), "p95": percentile(values, 95),
                           "p99": percentile(values, 99), "max": max(values),
                           "over": sum(v > (LATE_MS if column == "frame_ms" else BUDGET_MS) for v in values) / len(values)}
    out["frames"] = len(rows)
    return out


PHASE_LINES = {"gpupass": "since the previous mark", "renderbench": "ms avg per phase", "flushbench": "a frame:"}


def phase_lines(log, tag, windows):
    """The numbers of the last `windows` per-phase lines of a tag, as name -> average."""
    lines = [l for l in log if l.startswith("[%s]" % tag) and PHASE_LINES[tag] in l]
    sums, counts = {}, {}
    for line in lines[-windows:] if windows else lines:
        for name, value in re.findall(r"([A-Za-z][\w+\-() ]*?) (-?[0-9]+\.[0-9]+)", line.split(":", 1)[-1].replace("; ", ";")):
            sums[name] = sums.get(name, 0.0) + float(value)
            counts[name] = counts.get(name, 0) + 1
    return {k: sums[k] / counts[k] for k in sums}


def load(run, skip, windows, last=0):
    log = open(os.path.join(run, "Barnyard-NX.log"), encoding="utf-8", errors="replace").read().splitlines()
    data = {"frames": frame_stats(os.path.join(run, "deko3d-bench.csv"), skip, last)}
    for tag in ("gpupass", "renderbench", "flushbench"):
        data[tag] = phase_lines(log, tag, windows)
    data["clocks"] = [l for l in log if l.startswith("[clocks]")][-1:]
    data["memcensus"] = [l for l in log if l.startswith("[memcensus]")][-1:]
    data["dkstats"] = [l for l in log if l.startswith("[dkstats]")][-1:]
    data["graphics"] = [l for l in log if l.startswith("[graphics] Settings")][-1:] + [l for l in log if l.startswith("[graphics] deko3d scene")][-1:]
    return data


def stock(clock_lines):
    if not clock_lines:
        return "no [clocks] line"
    found = dict((k, float(v)) for k, v in re.findall(r"(CPU|GPU) ([0-9.]+) MHz", clock_lines[0]))
    if not found:
        return clock_lines[0]
    ok = all(abs(found.get(k, 0) - v) < 1.0 for k, v in STOCK_DOCKED.items())
    return "%s (%s)" % (clock_lines[0].split(":", 1)[-1].strip(), "stock docked" if ok else "NOT the stock docked clocks")


def show(data):
    f = data["frames"]
    print("frames: %d" % f["frames"])
    for column, stats in f.items():
        if column == "frames":
            continue
        print("  %-14s avg %6.2f  median %6.2f  p95 %6.2f  p99 %6.2f  max %6.2f  over budget %5.1f%%"
              % (column, stats["avg"], stats["median"], stats["p95"], stats["p99"], stats["max"], 100 * stats["over"]))
    print("clocks: %s" % stock(data["clocks"]))
    for key in ("graphics", "dkstats", "memcensus"):
        for line in data[key]:
            print(line)
    for tag in ("gpupass", "renderbench", "flushbench"):
        if data[tag]:
            items = sorted(data[tag].items(), key=lambda kv: -kv[1])
            print("%s: %s" % (tag, ", ".join("%s %.3f" % kv for kv in items if kv[1] >= 0.0005)))


def compare(a, b):
    print("B against A (negative is faster):")
    for column, stats in b["frames"].items():
        if column == "frames" or column not in a["frames"]:
            continue
        sa = a["frames"][column]
        print("  %-14s avg %+6.2f  median %+6.2f  p99 %+6.2f ms" % (column, stats["avg"] - sa["avg"], stats["median"] - sa["median"], stats["p99"] - sa["p99"]))
    for tag in ("gpupass", "renderbench", "flushbench"):
        names = sorted(set(a[tag]) & set(b[tag]), key=lambda n: -abs(b[tag][n] - a[tag][n]))
        if names:
            print("%s: %s" % (tag, ", ".join("%s %+.3f" % (n, b[tag][n] - a[tag][n]) for n in names[:12])))


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("runs", nargs="+")
    parser.add_argument("--skip", type=int, default=600, help="frames to leave out at the start (loading)")
    parser.add_argument("--windows", type=int, default=0, help="last 600-frame report windows to average (0: all)")
    parser.add_argument("--last", type=int, default=0, help="only the last N frames of the CSV (the benchmark segment; 0: all)")
    args = parser.parse_args()
    data = [load(r, args.skip, args.windows, args.last) for r in args.runs]
    for run, d in zip(args.runs, data):
        print("== %s" % run)
        show(d)
    if len(data) == 2:
        compare(data[0], data[1])


if __name__ == "__main__":
    main()
