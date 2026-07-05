#!/usr/bin/env python3
import argparse
import json
import os
import signal
import sys
from urllib.parse import quote

import paho.mqtt.client as mqtt


def build_topic(api_key: str) -> str:
    safe_api_key = quote(api_key, safe="")
    return f"esp32/{safe_api_key}/payment"


def parse_args() -> argparse.Namespace:
    parser = argparse.ArgumentParser(
        description="ESP32 payment listener simulator"
    )
    parser.add_argument(
        "api_key_positional",
        nargs="?",
        help="Device API key (positional shortcut)",
    )
    parser.add_argument(
        "--name",
        default="ESP32-SIM-01",
        help="Display name for logs",
    )
    parser.add_argument(
        "--api-key",
        default="",
        help="Device API key used to derive MQTT topic",
    )
    parser.add_argument(
        "--topic",
        default="",
        help="Override topic. If omitted, topic is auto-derived from api key",
    )
    parser.add_argument(
        "--host",
        default=os.getenv("MQTT_BROKER_HOST", "103.252.136.76"),
        help="MQTT broker host",
    )
    parser.add_argument(
        "--port",
        type=int,
        default=int(os.getenv("MQTT_BROKER_PORT", "1883")),
        help="MQTT broker port",
    )
    parser.add_argument(
        "--username",
        default=os.getenv("MQTT_USERNAME", ""),
        help="MQTT username",
    )
    parser.add_argument(
        "--password",
        default=os.getenv("MQTT_PASSWORD", ""),
        help="MQTT password",
    )
    args = parser.parse_args()
    args.api_key = args.api_key or args.api_key_positional or ""
    if not args.api_key:
        parser.error("the following arguments are required: --api-key")
    return args


def main() -> int:
    args = parse_args()
    topic = args.topic or build_topic(args.api_key)

    client_id = f"esp32-sim-{args.api_key[:12]}"
    try:
        client = mqtt.Client(mqtt.CallbackAPIVersion.VERSION2, client_id=client_id)
    except AttributeError:
        client = mqtt.Client(client_id=client_id)

    if args.username:
        client.username_pw_set(args.username, args.password)

    def on_connect(client: mqtt.Client, userdata, flags, reason_code, *extra):
        if reason_code == 0:
            print(f"[{args.name}] Connected to MQTT {args.host}:{args.port}")
            print(f"[{args.name}] Subscribed topic: {topic}")
            client.subscribe(topic, qos=1)
        else:
            print(f"[{args.name}] Connect failed with code: {reason_code}")

    def on_message(client: mqtt.Client, userdata, message: mqtt.MQTTMessage):
        raw_payload = message.payload.decode("utf-8", errors="replace")
        print(
            f"[{args.name}] Received topic={message.topic} qos={message.qos}"
        )
        print(f"[{args.name}] RAW: {raw_payload}")
        try:
            parsed = json.loads(raw_payload)
            pretty = json.dumps(parsed, indent=2, ensure_ascii=True)
            print(pretty)
        except json.JSONDecodeError:
            print(raw_payload)

    client.on_connect = on_connect
    client.on_message = on_message

    def handle_stop(signum, frame):
        print(f"[{args.name}] Stopping simulator")
        client.disconnect()
        sys.exit(0)

    signal.signal(signal.SIGINT, handle_stop)
    signal.signal(signal.SIGTERM, handle_stop)

    print(f"[{args.name}] Starting ESP32 simulator")
    print(f"[{args.name}] API key: {args.api_key}")

    client.connect(args.host, args.port, keepalive=60)
    client.loop_forever()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
