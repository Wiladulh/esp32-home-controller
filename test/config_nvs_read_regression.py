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
assert 'fromJson(json.c_str(), *loaded, err, ConfigSource::Stored)' in source
assert 'delete loaded' in source
assert 'AppConfig loaded;' not in source
