"""Incremental, defensive reader for FlashSim-Lite V2 JSONL sessions."""

from __future__ import annotations

import json
import math
from datetime import datetime
from pathlib import Path
from typing import Any


SCHEMA_VERSION = 1
LIVE_DATA_DIR = Path(__file__).resolve().parent / "live-data"
MAX_ISSUES = 100


def discover_sessions(directory: str | Path | None = None) -> list[Path]:
    """Return live session files, newest first. Missing directories are empty."""
    folder = Path(directory) if directory is not None else LIVE_DATA_DIR
    try:
        return sorted(
            (path for path in folder.glob("live-*.jsonl") if path.is_file()),
            key=lambda path: path.stat().st_mtime,
            reverse=True,
        )
    except OSError:
        return []


def _is_int(value: Any) -> bool:
    return isinstance(value, int) and not isinstance(value, bool)


def _is_number(value: Any) -> bool:
    if not isinstance(value, (int, float)) or isinstance(value, bool):
        return False
    try:
        return math.isfinite(value)
    except (OverflowError, ValueError):
        return False


def _validate_record(record: Any, expected_session: str) -> str | None:
    if not isinstance(record, dict):
        return "record must be a JSON object"

    required = {
        "schema_version", "session_id", "sequence", "timestamp_utc",
        "record_type", "status", "config", "host_writes_completed",
        "requested_host_writes", "flash_writes", "gc_relocation_writes",
        "wear_leveling_relocation_writes", "waf", "gc_operations",
        "free_pages", "valid_pages", "invalid_pages", "total_block_erasures",
        "block_erase_counts_by_block_id", "progress_percent", "elapsed_seconds",
    }
    missing = sorted(required.difference(record))
    if missing:
        return "missing required fields: " + ", ".join(missing)

    if not _is_int(record["schema_version"]) or record["schema_version"] != SCHEMA_VERSION:
        return "unsupported or invalid schema_version"
    if not isinstance(record["session_id"], str) or record["session_id"] != expected_session:
        return "session_id does not match the session filename"
    if not _is_int(record["sequence"]) or record["sequence"] < 0:
        return "sequence must be a nonnegative integer"

    timestamp = record["timestamp_utc"]
    if not isinstance(timestamp, str):
        return "timestamp_utc must be a string"
    try:
        datetime.fromisoformat(timestamp.replace("Z", "+00:00"))
    except ValueError:
        return "timestamp_utc is not a valid ISO timestamp"

    kind = record["record_type"]
    status = record["status"]
    if not isinstance(kind, str) or not isinstance(status, str):
        return "record_type and status must be strings"
    if kind == "snapshot":
        if status != "running":
            return "snapshot status must be 'running'"
    elif kind == "final":
        if status not in {"complete", "failed", "stopped"}:
            return "final status must be complete, failed, or stopped"
    else:
        return "record_type must be 'snapshot' or 'final'"

    config = record["config"]
    if not isinstance(config, dict):
        return "config must be a JSON object"
    config_required = {
        "num_blocks", "pages_per_block", "utilization", "gc_policy",
        "gc_watermark", "workload_type", "wear_leveling_enabled", "seed",
        "snapshot_interval", "hot_fraction", "hot_region_fraction",
    }
    missing_config = sorted(config_required.difference(config))
    if missing_config:
        return "missing config fields: " + ", ".join(missing_config)

    for name in ("num_blocks", "pages_per_block", "gc_watermark", "seed", "snapshot_interval"):
        if not _is_int(config[name]) or config[name] < 0:
            return f"config.{name} must be a nonnegative integer"
    if config["num_blocks"] == 0 or config["pages_per_block"] == 0 or config["gc_watermark"] == 0 or config["snapshot_interval"] == 0:
        return "block geometry, watermark, and snapshot interval must be positive"
    if not _is_number(config["utilization"]) or not 0 < config["utilization"] <= 1:
        return "config.utilization must be in (0, 1]"
    if not isinstance(config["gc_policy"], str) or config["gc_policy"] not in {"greedy", "cost-benefit"}:
        return "config.gc_policy is not supported"
    if not isinstance(config["workload_type"], str) or config["workload_type"] not in {"uniform", "hotcold"}:
        return "config.workload_type is not supported"
    if not isinstance(config["wear_leveling_enabled"], bool):
        return "config.wear_leveling_enabled must be boolean"
    for name in ("hot_fraction", "hot_region_fraction"):
        if not _is_number(config[name]) or not 0 <= config[name] <= 1:
            return f"config.{name} must be a finite fraction in [0, 1]"

    integer_metrics = (
        "host_writes_completed", "requested_host_writes", "flash_writes",
        "gc_relocation_writes", "wear_leveling_relocation_writes",
        "gc_operations", "free_pages", "valid_pages", "invalid_pages",
        "total_block_erasures",
    )
    for name in integer_metrics:
        if not _is_int(record[name]) or record[name] < 0:
            return f"{name} must be a nonnegative integer"
    if record["requested_host_writes"] == 0 or record["host_writes_completed"] > record["requested_host_writes"]:
        return "host write counts are inconsistent"

    erase_counts = record["block_erase_counts_by_block_id"]
    if not isinstance(erase_counts, list) or len(erase_counts) != config["num_blocks"]:
        return "block_erase_counts_by_block_id must have one count per block"
    if any(not _is_int(count) or count < 0 for count in erase_counts):
        return "block erase counts must be nonnegative integers"
    if sum(erase_counts) != record["total_block_erasures"]:
        return "total_block_erasures does not match the per-block counts"

    total_pages = config["num_blocks"] * config["pages_per_block"]
    if record["free_pages"] + record["valid_pages"] + record["invalid_pages"] != total_pages:
        return "free, valid, and invalid page totals do not match geometry"
    if record["flash_writes"] != (
        record["host_writes_completed"]
        + record["gc_relocation_writes"]
        + record["wear_leveling_relocation_writes"]
    ):
        return "flash write accounting does not match component counters"

    if not _is_number(record["waf"]) or record["waf"] < 0:
        return "waf must be a finite nonnegative number"
    expected_waf = (
        record["flash_writes"] / record["host_writes_completed"]
        if record["host_writes_completed"] > 0 else 0.0
    )
    if not math.isclose(record["waf"], expected_waf, rel_tol=1e-6, abs_tol=1e-6):
        return "waf does not match flash_writes / host_writes_completed"

    if not _is_number(record["progress_percent"]) or not 0 <= record["progress_percent"] <= 100:
        return "progress_percent must be in [0, 100]"
    expected_progress = 100 * record["host_writes_completed"] / record["requested_host_writes"]
    if not math.isclose(record["progress_percent"], expected_progress, abs_tol=0.00011):
        return "progress_percent does not match the host write counts"

    elapsed = record["elapsed_seconds"]
    if elapsed is not None and (not _is_number(elapsed) or elapsed < 0):
        return "elapsed_seconds must be null or a finite nonnegative number"
    return None


