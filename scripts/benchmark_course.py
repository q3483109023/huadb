#!/usr/bin/env python3
"""Run controlled HuaDB SQL benchmarks in isolated databases; never fabricates metrics."""
import argparse
from collections import Counter, defaultdict
import csv
from itertools import product
from pathlib import Path
import random
import re
import statistics
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
SHELL = ROOT / "build/debug/bin/shell"
FIELDS = ("experiment", "workload", "size", "capacity", "method", "repeat",
          "result_rows", "scan_rows", "scan_init", "scan_next", "join_rows",
          "disk_accesses", "elapsed_us", "hits", "misses", "evictions", "hit_rate")


def run(sql, timeout):
    with tempfile.TemporaryDirectory(prefix="huadb-bench-") as tmp:
        p = subprocess.run([str(SHELL), "-s"], input="\n".join(sql) + "\n",
                           cwd=tmp, text=True, capture_output=True, timeout=timeout)
        if p.returncode or p.stderr.strip() or re.search(r"(?im)^\s*error:", p.stdout):
            raise RuntimeError(p.stdout[-4000:] + "\n" + p.stderr)
        return p.stdout


def create(name, rows):
    sql = [f"CREATE TABLE {name}(k int, tag int);"]
    for i in range(0, len(rows), 16):
        values = ",".join(f"({k},{tag})" for k, tag in rows[i:i+16])
        sql.append(f"INSERT INTO {name} VALUES {values};")
    return sql


def parse_profile(output, expected, width):
    if output.count("===Execution profile===") != 1:
        raise AssertionError("Expected exactly one profile:\n" + output[-4000:])
    before, profile = output.split("===Execution profile===")
    pattern = r"^\s*" + r"\s+".join([r"(-?\d+)"] * width) + r"[ \t]*$"
    # Do not let \s cross lines: numeric result lines are parsed independently.
    actual = Counter()
    pattern = re.compile(r"[ \t]*" + r"[ \t]+".join([r"(-?\d+)"] * width) + r"[ \t]*")
    for line in before.splitlines():
        m = pattern.fullmatch(line)
        if m:
            actual[tuple(map(int, m.groups()))] += 1
    if actual != Counter(expected):
        raise AssertionError(f"Result mismatch: expected {sum(Counter(expected).values())}, got {sum(actual.values())}")
    nodes = []
    for line in profile.splitlines():
        m = re.match(r"^\s*(\d+)\s*\|\s*(.*?)\s*\|\s*(\d+)\s*\|\s*(\d+)\s*\|\s*(\d+)\s*\|\s*(\d+)\s*$", line)
        if m:
            _, name, child, rows, init, nxt = m.groups()
            nodes.append((name, int(rows), int(init), int(nxt)))
    m = re.search(r"disk accesses=(\d+), elapsed us=(\d+)", profile)
    if not nodes or not m or nodes[0][1] != sum(actual.values()):
        raise AssertionError("Invalid execution profile:\n" + profile)
    scans = [n for n in nodes if n[0].startswith("SeqScan")]
    joins = [n for n in nodes if "Join" in n[0]]
    metrics = dict(result_rows=sum(actual.values()), scan_rows=sum(n[1] for n in scans),
                   scan_init=sum(n[2] for n in scans), scan_next=sum(n[3] for n in scans),
                   join_rows=sum(n[1] for n in joins),
                   disk_accesses=int(m.group(1)), elapsed_us=int(m.group(2)))
    return metrics, nodes


