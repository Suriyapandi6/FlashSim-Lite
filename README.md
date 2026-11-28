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

## Performance Evaluation

The project includes experimental evaluation of:

- Write Amplification Factor (WAF)
- Garbage collection activity
- Block utilization
- Valid and invalid page distribution
- Wear-leveling behavior
- Watermark and reserve configurations

### Multi-Seed Watermark Validation

A controlled experiment evaluated:

- 5 random seeds (42–46)
- 2 utilization levels (70% and 95%)
- 3 GC watermark settings (64, 128, and 256)
- 1,000,000 writes per run
- 30 total simulation runs

The same generated workload trace was reused across the three watermark conditions for each seed and utilization level.

All 30 runs completed with zero reported GC failures, Greedy-selection violations, mapping errors, page-state errors, checkpoint errors, or accounting failures.

The measured WAF increased monotonically with the watermark across the tested conditions. Among these tested settings, watermark 64 produced the lower WAF. This is an experimental result for the evaluated configurations, not a claim of global optimality.

Experiment reports and selected CSV datasets are available in the `outputs/` directory.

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

```text
flashsim-lite-master/
├── include/
│   ├── forensic.h
│   ├── ftl.h
│   ├── gc.h
│   ├── recovery.h
│   ├── wear_leveling.h
│   └── workload.h
├── src/
│   ├── forensic.c
│   ├── ftl.c
│   ├── gc.c
│   ├── main.c
│   ├── recovery.c
│   ├── wear_leveling.c
│   └── workload.c
├── work/
│   ├── forensic_test.c
│   ├── gc_event_observer_test.c
│   ├── gc_event_screen.c
│   ├── gc_longrun.c
│   ├── gc_select_victim_test.c
│   ├── gc_watermark_test.c
│   ├── recovery_test.c
│   ├── wear_leveling_test.c
│   └── workload_test.c
├── outputs/
│   └── gc-event-screening/
├── Makefile
├── flashsim-problem-statement.md
└── README.md
```

## Requirements

- C compiler (GCC recommended)
- GNU Make
- Windows with MSYS2 UCRT64, or a compatible Unix-like environment

## Build and Run

From the project root directory:

```bash
make
```

Run the simulator:

```bash
./bin/flashsim
```

On Windows PowerShell, run the generated executable using:

```powershell
.\bin\flashsim.exe
```

The exact build and test targets are defined in the `Makefile`.

## Testing

The project includes standalone tests covering:

- FTL and mapping behavior
- Garbage collection
- Victim selection
- GC watermark behavior
- Workload generation
- Wear leveling
- Recovery
- Forensic analysis
- GC event observation

## Current Limitations

- FlashSim-Lite is a simplified SSD simulator, not a complete commercial SSD firmware implementation.
- NAND timing, controller hardware, channel-level parallelism, and real device behavior are outside the current model.
- Recovery and forensic analysis operate on simulated metadata and version tokens, not physical NAND data.
- Sanitizer-based validation has not been completed with the current toolchain.

## Future Development

Potential extensions include:

- More advanced SSD workload models
- Additional garbage collection policies
- Deeper wear-leveling evaluation
- More detailed SSD performance metrics
- Expanded forensic analysis and recovery experiments
- Improved simulation scalability

## Author

**Suriyapandi P**  
Electronics and Communication Engineering  
Chennai Institute of Technology

---

*FlashSim-Lite is an educational and experimental project developed to study NAND flash SSD management mechanisms, performance trade-offs, and simulated data recovery.*
