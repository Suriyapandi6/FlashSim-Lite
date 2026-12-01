"""Plotly chart builders for FlashSim-Lite experiment results."""

from __future__ import annotations

import pandas as pd
import plotly.express as px
import plotly.graph_objects as go


PALETTE = {"Greedy": "#4f8cff", "Cost-Benefit": "#f59e0b"}


def waf_utilization_chart(frame: pd.DataFrame) -> go.Figure:
    chart = px.line(
        frame,
        x="utilization",
        y=["waf_64", "waf_128", "waf_256"],
        markers=True,
        labels={"utilization": "SSD utilization (%)", "value": "WAF", "variable": "GC watermark"},
        title="Write amplification by utilization and GC watermark",
        color_discrete_sequence=["#4f8cff", "#a78bfa", "#f59e0b"],
    )
    chart.for_each_trace(lambda trace: trace.update(name=trace.name.replace("waf_", "") + " pages"))
    chart.update_layout(legend_title_text="Watermark", hovermode="x unified")
    chart.update_xaxes(dtick=5, ticksuffix="%")
    return chart


def policy_chart(frame: pd.DataFrame, metric: str, title: str, y_title: str) -> go.Figure:
    if frame.empty:
        return go.Figure().update_layout(title="No policy comparison data available")
    summary = frame.groupby("policy", as_index=False)[metric].agg(["mean", "std"]).reset_index()
    # pandas versions differ in named aggregation index behavior; normalize to columns.
    if "policy" not in summary.columns:
        summary = frame.groupby("policy")[metric].agg(mean="mean", std="std").reset_index()
    fig = go.Figure()
    for _, row in summary.iterrows():
        policy = row["policy"]
        fig.add_trace(go.Bar(
            name=policy,
            x=[policy],
            y=[row["mean"]],
            error_y={"type": "data", "array": [0 if pd.isna(row["std"]) else row["std"]], "visible": True},
            marker_color=PALETTE.get(policy, "#94a3b8"),
            customdata=[[int((frame["policy"] == policy).sum())]],
            hovertemplate="%{x}<br>Mean: %{y:,.3f}<br>Runs: %{customdata[0]}<extra></extra>",
        ))
    fig.update_layout(title=title, yaxis_title=y_title, xaxis_title="GC policy", barmode="group", showlegend=False)
    return fig


def watermark_chart(frame: pd.DataFrame, utilization: float) -> go.Figure:
    subset = frame[frame["utilization"].round(2) == round(float(utilization), 2)]
    summary = subset.groupby("watermark_pages", as_index=False).agg(
        mean_waf=("overall_waf", "mean"),
        std_waf=("overall_waf", "std"),
        mean_gc=("successful_gc_operations", "mean"),
    )
    fig = go.Figure()
    fig.add_trace(go.Scatter(
        x=summary["watermark_pages"], y=summary["mean_waf"], mode="lines+markers",
        error_y={"type": "data", "array": summary["std_waf"].fillna(0), "visible": True},
        name="Mean WAF", line={"color": "#4f8cff", "width": 3},
        customdata=summary[["mean_gc"]],
        hovertemplate="Watermark: %{x} pages<br>Mean WAF: %{y:.4f}<br>Mean GC operations: %{customdata[0]:,.0f}<extra></extra>",
    ))
    fig.update_layout(
        title=f"Watermark comparison at {utilization:.0%} utilization (5 seeds)",
        xaxis_title="GC watermark (pages)", yaxis_title="Mean overall WAF",
        xaxis={"tickmode": "array", "tickvals": [64, 128, 256]},
    )
    return fig


def gc_activity_chart(frame: pd.DataFrame, utilization: float) -> go.Figure:
    subset = frame[frame["utilization"].round(2) == round(float(utilization), 2)]
    summary = subset.groupby("watermark_pages", as_index=False).agg(
        gc_mean=("successful_gc_operations", "mean"),
        erase_mean=("successful_gc_operations", "mean"),
    )
    # The run summary records successful GC operations but not a separate erase counter.
    fig = go.Figure()
    fig.add_trace(go.Bar(x=summary["watermark_pages"], y=summary["gc_mean"], name="Successful GC operations", marker_color="#4f8cff"))
    fig.update_layout(title=f"GC activity at {utilization:.0%} utilization (mean across seeds)", xaxis_title="GC watermark (pages)", yaxis_title="Operations per run")
    fig.update_xaxes(tickmode="array", tickvals=[64, 128, 256])
    return fig
