"""Plotly visualizations for FlashSim-Lite dashboard V2."""

from __future__ import annotations

import pandas as pd
import plotly.express as px
import plotly.graph_objects as go


COLORS = {"Greedy": "#4f8cff", "Cost-Benefit": "#f59e0b"}


def _empty(title: str) -> go.Figure:
    return go.Figure().update_layout(title=title, template="plotly_dark")


def utilization_chart(frame: pd.DataFrame, watermarks: list[int]) -> go.Figure:
    if frame.empty or not watermarks:
        return _empty("No utilization data for this selection")
    columns = [f"waf_{value}" for value in watermarks if f"waf_{value}" in frame]
    if not columns:
        return _empty("No utilization data for this selection")
    chart = px.line(frame, x="utilization", y=columns, markers=True,
                    labels={"utilization": "SSD utilization (%)", "value": "WAF", "variable": "GC watermark"},
                    color_discrete_sequence=["#4f8cff", "#a78bfa", "#f59e0b"])
    chart.for_each_trace(lambda trace: trace.update(name=trace.name.replace("waf_", "") + " pages"))
    chart.update_layout(title="WAF across the recorded utilization sweep", template="plotly_dark", hovermode="x unified", legend_title="Watermark")
    chart.update_xaxes(ticksuffix="%")
    return chart


def watermark_seed_chart(frame: pd.DataFrame, watermarks: list[int]) -> go.Figure:
    data = frame[frame["watermark_pages"].isin(watermarks)]
    if data.empty:
        return _empty("No watermark runs for this selection")
    fig = px.line(data, x="seed", y="overall_waf", color="watermark_pages", markers=True,
                  error_y=None, labels={"seed": "Seed", "overall_waf": "Overall WAF", "watermark_pages": "Watermark (pages)"},
                  color_discrete_sequence=["#4f8cff", "#a78bfa", "#f59e0b"])
    fig.update_layout(title="Per-seed watermark results", template="plotly_dark", hovermode="x unified")
    return fig


def gc_timeline_chart(frame: pd.DataFrame) -> go.Figure:
    if frame.empty:
        return _empty("No GC events match the selected run")
    fig = go.Figure()
    fig.add_trace(go.Bar(x=frame["write_bucket"], y=frame["successful_events"], name="Successful GC events", marker_color="#4f8cff"))
    fig.add_trace(go.Scatter(x=frame["write_bucket"], y=frame["failed_events"], name="Failed event records", mode="lines+markers", line={"color": "#fb7185", "dash": "dash"}))
    fig.add_trace(go.Scatter(x=frame["write_bucket"], y=frame["relocation_writes"], name="Relocation writes", yaxis="y2", mode="lines+markers", line={"color": "#f59e0b"}))
    fig.update_layout(title="GC activity over host-write progress", template="plotly_dark", xaxis_title="Host writes (100k buckets)",
                      yaxis={"title": "Successful events"}, yaxis2={"title": "Relocation writes", "overlaying": "y", "side": "right"}, hovermode="x unified")
    return fig


def gc_state_chart(frame: pd.DataFrame) -> go.Figure:
    if frame.empty:
        return _empty("No block checkpoints match the selected run")
    summary = frame.groupby("host_writes", as_index=False)[["valid_pages", "invalid_pages", "free_pages"]].sum()
    fig = go.Figure()
    for col, color in (("valid_pages", "#4f8cff"), ("invalid_pages", "#f59e0b"), ("free_pages", "#34d399")):
        fig.add_trace(go.Scatter(x=summary["host_writes"], y=summary[col], name=col.replace("_", " ").title(), stackgroup="pages", mode="lines", line={"color": color}))
    fig.update_layout(title="Recorded block page states at checkpoints", template="plotly_dark", xaxis_title="Host writes", yaxis_title="Pages across blocks", hovermode="x unified")
    return fig


def block_occupancy_chart(frame: pd.DataFrame) -> go.Figure:
    if frame.empty:
        return _empty("No block checkpoint matches the selected run")
    snapshot = int(frame["host_writes"].max())
    data = frame[frame["host_writes"] == snapshot]
    fig = px.histogram(data, x="valid_pages", nbins=32, labels={"valid_pages": "Valid pages per block", "count": "Blocks"},
                       title=f"Block valid-page distribution at {snapshot:,} writes", color_discrete_sequence=["#a78bfa"])
    fig.update_layout(template="plotly_dark", yaxis_title="Block count")
    return fig


def policy_metric_chart(frame: pd.DataFrame, metric: str) -> go.Figure:
    if frame.empty:
        return _empty("No policy runs match these filters")
    fig = px.line(frame, x="seed", y=metric, color="policy", markers=True,
                  color_discrete_map=COLORS, labels={"seed": "Seed", metric: metric.replace("_", " ").title(), "policy": "GC policy"})
    fig.update_layout(title=f"{metric.replace('_', ' ').title()} by seed and policy", template="plotly_dark", hovermode="x unified")
    return fig


def erase_comparison_chart(frame: pd.DataFrame) -> go.Figure:
    if frame.empty:
        return _empty("No explicit block-erasure data available")
    summary = frame.groupby("policy", as_index=False)["block_erases"].agg(["mean", "std"]).reset_index()
    fig = go.Figure()
    for _, row in summary.iterrows():
        fig.add_trace(go.Bar(x=[row["policy"]], y=[row["mean"]], name=row["policy"],
                             marker_color=COLORS.get(row["policy"], "#94a3b8"),
                             error_y={"type": "data", "array": [0 if pd.isna(row["std"]) else row["std"]], "visible": True}))
    fig.update_layout(title="Recorded block erasures by policy (mean ± sample SD)", template="plotly_dark", yaxis_title="Block erasures", showlegend=False)
    return fig
