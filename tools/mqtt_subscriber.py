"""
MQTT Subscription Verification Tool
====================================
Subscribe to ESP32-S3 diagnostic reports, verify end-to-end link.

Usage:
    python tools/mqtt_subscriber.py                          # default broker
    python tools/mqtt_subscriber.py --broker broker-cn.emqx.io
    python tools/mqtt_subscriber.py --json-only              # raw JSON only
"""

import argparse
import json
import sys
import time
from datetime import datetime

try:
    import paho.mqtt.client as mqtt
except ImportError:
    print("Install paho-mqtt first: pip install paho-mqtt>=1.6")
    sys.exit(1)


# ============================================================
#  Defaults
# ============================================================

DEFAULT_BROKER = "broker-cn.emqx.io"
DEFAULT_PORT = 1883
TOPIC_REPORT = "wlan-monitor/report"
TOPIC_STATUS = "wlan-monitor/status"


# ============================================================
#  Callbacks
# ============================================================

def on_connect(client, userdata, flags, reason_code, properties):
    print(f"[{_ts()}] [OK] Connected to {userdata['broker']}:{userdata['port']}")
    client.subscribe(TOPIC_REPORT, qos=1)
    client.subscribe(TOPIC_STATUS, qos=1)
    print(f"[{_ts()}] Listening on: {TOPIC_REPORT}, {TOPIC_STATUS}")
    print(f"[{_ts()}] Waiting for ESP32 data...")
    print()


def on_message(client, userdata, msg):
    json_only = userdata.get("json_only", False)

    try:
        payload = json.loads(msg.payload.decode("utf-8"))
    except json.JSONDecodeError:
        print(f"[{_ts()}] [WARN] Non-JSON data: {msg.payload[:100]}")
        return

    if json_only:
        print(json.dumps(payload, indent=2, ensure_ascii=False))
        print("---")
        return

    # Format output
    print(f"{'='*60}")
    print(f"[{_ts()}] Report Received | Topic: {msg.topic}")
    print(f"{'='*60}")

    total = payload.get("total_ap", 0)
    campus = payload.get("campus_ap", 0)
    ts = payload.get("timestamp", 0)

    print(f"  Total APs: {total}  |  Campus: {campus}  |  Timestamp: {ts} ms")

    channels = payload.get("channels", [])
    if channels:
        print(f"  Channels:")
        for ch in channels[:6]:
            if ch["congestion"] >= 70:
                icon = "[HIGH]"
            elif ch["congestion"] >= 40:
                icon = "[MED] "
            elif ch["congestion"] >= 20:
                icon = "[LOW] "
            else:
                icon = "[OK]  "
            print(f"      {icon} CH{ch['channel']:>2}: {ch['ap_count']:>2} AP | {ch['congestion']}/100")

    diags = payload.get("diagnosis", [])
    if diags:
        print(f"  Issues ({len(diags)}):")
        for d in diags:
            if d["severity"] == "警告":
                sev = "[!!]"
            elif d["severity"] == "关注":
                sev = "[!] "
            else:
                sev = "[i] "
            print(f"      {sev} [{d['severity']}] {d['type']}: {d['message'][:80]}")
    else:
        print(f"  [OK] No issues detected")

    aps = payload.get("aps", [])
    campus_aps = [ap for ap in aps if ap.get("campus")]
    if campus_aps:
        print(f"  Campus APs ({len(campus_aps)}):")
        for ap in campus_aps[:8]:
            if ap["rssi"] >= -55:
                icon = "[++]"
            elif ap["rssi"] >= -65:
                icon = "[+] "
            elif ap["rssi"] >= -75:
                icon = "[~] "
            else:
                icon = "[-] "
            print(f"      {icon} {ap['ssid'][:28]:<30} CH{ap['channel']:>2}  RSSI={ap['rssi']} dBm")

    print()


def on_disconnect(client, userdata, reason_code, properties):
    print(f"[{_ts()}] [WARN] Disconnected from broker (code={reason_code})")


def _ts():
    return datetime.now().strftime("%H:%M:%S")


# ============================================================
#  Main
# ============================================================

def main():
    parser = argparse.ArgumentParser(description="ESP32-S3 WLAN Monitor - MQTT Subscriber")
    parser.add_argument("--broker", default=DEFAULT_BROKER, help=f"MQTT Broker (default: {DEFAULT_BROKER})")
    parser.add_argument("--port", type=int, default=DEFAULT_PORT, help=f"MQTT Port (default: {DEFAULT_PORT})")
    parser.add_argument("--json-only", action="store_true", help="Output raw JSON only")
    args = parser.parse_args()

    print(f"{'='*60}")
    print(f"  ESP32-S3 WLAN Monitor - MQTT Subscriber")
    print(f"  Broker: {args.broker}:{args.port}")
    print(f"  Topic:  {TOPIC_REPORT}")
    print(f"{'='*60}")
    print()

    client = mqtt.Client(
        client_id=f"wlan-monitor-sub-{int(time.time())}",
        callback_api_version=mqtt.CallbackAPIVersion.VERSION2,
        protocol=mqtt.MQTTv311,
    )
    client.user_data_set({
        "broker": args.broker,
        "port": args.port,
        "json_only": args.json_only,
    })
    client.on_connect = on_connect
    client.on_message = on_message
    client.on_disconnect = on_disconnect

    try:
        print(f"[{_ts()}] Connecting to {args.broker}:{args.port} ...")
        client.connect(args.broker, args.port, keepalive=60)
        client.loop_forever()
    except KeyboardInterrupt:
        print(f"\n[{_ts()}] Stopped by user")
    except Exception as e:
        print(f"[{_ts()}] Connection failed: {e}")
        print("  Tip: Make sure you can reach the broker from this network")
        sys.exit(1)


if __name__ == "__main__":
    main()
