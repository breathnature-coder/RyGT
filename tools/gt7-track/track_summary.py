"""DIAG-SGT-925. Summarize marked GT7 track windows, no third-party packages."""
import argparse
import csv
import json
import math
import statistics
from pathlib import Path


def percentile(values, fraction):
    return sorted(values)[math.ceil(fraction * len(values)) - 1]


def summarize(stream):
    reader = csv.reader(stream)
    if next(reader, None) != ["kind", "t0", "t1", "t2", "t3", "arg"]:
        raise ValueError("Expected the renderer's timeline.csv")
    windows, gpu, frames, waits, builds, settings = [], [], [], {}, {}, {}
    active = None
    malformed = 0
    for row in reader:
        if not row or row[0] not in {"M", "F", "T", "C", "W", "K"}:
            continue
        try:
            kind, a, b, c, d, arg = row
            a, b, c, d, arg = float(a), float(b), float(c), float(d), int(arg)
            if not all(map(math.isfinite, (a, b, c, d))):
                raise ValueError
        except ValueError:
            malformed += 1
            continue
        if kind == "M":
            if active is not None:
                windows.append((*active, a if arg == 0 else None))
            active = (arg, a) if arg in (1, 2) else None
        elif kind == "F":
            frames.append((a, b, c, d, arg))
        elif kind == "K":
            settings[a] = (b, c, d, arg)
        elif kind == "C":
            builds[arg] = (a, b, c, d)
        elif kind == "W":
            waits[arg] = (a, b, c, d)
        elif kind == "T":
            # Delayed query completions can follow M(end) in the file.
            gpu.append((a, b, c, d, arg))
    if active is not None:
        windows.append((*active, None))
    if not windows:
        raise ValueError("No F6/F7 windows. Use the track Diagnostics renderer.")
    reports = []
    for section, start, end in windows:
        config = settings.get(start)
        out = dict(section={1: "open", 2: "stands"}[section], start_s=start,
                   pro_tv_lock_flags=config, issues=[])
        reports.append(out)
        issues = out["issues"]
        if config != (1, 2160, 60, 0):
            issues.append("Check Pro mode, TV, frame limit, FG and extras")
        if end is None or end - start < 7.99:
            issues.append("Cut short or focus lost")
            continue
        # Exclude both transition boundaries and never join native and presented
        # frame identifiers. Use only whole intervals inside a common clock window.
        lo, hi = start + .25, min(start + 8, end) - .25
        f = [r for r in frames if lo <= r[0] - r[1] / 1000 and r[0] <= hi and r[1] > 0]
        if not f:
            issues.append("No complete game frame")
            continue
        ms = [r[1] for r in f]
        if any(y[4] != x[4] + 1 for x, y in zip(f, f[1:])) or sum(ms) < (hi - lo) * 950:
            issues.append("Incomplete frame coverage")
        out.update(frames=len(f), fps=round(1000 / statistics.mean(ms), 2),
                   p50_ms=round(statistics.median(ms), 3), p95_ms=percentile(ms, .95),
                   p99_ms=percentile(ms, .99), worst_ms=max(ms),
                   over_17ms_pct=round(sum(x > 17 for x in ms) * 100 / len(f), 2),
                   over_20ms_pct=round(sum(x > 20 for x in ms) * 100 / len(f), 2),
                   draws_mean=round(statistics.mean(r[2] for r in f), 2),
                   dispatches_mean=round(statistics.mean(r[3] for r in f), 2))
        for data, labels in [(builds, ["pipeline_builds", "shaders", "uploads", "upload_bytes"]),
                             (waits, ["gpu_wait_ms", "command_wait_ms", "present_wait_ms", "present_ms"])]:
            rows = [data[r[4]] for r in f if r[4] in data]
            if len(rows) != len(f):
                issues.append("Missing " + labels[0] + " records")
            for label, values in zip(labels, zip(*rows)):
                out[label + "_mean"] = round(statistics.mean(values), 3)
        lists = sorted(r for r in gpu if lo <= r[0] <= r[1] <= hi and 0 <= r[2] < 8000)
        if not lists:
            issues.append("No resolved GPU timestamps")
            continue
        out.update(main_lists=len(lists), native_ids=len(set(r[4] for r in lists)),
                   measured_gpu_ms_per_present=round(sum(r[2] for r in lists) / len(f), 3),
                   record_ms_per_present=round(sum((r[1]-r[0])*1000 for r in lists) / len(f), 3))
        if lists[-1][1] - lists[0][0] < (hi - lo) * .9:
            issues.append("Partial GPU window")
    return {"malformed_rows": malformed, "windows": reports}


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("timeline", type=Path)
    with parser.parse_args().timeline.open("r", encoding="utf-8-sig", newline="") as stream:
        print(json.dumps(summarize(stream), indent=2))
