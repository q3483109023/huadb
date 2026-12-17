# Five-join implementation and experiment protocol

This version compares the five families in lecture chapter 10.5. It does not implement external sort-merge, Grace hash join, recursive partitioning, persistent B+ trees, or an automatic physical cost-based selector.

## Run

From the repository root:
~~~bash
cmake -S . -B build/debug -DCMAKE_BUILD_TYPE=Debug -DCMAKE_POLICY_VERSION_MINIMUM=3.5 -DSIMPLE_CATALOG=OFF
cmake --build build/debug --parallel 2
make lab5
./build/debug/bin/sqllogictest test/advanced/*.test
python3 scripts/verify_observability.py
python3 scripts/compare_buffer_strategies.py
python3 scripts/verify_five_joins.py
python3 scripts/benchmark_five_joins.py --suite quick --repeats 1 --output results/five_join_smoke
python3 scripts/benchmark_five_joins.py --suite full --repeats 3 --output results/five_join_final
~~~

Use a new output path for reruns. A COMPLETE.json is written only on success. Old three-way CSVs are historical evidence, not new five-way results.

## Algorithms and boundaries

- Basic NLJ: stream left records and rescan right once per left row; output one result per Next rather than retaining the entire join output.
- Block NLJ: group visible outer rows by physical RID page for a base scan, or pack derived rows into logical 256-byte pages (16-byte header plus 4-byte slots); batch at most B-2 pages, subject to estimated work budget, then scan right once per batch. This does not pin physical BufferPool frames; a budget may split a physical page and invisible rows do not enter the batch. Oversized outer row is rejected.
- Indexed NLJ: build a temporary ordered multimap of normalized keys to record offsets in a private anonymous temporary row file. One lookup per non-null outer key; duplicate keys retained; right rows are obtained through the normal visibility-aware iterator. Construction and row-file access are measured. It is neither a persisted B+ tree nor a base-table RID index; CREATE INDEX remains the upstream stub. Rebuild on each initialization, so no stale index across statements. File is closed/removed by RAII on normal exit and exception. File errors are surfaced.
- Merge: existing in-memory OrderBy followed by sorted streaming merge; buffer right duplicate-key run, return matches incrementally. Numeric mixed types and CHAR/VARCHAR normalize consistently, NULL/NaN do not match. Sort gives NaN a deterministic position.
- Hash: existing in-memory build/probe; retain duplicate keys; bounded logical accounting, reject oversize instead of silently spilling or switching algorithms.
- Only INNER JOIN; explicitly reject unsupported outer joins. Basic/block support non-equality predicates. Forced index/merge/hash require explicit cross-relation column equality of supported types; unsupported cases return error rather than silent fallback. Keep optimizer disabled for controlled experiments.

## Memory and measurement

SET work_mem_pages = 65536 (default; 256 bytes/page). A per-operator *estimated* working-set accounting cap, not total process RSS; includes approximations for record/key structures but not allocator overhead, sort scratch, concurrent operator aggregate, and output/result-writer memory. Exceeding the cap gives a database exception for sort/hash/index/merge group; block can start another batch if a row fits. SET join_block_pages = 5 gives B-2 logical outer pages, independent of global buffer_capacity. Both settings are connection-local. Existing in-memory algorithms are not upgraded to spill.

SET enable_profile=true prints original operator iterator metrics, aggregate join metrics, and query I/O deltas. Aggregate join metrics cover the entire query (single join in formal experiments); comparisons mean explicit predicate tests for basic/block and explicit key comparison steps for merge, not all STL hash/tree internal comparisons. index_key_comparisons, hash_calls, and hash_key_comparisons separately count actual tree comparator, hash function, and hash equality functor invocations (including container maintenance). Zero in the generic comparisons field for hash/index does not mean no CPU work. sort_comparisons counts comparator invocations, not individual key comparisons. probes/build_rows count non-null/non-NaN index/hash entries/lookups. matches counts emitted join rows (not necessarily final SQL output for multi-join or filter queries). work_peak_bytes is the maximum estimated tracked working set of an individual operator, not total memory. Temp I/O counts logical successful record reads/writes and bytes; not OS device operations. Ordinary table page I/O excludes system tables and WAL; buffer statistics are global engine deltas valid for isolated single-session benchmarks. Timing includes executor construction, execution and result formatting, excludes parsing/planning/data generation/flush; profile is enabled for all runs.

The full suite uses fixed seeds, 3 repetitions by default, unique/duplicate/sparse/disjoint/skewed keys, 128/512/1024 sizes, asymmetric inputs, capacity 5/16/64/256 and LRU/CLOCK, block budgets 3/5/10/18. Verify exact result multiset against Python independent oracle and operator identity, not just result count. Calibrate base table page counts using cold single-table scans. Theory for Basic = br+nr*bs, block = br+ceil(br/(B-2))*bs, in-memory merge/hash and temporary-index base scans = br+bs. These are no-reuse reference estimates, not promises about physical reads; page cache reuse and interleaved scanning change actual I/O. The temporary index has additional build/file cost and cannot be compared to the lecture persistent B+ tree height formula. Compare temporary I/O separately. Compare median/mean/SD and speedup against matching Basic baseline; no universal speedup claim.

## Defense boundaries

Actual page size is 256 bytes and MAX_RECORD_SIZE=230 (constants.h), not 4 KiB. A buffer eviction frees a frame; it cannot fix oversized records. The original teaching kernel's ordinary buffer strategy does not model production pin counts/latches, and work memory does not modify storage page size. The scope of this change is query execution, not production-grade concurrent index maintenance or physical disk instrumentation.
