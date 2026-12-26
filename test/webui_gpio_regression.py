import re
from pathlib import Path

html = Path("data/index.html").read_text(encoding="utf-8")
gpio = Path("src/gpio_map.cpp").read_text(encoding="utf-8")
sensor = Path("src/sensor.cpp").read_text(encoding="utf-8")
web = Path("src/web.cpp").read_text(encoding="utf-8")

assert '$$("[data-led-color]")' in html
assert not any(line.lstrip().startswith('$("[data-led-color]")') for line in html.splitlines())
assert "function buildRelayCfg()" in html
assert "  buildRelayCfg();" in html

match = re.search(r"constexpr int8_t BOARD_PINS\[\] = \{([^}]+)\};", gpio)
assert match, "GPIO allowlist declaration missing"
pins = tuple(int(value.strip()) for value in match.group(1).split(","))
assert pins == (4, 16, 17, 18, 19, 21, 22, 23, 25, 26, 27, 32, 33), pins
assert "bool reservedForPsram(int8_t gpio)" in gpio
assert "psramFound() && (gpio == 16 || gpio == 17)" in gpio
assert "bool isAllowed(int8_t gpio) { return onBoard(gpio) && !reservedForPsram(gpio); }" in gpio
assert "if (!isAllowed(BOARD_PINS[i])) continue;" in gpio

assert "cfg.ledClock.enabled && cfg.ledThermalSensor.type != SensorType::None" in gpio
assert "SensorType::Ntc" in gpio
assert "isAdc1Pin" in gpio
assert '<option value="4">NTC thermistor (ADC1)</option>' in html
assert 'id="ledNtcNominal"' in html
assert 'id="ledNtcSeries"' in html
assert 'id="ledNtcBeta"' in html
assert "analogReadMilliVolts" in sensor
assert "std::min<uint16_t>(configuredLedInterval, (uint16_t)10)" in sensor
assert 's["valid"] = Sensor::isFresh();' in web

main = Path("src/main.cpp").read_text(encoding="utf-8")
mqtt = Path("src/mqtt.cpp").read_text(encoding="utf-8")

assert "constexpr uint32_t SENSOR_UPDATE_INTERVAL_MS = 5000;" in sensor
assert "intervalMs = SENSOR_UPDATE_INTERVAL_MS;" in sensor
assert "uint16_t intervalSec = 5;" in Path("src/config.h").read_text(encoding="utf-8")
assert "function refreshSensorIntervalControl()" in html
assert "refreshSensorIntervalControl();" in html
assert 'interval.value = "5";' in html
assert "interval.disabled = true;" in html
assert "All primary sensors are read every 5 seconds." in html
assert 'setInterval(refreshStatus, 5000);' in html
assert "Sensor::onReading(onSensor);" in main
assert "Mqtt::publishSensor(t, h, hasH);" in main
assert 'topic("sensor/temp")' in mqtt
assert 'topic("sensor/humidity")' in mqtt

print("WebUI selector, GPIO allowlist, optional LED sensor, freshness and five-second sensor interval regressions passed.")
