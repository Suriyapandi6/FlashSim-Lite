# FlashSim-Lite — Problem Statement & Solution

**One sentence:** simulate the decision-making brain of an SSD and measure the cost of its decisions.

## Background

NAND flash's brutal rule:

- Reads/writes happen in **pages** (~4 KB); erases happen only in whole **blocks** (64–256 pages at once).
- A written page **cannot be overwritten** — its whole block must be erased first.
- Each block survives a limited number of erases (SLC ~50k–100k, MLC ~3k–10k, TLC ~1k–3k, QLC ~100–1k), then dies.

```
BLOCK (erase unit)
┌──────┬──────┬──────┬──────┬─────┐
│page 0│page 1│page 2│page 3│ ... │  write: one page at a time
└──────┴──────┴──────┴──────┴─────┘  erase: ALL pages at once, or nothing
```

## The problem (detailed)

OS says "overwrite sector 5." Flash physically can't. The SSD firmware — the **Flash Translation Layer (FTL)** — cheats:

1. **Out-of-place write:** new data goes to a fresh page elsewhere; old page marked INVALID; **L2P table** (logical→physical map) updated to point at new location.
2. Garbage (invalid pages) accumulates → free pages run out → **garbage collection (GC)**: pick a victim block, copy its still-valid pages to a fresh block, erase the victim.
3. GC copies are writes the user never asked for. **Write amplification factor (WAF)** = total flash writes / user writes. WAF 3.0 → drive writes 3 GB per 1 GB saved → slower drive, cells wear 3× faster. Controlling WAF is the core job of SanDisk firmware engineers.
4. Victim choice matters: **greedy** (fewest valid pages) looks obviously right but loses under realistic hot/cold workloads; **cost-benefit** (adds block-age term) fixes it.
5. **Wear leveling:** GC's preferences concentrate erases on some blocks → early death. Spreading erases conflicts with GC's efficiency goals — a real, discussable design tension.

The whole project is: build the smallest honest model of this decision loop, then measure whether it behaves the way the closed-form theory says it must.

## The solution (detailed)

### Data model

```
enum page_state { FREE, VALID, INVALID };

struct page {
    enum page_state state;
    int lba;              // logical block address this page currently holds, -1 if FREE
};

struct block {
    struct page *pages;   // array of PAGES_PER_BLOCK
    int valid_count;
    int invalid_count;
    int erase_count;      // for wear leveling later
};

struct ftl {
    struct block *blocks;     // array of NUM_BLOCKS (includes over-provisioned blocks)
    int *l2p;                 // l2p[lba] = physical page index (or -1 if never written)
    int free_page_count;
    long user_writes;
    long flash_writes;        // user writes + GC copy writes — this is WAF's numerator
};
```

Geometry is configurable: `NUM_BLOCKS`, `PAGES_PER_BLOCK`, and over-provisioning ratio `u` (fraction of raw capacity exposed as logical space — the rest is spare area GC needs to work with).

### Write path (out-of-place)

1. Caller wants to write logical address `lba`.
2. If `l2p[lba]` already points somewhere: mark that old physical page `INVALID`, decrement its block's `valid_count`, increment `invalid_count`.
3. Pop the next `FREE` page from the current write pointer (log-structured — always write to the next free page in the current open block, roll to a new block when the current one fills).
4. Mark that page `VALID`, set its `lba`, update `l2p[lba]` to the new physical address.
5. Increment `flash_writes` and `user_writes`.
6. If `free_page_count` drops below a watermark, trigger GC **before** returning (or right after, depending on foreground/background choice — foreground GC is the simple, correct-first version).

### Garbage collection

1. **Victim selection** picks one block to reclaim:
   - **Greedy:** victim = block with the fewest `valid_count` pages (minimizes copy work this round).
   - **Cost-benefit:** victim = block maximizing `(age · (1 − u)) / (2u)` where `age` = time since block's last write and `u` = block's utilization (valid/total). This trades a bit of extra copying now for picking blocks that are less likely to be touched again soon — the age term is what greedy is blind to.
2. **Relocate:** for every `VALID` page in the victim, copy its data to a fresh page elsewhere (this copy itself goes through the write path above and counts toward `flash_writes`, but **not** `user_writes` — this gap is exactly what WAF measures).
3. **Erase:** once all valid pages are relocated, erase the victim block — all its pages become `FREE`, `erase_count++`, `valid_count = invalid_count = 0`.
4. Return the freed pages to the free list.

### Workload generator

Two write patterns feed the FTL:
- **Uniform random:** every write picks an LBA uniformly at random across the whole logical space — this is the pattern the WA ≈ 1/(2(1−u)) closed form assumes.
- **Hot/cold:** e.g. 80% of writes land on 20% of logical space (the "hot" region), 20% land on the remaining 80% ("cold"). This is where greedy visibly loses to cost-benefit — greedy keeps picking blocks by valid-count alone and ends up repeatedly copying cold data that didn't need to move yet.

### Wear leveling

Track `erase_count` per block. Periodically (or when GC is idle), force-relocate long-untouched *valid* data out of low-erase-count blocks so they get folded back into the write rotation, instead of leaving all the erasing concentrated on whichever blocks GC naturally prefers. This is measured as an erase-count histogram before/after — a flat histogram means wear is spread; a spiky one means a subset of blocks will die first.

### Measurement / output

- **WAF** = `flash_writes / user_writes`, swept across over-provisioning ratios `u`.
- **Correctness gate:** under uniform-random writes with greedy GC, the measured WAF curve must converge to the closed-form **WA ≈ 1/(2(1−u))** (Hu et al., SYSTOR '09; Agarwal–Marrow 2010). If the simulator's curve diverges from this, the model has a bug — this is the non-negotiable check before anything else gets built on top.
- **Hot/cold comparison:** same sweep, greedy vs cost-benefit, showing cost-benefit's lower WAF under skewed access.
- **Wear histograms:** per-block erase counts, greedy-only vs greedy+wear-leveling.

### Scope contract (why the build stays small)

- **Count-based simulator ONLY:** write amplification + erase counts. NO timing/latency modeling, NO channel contention, NO nanoseconds — that's MQSim's 13K LOC and a guaranteed DNF.
- Single-threaded, plain C, no deps beyond libc (+ gnuplot/python for plots at the end).
- Reference repos to *study, never copy*: Eyallotan/GC_Simulator, beowulf/FTLSim, MatiasBjorling/flashsim. Read: Goossaert "Coding for SSDs – Part 3".

## Honesty clause (say unprompted in interviews)

It's a simulator — modeling NAND, not driving a chip. Frame: "a count-based model that let me study GC/WAF trade-offs quantitatively." Claiming more backfires; the honesty plays well.

---
Source: `flashsim-decision.md`, `systems-project.md`.
