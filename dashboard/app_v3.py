"""Version 3 dashboard; preserves V2 analysis and adds wear distributions."""

from __future__ import annotations

import streamlit as st

from charts_v3 import (
    block_occupancy_chart, erase_comparison_chart, gc_state_chart,
    gc_timeline_chart, policy_metric_chart, utilization_chart,
    watermark_seed_chart, wear_distribution_chart,
)
from data_loader_v3 import (
    OUTPUTS, load_checkpoints, load_event_timeline, load_policy_runs,
    load_utilization_sweep, load_watermark_runs, load_wear_distribution,
    summarize_wear_distribution, validate_wear_distribution,
)


st.set_page_config(page_title="FlashSim-Lite · V3", page_icon="💾", layout="wide")
st.markdown("""
<style>
  .stApp { background: #0b1020; }
  [data-testid="stMetric"] { background: #141b2d; border: 1px solid #25304a; padding: 15px; border-radius: 12px; }
  [data-testid="stSidebar"] { background: #101729; }
  h1, h2, h3 { letter-spacing: -0.02em; }
</style>
""", unsafe_allow_html=True)


@st.cache_data(show_spinner=False)
def cached_data(name: str):
    if name == "policy":
        return load_policy_runs()
    if name == "watermarks":
        return load_watermark_runs()
    if name == "utilization":
        return load_utilization_sweep()
    if name == "checkpoints":
        return load_checkpoints()
    if name == "wear-distribution":
        return load_wear_distribution()
    return load_event_timeline(*name)  # tuple (utilization, seed, watermark)


st.title("FlashSim-Lite")
st.caption("Version 3 · experiment analysis and wear-leveling distributions · existing CSVs only")

policy = cached_data("policy")
watermarks = cached_data("watermarks")
util_sweep = cached_data("utilization")
if policy.empty or watermarks.empty or util_sweep.empty:
    st.error("Expected experiment summary CSVs are missing or empty. The simulator was not started.")
    st.stop()

pages = ["Overview", "WAF & Watermark", "GC Activity", "Policy Comparison", "Wear-Leveling Distribution", "Validation"]
page = st.sidebar.radio("Explore", pages, index=0)
st.sidebar.caption("Filters apply only where that experiment recorded the selected field.")

all_seeds = sorted(watermarks["seed"].dropna().astype(int).unique().tolist())
all_util = sorted(watermarks["utilization"].dropna().unique().tolist())
all_wm = sorted(watermarks["watermark_pages"].dropna().astype(int).unique().tolist())


def watermark_filters(key: str):
    utilization = st.selectbox("Utilization", all_util, format_func=lambda value: f"{value:.0%}", key=f"{key}_util")
    seeds = st.multiselect("Seeds", all_seeds, default=all_seeds, key=f"{key}_seeds")
    wms = st.multiselect("GC watermarks (pages)", all_wm, default=all_wm, key=f"{key}_wms")
    subset = watermarks[
        watermarks["utilization"].sub(utilization).abs().lt(0.001)
        & watermarks["seed"].isin(seeds)
        & watermarks["watermark_pages"].isin(wms)
    ]
    return utilization, seeds, wms, subset


if page == "Overview":
    st.header("Experiment overview")
    ok_runs = int(watermarks[["accounting_ok", "page_totals_ok", "output_ok", "execution_ok"]].eq(1).all(axis=1).sum())
    c1, c2, c3, c4 = st.columns(4)
    c1.metric("Watermark runs", f"{len(watermarks):,}")
    c2.metric("Policy runs", f"{len(policy):,}")
    c3.metric("Validation pass", f"{ok_runs}/{len(watermarks)} runs")
    c4.metric("Mapping errors", f"{int(watermarks['mapping_errors'].sum()):,}")
    a, b = st.columns([1.4, 1])
    with a:
        chosen_wms = st.multiselect("Watermarks for utilization sweep", all_wm, default=all_wm, key="overview_sweep_wm")
        st.plotly_chart(utilization_chart(util_sweep, chosen_wms), width="stretch")
    with b:
        st.plotly_chart(erase_comparison_chart(policy), width="stretch")
    st.info("Watermark results cover 70% and 95% utilization across five seeds. Policy results cover five seeds but have no utilization or watermark fields. Workload-specific and wear-leveling performance breakdowns are not present in these result tables.")

