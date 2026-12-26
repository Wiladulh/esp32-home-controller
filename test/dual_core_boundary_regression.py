from pathlib import Path

main = Path("src/main.cpp").read_text(encoding="utf-8")
relay = Path("src/relay.cpp").read_text(encoding="utf-8")
fan = Path("src/fan.cpp").read_text(encoding="utf-8")
web = Path("src/web.cpp").read_text(encoding="utf-8")
mqtt = Path("src/mqtt.cpp").read_text(encoding="utf-8")
alarm = Path("src/alarm.cpp").read_text(encoding="utf-8")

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

relay_required = [
    "RELAY_COMMAND_QUEUE_LENGTH = 16",
    "xQueueCreate(RELAY_COMMAND_QUEUE_LENGTH, sizeof(RelayCommand))",
    "xQueueSend(commandQueue, &command, 0) == pdTRUE",
    "xQueueReceive(commandQueue, &command, 0) == pdTRUE",
    "bool requestSet(",
]
for text in relay_required:
    if text not in relay:
        raise SystemExit(f"Missing loop-owned relay command invariant: {text}")

fan_required = [
    "FAN_COMMAND_QUEUE_LENGTH = 8",
    "xQueueCreate(FAN_COMMAND_QUEUE_LENGTH, sizeof(FanCommand))",
    "xQueueSend(commandQueue, &command, 0) == pdTRUE",
    "xQueueReceive(commandQueue, &command, 0) == pdTRUE",
    "bool requestSpeed(",
    "bool requestResumeAuto",
]
for text in fan_required:
    if text not in fan:
        raise SystemExit(f"Missing loop-owned fan command invariant: {text}")

if "Relay::set(" in web or "Relay::set(" in mqtt:
    raise SystemExit("Async WebUI/MQTT paths must not call direct relay GPIO setters")
if "Fan::setSpeed(" in web or "Fan::setSpeed(" in mqtt or "Fan::resumeAuto(" in web:
    raise SystemExit("Async WebUI/MQTT paths must not call direct fan GPIO setters")
if "Relay::requestSet(" not in web or "Relay::requestSet(" not in mqtt:
    raise SystemExit("WebUI/MQTT relay commands must enter the loop-owned queue")
if "Fan::requestSpeed(" not in web or "Fan::requestSpeed(" not in mqtt:
    raise SystemExit("WebUI/MQTT fan commands must enter the loop-owned queue")

stop_body = alarm.split("void stop() {", 1)[1].split("}", 1)[0]
if "stopRequested.store" not in stop_body or "drive(" in stop_body:
    raise SystemExit("Async alarm stop must be an atomic request; GPIO changes stay in Alarm::tick")

print("Core-0 sensor task and loop-owned relay/fan/alarm output boundaries passed.")
