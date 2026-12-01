"""Independent Streamlit viewer for live FlashSim-Lite telemetry sessions."""

from __future__ import annotations

import plotly.graph_objects as go
import streamlit as st

from live_adapter_v2 import LiveSessionReader, discover_sessions


st.set_page_config(page_title="FlashSim-Lite · Live", page_icon="💾", layout="wide")
st.markdown("""
<style>
  .stApp { background: #0b1020; }
  [data-testid="stMetric"] { background: #141b2d; border: 1px solid #25304a; padding: 15px; border-radius: 12px; }
  [data-testid="stSidebar"] { background: #101729; }
  h1, h2, h3 { letter-spacing: -0.02em; }
</style>
""", unsafe_allow_html=True)

st.title("FlashSim-Lite · Live Monitor")
st.caption("Independent live-session viewer · refreshes every 2 seconds")


def _elapsed_text(value: object) -> str:
    if not isinstance(value, (int, float)):
        return "—"
    seconds = max(0, int(value))
    hours, remainder = divmod(seconds, 3600)
    minutes, seconds = divmod(remainder, 60)
    return f"{hours:02d}:{minutes:02d}:{seconds:02d}"


def _status_message(reader: LiveSessionReader) -> tuple[str, str]:
    if reader.latest is None:
        if reader.pending_bytes:
            return "Incomplete · waiting for a complete record", "warning"
        return "Waiting for first complete record", "info"

    status = reader.status
    if reader.pending_bytes:
        return f"{status.title()} · trailing record is incomplete", "warning"
    if status == "running":
        return "Running", "info"
    if status == "complete":
        return "Completed", "success"
    if status == "failed":
        return "Failed", "error"
    if status == "stopped":
        return "Stopped", "warning"
    return f"Unknown status: {status}", "warning"


def _history_chart(records: list[dict]) -> go.Figure:
    fig = go.Figure()
    writes = [record["host_writes_completed"] for record in records]
    fig.add_trace(go.Scatter(
        x=writes, y=[record["waf"] for record in records],
        name="WAF", mode="lines+markers", line={"color": "#4f8cff", "width": 3},
        hovertemplate="Host writes: %{x:,}<br>WAF: %{y:.4f}<extra></extra>",
    ))
    fig.add_trace(go.Scatter(
        x=writes, y=[record["gc_operations"] for record in records],
        name="GC operations", mode="lines+markers", yaxis="y2",
        line={"color": "#f59e0b", "width": 2},
        hovertemplate="Host writes: %{x:,}<br>GC operations: %{y:,}<extra></extra>",
    ))
    fig.update_layout(
        title="Run progress and cumulative metrics", template="plotly_dark",
        xaxis_title="Host writes completed", yaxis={"title": "WAF"},
        yaxis2={"title": "GC operations", "overlaying": "y", "side": "right"},
        hovermode="x unified", legend={"orientation": "h", "y": 1.12},
    )
    return fig


def _erase_chart(record: dict) -> go.Figure:
    counts = record["block_erase_counts_by_block_id"]
    fig = go.Figure(go.Bar(
        x=list(range(len(counts))), y=counts,
        marker_color="#a78bfa",
        hovertemplate="Block %{x}<br>Erase count: %{y}<extra></extra>",
    ))
    fig.update_layout(
        title="Block erase counts by block ID", template="plotly_dark",
        xaxis_title="Block ID", yaxis_title="Cumulative erase count",
    )
    return fig


@st.fragment(run_every="2s")
def live_panel() -> None:
    sessions = discover_sessions()
    known_key = "_known_live_session_names_v2"
    known_sessions = st.session_state.setdefault(known_key, set())
    if not sessions:
        st.info("No live session files are available yet. Start a monitored run to see telemetry here.")
        return

    session_names = {path.name for path in sessions}
    new_sessions = [path for path in sessions if path.name not in known_sessions]
    if new_sessions:
        # The list is newest-first; select a new run once, then preserve manual choices.
        st.session_state["live_session_v2"] = new_sessions[0]
    st.session_state[known_key] = session_names

    selected = st.selectbox(
        "Live session", sessions, format_func=lambda path: path.name,
        key="live_session_v2",
    )
    reader_key = f"_live_reader_v2_{selected.name}"
    reader = st.session_state.get(reader_key)
    if not isinstance(reader, LiveSessionReader):
        reader = LiveSessionReader(selected)
        st.session_state[reader_key] = reader

    poll_error = None
    try:
        reader.poll()
    except Exception as error:  # Keep an unreadable session from breaking the page.
        poll_error = str(error)

    if poll_error:
        st.error(f"Could not refresh this session: {poll_error}")
    if reader.issues:
        with st.expander(f"Validation issues ({len(reader.issues)})", expanded=False):
            for issue in reader.issues:
                st.warning(issue)

    status_text, status_kind = _status_message(reader)
    status_metric, session_metric, seq_metric = st.columns(3)
    status_metric.metric("Session status", status_text)
    session_metric.metric("Session ID", reader.session_id)
    seq_metric.metric("Accepted records", f"{len(reader.records):,}")

    record = reader.latest
    if record is None:
        if reader.issues and status_kind != "error":
            st.warning("No complete valid telemetry record has been accepted yet.")
        return

    if status_kind == "success":
        st.success(status_text)
    elif status_kind == "error":
        st.error(status_text)
    elif status_kind == "warning":
        st.warning(status_text)
    else:
        st.info(status_text)

    progress = float(record["progress_percent"])
    st.progress(progress / 100.0, text=f"{progress:.2f}% complete")

    completed = int(record["host_writes_completed"])
    requested = int(record["requested_host_writes"])
    row1 = st.columns(4)
    row1[0].metric("Host writes", f"{completed:,} / {requested:,}")
    row1[1].metric("WAF", f"{record['waf']:.4f}")
    row1[2].metric("Flash writes", f"{record['flash_writes']:,}")
    row1[3].metric("Elapsed", _elapsed_text(record["elapsed_seconds"]))

    row2 = st.columns(4)
    row2[0].metric("GC operations", f"{record['gc_operations']:,}")
    row2[1].metric("GC relocation writes", f"{record['gc_relocation_writes']:,}")
    row2[2].metric("Total block erasures", f"{record['total_block_erasures']:,}")
    row2[3].metric("Wear-leveling relocation writes", f"{record['wear_leveling_relocation_writes']:,}")

    row3 = st.columns(3)
    row3[0].metric("Free pages", f"{record['free_pages']:,}")
    row3[1].metric("Valid pages", f"{record['valid_pages']:,}")
    row3[2].metric("Invalid pages", f"{record['invalid_pages']:,}")

    charts = st.columns([1.25, 1])
    with charts[0]:
        st.plotly_chart(_history_chart(reader.records), width="stretch")
    with charts[1]:
        st.plotly_chart(_erase_chart(record), width="stretch")

    config = record["config"]
    config_rows = [
        {"Setting": name.replace("_", " ").title(), "Value": value}
        for name, value in config.items()
    ]
    with st.expander("Simulator configuration", expanded=False):
        st.dataframe(config_rows, hide_index=True, width="stretch")

    if reader.pending_bytes:
        st.caption(f"Waiting for newline to complete the current record ({reader.pending_bytes} buffered bytes).")


live_panel()
