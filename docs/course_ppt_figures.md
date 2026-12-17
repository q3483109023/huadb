# Academic figure bundle for the HuaDB course presentation

Run from repository root (no database recompilation or benchmark rerun):

```bash
python3 -m pip install 'matplotlib>=3.6,<4'
python3 scripts/plot_course_ppt.py
```

Default input: `results/five_join_20261217_102403/formal`.
Default output: `results/five_join_20261217_102403/ppt_figures`.
Use `--output PATH` for another run; the script refuses to overwrite a nonempty directory.
English technical labels avoid font fallback on Linux; the PPT narrative remains Chinese.
All figures: SVG (vector with text), PNG (300 dpi). All tables also have CSV for native editable PPT tables. Do not use raster screenshots for entire slides.

| Slides | Files |
|---|---|
| P03 | module_scope, lab_content |
| P04 | engine_objects, dependencies |
| P05 | sql_execution |
| P06 | nested_loop_order |
| P07 | temporary_index |
| P08 | merge_hash |
| P09 | executor_dispatch, resource_limits |
| P10 | profile_instrumentation |
| P11 | correctness_protocol, experiment_setup |
| P12 | scale_runtime, runtime_table |
| P13 | shared_behavior, working_set |
| P14 | block_io, block_table |
| P15 | cache_effect, cache_basic |
| P16 | distribution_runtime, output_cost |
| P17 | build_side_memory, basic_asymmetry |
| P18 | comparison |
| Appendix | A10 internal_operations, A11 theory_vs_measured, A12 cache_policy |

The main slides' figures and tables are included. P1/P2 use plain editable text. P18 table describes supported conditions, not a proven optimal-algorithm selector. A12 is a full 40-row reference table: select rows for projection, don't display the whole table. Other appendix pages require separate source audit and actual member contribution evidence.

The script uses fixed academic colors, line styles and markers, explicitly labels logarithmic axes, uses zero-based linear bars or logarithmic dot/line plots, and generates the E1 error bars from actual min/max runs around the median. Standard deviations are separately reported in the table. No real device I/O, RSS or phase timing is inferred. Architecture/algorithm diagrams are explanatory schematics, not runtime captures. The script verifies run/group counts, replicate identity and elapsed-time medians against raw data, records SHA256 input hashes and distinguishes schematics from measured plots in MANIFEST.json. Add the experimental conditions in slide captions according to MANIFEST.json. Exact source references: docs/five_join_experiment.md and results/five_join_20261217_102403/REPORT.md.
