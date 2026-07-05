#!/usr/bin/env python3
"""
Test script: gửi giả lập xác nhận thanh toán về ESP32 qua MQTT.
Usage:
  python test_payment.py <code>  [amount]
  python test_payment.py DHEF55E908 6000

Nếu không truyền code, sẽ nhắc nhập.
"""
import sys
import time
import json

try:
    import paho.mqtt.client as mqtt
except ImportError:
    print("Cai paho-mqtt truoc: pip install paho-mqtt")
    sys.exit(1)

MQTT_HOST = "103.252.136.76"
MQTT_PORT = 1883
TOPIC = "esp32/esp32_sim_01/payment"

def send_payment(code: str, amount: int):
    payload = json.dumps({
        "transferType": "in",
        "content": code,
        "transferAmount": amount
    })

    connected = False
    result_rc = None

    try:
        # paho-mqtt >= 2.0
        client = mqtt.Client(mqtt.CallbackAPIVersion.VERSION2)

        def on_connect(client, userdata, flags, reason_code, properties):
            nonlocal connected
            if reason_code == 0:
                connected = True
                print(f"[MQTT] Ket noi thanh cong toi {MQTT_HOST}:{MQTT_PORT}")
            else:
                print(f"[MQTT] Ket noi that bai, rc={reason_code}")
    except AttributeError:
        # paho-mqtt < 2.0
        client = mqtt.Client()

        def on_connect(client, userdata, flags, rc):
            nonlocal connected
            if rc == 0:
                connected = True
                print(f"[MQTT] Ket noi thanh cong toi {MQTT_HOST}:{MQTT_PORT}")
            else:
                print(f"[MQTT] Ket noi that bai, rc={rc}")

    client.on_connect = on_connect

    print(f"[MQTT] Dang ket noi {MQTT_HOST}:{MQTT_PORT}...")
    try:
        client.connect(MQTT_HOST, MQTT_PORT, keepalive=10)
    except Exception as e:
        print(f"[MQTT] Khong ket noi duoc: {e}")
        print("  - Kiem tra WiFi / mang co the reach 103.252.136.76:1883 khong")
        return False

    deadline = time.time() + 5.0
    while not connected and time.time() < deadline:
        client.loop(timeout=0.1)

    if not connected:
        print("[MQTT] Timeout ket noi - broker co the down hoac firewall chan port 1883")
        return False

    result = client.publish(TOPIC, payload, qos=1)
    time.sleep(0.5)
    client.loop(timeout=0.5)
    client.disconnect()

    print(f"[MQTT] Da gui -> topic: {TOPIC}")
    print(f"[MQTT] Payload: {payload}")
    print(f"[MQTT] rc={result.rc}  ({'OK' if result.rc == 0 else 'FAIL'})")
    return result.rc == 0


if __name__ == "__main__":
    if len(sys.argv) >= 2:
        code = sys.argv[1]
    else:
        code = input("Nhap code thanh toan (vi du DHEF55E908): ").strip()
        if not code:
            print("Code khong duoc de trong")
            sys.exit(1)

    if len(sys.argv) >= 3:
        amount = int(sys.argv[2])
    else:
        try:
            amount = int(input("Nhap so tien (vi du 6000): ").strip())
        except ValueError:
            amount = 6000
            print(f"So tien khong hop le, dung mac dinh {amount}")

    ok = send_payment(code, amount)
    sys.exit(0 if ok else 1)