elif page == "WAF & Watermark":
    st.header("WAF and GC watermark")
    st.caption("Utilization sweep and multi-seed watermark experiments are distinct datasets; filters are scoped accordingly.")
    chosen_wms = st.multiselect("Utilization sweep watermarks", all_wm, default=all_wm, key="waf_sweep_wm")
    st.plotly_chart(utilization_chart(util_sweep, chosen_wms), width="stretch")
    with st.container(border=True):
        st.subheader("Multi-seed watermark comparison")
        utilization, seeds, wms, subset = watermark_filters("waf")
        st.caption(f"Showing {len(subset)} runs · utilization {utilization:.0%} · {len(seeds)} seeds · {len(wms)} watermarks")
        st.plotly_chart(watermark_seed_chart(subset, wms), width="stretch")
        st.dataframe(subset[["seed", "watermark_pages", "overall_waf", "successful_gc_operations", "gc_relocation_writes"]].sort_values(["seed", "watermark_pages"]), hide_index=True, width="stretch")

elif page == "GC Activity":
    st.header("GC events and block state")
    utilization, seeds, wms, subset = watermark_filters("gc")
    if not seeds or not wms:
        st.warning("Select at least one seed and watermark to view activity.")
        st.stop()
    selected_seed = st.selectbox("Event detail seed", seeds, key="gc_event_seed")
    selected_wm = st.selectbox("Event detail watermark", wms, key="gc_event_wm")
    st.caption("The summary counters load quickly. Event-level details scan the large CSV in chunks and cache the selected run summary.")
    summary = subset.groupby("watermark_pages", as_index=False).agg(
        mean_gc_operations=("successful_gc_operations", "mean"),
        total_gc_operations=("successful_gc_operations", "sum"),
        mean_relocation_writes=("gc_relocation_writes", "mean"),
        failed_attempts=("failed_gc_attempts", "sum"),
    )
    st.dataframe(summary, hide_index=True, width="stretch")
    checkpoint_all = cached_data("checkpoints")
    checkpoints = checkpoint_all[
        checkpoint_all["utilization"].sub(utilization).abs().lt(0.001)
        & checkpoint_all["seed"].eq(selected_seed)
        & checkpoint_all["watermark_pages"].eq(selected_wm)
    ]
    col_a, col_b = st.columns(2)
    with col_a:
        st.plotly_chart(gc_state_chart(checkpoints), width="stretch")
    with col_b:
        st.plotly_chart(block_occupancy_chart(checkpoints), width="stretch")
    with st.spinner("Reading the selected event stream in bounded-memory chunks…"):
        timeline = cached_data((float(utilization), int(selected_seed), int(selected_wm)))
    st.plotly_chart(gc_timeline_chart(timeline), width="stretch")
    if not timeline.empty:
        err_col, fail_col = st.columns(2)
        invariant_errors = int(timeline[["minimum_violations", "free_accounting_errors", "victim_page_errors", "distribution_count_errors"]].sum().sum())
        failed_records = int(timeline["failed_events"].sum())
        err_col.metric("Recorded event invariant errors", f"{invariant_errors:,}")
        fail_col.metric("Failed GC event records", f"{failed_records:,}")
    st.caption("Watermark run summaries do not contain an explicit block_erases field. GC event counts are presented as GC activity, not relabeled as measured block erasures.")

elif page == "Policy Comparison":
    st.header("Greedy vs Cost-Benefit")
    st.caption("Experiment configuration (from the associated runner): Uniform workload · 85% utilization · 64-page GC watermark · 1,000,000 host writes/run · five seeds (42–46). The CSV itself has seed and policy fields, but no utilization or watermark columns.")
    chosen_seeds = st.multiselect("Seeds", sorted(policy["seed"].dropna().astype(int).unique()), default=sorted(policy["seed"].dropna().astype(int).unique()), key="policy_seeds")
    chosen_policies = st.multiselect("GC policies", sorted(policy["policy"].dropna().unique()), default=sorted(policy["policy"].dropna().unique()), key="policy_names")
    policy_subset = policy[policy["seed"].isin(chosen_seeds) & policy["policy"].isin(chosen_policies)]
    metric_labels = {
        "waf": "WAF",
        "gc_operations": "GC Operations",
        "block_erases": "Total Block Erasures per Run",
        "gc_relocation_writes": "GC relocation writes",
        "wear_leveling_writes": "Wear-leveling writes",
        "mapping_errors": "Mapping errors",
    }
    metric = st.selectbox(
        "Metric", list(metric_labels), format_func=lambda value: metric_labels[value]
    )
    st.caption(f"Showing {len(policy_subset)} runs · {len(chosen_seeds)} seeds · {len(chosen_policies)} policies")
    st.plotly_chart(policy_metric_chart(policy_subset, metric), width="stretch")
    st.plotly_chart(erase_comparison_chart(policy_subset), width="stretch")
    st.dataframe(policy_subset.sort_values(["seed", "policy"]), hide_index=True, width="stretch")
    if (policy_subset["wear_leveling_writes"].fillna(0) == 0).all():
        st.info("Wear-leveling writes are zero in the selected policy runs. No erase-cycle distribution or measured wear-leveling performance dataset was found.")

