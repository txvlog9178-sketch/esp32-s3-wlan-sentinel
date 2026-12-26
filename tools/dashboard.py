"""
WLAN 智能运维辅助系统 — 云端诊断看板
启动: streamlit run tools/dashboard.py

数据源: 串口 (COM5) 或 MQTT (test.mosquitto.org)
"""
import streamlit as st
import pandas as pd
import plotly.graph_objects as go
import json
import os
from pathlib import Path
import serial
import time
import threading
from collections import deque

from ai_diagnosis import create_engine, DemoDiagnosisEngine

# ═══════════════════════════════════════════════════
#  页面配置
# ═══════════════════════════════════════════════════
st.set_page_config(
    page_title="ESP32-S3智慧校园WLAN智诊系统",
    page_icon="📡",
    layout="wide",
)


# ═══════════════════════════════════════════════════
#  MQTT 后台线程
# ═══════════════════════════════════════════════════

def _mqtt_thread(mqtt_queue, broker, port):
    """后台线程：连接 MQTT Broker 并将消息放入队列"""
    try:
        import paho.mqtt.client as mqtt

        def on_connect(client, userdata, flags, reason_code, properties):
            client.subscribe("wlan-monitor/report", qos=1)
            client.subscribe("wlan-monitor/status", qos=1)

        def on_message(client, userdata, msg):
            try:
                payload = json.loads(msg.payload.decode("utf-8"))
                mqtt_queue.append(payload)
            except (json.JSONDecodeError, UnicodeDecodeError):
                pass

        client = mqtt.Client(
            client_id=f"dashboard-{int(time.time())}",
            callback_api_version=mqtt.CallbackAPIVersion.VERSION2,
            protocol=mqtt.MQTTv5,
        )
        client.on_connect = on_connect
        client.on_message = on_message
        client.connect(broker, port, keepalive=60)
        client.loop_forever()
    except (ConnectionRefusedError, OSError, TimeoutError, ImportError):
        pass  # MQTT 不可用时静默失败，fallback 到串口


# ═══════════════════════════════════════════════════
#  数据层
# ═══════════════════════════════════════════════════
SERIAL_PORT = os.getenv("WLAN_SERIAL_PORT", "COM5")
BAUD_RATE = int(os.getenv("WLAN_BAUD_RATE", "115200"))
MQTT_BROKER = os.getenv("WLAN_MQTT_BROKER", "broker-cn.emqx.io")
MQTT_PORT = int(os.getenv("WLAN_MQTT_PORT", "1883"))
TARGET_SSID_LABEL = os.getenv("WLAN_SSID_PREFIXES", "NCIST / IDP")
SAMPLE_DATA_PATH = Path(__file__).resolve().parent.parent / "data" / "sample_scan.json"

if "history" not in st.session_state:
    st.session_state.history = deque(maxlen=20)
if "latest" not in st.session_state:
    st.session_state.latest = None
if "ser" not in st.session_state:
    st.session_state.ser = None
if "status" not in st.session_state:
    st.session_state.status = "未连接"
if "data_source" not in st.session_state:
    st.session_state.data_source = "串口"  # "串口" | "MQTT"
if "mqtt_queue" not in st.session_state:
    st.session_state.mqtt_queue = deque(maxlen=100)
if "mqtt_thread_started" not in st.session_state:
    st.session_state.mqtt_thread_started = False

# AI 诊断
if "ai_engine" not in st.session_state:
    st.session_state.ai_engine = create_engine()
if "ai_result" not in st.session_state:
    st.session_state.ai_result = None
if "ai_auto_enabled" not in st.session_state:
    st.session_state.ai_auto_enabled = False
if "ai_auto_interval" not in st.session_state:
    st.session_state.ai_auto_interval = 5
if "ai_requested" not in st.session_state:
    st.session_state.ai_requested = False
if "scan_round_counter" not in st.session_state:
    st.session_state.scan_round_counter = 0
