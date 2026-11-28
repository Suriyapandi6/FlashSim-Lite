# Event-Level GC Screening Analysis

## Scope and data

This report analyzes the existing files in `outputs/gc-event-screening/` only. No simulator was rerun and no source or algorithm was changed. The data cover six runs: seed 42, uniform-random workload, 1,000,000 host writes, utilization 0.70 or 0.95, and watermarks of 64, 128, or 256 pages. The trace hashes match across all three watermark runs at each utilization (`33c7463e33306a4e` at 0.70; `8d067c82b33b7405` at 0.95), so the within-utilization comparisons use identical traces.

The event file contains 557,582 GC records; the checkpoint file contains 15,360 block records: 10 checkpoints × 256 blocks for each run. Each event's eligible-valid histogram sums to its eligible-block count. Run summary flags report zero failed GC attempts, Greedy minimum violations, event invariant errors, mapping errors, page-state errors, and checkpoint errors. Accounting and page-total checks are true for all six runs.

## Run-level results

| Utilization | Watermark | GC operations | Relocation writes | Overall WAF | Mean eligible blocks/event | Mean selected valid pages/event | Mean relocated pages/event |
|---:|---:|---:|---:|---:|---:|---:|---:|
| 70% | 64 | 28,331 | 829,484 | 1.829484 | 250.12 | 29.278 | 29.278 |
| 70% | 128 | 28,540 | 842,782 | 1.842782 | 249.11 | 29.530 | 29.530 |
| 70% | 256 | 29,011 | 872,806 | 1.872806 | 246.97 | 30.085 | 30.085 |
| 95% | 64 | 141,620 | 8,079,997 | 9.079997 | 220.00 | 57.054 | 57.054 |
| 95% | 128 | 151,638 | 8,721,082 | 9.721082 | 216.31 | 57.513 | 57.513 |
| 95% | 256 | 178,442 | 10,436,413 | 11.436413 | 207.55 | 58.486 | 58.486 |

Overall WAF is `(host writes + relocation writes) / host writes`; thus it equals `1 + relocation writes / 1,000,000` in these runs. The equality of relocated pages/event and selected valid pages/event is consistent with one relocation write per victim valid page in this experiment.

## Eligible victim valid-page distributions

The event histogram records the complete valid-page distribution among eligible candidates for each event. The following table pools eligible candidate blocks across events with `host_writes >= 250,000`, to reduce the initial-fill transient. Percentiles are over candidate-block observations, not over GC events; candidates from events with larger eligible sets therefore contribute more observations.

| Utilization | Watermark | Candidate blocks observed | Mean valid pages | P10 | Median | P90 | Min–max |
|---:|---:|---:|---:|---:|---:|---:|---:|
| 70% | 64 | 5,430,406 | 44.599 | 32 | 44 | 59 | 26–63 |
| 70% | 128 | 5,446,706 | 44.777 | 33 | 44 | 59 | 27–63 |
| 70% | 256 | 5,489,755 | 45.127 | 33 | 44 | 59 | 27–63 |
| 95% | 64 | 24,436,414 | 60.555 | 58 | 61 | 63 | 55–63 |
| 95% | 128 | 25,746,895 | 60.793 | 59 | 61 | 63 | 55–63 |
| 95% | 256 | 29,138,179 | 61.274 | 60 | 61 | 63 | 56–63 |

The utilization difference is pronounced. At 70%, the median eligible block has 44 valid and 20 invalid pages; at 95%, the median has 61 valid and only 3 invalid pages. The 95% candidate distribution is compressed near the full-block limit: its P10 is 58–60 and P90 is 63. At 70%, the P10 is 32–33 and P90 is 59. The minimum candidates actually observed after warm-up are much higher than the initial-fill minima: 26–27 valid pages at 70%, and 55–56 at 95%.

Increasing the watermark shifts candidate distributions toward higher valid counts, especially at 95%: candidate mean rises from 60.555 to 61.274 valid pages between 64 and 256 pages. It also reduces the average eligible set from 220.00 to 207.55 blocks at 95% (5.7% fewer); at 70%, it falls from 250.12 to 246.97 (1.3% fewer). This is consistent with a larger reserve changing the state at which collection occurs, leaving fewer blocks eligible and a less favorable minimum to choose from.

