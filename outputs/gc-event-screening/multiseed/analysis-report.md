# Multi-Seed GC Watermark Validation

## Purpose and method

This validation tests whether the GC reserve/watermark effect seen with seed 42 recurs across independent uniform-random workload traces. The experiment comprises 30 runs: utilization 70% and 95%; seeds 42–46; and GC watermarks 64, 128, and 256 pages. Each run has 1,000,000 host writes, Greedy GC, and wear leveling disabled.

For each utilization and seed, the harness generated one trace and replayed that same trace under all three watermarks. The trace hash is recorded in the raw summary CSV. Hashes match within all ten utilization/seed groups. Different seed hashes are distinct. Mean and standard deviation below are across the five seeds; standard deviation is the sample standard deviation (`n−1`). Min–max is the observed five-seed range. Paired watermark changes compare each seed against its own 64-page baseline.

The existing implementation in `work/gc_event_screen.c` was reused. The seed list was extended to 42–46 and the summary CSV now also records per-run mean victim valid pages and mean eligible candidates. No FTL, GC, workload, formula, default watermark, or wear-leveling behavior was changed.

## Results by configuration

Values are shown as **mean ± sample SD [minimum–maximum] across seeds**.

| Utilization | Watermark | Overall WAF | GC operations | Relocation writes | Mean victim valid pages/GC | Mean eligible candidates/GC |
|---:|---:|---:|---:|---:|---:|---:|
| 70% | 64 | 1.828918 ± 0.000684 [1.828069–1.829667] | 28,322.2 ± 10.7 [28,309–28,334] | 828,918 ± 684 [828,069–829,667] | 29.2674 ± 0.0131 [29.2511–29.2817] | 250.068 ± 0.032 [250.044–250.120] |
| 70% | 128 | 1.843089 ± 0.000973 [1.842098–1.844716] | 28,544.6 ± 15.2 [28,529–28,570] | 843,089 ± 973 [842,098–844,716] | 29.5358 ± 0.0183 [29.5173–29.5665] | 249.040 ± 0.043 [248.995–249.108] |
| 70% | 256 | 1.872758 ± 0.001016 [1.871344–1.874147] | 29,010.2 ± 16.0 [28,988–29,032] | 872,758 ± 1,016 [871,344–874,147] | 30.0845 ± 0.0185 [30.0588–30.1098] | 246.971 ± 0.023 [246.947–247.001] |
| 95% | 64 | 9.075785 ± 0.009863 [9.064827–9.086909] | 141,554.2 ± 154.1 [141,383–141,728] | 8,075,785 ± 9,863 [8,064,827–8,086,909] | 57.0508 ± 0.0076 [57.0424–57.0594] | 219.933 ± 0.088 [219.809–220.031] |
| 95% | 128 | 9.725897 ± 0.005213 [9.719803–9.731518] | 151,713.2 ± 81.4 [151,618–151,801] | 8,725,897 ± 5,213 [8,719,803–8,731,518] | 57.5157 ± 0.0035 [57.5117–57.5195] | 216.377 ± 0.067 [216.307–216.461] |
| 95% | 256 | 11.429015 ± 0.007457 [11.418174–11.436413] | 178,326.4 ± 116.5 [178,157–178,442] | 10,429,015 ± 7,457 [10,418,174–10,436,413] | 58.4827 ± 0.0036 [58.4775–58.4863] | 207.653 ± 0.069 [207.552–207.733] |

## Paired WAF effect of increasing the watermark

The deltas below are `(WAF at larger watermark − WAF at 64 pages)` calculated per seed first, then summarized across seeds. Relative changes use each seed’s 64-page WAF as its denominator.

| Utilization | Comparison | Mean paired WAF delta ± SD [range] | Mean relative change ± SD [range] |
|---:|---:|---:|---:|
| 70% | 64 → 128 | +0.014171 ± 0.000739 [+0.013298 to +0.015049] | +0.7748% ± 0.0404% [+0.7269% to +0.8225%] |
| 70% | 64 → 256 | +0.043840 ± 0.000675 [+0.042942 to +0.044480] | +2.3970% ± 0.0368% [+2.3486% to +2.4310%] |
| 95% | 64 → 128 | +0.650112 ± 0.008466 [+0.641085 to +0.661440] | +7.1632% ± 0.1000% [+7.0604% to +7.2959%] |
| 95% | 64 → 256 | +2.353230 ± 0.004678 [+2.347394 to +2.358975] | +25.9287% ± 0.0738% [+25.8327% to +26.0203%] |