if "_last_ai_round" not in st.session_state:
    st.session_state._last_ai_round = 0

def parse_esp32_line(line):
    line = line.strip()
    idx = line.find('{"total_ap"')
    if idx < 0:
        return None
    try:
        return json.loads(line[idx:])
    except json.JSONDecodeError:
        return None

def read_serial_chunk():
    results = []
    ser = st.session_state.ser
    if not ser or not ser.is_open:
        return results
    try:
        while ser.in_waiting > 0:
            line = ser.readline().decode("utf-8", errors="ignore")
            data = parse_esp32_line(line)
            if data:
                results.append(data)
    except Exception:
        pass
    return results

# ── 启动 MQTT 后台线程 ──
if st.session_state.data_source == "MQTT" and not st.session_state.mqtt_thread_started:
    st.session_state.mqtt_thread_started = True
    t = threading.Thread(
        target=_mqtt_thread,
        args=(st.session_state.mqtt_queue, MQTT_BROKER, MQTT_PORT),
        daemon=True,
    )
    t.start()

# 读取新数据
if st.session_state.data_source == "串口":
    for data in read_serial_chunk():
        st.session_state.history.append(data)
        st.session_state.latest = data
        st.session_state.scan_round_counter += 1
else:
    # MQTT 模式：从队列读取
    while st.session_state.mqtt_queue:
        data = st.session_state.mqtt_queue.popleft()
        st.session_state.history.append(data)
        st.session_state.latest = data
        st.session_state.scan_round_counter += 1

latest = st.session_state.latest
diags = latest.get("diagnosis", []) if latest else []
warnings = sum(1 for d in diags if d.get("severity", "") == "警告")

# ── AI 自动触发 ──
if (st.session_state.ai_auto_enabled
    and st.session_state.scan_round_counter > 0
    and st.session_state.scan_round_counter % st.session_state.ai_auto_interval == 0
    and st.session_state.scan_round_counter != st.session_state._last_ai_round):
    st.session_state.ai_requested = True

# ── AI 执行 ──
if st.session_state.ai_requested and latest:
    with st.spinner("🤖 AI 正在分析WiFi环境数据..."):
        try:
            result = st.session_state.ai_engine.diagnose(
                latest, st.session_state.scan_round_counter)
            st.session_state.ai_result = result
            st.session_state._last_ai_round = st.session_state.scan_round_counter
        except Exception as e:
            from ai_diagnosis import AIDiagnosisResult
            st.session_state.ai_result = AIDiagnosisResult(
                success=False,
                scan_round=st.session_state.scan_round_counter,
                error=f"AI分析异常: {e}",
            )
    st.session_state.ai_requested = False
    st.rerun()

# ═══════════════════════════════════════════════════
#  顶部标题行
# ═══════════════════════════════════════════════════
col_h1, col_h2 = st.columns([4, 1])
with col_h1:
    st.title("📡 ESP32-S3智慧校园WLAN智诊系统")
    ds_label = f"数据源: {st.session_state.data_source}"
    if st.session_state.data_source == "串口":
        ds_label += f" (COM5)"
    else:
        ds_label += f" (MQTT)"
    st.caption(f"ESP32-S3 边缘诊断 | 目标前缀: {TARGET_SSID_LABEL} | {ds_label}")
with col_h2:
    if st.session_state.data_source == "MQTT":
        has_data = len(st.session_state.history) > 0
        if st.session_state.mqtt_thread_started and has_data:
            st.caption("🟢 MQTT 在线")
        elif st.session_state.mqtt_thread_started:
            st.caption("🟡 MQTT 等待数据")
        else:
            st.caption("🔴 MQTT 未连接")
    elif st.session_state.status == "已连接":
        st.caption("🟢 设备在线")
    else:
        st.caption("🔴 未连接")

st.divider()