elif page == "Wear-Leveling Distribution":
    st.header("Wear-leveling erase-count distribution")
    st.caption("Per-block erase counts from matched Greedy and Greedy+WL runs; this page reads the existing validated CSV only.")
    wear = cached_data("wear-distribution")
    if wear.empty:
        st.warning(wear.attrs.get("load_error", "No wear-leveling distribution rows were found."))
    else:
        issues = validate_wear_distribution(wear)
        if issues:
            st.warning("CSV validation findings: " + " ".join(issues[:5]))
            if len(issues) > 5:
                st.caption(f"{len(issues) - 5} additional finding(s) are not shown.")
        usable = wear.dropna(subset=["workload", "seed", "policy", "checkpoint_writes", "block_id", "erase_count"])
        usable = usable[usable["erase_count"] >= 0]
        workloads = sorted(usable["workload"].dropna().unique().tolist())
        if not workloads:
            st.info("No valid distribution rows are available to plot.")
        else:
            workload = st.selectbox("Workload", workloads, key="wear_workload")
            workload_frame = usable[usable["workload"].eq(workload)]
            seeds = sorted(workload_frame["seed"].astype(int).unique().tolist())
            seed = st.selectbox("Seed", seeds, key="wear_seed")
            seed_frame = workload_frame[workload_frame["seed"].eq(seed)]
            policies = [policy for policy in ["Greedy", "Greedy+WL"] if policy in set(seed_frame["policy"])]
            selected_policies = st.multiselect("Policies", policies, default=policies, key="wear_policies")
            selection = seed_frame[seed_frame["policy"].isin(selected_policies)]
            checkpoints = sorted(selection["checkpoint_writes"].astype(int).unique().tolist())
            st.caption(f"Workload: {workload} · Seed: {seed} · Policies: {', '.join(selected_policies) if selected_policies else 'none'} · {len(checkpoints)} checkpoint(s)")
            if not selected_policies:
                st.info("Select at least one policy to compare.")
            else:
                stats = summarize_wear_distribution(selection)
                if not stats.empty:
                    st.subheader("Distribution statistics")
                    st.dataframe(
                        stats.rename(columns={
                            "workload": "Workload", "seed": "Seed", "policy": "Policy",
                            "checkpoint_writes": "Checkpoint (host writes)",
                            "mean": "Mean", "standard_deviation": "Population SD",
                            "minimum": "Minimum", "maximum": "Maximum", "range": "Range",
                        }).round({"Mean": 3, "Population SD": 3}),
                        hide_index=True, width="stretch",
                    )
                tabs = st.tabs([f"{checkpoint:,} writes" for checkpoint in checkpoints])
                for tab, checkpoint in zip(tabs, checkpoints):
                    with tab:
                        chart_frame = selection[selection["checkpoint_writes"].eq(checkpoint)]
                        block_counts = chart_frame.groupby("policy")["block_id"].nunique().to_dict()
                        st.caption(f"Workload: {workload} · Seed: {seed} · Policies: {', '.join(selected_policies)} · Checkpoint: {checkpoint:,} host writes · Blocks per policy: {block_counts}")
                        st.plotly_chart(
                            wear_distribution_chart(chart_frame, workload, seed, checkpoint),
                            width="stretch", key=f"wear_distribution_{checkpoint}",
                        )
else:
    st.header("Validation and experiment summaries")
    utilization, seeds, wms, subset = watermark_filters("validation")
    st.caption(f"Selected validation scope: {utilization:.0%} utilization · {len(seeds)} seeds · {len(wms)} watermarks · {len(subset)} runs")
    checks = ["accounting_ok", "page_totals_ok", "output_ok", "execution_ok"]
    errors = ["failed_gc_attempts", "greedy_minimum_violations", "event_invariant_errors", "mapping_errors", "page_state_errors", "checkpoint_errors"]
    cols = st.columns(4)
    for column, check in zip(cols, checks):
        passed = int(subset[check].eq(1).sum()) if not subset.empty else 0
        column.metric(check.replace("_", " ").title(), f"{passed}/{len(subset)} passed")
    st.subheader("Error and failure counters")
    err_cols = st.columns(3)
    for column, error in zip(err_cols * 2, errors):
        total = int(subset[error].sum()) if not subset.empty else 0
        column.metric(error.replace("_", " ").title(), f"{total:,}")
    st.subheader("Selected experiment runs")
    display_columns = ["utilization", "seed", "watermark_pages", "trace_hash", "user_writes", "overall_waf", "successful_gc_operations", *errors, *checks]
    st.dataframe(subset[display_columns].sort_values(["seed", "watermark_pages"]), hide_index=True, width="stretch")
    st.caption("Validation records come from the watermark experiment summary. Policy comparison runs have their own mapping-error field, shown on the Policy Comparison page.")
