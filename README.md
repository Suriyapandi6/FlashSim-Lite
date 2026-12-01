# FlashSim-Lite
### A C-Based NAND Flash SSD Simulator with Garbage Collection, Wear Leveling, Data Recovery, and Forensic Analysis

FlashSim-Lite is a lightweight, C-based simulation of the internal decision-making mechanisms of a NAND flash-based Solid-State Drive (SSD).

The project models how an SSD manages logical-to-physical address translation, handles out-of-place writes, performs garbage collection, distributes erase cycles, and analyzes previously written or invalidated data versions.

The primary objective is to understand and evaluate SSD management strategies through controlled workloads, measurable performance metrics, and experimental validation.

## Key Features

- **Flash Translation Layer (FTL):** Implements logical-to-physical address mapping.
- **NAND Flash Page Management:** Models FREE, VALID, and INVALID page states.
- **Out-of-Place Writes:** Simulates NAND flash write constraints.
- **Garbage Collection:** Implements Greedy and Cost-Benefit victim-selection strategies.
- **Wear Leveling:** Models erase-cycle distribution across flash blocks.
- **Workload Generation:** Supports uniform and hot/cold workloads with seeded random generation.
- **Write Amplification Factor (WAF):** Measures the relationship between physical and host writes.
- **GC Watermark Experiments:** Evaluates garbage collection behavior under different reserve and watermark settings.
- **Deleted-Data Recovery:** Implements simulated version-based recovery.
- **Forensic Analysis:** Provides read-only snapshots, page classification, block summaries, version timelines, and recovery-opportunity reports.

## System Architecture

The simulator is organized into independent modules:

| Module | Responsibility |
|---|---|
| FTL | Logical-to-physical address translation |
| Garbage Collection | Victim selection and block reclamation |
| Workload | Uniform and hot/cold workload generation |
| Wear Leveling | Erase-cycle distribution |
| Recovery | Simulated deleted-version recovery |
| Forensic Analysis | Snapshot-based analysis and reporting |

## Garbage Collection Strategies

FlashSim-Lite implements two garbage collection strategies:

**1. Greedy Garbage Collection**

Selects the block with the fewest valid pages, aiming to reduce the number of pages that must be relocated before erasing a block.

**2. Cost-Benefit Garbage Collection**

Uses a cost-benefit-based victim-selection approach to evaluate candidate blocks.

Both strategies can be evaluated under controlled workloads to study their impact on write amplification and garbage collection behavior.

## Existing Experiment Results

The following existing outputs support the documented experiment summaries. Results apply to the configurations and seeds listed here; they are not claims about every SSD workload or setting.

### Multi-seed GC watermark validation

[`outputs/gc-event-screening/multiseed/analysis-report.md`](outputs/gc-event-screening/multiseed/analysis-report.md) summarizes 30 runs: uniform workloads, Greedy GC, wear leveling disabled, five seeds (42–46), utilization 70% and 95%, and watermarks of 64, 128, and 256 pages. Each run used 1,000,000 host writes. For each seed and utilization, the same trace was replayed at all three watermarks. The report records zero GC failures, Greedy minimum-selection violations, event invariant errors, mapping errors, page-state errors, and checkpoint errors across those runs. WAF rose with watermark in each tested seed/utilization group; 64 pages was the lowest-WAF setting among those tested, not a claim of global optimality.

### Workload and policy comparison

[`outputs/verification/combined-experiment.log`](outputs/verification/combined-experiment.log) contains four workloads (Uniform and three hot/cold configurations), three seeds (42–44), and Greedy, Cost-Benefit, and Greedy+WL runs at 85% utilization. Each run used 1,000,000 writes. Policy rankings vary by workload; these results do not establish that Cost-Benefit is universally better than Greedy.

[`outputs/verification/gc-policy-multiseed.csv`](outputs/verification/gc-policy-multiseed.csv) provides a separate five-seed Greedy versus Cost-Benefit summary. Its recorded fields do not include utilization or watermark, so do not infer those settings from this CSV.