Every one of the ten paired seed/utilization groups had strictly increasing WAF at 64, 128, and 256 pages. The paired increase is much larger than the between-seed variation. This supports the conclusion that the watermark effect is reproducible for the tested workload traces and parameters, particularly at 95% utilization. It does not establish behavior for other workloads, utilization levels, geometries, or seeds outside this set.

## Why WAF rises with reserve size

The raw counters show two related changes as the watermark grows:

1. **More collections:** at 70%, the mean GC count rises from 28,322 at 64 pages to 29,010 at 256 pages (+2.4%). At 95%, it rises from 141,554 to 178,326 (+26.0%).
2. **More valid pages copied per collection:** at 70%, mean victim valid pages rise from 29.267 to 30.085 (+2.8%); at 95%, they rise from 57.051 to 58.483 (+2.5%).

At the same time, the eligible candidate set gets smaller: 250.068 to 246.971 blocks on average at 70%, and 219.933 to 207.653 at 95%. Greedy still chooses the minimum-valid eligible victim; the run-level violation counters are zero. The observed direction is therefore consistent with having fewer eligible choices and a higher selected-victim live-page count, which increases relocation work per collection. A larger collection count multiplies this effect.

At 70%, both the count and per-collection cost rise modestly, producing a 2.40% mean WAF increase from 64 to 256 pages. At 95%, the higher collection count is dominant: GC count increases by about 26%, while victim valid-page count per collection increases by about 2.5%. Relocation writes increase by about 29.1%, and WAF increases by about 25.93%. Since each successful collection relocates the valid pages in its victim, the summary’s relocation writes equal the victim-valid-page sum.

These measurements show the association and the event-level mechanism. They do not isolate the complete causal path through the global allocator and reserve state, and they are not evidence that the watermark should be changed from its existing 64-page default.

## Validation and trace fairness

- All 30 requested configurations are present exactly once in `run-summary.csv`.
- All 10 seed/utilization trace hashes match across their three watermark runs.
- Each run completed 1,000,000 host writes; all recorded GC trigger attempts succeeded.
- All runs report zero Greedy minimum-selection violations and zero GC event invariant errors.
- All runs report zero mapping errors, page-state errors, and checkpoint errors.
- Write-accounting, total-page, output, and execution flags are true for every run.
- The event file contains 2,787,354 GC-event records, matching the total successful GC operations. The checkpoint file contains 76,800 block records (30 runs × 10 checkpoints × 256 blocks).

## Individual WAF values by seed

| Utilization | Seed | Trace hash | WAF (64 pages) | WAF (128 pages) | WAF (256 pages) | Δ WAF 128−64 | Δ WAF 256−64 |
|---:|---:|---|---:|---:|---:|---:|---:|
| 70% | 42 | `33c7463e33306a4e` | 1.829484 | 1.842782 | 1.872806 | +0.013298 | +0.043322 |
| 70% | 43 | `62ade79e12c43f6a` | 1.828069 | 1.842871 | 1.872430 | +0.014802 | +0.044361 |
| 70% | 44 | `01546a9ea976cdda` | 1.829667 | 1.844716 | 1.874147 | +0.015049 | +0.044480 |
| 70% | 45 | `f31ac3523869ccd8` | 1.828402 | 1.842098 | 1.871344 | +0.013696 | +0.042942 |
| 70% | 46 | `ef69967f394dd740` | 1.828969 | 1.842978 | 1.873063 | +0.014009 | +0.044094 |
| 95% | 42 | `8d067c82b33b7405` | 9.079997 | 9.721082 | 11.436413 | +0.641085 | +2.356416 |
| 95% | 43 | `7b1ca49fc633b6dd` | 9.064827 | 9.719803 | 11.418174 | +0.654976 | +2.353347 |
| 95% | 44 | `1adb12b863b372e1` | 9.081277 | 9.731518 | 11.431295 | +0.650241 | +2.350018 |
| 95% | 45 | `ce2091a4c3495d17` | 9.086909 | 9.729725 | 11.434303 | +0.642816 | +2.347394 |
| 95% | 46 | `2f5c0bc5e5af54c1` | 9.065916 | 9.727356 | 11.424891 | +0.661440 | +2.358975 |

## Output files

- `run-summary.csv`: one row per configuration, including overall WAF, GC count, relocation writes, per-run means, trace hash, page totals, and invariant flags.
- `gc-events.csv`: every GC event and its eligible-victim valid-page histogram.
- `block-checkpoints.csv`: per-block occupancy at each 100,000-write checkpoint.
- `analysis-report.md`: this analysis.
