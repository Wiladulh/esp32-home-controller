from pathlib import Path

main = Path("src/main.cpp").read_text(encoding="utf-8")

required = [
    "xQueueCreate(1, sizeof(SensorTelemetry))",
    "xQueueOverwrite(sensorTelemetryQueue, &latest)",
    "xQueueReceive(sensorTelemetryQueue, &latest, 0)",
    "Mqtt::publishSensor(latest.temperature, latest.humidity, latest.hasHumidity)",
    "Sensor::tick()",
    "Mqtt::tick()",
    "measureTick(tickMetrics[13], [] { flushSensorTelemetry(); })",
]
for text in required:
    if text not in main:
        raise SystemExit(f"Missing dual-core handoff invariant: {text}")

if "void flushSensorTelemetry()" not in main or "void onSensor(" not in main:
    raise SystemExit("Sensor callback and loop-side telemetry consumer must both exist")

print("Sensor-to-MQTT latest-value queue and loop ownership checks passed.")
