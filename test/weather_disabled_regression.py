from pathlib import Path

led = Path("src/led_clock.cpp").read_text(encoding="utf-8")
config = Path("src/config.cpp").read_text(encoding="utf-8")
config_header = Path("src/config.h").read_text(encoding="utf-8")
web = Path("data/index.html").read_text(encoding="utf-8")

# Weather-specific runtime/configuration code must stay removed.
assert "Weather" not in led
assert "weather" not in led
assert "LedWeatherStyle" not in config_header
assert "weatherEnabled" not in config
assert "colorRain" not in config
assert "weatherEnabled:" not in web
assert "weatherDurationSec:" not in web
assert 'id="ledColorMode"' in web
assert '<option value="0">Manual</option>' in web
assert '<option value="1">Automatic</option>' in web
assert "savedColorMode == 2" in config, "legacy Weather mode must migrate without invalidating config"

print("Weather implementation is removed; legacy configuration migrates safely.")