class LiveSessionReader:
    """Incrementally read one JSONL session; incomplete trailing bytes are held."""

    def __init__(self, path: str | Path):
        self.path = Path(path)
        self.session_id = self.path.stem
        self.offset = 0
        self._pending = b""
        self._line_number = 0
        self._last_sequence = -1
        self.records: list[dict[str, Any]] = []
        self.issues: list[str] = []
        self.status = "unknown"

    @property
    def latest(self) -> dict[str, Any] | None:
        return self.records[-1] if self.records else None

    @property
    def is_final(self) -> bool:
        return bool(self.latest and self.latest.get("record_type") == "final")

    @property
    def pending_bytes(self) -> int:
        return len(self._pending)

    def _issue(self, message: str) -> None:
        if len(self.issues) < MAX_ISSUES:
            self.issues.append(message)

    def _consume(self, data: bytes) -> list[dict[str, Any]]:
        """Process complete lines from bytes; retain any unterminated tail."""
        self._pending += data
        lines = self._pending.split(b"\n")
        self._pending = lines.pop()
        accepted: list[dict[str, Any]] = []

        for raw_line in lines:
            self._line_number += 1
            raw_line = raw_line.rstrip(b"\r")
            if not raw_line.strip():
                self._issue(f"line {self._line_number}: blank JSONL record")
                continue
            try:
                decoded = raw_line.decode("utf-8")
                record = json.loads(decoded)
            except (UnicodeDecodeError, json.JSONDecodeError) as error:
                self._issue(f"line {self._line_number}: malformed JSON ({error})")
                continue

            try:
                problem = _validate_record(record, self.session_id)
            except (TypeError, ValueError, OverflowError, ZeroDivisionError) as error:
                self._issue(f"line {self._line_number}: invalid record ({error})")
                continue
            if problem:
                self._issue(f"line {self._line_number}: {problem}")
                continue

            sequence = record["sequence"]
            if sequence <= self._last_sequence:
                self._issue(f"line {self._line_number}: duplicate or out-of-order sequence {sequence}")
                continue
            expected = self._last_sequence + 1
            if sequence != expected:
                self._issue(f"line {self._line_number}: sequence gap (expected {expected}, got {sequence})")

            self._last_sequence = sequence
            self.records.append(record)
            accepted.append(record)
            self.status = record["status"]
        return accepted

    def poll(self) -> list[dict[str, Any]]:
        """Read and validate newly appended complete records; return accepted rows."""
        try:
            with self.path.open("rb") as stream:
                stream.seek(self.offset)
                data = stream.read()
        except OSError as error:
            self._issue(f"could not read session file: {error}")
            return []

        self.offset += len(data)
        return self._consume(data)
