import requests
import json
from datetime import datetime

url = "https://script.google.com/macros/s/AKfycbyPKZcmHvO6XREPcPmzbrv10ap4qTLWHdx5x6Sz4arHflGPOhevtXkqmETDWo65IsQvCw/exec"

payload = {
    "date": datetime.now().strftime("%Y-%m-%d"),
    "time": datetime.now().strftime("%H:%M:%S"),
    "station": "A",
    "weight": 450,
    "amount": 20000,
    "code": "DH1A2B3C",
    "source": "TEST_PYTHON"
}

print("Sending:")
print(json.dumps(payload, indent=2))
print()

try:
    r = requests.post(url, json=payload, allow_redirects=True, timeout=15)
    print("Status:", r.status_code)
    print("Response:", r.text)
except Exception as e:
    print("Error:", e)
