"""Offline audit of the committed course benchmark CSV; standard library only."""
import csv
import itertools
import math
import statistics
from collections import defaultdict
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
KEY = ("experiment", "workload", "size", "capacity", "method")
FIELDS = ("result_rows", "scan_rows", "scan_init", "scan_next", "join_rows",
          "disk_accesses", "elapsed_us", "hits", "misses", "evictions", "hit_rate")


def read(path):
    with path.open(newline="") as f:
        return list(csv.DictReader(f))


def key(row):
    return tuple(row[k] for k in KEY)


def equal(a, b):
    return math.isclose(float(a), float(b), rel_tol=1e-9, abs_tol=1e-8)


def expected(mode):
    if mode == "cache":
        return {(mode, w, str(2*c), str(c), m)
                for w, c, m in itertools.product(
                    ("sequential", "uniform_random", "hotspot", "cycle_fits"),
                    (5, 16, 64), ("lru", "clock"))}
    if mode == "join":
        return {(mode, w, str(n), "16", m)
                for w, n, m in itertools.product(
                    ("unique", "duplicates", "sparse"), (32, 128, 256),
                    ("NestedLoop", "MergeJoin", "HashJoin"))}
    return {(mode, w, str(n), "16", m)
            for n in (32, 128, 256)
            for w, methods in (("pushdown", ("optimizer_off", "optimizer_on")),
                               ("join_order", ("original_order", "greedy")))
            for m in methods}


def audit(mode):
    folder = ROOT / "results/course_benchmark"
    raw = read(folder / (mode+"_raw.csv"))
    summary = read(folder / (mode+"_summary.csv"))
    groups = defaultdict(list)
    outputs = defaultdict(set)
    for row in raw:
        groups[key(row)].append(row)
        outputs[tuple(row[k] for k in KEY[:-1])].add(row["result_rows"])
        if mode == "cache":
            h, m, e, cap = map(int, (row["hits"], row["misses"], row["evictions"], row["capacity"]))
            assert e == max(0, m-cap), row
            assert abs(float(row["hit_rate"]) - h/(h+m)) <= 0.00000051, row
        else:
            assert int(row["elapsed_us"]) > 0, row
    assert set(groups) == expected(mode)
    assert all(len(v) == 1 for v in outputs.values())
    assert len(summary) == len(groups)
    assert {key(x) for x in summary} == set(groups)
    for s in summary:
        rows = groups[key(s)]
        assert sorted(int(x["repeat"]) for x in rows) == [1, 2, 3]
        assert int(s["runs"]) == 3
        for field in FIELDS:
            values = [float(x[field]) for x in rows if x[field]]
            target = s[field+"_median"]
            assert (not target and not values) or (len(values) == 3 and equal(target, statistics.median(values))), (s, field)
        times = [float(x["elapsed_us"]) for x in rows if x["elapsed_us"]]
        target = s["elapsed_us_stdev"]
        assert (not times and not target) or (len(times) == 3 and equal(target, statistics.stdev(times))), s
    print(f"PASS {mode}: {len(raw)} runs / {len(groups)} groups, repetitions, medians, SD and output counts")
    return len(raw)


if __name__ == "__main__":
    total = sum(audit(mode) for mode in ("cache", "join", "optimizer"))
    smoke = read(ROOT / "results/smoke/all_raw.csv")
    assert len(smoke) == 29 and len({key(x) for x in smoke}) == 29
    assert total == 189
    print("PASS: 189 formal runs and 29 smoke records")
    print("CSV audit is not a substitute for running the binaries and checking SQL result multisets.")