# ═══════════════════════════════════════════════════
#  侧边栏
# ═══════════════════════════════════════════════════
with st.sidebar:
    st.markdown("### 🔌 设备控制")

    # 数据源选择
    ds = st.radio("数据源", ["串口", "MQTT"], horizontal=True,
                  key="datasource_radio")
    if ds != st.session_state.data_source:
        # 切换前先清理旧连接
        if st.session_state.data_source == "串口" and st.session_state.ser:
            try:
                st.session_state.ser.close()
            except (OSError, AttributeError):
                pass
            st.session_state.ser = None
        st.session_state.data_source = ds
        if ds == "MQTT":
            st.session_state.status = "MQTT连接中"
            st.session_state.mqtt_thread_started = False
        else:
            st.session_state.status = "未连接"
        st.rerun()

    if st.session_state.data_source == "串口":
        c1, c2, c3 = st.columns([1, 1, 1])
        with c1:
            if st.button("⚡ 连接", use_container_width=True):
                # 先确保旧连接已关闭
                if st.session_state.ser:
                    try:
                        st.session_state.ser.close()
                    except Exception:
                        pass
                    st.session_state.ser = None
                try:
                    ser = serial.Serial(SERIAL_PORT, BAUD_RATE, timeout=0.1)
                    st.session_state.ser = ser
                    st.session_state.status = "已连接"
                except Exception as e:
                    st.session_state.status = f"失败: {e}"
        with c2:
            if st.button("⏹ 断开", use_container_width=True):
                if st.session_state.ser:
                    try:
                        st.session_state.ser.close()
                    except Exception:
                        pass
                    st.session_state.ser = None
                st.session_state.status = "未连接"
        with c3:
            if st.button("🔁 刷新", use_container_width=True):
                if st.session_state.ser:
                    try:
                        st.session_state.ser.close()
                    except Exception:
                        pass
                    st.session_state.ser = None
                try:
                    ser = serial.Serial(SERIAL_PORT, BAUD_RATE, timeout=0.1)
                    st.session_state.ser = ser
                    st.session_state.status = "已连接"
                except Exception as e:
                    st.session_state.status = f"失败: {e}"
    else:
        if st.button("🔄 重连MQTT", use_container_width=True):
            st.session_state.mqtt_thread_started = False
            st.rerun()

    st.caption(f"状态: {st.session_state.status} | 历史: {len(st.session_state.history)} 轮")

    if SAMPLE_DATA_PATH.exists():
        if st.button("🧪 加载演示数据（无硬件体验）", use_container_width=True):
            try:
                with open(SAMPLE_DATA_PATH, "r", encoding="utf-8") as f:
                    sample_payload = json.load(f)
                rounds = sample_payload if isinstance(sample_payload, list) else [sample_payload]
                st.session_state.history.clear()
                for item in rounds:
                    st.session_state.history.append(item)
                st.session_state.latest = rounds[-1]
                st.session_state.scan_round_counter = len(rounds)
                st.session_state.status = "演示数据已加载"
                st.rerun()
            except Exception as e:
                st.error(f"演示数据加载失败: {e}")

    st.markdown("---")
    st.markdown("### 📋 系统信息")
    ts_text = f"采集时间戳: {latest.get('timestamp', 0)} ms" if latest else "采集时间戳: 等待数据..."
    st.caption(ts_text)
    dev_mac = (latest.get("device_mac") if latest else None) or "未上报 / 演示模式"
    st.caption(f"设备 MAC: {dev_mac}")
    st.caption("固件: ESP-IDF v5.5.4")

    st.markdown("---")
    st.markdown("### 🤖 AI 智能分析")

    ai_engine = st.session_state.ai_engine
    if ai_engine.config.enabled:
        st.caption(f"🟢 DeepSeek: {ai_engine.config.model}")
    else:
        st.caption("📴 演示模式")

    if st.button("🔮 AI 智能诊断", use_container_width=True,
                 disabled=latest is None):
        st.session_state.ai_requested = True

    auto_val = st.checkbox("⏱ 自动AI分析",
                           value=st.session_state.ai_auto_enabled)
    st.session_state.ai_auto_enabled = auto_val
    if auto_val:
        interval = st.number_input(
            "触发间隔(轮)", min_value=1, max_value=20,
            value=st.session_state.ai_auto_interval)
        st.session_state.ai_auto_interval = interval

    ai_result = st.session_state.ai_result
    if ai_result and ai_result.success:
        ts = time.strftime("%H:%M:%S", time.localtime(ai_result.timestamp))
        st.caption(f"上次分析: {ts} | 轮次: #{ai_result.scan_round}")

