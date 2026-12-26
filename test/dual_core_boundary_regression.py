from pathlib import Path

main = Path("src/main.cpp").read_text(encoding="utf-8")

required = [
    "xQueueCreate(1, sizeof(SensorTelemetry))",
    "xQueueOverwrite(sensorTelemetryQueue, &latest)",
    "xQueueReceive(sensorTelemetryQueue, &latest, 0)",
    "Mqtt::publishSensor(latest.temperature, latest.humidity, latest.hasHumidity)",
    "xTaskCreatePinnedToCore(",
    '"sensor_acq"',
    "SENSOR_TASK_CORE = 0",
    "SENSOR_TASK_PRIORITY = 1",
    "SENSOR_TASK_STACK_BYTES = 6144",
    "if (safeMode || !sensorTelemetryQueue)",
    "sensorTaskRunning = startSensorTask()",
    "if (!sensorTaskRunning) measureTick(tickMetrics[5], [] { Sensor::tick(); });",
    "measureTick(tickMetrics[14], [] { flushSensorTelemetry(); })",
]
for text in required:
    if text not in main:
        raise SystemExit(f"Missing sensor-task invariant: {text}")

task_start = main.index("void sensorAcquisitionTask(void*)")
task_end = main.index("bool startSensorTask()", task_start)
task_body = main[task_start:task_end]
if "Sensor::tick();" not in task_body or "Mqtt::publishSensor" in task_body:
    raise SystemExit("Sensor task must acquire only; MQTT publication stays in loop")

print("Core-0 sensor task, queue gate, loop fallback, and MQTT ownership checks passed.")
