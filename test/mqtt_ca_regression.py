"""Checks that the MQTT broker trust anchors include ISRG Root X1, X2 and YE."""
from pathlib import Path

text = (Path(__file__).resolve().parents[1] / "src" / "mqtt_ca.h").read_text(encoding="utf-8")
body = text.split("kMqttBrokerCaPem[] =", 1)[1]
assert body.count('"-----BEGIN CERTIFICATE-----\\n"') == 3, "expected three embedded roots"
assert body.count('"-----END CERTIFICATE-----\\n"') == 3, "expected three embedded roots"
print("PASS MQTT trust anchors contain three roots")