### WAF versus utilization

[`outputs/visualization/waf-vs-utilization.csv`](outputs/visualization/waf-vs-utilization.csv) contains summary WAF values at 70%, 75%, 80%, 85%, 90%, and 95% utilization for watermarks 64, 128, and 256. It is a summary curve and does not contain per-seed rows.

### Wear-leveling erase-count distributions

[`outputs/wear-distribution/wear_distribution.csv`](outputs/wear-distribution/wear_distribution.csv) contains 12,288 per-block rows: four workloads, three seeds, two policies (Greedy and Greedy+WL), two checkpoints (250,000 and 1,000,000 host writes), and 256 blocks per group. It supports matched per-block distribution comparisons in V3. The capture was checked against the existing combined experiment’s final erase totals and wear standard deviations rounded to two decimal places.

### GC event-level results

The single-seed and multiseed GC event datasets and their scope notes are under `outputs/gc-event-screening/`. The multiseed event dataset contains 30 runs; the single-seed analysis report covers only seed 42 at 70% and 95% utilization. Cite those scopes when describing event-level findings.

## Deleted-Data Recovery and Forensic Analysis

FlashSim-Lite includes a simulated recovery and forensic-analysis subsystem.

It supports:

- Recovery using simulated version tokens
- Read-only FTL snapshots
- Classification of page states
- Block-level summaries
- Resident-version timelines
- Recovery-opportunity analysis
- Forensic report generation

**Important limitation:** This is a simulator-level implementation. Version tokens represent simulated data versions, not actual NAND payload contents. It does not perform physical recovery from real SSD hardware or guarantee recovery of deleted files.

## Project Structure

Selected project paths are shown below; generated binaries, individual logs, and transient live sessions are omitted.

```text
flashsim-lite-master/
├── bin/                         # C simulator and verification binaries
├── dashboard/
│   ├── app.py                   # V1 dashboard
│   ├── app_v2.py                # V2 dashboard
│   ├── app_v3.py                # V3 dashboard
│   ├── charts.py                # V1 chart components
│   ├── charts_v2.py             # V2 chart components
│   ├── charts_v3.py             # V3 chart components
│   ├── data_loader.py           # V1 data access
│   ├── data_loader_v2.py        # V2 data access
│   ├── data_loader_v3.py        # V3 data access and wear CSV validation
│   ├── live_simulator_v2.c      # Separate live telemetry runner
│   ├── live_adapter_v2.py       # Incremental JSONL reader
│   ├── live_app_v2.py           # Live Streamlit dashboard
│   └── live-data/               # Unique JSONL live sessions
├── dashboard-env/               # Existing Python virtual environment
├── include/                      # Public C headers
├── outputs/
│   ├── gc-event-screening/       # GC events, checkpoints, reports
│   ├── verification/             # Test logs and experiment summaries
│   ├── visualization/            # WAF versus utilization CSV
│   └── wear-distribution/        # Per-block erase-count CSV
├── src/                          # C simulator implementation
├── work/
│   ├── verify_all.sh             # Standalone verification script
│   ├── wear_distribution_capture.c
│   └── ...                       # Standalone test and experiment utilities
├── Makefile
├── flashsim-problem-statement.md
└── README.md
```

## Requirements

For the C simulator, use GCC (or a compatible C compiler) and GNU Make. Windows builds are intended for the MSYS2 UCRT64 shell; compatible Unix-like environments are also supported.

The dashboards use Python 3.14.6, Streamlit, Plotly, and Pandas. Dashboard dependencies are listed in `requirements.txt`. The existing project virtual environment is `dashboard-env/`; activate or invoke its Python executable directly as shown below. No global package installation is required.

## Build and Run the Simulator

From the project root in the MSYS2 UCRT64 shell, build with the existing Makefile:

```bash
make
```

Run the built Windows executable in MSYS2 UCRT64:

