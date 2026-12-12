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

assert "cfg.ledClock.enabled && cfg.ledThermalSensor.type != SensorType::None" in gpio
assert "SensorType::Ntc100k" in gpio
assert "isAdc1Pin" in gpio
assert '<option value="4">NTC thermistor (ADC1)</option>' in html
assert 'id="ledNtcNominal"' in html
assert 'id="ledNtcSeries"' in html
assert 'id="ledNtcBeta"' in html
assert "analogReadMilliVolts" in sensor
assert "std::min<uint16_t>(configuredLedInterval, (uint16_t)10)" in sensor
assert 's["valid"] = Sensor::isFresh();' in web

print("WebUI selector, GPIO allowlist, optional LED sensor and freshness regressions passed.")
