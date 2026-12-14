# Course-final: core algorithm extensions and reproducible experiments

## Scope
- Existing 28 Lab 0–5 public tests and teammate scripts are unchanged.
- HashJoin implements single-column inner equijoin, including duplicate keys, null rejection, numeric/string equality and lazy probing. The right input is built in memory; no spill, multi-column hashing, outer join or automatic build-side selection.
- Planner normalizes reversed join-key operands and falls back to NestedLoopJoin on unsupported forced key shapes/types. Forced hash/merge outer joins are rejected explicitly. This is not a full outer-join implementation.
- Ordinary buffer capacity is adjustable via SET buffer_capacity = 16; and SHOW buffer_capacity;. Default 5; range 5–4096; resize flushes through existing WAL path, resets policy state, does not reset counters. System catalog buffer is unaffected. Runtime configuration resets after engine restart.
- Existing LRU/CLOCK scripts remain the correctness baseline. The new benchmark uses real SQL, not simulated counters.

## Server acceptance (Linux)
```bash
cmake -S . -B build/debug -DCMAKE_BUILD_TYPE=Debug -DCMAKE_POLICY_VERSION_MINIMUM=3.5 -DSIMPLE_CATALOG=OFF
cmake --build build/debug --parallel 16
make lab5
make advanced/10
make advanced/20
python3 scripts/verify_observability.py
python3 scripts/compare_buffer_strategies.py
python3 scripts/benchmark_course.py --mode all --sizes 32 --capacities 5 16 --repeats 1 --output results/smoke
python3 scripts/benchmark_course.py --mode all --sizes 32 128 256 --capacities 5 16 64 --repeats 3
```

Stop on failure. Smoke results are not performance conclusions. Raw and summary CSV are generated under results/course_benchmark/; each case verifies output before saving. Never commit fabricated results. To rerun a failed mode, use --mode join, optimizer or cache. Modes write separate CSV names.

## Metrics and controls
Join: force none/merge/hash with optimizer disabled, identical inputs and equijoin; compare result multisets, operator names, SeqScan output rows / Init / Next, sum of Join output rows, disk read/write counts, execution-stage microseconds. Workloads: unique, duplicated, sparse overlap; fixed deterministic input permutation. Merge sorting and profile/formatting overhead are included in timing; setup and EXPLAIN are excluded. Each measurement starts with a cleared HuaDB buffer (not an OS page-cache flush). No direct memory usage, hash collision, or predicate comparison counters are claimed. Hash build side fixed right.
Optimizer: compare optimizer off/on with filter pushdown; separately compare none/greedy with optimizer enabled in both, ANALYZE before plans. Require trace evidence and result equality. Estimated cardinality is not real measured cost.
Cache: capacity 5/16/64 by default, working set 2x capacity, sequential/random/80% hotspot/fits, same deterministic access sequence for both policies. Count real regular-table GetPage hits/misses and evictions, not SQL-level hit rate. Fitting workload accesses only capacity pages. No CPU policy speedup claim; workload data and policy are reset for each measurement.
Time: report medians and sample standard deviations across repetitions. Do not infer statistical significance from three runs. No performance winner is assumed.

## Status
Implementation and static code review only until build and all checks execute successfully on the actual server. Keep original lab branches and teammate scripts intact.
