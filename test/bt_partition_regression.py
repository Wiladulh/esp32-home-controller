"""Checks Bluetooth-off guards, the custom partition table, and app partition alignment."""
from pathlib import Path

root = Path(__file__).resolve().parents[1]

sdk = (root / "sdkconfig.custom").read_text(encoding="utf-8")
assert "# CONFIG_BT_ENABLED is not set" in sdk, "Bluetooth must be disabled in sdkconfig.custom"
assert "CONFIG_PARTITION_TABLE_CUSTOM=y" in sdk, "custom partition table must be enabled"
assert 'CONFIG_PARTITION_TABLE_CUSTOM_FILENAME="partitions.csv"' in sdk

itag_cpp = (root / "src" / "itag.cpp").read_text(encoding="utf-8")
assert "#if CONFIG_BT_ENABLED" in itag_cpp and "#endif  // CONFIG_BT_ENABLED" in itag_cpp, "itag.cpp must be guarded"
assert "#include <NimBLEDevice.h>" in itag_cpp.split("#if CONFIG_BT_ENABLED", 1)[1], "NimBLE include must sit inside the guard"

itag_h = (root / "src" / "itag.h").read_text(encoding="utf-8")
assert "#if CONFIG_BT_ENABLED" in itag_h and "inline void begin(ClickCb) {}" in itag_h, "itag.h must provide stubs when Bluetooth is off"

pio = (root / "platformio.ini").read_text(encoding="utf-8")
assert "NimBLE" not in pio, "NimBLE-Arduino must not be in lib_deps while Bluetooth is off"

rows = []
for line in (root / "partitions.csv").read_text(encoding="utf-8").splitlines():
    line = line.strip()
    if not line or line.startswith("#"):
        continue
    f = [x.strip() for x in line.split(",")]
    rows.append((f[0], f[2], int(f[3], 16), int(f[4], 16)))

for name, sub, offset, size in rows:
    if sub in ("factory", "ota_0", "ota_1"):
        assert offset % 0x10000 == 0, f"{name} must start on a 64 KB boundary, got {hex(offset)}"

rows.sort(key=lambda r: r[2])
for a, b in zip(rows, rows[1:]):
    assert a[2] + a[3] <= b[2], f"{a[0]} overlaps {b[0]}"
assert rows[-1][2] + rows[-1][3] <= 0x400000, "partitions exceed 4 MB"

print("PASS Bluetooth guard, custom partition table, and alignment are consistent")

# The app image offset used when merging full-flash-4MB.bin must match ota_0.
ota0_offset = next(r[2] for r in rows if r[0] == "ota_0")
workflow = (root / ".github" / "workflows" / "build.yml").read_text(encoding="utf-8")
merge_line = next(l for l in workflow.splitlines() if "$B/firmware.bin" in l)
merge_offset = int(merge_line.split()[0], 16)
assert merge_offset == ota0_offset, f"merge offset {hex(merge_offset)} != ota_0 {hex(ota0_offset)}"
print("PASS merge offset matches ota_0 partition")

# The same LittleFS image must populate both filesystem slots.
fs_offsets = {r[2] for r in rows if r[1] == "spiffs"}
littlefs_offsets = {
    int(line.split()[0], 16)
    for line in workflow.splitlines()
    if "$B/littlefs.bin" in line and line.strip().startswith("0x")
}
assert littlefs_offsets == fs_offsets, (
    f"LittleFS merge offsets {sorted(map(hex, littlefs_offsets))} "
    f"do not match A/B partition offsets {sorted(map(hex, fs_offsets))}"
)
print("PASS LittleFS image is merged into both A/B partitions")