# ═══════════════════════════════════════════════════
#  无数据提示
# ═══════════════════════════════════════════════════
if latest is None:
    st.info("📡 等待 ESP32 数据：请连接设备后点击左侧「⚡ 连接」，或直接点击「🧪 加载演示数据（无硬件体验）」查看完整看板与 AI 诊断效果。")
    time.sleep(3)
    st.rerun()

# ═══════════════════════════════════════════════════
#  KPI 卡片行
# ═══════════════════════════════════════════════════
st.markdown("### 📊 实时态势")

total_ap = latest.get("total_ap", 0)
campus_ap = latest.get("campus_ap", 0)
chs = latest.get("channels", [])
max_cong = min(max((c.get("congestion", 0) for c in chs), default=0), 100)
cong_ch = max(chs, key=lambda c: c.get("congestion", 0)).get("channel", "?") if chs else "?"

k1, k2, k3, k4, k5, k6, k7 = st.columns(7)
with k1:
    st.metric("📶 总 AP", total_ap)
with k2:
    st.metric("🏫 校园网 AP", campus_ap)
with k3:
    st.metric("⚠️ 信道拥挤度", f"{max_cong}/100", delta=f"CH{cong_ch}", delta_color="off")
with k4:
    st.metric("🔴 严重告警", warnings, delta="需关注" if warnings > 0 else None, delta_color="inverse")
with k5:
    st.metric("📋 诊断项", len(diags))

# 环境传感器（仅当有数据时显示）
env = latest.get("environment", {})
with k6:
    t_val = env.get("temperature"); t_str = f"{t_val:.1f}°C" if t_val is not None else "--"
    st.metric("🌡️ 温度", t_str)
with k7:
    h_val = env.get("humidity"); h_str = f"{h_val:.1f}%" if h_val is not None else "--"
    st.metric("💧 湿度", h_str)

# ═══════════════════════════════════════════════════
#  主体：AP 列表 + 信道热力
# ═══════════════════════════════════════════════════
st.markdown("---")
left, right = st.columns([1, 1.2])

