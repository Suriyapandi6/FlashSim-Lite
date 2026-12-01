"""Interactive dashboard for existing FlashSim-Lite experiment outputs."""

from __future__ import annotations

import streamlit as st

from charts import gc_activity_chart, policy_chart, waf_utilization_chart, watermark_chart
from data_loader import (
    load_gc_policy_comparison,
    load_validation_summary,
    load_waf_utilization,
    load_watermark_summary,
)


st.set_page_config(page_title="FlashSim-Lite Dashboard", page_icon="💾", layout="wide")
st.markdown("""
<style>
  .stApp { background: #0b1020; }
  [data-testid="stMetric"] { background: #141b2d; border: 1px solid #25304a; padding: 16px; border-radius: 12px; }
  h1, h2, h3 { letter-spacing: -0.02em; }
</style>
""", unsafe_allow_html=True)

st.title("FlashSim-Lite")
st.caption("SSD simulator experiment dashboard · read-only view of existing results")

policy = load_gc_policy_comparison()
watermarks = load_watermark_summary()
utilization = load_waf_utilization()
validation = load_validation_summary()

if policy.empty or watermarks.empty or utilization.empty:
    st.error("One or more expected experiment CSV files are missing or empty. Check the project's outputs folder.")
    st.stop()

page = st.sidebar.radio("Dashboard", ["Overview", "WAF & utilization", "GC comparison", "Validation & coverage"])

if page == "Overview":
    st.header("Experiment overview")
    col1, col2, col3, col4 = st.columns(4)
    col1.metric("Policy comparison runs", len(policy))
    col2.metric("Watermark validation runs", len(watermarks))
    col3.metric("Seeds", watermarks["seed"].nunique())
    col4.metric("Mapping errors", f"{int(watermarks['mapping_errors'].sum()):,}")

    left, right = st.columns([1.5, 1])
    with left:
        st.plotly_chart(waf_utilization_chart(utilization), use_container_width=True)
    with right:
        st.plotly_chart(policy_chart(policy, "waf", "GC policy WAF (mean ± SD)", "WAF"), use_container_width=True)
    st.info("The policy comparison covers five seeds. Watermark validation covers five seeds at 70% and 95% utilization. Workload-specific and wear-leveling performance breakdowns are not present in the available result tables.")

elif page == "WAF & utilization":
    st.header("WAF and SSD utilization")
    st.plotly_chart(waf_utilization_chart(utilization), use_container_width=True)
    st.caption("The utilization sweep CSV contains 70%, 75%, 80%, 85%, 90%, and 95% points. Separate five-seed watermark results are available at 70% and 95%.")
    selected_utilization = st.selectbox("Multi-seed watermark comparison", [0.70, 0.95], format_func=lambda value: f"{value:.0%}")
    st.plotly_chart(watermark_chart(watermarks, selected_utilization), use_container_width=True)
    st.plotly_chart(gc_activity_chart(watermarks, selected_utilization), use_container_width=True)

elif page == "GC comparison":
    st.header("Garbage collection policies")
    st.caption("Bars show the mean of five recorded seeds; whiskers show sample standard deviation.")
    metric = st.selectbox("Metric", ["waf", "gc_operations", "block_erases", "gc_relocation_writes"], format_func=lambda value: {
        "waf": "Write amplification factor", "gc_operations": "GC operations",
        "block_erases": "Block erasures", "gc_relocation_writes": "Relocation writes",
    }[value])
    units = {"waf": "WAF", "gc_operations": "Operations per run", "block_erases": "Erases per run", "gc_relocation_writes": "Writes per run"}
    st.plotly_chart(policy_chart(policy, metric, f"Greedy vs Cost-Benefit · {metric.replace('_', ' ')}", units[metric]), use_container_width=True)
    st.dataframe(policy.groupby("policy", as_index=False).agg(
        runs=("seed", "count"), mean_waf=("waf", "mean"), mean_gc_operations=("gc_operations", "mean"),
        mean_block_erases=("block_erases", "mean"), mean_relocation_writes=("gc_relocation_writes", "mean"),
        total_mapping_errors=("mapping_errors", "sum"),
    ), hide_index=True, use_container_width=True)
    st.subheader("Wear-leveling counters in policy experiment")
    wl = policy.groupby("policy")["wear_leveling_writes"].agg(["mean", "min", "max"]).reset_index()
    st.dataframe(wl, hide_index=True, use_container_width=True)
    st.caption("The available policy dataset reports zero wear-leveling writes; it does not include block erase-cycle distributions or a wear-leveling performance comparison.")

else:
    st.header("Validation and dataset coverage")
    flags = ["failed_gc_attempts", "greedy_minimum_violations", "event_invariant_errors", "mapping_errors", "page_state_errors", "checkpoint_errors"]
    totals = {name: int(validation[name].sum()) for name in flags}
    cols = st.columns(3)
    for column, name in zip(cols * 2, flags):
        column.metric(name.replace("_", " ").title(), f"{totals[name]:,}")
    pass_cols = ["accounting_ok", "page_totals_ok", "output_ok", "execution_ok"]
    st.subheader("Run-level checks")
    check_data = validation.groupby(["utilization", "watermark_pages"], as_index=False)[pass_cols].min()
    st.dataframe(check_data, hide_index=True, use_container_width=True)
    st.subheader("Available experiment coverage")
    st.markdown("""
    - **Supported now:** WAF by utilization and watermark; five-seed Greedy vs Cost-Benefit comparison; GC operation and erasure counters; multi-seed validation and mapping errors.
    - **Limited:** wear-leveling writes are reported as zero in the policy results; no erase-cycle distribution or measured wear-leveling effect was found.
    - **Not available in the inspected result tables:** comparable uniform vs hot/cold workload metrics, forensic-analysis result summaries, or a live simulator feed.
    """)
    st.caption("This dashboard reads existing CSVs only. It does not start or modify the C simulator.")
