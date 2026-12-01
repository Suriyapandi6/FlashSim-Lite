"""Plotly charts for V3, with the established V2 charts re-exported."""

from __future__ import annotations

import pandas as pd
import plotly.graph_objects as go
from charts_v2 import (
    block_occupancy_chart,
    erase_comparison_chart as _v2_erase_comparison_chart,
    gc_state_chart,
    gc_timeline_chart,
    policy_metric_chart as _v2_policy_metric_chart,
    utilization_chart,
    watermark_seed_chart,
)

POLICY_METRIC_LABELS = {
    "waf": "WAF",
    "gc_operations": "GC Operations",
    "block_erases": "Total Block Erasures per Run",
}


def policy_metric_chart(frame: pd.DataFrame, metric: str) -> go.Figure:
    """Keep V2 policy data/plotting while correcting V3 metric labels."""
    fig = _v2_policy_metric_chart(frame, metric)
    label = POLICY_METRIC_LABELS.get(metric)
    if label is not None:
        fig.update_yaxes(title_text=label)
        fig.update_layout(title=f"{label} by seed and policy")
    return fig


def erase_comparison_chart(frame: pd.DataFrame) -> go.Figure:
    """Keep V2 mean and sample-SD calculations with a clearer V3 label."""
    fig = _v2_erase_comparison_chart(frame)
    if not frame.empty:
        fig.update_layout(
            title="Total Block Erasures per Run by policy (mean ± sample SD)",
            yaxis_title="Total Block Erasures per Run",
        )
    return fig

WEAR_COLORS = {"Greedy": "#4f8cff", "Greedy+WL": "#34d399"}


def wear_distribution_chart(frame: pd.DataFrame, workload: str,
                            seed: int, checkpoint: int) -> go.Figure:
    """Overlay per-block erase-count histograms for a selected run checkpoint."""
    title = (f"Per-block erase-count distribution · {workload} · seed {seed} · "
             f"{checkpoint:,} host writes")
    if frame.empty:
        return go.Figure().update_layout(title=f"{title} · no data", template="plotly_dark")
    end = max(1, int(frame["erase_count"].max()) + 1)
    fig = go.Figure()
    for policy in ("Greedy", "Greedy+WL"):
        selected = frame.loc[frame["policy"].eq(policy), "erase_count"]
        if selected.empty:
            continue
        fig.add_trace(go.Histogram(
            x=selected, name=policy, opacity=0.62,
            marker_color=WEAR_COLORS[policy],
            xbins={"start": 0, "end": end, "size": 1},
            hovertemplate=(f"Policy: {policy}<br>Erase count: %{{x}}"
                           "<br>Blocks: %{y}<extra></extra>"),
        ))
    fig.update_layout(
        title=title, template="plotly_dark", barmode="overlay", bargap=0.04,
        xaxis_title="Erase count per block", yaxis_title="Number of blocks",
        legend_title="GC policy", hovermode="x unified",
    )
    return fig