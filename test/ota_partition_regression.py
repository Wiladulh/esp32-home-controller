import csv
from pathlib import Path

rows = []
with Path("partitions.csv").open(encoding="utf-8") as stream:
    for row in csv.reader(stream, skipinitialspace=True):
        if not row or row[0].strip().startswith("#"):
            continue
        name, kind, subtype, offset, size, *_ = [part.strip() for part in row]
        rows.append((name, kind, subtype, int(offset, 0), int(size, 0)))

by_name = {row[0]: row for row in rows}
required = {"nvs", "phy_init", "coredump", "otadata", "ota_0", "ota_1", "spiffs"}
if not required.issubset(by_name):
    raise SystemExit(f"Missing OTA partition(s): {sorted(required - by_name.keys())}")

if by_name["nvs"][3:5] != (0x9000, 0x7000):
    raise SystemExit("NVS location/size changed; migration would not preserve configuration")
if by_name["coredump"][3:5] != (0x11000, 0x20000):
    raise SystemExit("Core dump partition location/size changed unexpectedly")
if by_name["otadata"][1:5] != ("data", "ota", 0x31000, 0x2000):
    raise SystemExit("OTA data partition must be 0x2000 bytes at 0x31000")

for name in ("ota_0", "ota_1"):
    row = by_name[name]
    if row[1] != "app" or row[2] != name:
        raise SystemExit(f"{name} has incorrect app subtype")
    if row[4] != 0x180000 or row[3] % 0x10000:
        raise SystemExit(f"{name} must be 1.5 MiB and 64 KiB aligned")

if by_name["ota_0"][3] + by_name["ota_0"][4] != by_name["ota_1"][3]:
    raise SystemExit("OTA application slots are not contiguous")
if by_name["ota_1"][3] + by_name["ota_1"][4] != by_name["spiffs"][3]:
    raise SystemExit("OTA slots overlap or leave an unexpected gap before LittleFS")
if by_name["spiffs"][3] + by_name["spiffs"][4] != 0x400000:
    raise SystemExit("Partition layout does not end at the 4 MiB flash boundary")
if by_name["spiffs"][3:5] != (0x340000, 0xC0000):
    raise SystemExit("LittleFS migration location/size is not the expected layout")

sdkconfig = Path("sdkconfig.custom").read_text(encoding="utf-8")
if "CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE=y" not in sdkconfig:
    raise SystemExit("OTA application rollback is not enabled")

ota_source = Path("src/ota.cpp").read_text(encoding="utf-8")
web_source = Path("src/web.cpp").read_text(encoding="utf-8")
if "esp_ota_get_next_update_partition" not in ota_source or "Update.end(true)" not in ota_source:
    raise SystemExit("OTA writer does not target and verify the inactive application slot")
if "data[0] != 0xE9" not in ota_source:
    raise SystemExit("OTA image magic validation is missing")
if 'server.on("/api/update", HTTP_POST' not in web_source or "REQUIRE_AUTH(req);" not in web_source:
    raise SystemExit("OTA endpoint or session authentication is missing")

print("OTA partition, migration-preservation, rollback and endpoint regression checks passed.")