## Greedy selection and victim state

For every successful event in all six files, the recorded selected victim valid count equals the minimum valid count in the eligible candidate histogram. The run summaries report zero violations. Thus the evidence supports that Greedy selects an actual minimum-valid eligible candidate throughout these runs; no exception is visible in the event log.

Every recorded selected victim had zero free pages before erase, and every successful victim had at least one invalid page. The victim was therefore a full block with a reclaimable page. No failed GC attempts occurred, so the data do not expose failure-path behavior. At 95% utilization, mean victim invalid pages decrease from 6.946 (64-page reserve) to 5.514 (256-page reserve); equivalently, mean victim valid/relocated pages increase from 57.054 to 58.486. At 70%, mean victim invalid pages decrease from 34.722 to 33.915 while valid/relocated pages rise from 29.278 to 30.085.

For events after 250,000 host writes, victim valid-page distributions are:

| Utilization | Watermark | Mean | P10 | Median | P90 | Min–max |
|---:|---:|---:|---:|---:|---:|---:|
| 70% | 64 | 29.459 | 29 | 29 | 30 | 26–31 |
| 70% | 128 | 29.702 | 29 | 30 | 30 | 27–31 |
| 70% | 256 | 30.267 | 29 | 30 | 31 | 27–32 |
| 95% | 64 | 57.265 | 57 | 57 | 58 | 55–58 |
| 95% | 128 | 57.715 | 57 | 58 | 58 | 55–59 |
| 95% | 256 | 58.674 | 58 | 59 | 59 | 56–60 |

These are event-level victim statistics, rather than the candidate-block pooled statistics above. The 95% victims are consistently much closer to full capacity and therefore cost more relocation writes.

## Free, valid, and invalid page behavior

At each successful event, the free-page count before collection is exactly the configured watermark: 64, 128, or 256. After collection, free pages equal `64 + victim invalid pages` in the recorded events: the erased 64-page block is made available, and the valid victim pages are relocated out of it. The event-level averages after GC are:

| Utilization | Watermark | Mean free before | Mean free after | Median free after | Range after |
|---:|---:|---:|---:|---:|---:|
| 70% | 64 | 64 | 98.722 | 99 | 97–118 |
| 70% | 128 | 128 | 162.470 | 162 | 160–182 |
| 70% | 256 | 256 | 289.915 | 290 | 288–310 |
| 95% | 64 | 64 | 70.946 | 70 | 70–113 |
| 95% | 128 | 128 | 134.487 | 134 | 133–177 |
| 95% | 256 | 256 | 261.514 | 261 | 260–305 |

The 95% post-GC reserve increment is much smaller because victims contain fewer invalid pages and hence reclaim fewer net pages after relocations. The wide maxima include early-run events; after 250,000 writes, free-after ranges narrow to 97–102, 161–165, 288–293 pages at 70%, and 70–73, 133–137, 260–264 pages at 95%.

Block checkpoints show one partially free block at every checkpoint across all configurations. The remainder of free pages appear as fully free blocks: one, two, or four blocks for 64-, 128-, or 256-page watermarks, respectively, plus the one partially free block. This pattern is consistent with the global moving page allocator filling one block at a time. It is not evidence that many blocks are partially filled at checkpoint boundaries. It does not rule out transient intermediate states between checkpoints.

Per-block totals reconcile to 16,384 pages at every checkpoint (256 × 64), and valid + invalid + free equals total in the summarized run checks. Global valid page totals vary slightly between checkpoints: 11,463 or 11,468 at 70%, and 15,542 or 15,564 at 95%. Since the logical address count should ordinarily constrain the number of currently valid mapped pages, this variation deserves attention. The CSVs alone do not show whether this reflects checkpoint timing during a write/GC sequence, the way logical pages are initialized or counted, or an accounting detail. It does not invalidate the per-checkpoint physical page totals, but it is a potential model/accounting limitation and means one should avoid claiming a perfectly constant live-page count from these snapshots.

