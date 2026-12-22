from pathlib import Path

source = Path("src/config.cpp").read_text(encoding="utf-8")

assert "MAX_CONFIG_NVS_STRING_SIZE = 4000" in source
assert "prefs.getStringLength(KEY)" in source
assert "const size_t capacity = length + 1;" in source
assert "malloc(capacity)" in source
assert "prefs.getString(KEY, buffer, capacity)" in source
assert "free(buffer)" in source
assert "bytesRead > 0" in source
assert "strnlen(buffer, capacity)" in source
read_check = source.index("const size_t bytesRead = prefs.getString(KEY, buffer, capacity);")
terminator_check = source.index("buffer[capacity - 1] = '\\0';", read_check)
assert terminator_check > read_check
assert "readConfigJson(json)" in source
assert "verifyConfigString(buffer, sizeof(buffer), expectedLength, expectedFingerprint)" in source
assert "static char buffer[MAX_CONFIG_NVS_STRING_SIZE + 1];" in source
assert "configFingerprint(buffer, storedLength) == expectedFingerprint" in source
assert "readConfigJson(stored)" not in source
assert 'prefs.getString(KEY, "")' not in source
assert "prefs.getString(KEY)" not in source

print("NVS config reads are bounded and save verification reuses its JSON buffer.")


# Config::begin must not place a full AppConfig copy on the loopTask stack.
assert '#include <new>' in source
assert 'new (std::nothrow) AppConfig{}' in source
assert 'fromJson(json.c_str(), *loaded, err)' in source
assert 'delete loaded' in source
assert 'AppConfig loaded;' not in source

# LED Clock runtime controls must round-trip through the same verified NVS config.
assert 'led["manualColor"] = cfg.ledClock.manualColor;' in source
assert 'led["brightness"] = cfg.ledClock.brightness;' in source
assert 'out.ledClock.manualColor = led["manualColor"] | out.ledClock.manualColor;' in source
assert "if (brightnessPercent < 3) brightnessPercent = 3;" in source
assert "if (brightnessPercent < 25)" not in source

led_clock = Path("src/led_clock.cpp").read_text(encoding="utf-8")
assert "CONTROL_SAVE_DEBOUNCE_MS = 10000UL" in led_clock
assert "CONTROL_SAVE_RETRY_MS = 5000UL" in led_clock
assert "dashboardChangedAtMs = millis();" in led_clock
assert "cfg.ledClock.manualColor = color;" in led_clock
assert "cfg.ledClock.brightness = brightness;" in led_clock
assert "if (Config::save(cfg))" in led_clock
assert "dashboard settings saved to NVS" in led_clock
assert "dashboard settings save failed; will retry" in led_clock

print("LED Clock brightness and manual color are serialized, restored, and debounced for verified NVS persistence.")