def join_bench(args):
    for n, workload in product(args.sizes, ("unique", "duplicates", "sparse")):
        left = [(i if workload != "duplicates" else i % max(1, n//8), i) for i in range(n)]
        right = [(i if workload == "unique" else i % max(1, n//8) if workload == "duplicates"
                  else i + n//2, i+100000) for i in range(n)]
        random.Random(11).shuffle(left)
        random.Random(17).shuffle(right)
        expected = [(at, bt) for ak, at in left for bk, bt in right if ak == bk]
        setup = create("bench_a", left) + create("bench_b", right)
        query = "SELECT a.tag, b.tag FROM bench_a a JOIN bench_b b ON a.k=b.k;"
        for repeat in range(1, args.repeats+1):
            methods = [("none", "NestedLoop"), ("merge", "MergeJoin"), ("hash", "HashJoin")]
            random.Random(repeat).shuffle(methods)
            for force, name in methods:
                sql = setup + ["SET enable_optimizer = false;", f"SET force_join = {force};",
                               f"SET buffer_capacity = {args.join_capacity};", "flush;",
                               "SET enable_profile = true;", query]
                metrics, nodes = parse_profile(run(sql, args.timeout), expected, 2)
                if not any(node[0].startswith(name) for node in nodes):
                    raise AssertionError(f"Expected {name}, got {nodes}")
                yield dict(experiment="join", workload=workload, size=n, capacity=args.join_capacity,
                           method=name, repeat=repeat, **metrics)


def optimizer_bench(args):
    for n in args.sizes:
        a = [(i, i) for i in range(n)]
        b = [(i, i+100000) for i in range(n)]
        c = [(i, i+200000) for i in range(max(2, n//8))]
        for workload in ("pushdown", "join_order"):
            setup = create("bench_a", a) + create("bench_b", b)
            if workload == "pushdown":
                keep = max(1, n//8)
                query = f"SELECT a.tag, b.tag FROM bench_a a JOIN bench_b b ON a.k=b.k WHERE a.k<{keep};"
                expected = [(i, i+100000) for i in range(keep)]
                modes = [("optimizer_off", "false", "none"), ("optimizer_on", "true", "none")]
                width = 2
            else:
                setup += create("bench_c", c)
                setup += ["ANALYZE bench_a;", "ANALYZE bench_b;", "ANALYZE bench_c;"]
                query = ("SELECT a.tag, b.tag, c.tag FROM bench_a a, bench_b b, bench_c c "
                         "WHERE a.k=b.k AND b.k=c.k;")
                expected = [(i, i+100000, i+200000) for i in range(len(c))]
                modes = [("original_order", "true", "none"), ("greedy", "true", "greedy")]
                width = 3
            for repeat in range(1, args.repeats+1):
                for name, optimizer, order in modes:
                    sql = setup + [f"SET buffer_capacity = {args.join_capacity};",
                                   "SET force_join = none;", f"SET enable_optimizer = {optimizer};",
                                   f"SET join_order_algorithm = {order};",
                                   "SET enable_optimizer_trace = true;", "EXPLAIN (optimizer) " + query,
                                   "SET enable_optimizer_trace = false;", "flush;",
                                   "SET enable_profile = true;", query]
                    output = run(sql, args.timeout)
                    if name == "optimizer_on" and "Predicate pushdown: changed" not in output:
                        raise AssertionError("Predicate pushdown did not change plan:\n" + output[-4000:])
                    if name == "greedy" and not all(s in output for s in ("Greedy seed:", "Candidate:", "Selected:")):
                        raise AssertionError("Missing greedy decisions:\n" + output[-4000:])
                    metrics, _ = parse_profile(output, expected, width)
                    yield dict(experiment="optimizer", workload=workload, size=n,
                               capacity=args.join_capacity, method=name, repeat=repeat, **metrics)


def cache_bench(args):
    for cap in args.capacities:
        for repeat in range(1, args.repeats+1):
            rng = random.Random(2026 + repeat)
            pages = cap * 2
            hot = max(1, cap//2)
            workloads = {
                "sequential": list(range(pages))*3,
                "uniform_random": [rng.randrange(pages) for _ in range(3*pages)],
                "hotspot": [rng.randrange(hot) if rng.random() < .8 else rng.randrange(hot, pages)
                            for _ in range(3*pages)],
                "cycle_fits": list(range(cap))*3,
            }
            setup = [stmt for i in range(pages) for stmt in
                     (f"CREATE TABLE cache_{i}(id int);", f"INSERT INTO cache_{i} VALUES ({i});")]
            for workload, sequence in workloads.items():
                for method in ("lru", "clock"):
                    sql = setup + [f"SET buffer_capacity = {cap};", f"SET buffer_strategy = {method};",
                                   "flush;", "SET reset_buffer_stats = true;"]
                    sql += [f"SELECT id FROM cache_{i};" for i in sequence]
                    sql += ["SHOW buffer_stats;", "SHOW buffer_capacity;"]
                    output = run(sql, args.timeout)
                    rows = re.findall(r"^cache_\d+\.id \n(\d+) ", output, re.M)
                    if list(map(int, rows)) != sequence:
                        raise AssertionError("Cache SQL result mismatch")
                    m = re.search(r"strategy=(\w+) hits=(\d+) misses=(\d+) new_pages=(\d+) "
                                  r"evictions=(\d+) dirty_writes=(\d+) hit_rate=([\d.]+)", output)
                    if not m:
                        raise AssertionError("Missing buffer stats")
                    policy, h, miss, new, evict, dirty, rate = m.groups()
                    h, miss, new, evict, dirty = map(int, (h, miss, new, evict, dirty))
                    if policy != method or new or dirty or evict != max(0, miss-cap):
                        raise AssertionError(f"Invalid buffer statistics: {m.group(0)}")
                    if not re.search(rf"buffer_capacity\s*\n{cap}[ \t]*\n", output):
                        raise AssertionError("Capacity did not take effect")
                    if workload == "cycle_fits" and miss != cap:
                        raise AssertionError("Fitting working set should miss only on first access")
                    yield dict(experiment="cache", workload=workload, size=pages, capacity=cap,
                               method=method, repeat=repeat, result_rows=len(sequence),
                               hits=h, misses=miss, evictions=evict, hit_rate=float(rate))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--mode", choices=["all", "join", "optimizer", "cache"], default="all")
    parser.add_argument("--sizes", nargs="+", type=int, default=[32, 128, 256])
    parser.add_argument("--capacities", nargs="+", type=int, default=[5, 16, 64])
    parser.add_argument("--join-capacity", type=int, default=16)
    parser.add_argument("--repeats", type=int, default=3)
    parser.add_argument("--timeout", type=int, default=180)
    parser.add_argument("--output", type=Path, default=ROOT/"results/course_benchmark")
    args = parser.parse_args()
    if not SHELL.is_file():
        parser.error("Build build/debug/bin/shell first")
    if args.repeats < 1 or any(n < 8 or n > 4096 for n in args.sizes):
        parser.error("Use positive repeats and sizes from 8 to 4096")
    if any(c < 5 or c > 128 for c in args.capacities) or not 5 <= args.join_capacity <= 4096:
        parser.error("Use cache benchmark capacities 5–128 and join capacity 5–4096")
    args.output.mkdir(parents=True, exist_ok=True)
    raw = args.output / f"{args.mode}_raw.csv"
    summary = args.output / f"{args.mode}_summary.csv"
    groups = defaultdict(list)
    generators = {"join": join_bench, "optimizer": optimizer_bench, "cache": cache_bench}
    with raw.open("w", newline="") as f:
        writer = csv.DictWriter(f, fieldnames=FIELDS)
        writer.writeheader()
        for mode, bench in generators.items():
            if args.mode not in ("all", mode):
                continue
            for row in bench(args):
                writer.writerow(row)
                f.flush()
                key = tuple(row[k] for k in FIELDS[:5])
                groups[key].append(row)
                print("PASS", *(f"{k}={v}" for k,v in row.items()), flush=True)
    with summary.open("w", newline="") as f:
        names = list(FIELDS[:5])+["runs"]+[k+"_median" for k in FIELDS[6:]]+["elapsed_us_stdev"]
        writer = csv.DictWriter(f, fieldnames=names)
        writer.writeheader()
        for key, rows in sorted(groups.items()):
            out = dict(zip(FIELDS[:5], key), runs=len(rows))
            for metric in FIELDS[6:]:
                vals = [r[metric] for r in rows if metric in r]
                if vals:
                    out[metric+"_median"] = statistics.median(vals)
            times = [r["elapsed_us"] for r in rows if "elapsed_us" in r]
            if len(times)>1:
                out["elapsed_us_stdev"] = statistics.stdev(times)
            writer.writerow(out)
    print("Raw:", raw, "\nSummary:", summary)


if __name__ == "__main__":
    main()