## Watermark effect on WAF

| Utilization | WAF at 64 | WAF at 128 | WAF at 256 | 64→128 change | 64→256 change |
|---:|---:|---:|---:|---:|---:|
| 70% | 1.829484 | 1.842782 | 1.872806 | +0.013298 (+0.73%) | +0.043322 (+2.37%) |
| 95% | 9.079997 | 9.721082 | 11.436413 | +0.641085 (+7.06%) | +2.356416 (+25.95%) |

At 70%, the 64→256 change consists of 680 more GC operations (+2.4%) and about 0.807 more relocated pages per event (+2.8%), yielding 43,322 more relocation writes. At 95%, the same reserve increase adds 36,822 GC operations (+26.0%) while mean relocation per event rises only about 2.8%; together these account for 2,356,416 more relocation writes. In short, at high utilization the frequency of GC operations is the dominant part of the increase, with more expensive victims adding to it.

The immediate event mechanism is directly supported: larger reserve → fewer eligible candidates and slightly higher selected minimum-valid count → more relocation writes per GC. The larger number of collections is also directly observed. Why the reserve produces more collections over the same host-write trace is a system-level consequence of the allocator/GC cycle and reserve state; the data show the outcome, not a full causal decomposition. WAF rises much more at 95% because high-utilization victims have only about 5–7 invalid pages to reclaim, so increasing the reserve substantially amplifies the number of costly relocations.

## Unexpected patterns and limitations

- All successful events satisfy the recorded Greedy minimum and victim/page invariants. This is strong evidence against a victim-selection implementation error in the measured runs, not a proof for every possible simulator state.
- Checkpoint block occupancy has very little partial-block fragmentation: one partially free block at each checkpoint. The remaining eligible-block changes are therefore better associated with reserve/state and full-block valid distributions than with many partially filled blocks at those sampled instants.
- The candidate distribution includes all candidate observations over time, while victim statistics include one minimum per event. These populations answer different questions and should not be conflated.
- Only one seed was run, by design. The comparison is controlled across watermarks, but statistical generalization across workload randomness is not established.
- Only 70% and 95% utilization were screened. No conclusions about intermediate levels follow directly.
- Checkpoints are spaced 100,000 writes apart and cannot reveal all transient block states or the precise state transition within a GC operation.
- No runtime or independent trace-generation validation is contained in these three CSV files; matching trace hashes are the available identity evidence.
- The CSVs establish an association between watermark, candidate/victim state, GC count, and WAF. They do not isolate every mechanism in the allocator and cannot by themselves prove equivalence or non-equivalence to a theoretical free-block allocation model.

## Conclusions

1. Greedy selected an eligible minimum-valid victim at every successful GC event in all six runs; the recorded violation count is zero.
2. The 95% runs have dramatically more valid eligible candidates and victims than the 70% runs. Mean post-warm-up victim occupancy is about 57–59 pages at 95% versus 29–30 at 70%.
3. A larger watermark reduces the eligible set and raises the selected victim's valid-page count. Both effects are visible at both utilization levels, but are much stronger in WAF impact at 95%.
4. At 95%, the WAF increase from watermark 64 to 256 is 25.95%, principally because the run executes 26.0% more collections, with a smaller additional increase in relocation cost per event.
5. These data support reserve-sensitive victim quality and GC frequency as causes of higher WAF. They do not identify a bug in Greedy selection, nor do they fully explain any remaining difference from theory.

## Recommended next step

Before another simulator experiment, resolve the small checkpoint variation in global valid-page totals by tracing when checkpoint snapshots are taken relative to host writes, mapping updates, and GC relocation. If that accounting/timing point is sound, the next controlled study should use multiple seeds at these same two utilizations and watermarks, retaining identical per-seed traces across watermarks. That would establish whether the observed reserve effect generalizes beyond seed 42. Keep the existing algorithm and theoretical formula unchanged during that validation.

## Source of metrics

- `outputs/gc-event-screening/gc-events.csv`
- `outputs/gc-event-screening/block-checkpoints.csv`
- `outputs/gc-event-screening/run-summary.csv`