with left:
    st.subheader("📡 AP 信号扫描")

    aps = latest.get("aps", [])
    if aps:
        rows = []
        for ap in aps:
            rssi = ap.get("rssi", -100)
            bar_len = max(0, min(30, (rssi + 100) * 30 // 70))
            bar = "█" * (bar_len // 2) + "░" * (15 - bar_len // 2)
            icon = "🟢" if rssi >= -55 else "🟡" if rssi >= -65 else "🟠" if rssi >= -75 else "🔴"
            rows.append({
                "🏫": "⭐" if ap.get("campus") else "",
                "SSID": ap["ssid"],
                "CH": ap.get("channel", 0),
                "RSSI (dBm)": f"{icon} {rssi}",
                "_rssi": rssi,
                "信号强度": bar,
                "等级": ap.get("level", "未知"),
            })

        df = pd.DataFrame(rows)
        df = df.sort_values("_rssi", ascending=False)

        st.dataframe(
            df, use_container_width=True, hide_index=True,
            column_order=["🏫", "SSID", "CH", "RSSI (dBm)", "信号强度", "等级"],
            column_config={
                "🏫": st.column_config.TextColumn("🏫", width="small"),
                "SSID": st.column_config.TextColumn("SSID"),
                "CH": st.column_config.TextColumn("CH", width="small"),
                "RSSI (dBm)": st.column_config.TextColumn("RSSI (dBm)"),
                "信号强度": st.column_config.TextColumn("信号强度"),
                "等级": st.column_config.TextColumn("等级"),
            })

with right:
    st.subheader("📊 信道拥挤热力")

    if chs:
        # 热力图风格柱状图
        ch_labels = [f"CH{c.get('channel', '?')}" for c in chs]
        ch_values = [c.get("ap_count", 0) for c in chs]
        ch_cong = [c.get("congestion", 0) for c in chs]
        colors = [
            "#ef4444" if v >= 70 else "#f59e0b" if v >= 40 else "#84cc16" if v >= 20 else "#22c55e"
            for v in ch_cong
        ]
        fig = go.Figure()
        fig.add_trace(go.Bar(
            x=ch_labels, y=ch_values,
            marker_color=colors,
            text=[f"{v} AP" for v in ch_values],
            textposition="outside",
            textfont=dict(color="#e2e8f0"),
            hovertemplate="<b>%{x}</b><br>AP数: %{y}<br>拥挤度: %{customdata}<extra></extra>",
            customdata=[f"{c}/100" for c in ch_cong],
        ))
        fig.update_layout(
            template="plotly_dark",
            paper_bgcolor="rgba(0,0,0,0)",
            plot_bgcolor="rgba(0,0,0,0)",
            height=320,
            margin=dict(t=10, b=10, l=10, r=10),
            xaxis=dict(showgrid=False, color="#94a3b8"),
            yaxis=dict(showgrid=True, gridcolor="rgba(255,255,255,0.05)", color="#64748b", title="AP 数量"),
        )
        st.plotly_chart(fig, use_container_width=True)

        # 拥挤度图例
        st.caption("拥挤度图例: 🟢 <20  |  🟡 20-40  |  🟠 40-70  |  🔴 >70")

# ═══════════════════════════════════════════════════
#  底部：RSSI 趋势 + 诊断
# ═══════════════════════════════════════════════════
st.markdown("---")
left2, right2 = st.columns([1.2, 1])

with left2:
    st.subheader("📈 校园网 AP 信号趋势")

    history = st.session_state.history
    if len(history) >= 2:
        ap_rssi = {}
        for hidx, h in enumerate(history):
            for ap in h.get("aps", []):
                if not ap.get("campus"):
                    continue
                ssid = ap.get("ssid", "?")
                if ssid not in ap_rssi:
                    ap_rssi[ssid] = {"round": [], "rssi": []}
                ap_rssi[ssid]["round"].append(hidx + 1)
                ap_rssi[ssid]["rssi"].append(ap["rssi"])

        if ap_rssi:
            fig2 = go.Figure()
            colors_2 = ["#6366f1", "#8b5cf6", "#a78bfa", "#22c55e", "#f59e0b"]
            for idx, (ssid, data) in enumerate(ap_rssi.items()):
                if len(data["rssi"]) >= 1:
                    fig2.add_trace(go.Scatter(
                        x=data["round"], y=data["rssi"],
                        mode="lines+markers",
                        name=ssid,
                        line=dict(color=colors_2[idx % len(colors_2)], width=2),
                        marker=dict(size=8),
                    ))
            fig2.add_hline(y=-55, line_dash="dash", line_color="#22c55e", opacity=0.5, annotation_text="优秀线")
            fig2.add_hline(y=-70, line_dash="dash", line_color="#ef4444", opacity=0.5, annotation_text="弱信号线")
            fig2.update_layout(
                template="plotly_dark",
                paper_bgcolor="rgba(0,0,0,0)",
                plot_bgcolor="rgba(0,0,0,0)",
                height=350,
                xaxis=dict(title="诊断轮次", color="#94a3b8", dtick=1),
                yaxis=dict(title="RSSI (dBm)", color="#94a3b8", range=[-100, -35]),
                legend=dict(orientation="h", y=1.12, font=dict(color="#94a3b8")),
            )
            st.plotly_chart(fig2, use_container_width=True)
        else:
            st.info("等待校园网 AP 数据...")
    else:
        st.info(f"累计 {len(history)} 轮数据（≥2 轮启用趋势图）")

with right2:
    st.subheader("🩺 智能诊断报告")

    if not diags:
        st.success("✅ 校园网状态良好，未检测到明显问题")
    else:
        for d in diags:
            sev = d.get("severity", "提示")
            msg = f"**{d.get('type', '')}**  \n{d.get('message', '')}"
            if sev == "警告":
                st.error(msg)
            elif sev == "关注":
                st.warning(msg)
            else:
                st.info(msg)

    # 无告警时展示更多信息
    st.markdown("---")
    st.caption(f"📋 扫描到 {latest.get('total_ap', 0)} 个 AP，其中 {latest.get('campus_ap', 0)} 个校园网 AP")
    if chs:
        ch_summary = ", ".join(f"CH{c['channel']}({c['ap_count']}AP)" for c in chs[:4])
        st.caption(f"📊 活跃信道: {ch_summary}")

# ═══════════════════════════════════════════════════
#  AI 深度分析
# ═══════════════════════════════════════════════════
st.markdown("---")
ai_result = st.session_state.ai_result
is_demo = isinstance(st.session_state.ai_engine, DemoDiagnosisEngine)

with st.expander("🤖 AI 深度分析 (DeepSeek大模型)",
                 expanded=ai_result is not None):
    if ai_result is None:
        st.info("点击侧边栏「🔮 AI 智能诊断」按钮启动AI分析，或开启自动分析模式。")
        st.caption("AI分析基于DeepSeek大模型，提供深度根因分析和优化建议。")

    elif not getattr(ai_result, 'success', False):
        st.error(f"❌ AI分析失败: {getattr(ai_result, 'error', '未知错误')}")
        if st.button("🔄 重试"):
            st.session_state.ai_requested = True
            st.rerun()

    else:
        model_label = f"{ai_result.model_used}"
        demo_badge = " 📴 演示模式" if is_demo else ""
        st.caption(
            f"✅ 分析完成 | 模型: {model_label}{demo_badge} "
            f"| 轮次: #{ai_result.scan_round} "
            f"| 消耗 {ai_result.tokens_used} Tokens"
        )

        structured = getattr(ai_result, 'structured', {}) or {}
        tab1, tab2, tab3 = st.tabs(
            ["📋 问题总结", "🔍 根因分析", "💡 优化建议"])

        with tab1:
            summary = structured.get("summary", "")
            if summary:
                st.markdown(summary)
            else:
                st.info("无总结内容")

        with tab2:
            causes = structured.get("root_causes", [])
            if causes:
                for cause in causes:
                    st.markdown(f"- {cause}")
            else:
                st.info("无根因分析")

        with tab3:
            suggestions = structured.get("suggestions", [])
            if suggestions:
                for sug in suggestions:
                    if "[优先级: 高]" in sug:
                        st.error(sug)
                    elif "[优先级: 中]" in sug:
                        st.warning(sug)
                    else:
                        st.info(sug)
            else:
                st.info("无优化建议")

        priority_table = structured.get("priority_table", "")
        if priority_table:
            st.markdown("### 📊 优先级排序")
            st.markdown(priority_table)

        with st.expander("📝 查看完整AI回复"):
            st.text(ai_result.raw_response)

# ═══════════════════════════════════════════════════
#  自动刷新
# ═══════════════════════════════════════════════════
st.divider()
st.caption("🔄 自动刷新中 · 数据来源: ESP32-S3 COM5 · 间隔 3 秒")
time.sleep(3)
st.rerun()
