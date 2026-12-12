from pathlib import Path

source = Path("src/config.cpp").read_text(encoding="utf-8")

assert "MAX_CONFIG_NVS_STRING_SIZE = 4000" in source
assert "prefs.getStringLength(KEY)" in source
assert "prefs.getString(KEY, buffer, length)" in source
assert "malloc(length)" in source
assert "free(buffer)" in source
assert "bytesRead == length" in source
assert "strnlen(buffer, length) == length - 1" in source
read_check = source.index("const bool readOk = bytesRead == length &&")
terminator_check = source.index("buffer[length - 1]", read_check)
assert terminator_check > read_check
assert "readConfigJson(json)" in source
assert "readConfigJson(stored)" in source
assert 'prefs.getString(KEY, "")' not in source
assert "prefs.getString(KEY)" not in source

print("NVS config reads use a bounded heap buffer; unsafe String overload is absent.")


# Config::begin must not place a full AppConfig copy on the loopTask stack.
assert '#include <new>' in source
assert 'new (std::nothrow) AppConfig{}' in source
assert 'fromJson(json.c_str(), *loaded, err)' in source
assert 'delete loaded' in source
assert 'AppConfig loaded;' not in source