```bash
./bin/flashsim.exe
```

Or run it from PowerShell:

```powershell
.\bin\flashsim.exe
```

The Makefile provides `all` and `clean` targets; it does not define a verification target. The main simulator runs its configured experiment suite: 36 policy/workload runs and 54 utilization/watermark runs, each with 1,000,000 host writes. Running it reruns those experiments.

## Dashboards

For a fresh clone, create the virtual environment and install dashboard dependencies from the project root in PowerShell:

```powershell
python -m venv dashboard-env
.\dashboard-env\Scripts\python.exe -m pip install -r requirements.txt
```

Run these commands from the project root in PowerShell. Each dashboard reads existing experiment data and runs independently:

```powershell
.\dashboard-env\Scripts\python.exe -m streamlit run dashboard\app.py
.\dashboard-env\Scripts\python.exe -m streamlit run dashboard\app_v2.py
.\dashboard-env\Scripts\python.exe -m streamlit run dashboard\app_v3.py
```

- **V1** provides the overview, WAF versus utilization, GC policy comparison, and validation/dataset coverage views.
- **V2** adds interactive watermark filters, GC event and block-state analysis, policy comparisons, and validation summaries.
- **V3** preserves the V2 pages and adds workload-, seed-, policy-, and checkpoint-selectable per-block wear-leveling erase-count distributions. V3 reuses the V2 data and chart helpers.

The Python environment and Streamlit, Plotly, and Pandas are already available in `dashboard-env/`.

## Live Simulator Monitoring

The live runner is a separate executable and does not use `src/main.c`. Build it from the project root in MSYS2 UCRT64:

```bash
gcc -std=c11 -Wall -Wextra -Wno-unused-parameter -Iinclude \
  dashboard/live_simulator_v2.c src/ftl.c src/gc.c src/workload.c \
  -o dashboard/live_simulator_v2.exe
```

In one PowerShell terminal, start a run (the example uses the runner's normal default-scale workload):

```powershell
.\dashboard\live_simulator_v2.exe --writes 100000 --snapshot-interval 10000 --policy greedy --watermark 64 --workload uniform --seed 42
```

In a second terminal, launch the live dashboard:

```powershell
.\dashboard-env\Scripts\python.exe -m streamlit run dashboard\live_app_v2.py
```

The runner creates a unique JSONL session under `dashboard/live-data/`; the dashboard refreshes approximately every two seconds. The current runner supports Greedy or Cost-Benefit GC but does not enable wear leveling.

## Verification

The standalone verification script is `work/verify_all.sh`. From the project root in MSYS2 UCRT64, run it with:

```bash
bash work/verify_all.sh
```

The script builds and runs the standalone GC selection, watermark, observer, long-run, workload, wear-leveling, recovery, and forensic tests. It compiles `gc_event_screen` but intentionally does not run that long experiment. The latest recorded summary is `outputs/verification/verification-summary.txt`; it reports those eight tests passing and `gc_event_screen` as compiled but not run.

**Running this script overwrites its generated verification logs and summary** under `outputs/verification/`, and recreates verification binaries under `bin/verification/`.

## Current Limitations

- FlashSim-Lite is a simplified SSD simulator, not a complete commercial SSD firmware implementation.
- NAND timing, controller hardware, channel-level parallelism, and real device behavior are outside the current model.
- Recovery and forensic analysis operate on simulated metadata and version tokens, not physical NAND data.
- Sanitizer-based validation has not been completed with the current toolchain.

## Future Development

Potential extensions include:

- More advanced SSD workload models
- Additional garbage collection policies
- Expanded forensic analysis and recovery experiments
- Improved simulation scalability

## Author

**Suriyapandi P**  
Electronics and Communication Engineering  
Chennai Institute of Technology

---

*FlashSim-Lite is an educational and experimental project developed to study NAND flash SSD management mechanisms, performance trade-offs, and simulated data recovery.*
