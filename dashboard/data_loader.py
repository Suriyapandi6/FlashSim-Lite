"""Read-only loaders for the existing FlashSim-Lite experiment CSVs."""

from __future__ import annotations

from pathlib import Path

import pandas as pd


PROJECT_ROOT = Path(__file__).resolve().parent.parent
OUTPUTS = PROJECT_ROOT / "outputs"


def _read_csv(relative_path: str) -> pd.DataFrame:
    path = OUTPUTS / relative_path
    if not path.is_file():
        return pd.DataFrame()
    return pd.read_csv(path)


def load_waf_utilization() -> pd.DataFrame:
    """Load the compact utilization-by-watermark dataset."""
    frame = _read_csv("visualization/waf-vs-utilization.csv")
    if not frame.empty:
        frame["utilization"] = pd.to_numeric(frame["utilization"], errors="coerce")
        for column in ("waf_64", "waf_128", "waf_256"):
            frame[column] = pd.to_numeric(frame[column], errors="coerce")
    return frame


def load_gc_policy_comparison() -> pd.DataFrame:
    """Load five-seed Greedy vs Cost-Benefit policy results."""
    frame = _read_csv("verification/gc-policy-multiseed.csv")
    numeric = (
        "seed", "host_writes", "flash_writes", "gc_relocation_writes",
        "gc_operations", "block_erases", "wear_leveling_writes", "waf",
        "mapping_errors",
    )
    for column in numeric:
        if column in frame:
            frame[column] = pd.to_numeric(frame[column], errors="coerce")
    return frame


def load_watermark_summary() -> pd.DataFrame:
    """Load the 30-run multi-seed watermark summary (not the large event log)."""
    frame = _read_csv("gc-event-screening/multiseed/run-summary.csv")
    numeric = (
        "utilization", "seed", "watermark_pages", "user_writes",
        "successful_gc_operations", "failed_gc_attempts",
        "greedy_minimum_violations", "event_invariant_errors",
        "gc_relocation_writes", "overall_waf", "total_flash_writes",
        "final_free", "final_valid", "final_invalid", "mapping_errors",
        "page_state_errors", "checkpoint_errors", "accounting_ok",
        "page_totals_ok", "output_ok", "execution_ok",
    )
    for column in numeric:
        if column in frame:
            frame[column] = pd.to_numeric(frame[column], errors="coerce")
    return frame


def load_validation_summary() -> pd.DataFrame:
    """Return the watermark run summary used for validation indicators."""
    return load_watermark_summary()
