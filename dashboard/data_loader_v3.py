"""V3 data access: reuse V2 experiment loaders and add validated wear data."""

from __future__ import annotations

import pandas as pd
from data_loader_v2 import (
    OUTPUTS, load_checkpoints, load_event_timeline, load_policy_runs,
    load_utilization_sweep, load_watermark_runs,
)

WEAR_COLUMNS = ["workload", "seed", "policy", "checkpoint_writes", "block_id", "erase_count"]
WEAR_PATH = OUTPUTS / "wear-distribution" / "wear_distribution.csv"
RUN_KEYS = ["workload", "seed", "policy", "checkpoint_writes"]
ROW_KEYS = [*RUN_KEYS, "block_id"]
EXPECTED_BLOCK_IDS = set(range(256))


def load_wear_distribution() -> pd.DataFrame:
    """Load the existing per-block capture without changing or regenerating it."""
    if not WEAR_PATH.is_file():
        frame = pd.DataFrame(columns=WEAR_COLUMNS)
        frame.attrs["load_error"] = f"Wear distribution CSV not found: {WEAR_PATH}"
        return frame
    try:
        frame = pd.read_csv(WEAR_PATH, usecols=WEAR_COLUMNS)
    except (OSError, ValueError, pd.errors.ParserError) as exc:
        frame = pd.DataFrame(columns=WEAR_COLUMNS)
        frame.attrs["load_error"] = f"Could not read wear distribution CSV: {exc}"
        return frame
    for column in ("seed", "checkpoint_writes", "block_id", "erase_count"):
        frame[column] = pd.to_numeric(frame[column], errors="coerce")
    for column in ("workload", "policy"):
        frame[column] = frame[column].astype("string").str.strip()
    return frame


def validate_wear_distribution(frame: pd.DataFrame) -> list[str]:
    """Return data-quality findings for UI display; never raise on bad input."""
    load_error = frame.attrs.get("load_error")
    if load_error:
        return [str(load_error)]
    missing = [column for column in WEAR_COLUMNS if column not in frame.columns]
    if missing:
        return [f"Missing required CSV columns: {', '.join(missing)}"]
    if frame.empty:
        return ["The wear distribution CSV contains no data rows."]
    numeric = ["seed", "checkpoint_writes", "block_id", "erase_count"]
    invalid_count = int(frame[numeric].isna().any(axis=1).sum())
    issues = []
    if invalid_count:
        issues.append(f"{invalid_count} row(s) contain missing or nonnumeric values.")
    if frame["workload"].isna().any() or frame["policy"].isna().any():
        issues.append("Some rows have a missing workload or policy label.")
    usable = frame.dropna(subset=[*numeric, "workload", "policy"]).copy()
    if (usable["erase_count"] < 0).any():
        issues.append("Some rows have negative erase counts.")
    if usable.duplicated(ROW_KEYS).any():
        issues.append("Duplicate workload/seed/policy/checkpoint/block rows were found.")
    for key, group in usable.groupby(RUN_KEYS, dropna=False):
        block_ids = set(group["block_id"].astype(int).tolist())
        if len(group) != 256 or block_ids != EXPECTED_BLOCK_IDS:
            issues.append(
                f"Incomplete block coverage for {key}: {len(group)} row(s), "
                f"{len(block_ids)} distinct block ID(s)."
            )
    return issues


def summarize_wear_distribution(frame: pd.DataFrame) -> pd.DataFrame:
    """Calculate population statistics per selected run, checkpoint and policy."""
    columns = [*RUN_KEYS, "mean", "standard_deviation", "minimum", "maximum", "range"]
    if frame.empty:
        return pd.DataFrame(columns=columns)
    summary = frame.groupby(RUN_KEYS, as_index=False)["erase_count"].agg(
        mean="mean",
        standard_deviation=lambda values: values.std(ddof=0),
        minimum="min",
        maximum="max",
    )
    summary["range"] = summary["maximum"] - summary["minimum"]
    return summary[columns]