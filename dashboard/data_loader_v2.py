"""Read-only, bounded-memory data access for FlashSim-Lite dashboard V2."""

from __future__ import annotations

from pathlib import Path
from typing import Iterator

import pandas as pd


PROJECT_ROOT = Path(__file__).resolve().parent.parent
OUTPUTS = PROJECT_ROOT / "outputs"


def _read(relative_path: str, **kwargs) -> pd.DataFrame:
    path = OUTPUTS / relative_path
    if not path.is_file():
        return pd.DataFrame()
    return pd.read_csv(path, **kwargs)


def load_utilization_sweep() -> pd.DataFrame:
    frame = _read("visualization/waf-vs-utilization.csv")
    if not frame.empty:
        for column in frame.columns:
            frame[column] = pd.to_numeric(frame[column], errors="coerce")
    return frame


def load_policy_runs() -> pd.DataFrame:
    frame = _read("verification/gc-policy-multiseed.csv")
    for column in (
        "seed", "host_writes", "flash_writes", "gc_relocation_writes",
        "gc_operations", "block_erases", "wear_leveling_writes", "waf", "mapping_errors",
    ):
        if column in frame:
            frame[column] = pd.to_numeric(frame[column], errors="coerce")
    return frame


def load_watermark_runs() -> pd.DataFrame:
    frame = _read("gc-event-screening/multiseed/run-summary.csv")
    for column in frame.columns:
        if column not in {"trace_hash"}:
            frame[column] = pd.to_numeric(frame[column], errors="coerce")
    return frame


def load_checkpoints() -> pd.DataFrame:
    frame = _read(
        "gc-event-screening/multiseed/block-checkpoints.csv",
        usecols=["utilization", "seed", "watermark_pages", "host_writes", "block_id", "total_pages", "valid_pages", "invalid_pages", "free_pages"],
    )
    for column in frame.columns:
        frame[column] = pd.to_numeric(frame[column], errors="coerce")
    return frame


def iter_event_chunks(chunksize: int = 100_000) -> Iterator[pd.DataFrame]:
    """Yield the selected numeric event columns without loading the huge CSV at once."""
    path = OUTPUTS / "gc-event-screening" / "multiseed" / "gc-events.csv"
    columns = [
        "utilization", "seed", "watermark_pages", "event_number", "host_writes",
        "success", "free_pages_before", "free_pages_after", "selected_valid_pages",
        "selected_invalid_pages", "relocated_valid_pages", "relocation_writes_delta",
        "selected_is_minimum", "free_accounting_ok", "victim_page_total_ok", "distribution_count_ok",
    ]
    if not path.is_file():
        return
    for chunk in pd.read_csv(path, usecols=columns, chunksize=chunksize):
        for column in columns:
            chunk[column] = pd.to_numeric(chunk[column], errors="coerce")
        yield chunk


def load_event_timeline(utilization: float, seed: int, watermark: int, chunksize: int = 100_000) -> pd.DataFrame:
    """Aggregate one run's events into 100k-host-write buckets in bounded memory."""
    parts: list[pd.DataFrame] = []
    for chunk in iter_event_chunks(chunksize):
        selected = chunk[
            (chunk["utilization"].sub(float(utilization)).abs() < 0.001)
            & (chunk["seed"] == int(seed))
            & (chunk["watermark_pages"] == int(watermark))
        ].copy()
        if selected.empty:
            continue
        selected["write_bucket"] = (selected["host_writes"] // 100_000 * 100_000).astype("int64")
        selected["successful_events"] = selected["success"].eq(1).astype("int64")
        selected["failed_events"] = selected["success"].eq(0).astype("int64")
        selected["minimum_violations"] = selected["selected_is_minimum"].eq(0).astype("int64")
        selected["selected_valid_sum"] = selected["selected_valid_pages"]
        selected["selected_invalid_sum"] = selected["selected_invalid_pages"]
        selected["free_before_sum"] = selected["free_pages_before"]
        selected["free_after_sum"] = selected["free_pages_after"]
        for flag, out in (("free_accounting_ok", "free_accounting_errors"), ("victim_page_total_ok", "victim_page_errors"), ("distribution_count_ok", "distribution_count_errors")):
            selected[out] = selected[flag].eq(0).astype("int64")
        parts.append(selected.groupby("write_bucket", as_index=False).agg(
            event_records=("event_number", "count"),
            successful_events=("successful_events", "sum"),
            failed_events=("failed_events", "sum"),
            relocation_writes=("relocation_writes_delta", "sum"),
            selected_valid_sum=("selected_valid_sum", "sum"),
            selected_invalid_sum=("selected_invalid_sum", "sum"),
            free_before_sum=("free_before_sum", "sum"),
            free_after_sum=("free_after_sum", "sum"),
            minimum_violations=("minimum_violations", "sum"),
            free_accounting_errors=("free_accounting_errors", "sum"),
            victim_page_errors=("victim_page_errors", "sum"),
            distribution_count_errors=("distribution_count_errors", "sum"),
        ))
    if not parts:
        return pd.DataFrame()
    result = pd.concat(parts, ignore_index=True).groupby("write_bucket", as_index=False).sum(numeric_only=True)
    denominator = result["event_records"].replace(0, pd.NA)
    result["mean_selected_valid_pages"] = result["selected_valid_sum"] / denominator
    result["mean_selected_invalid_pages"] = result["selected_invalid_sum"] / denominator
    result["mean_free_before"] = result["free_before_sum"] / denominator
    result["mean_free_after"] = result["free_after_sum"] / denominator
    return result.sort_values("write_bucket")
