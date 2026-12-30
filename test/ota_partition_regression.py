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
expected = {
    "nvs": ("data", "nvs", 0x9000, 0x7000),
    "otadata": ("data", "ota", 0x31000, 0x2000),
    "ota_0": ("app", "ota_0", 0x40000, 0x180000),
    "ota_1": ("app", "ota_1", 0x1C0000, 0x180000),
    "littlefs0": ("data", "spiffs", 0x340000, 0x60000),
    "littlefs1": ("data", "spiffs", 0x3A0000, 0x60000),
}
for name, layout in expected.items():
    if name not in by_name or by_name[name][1:] != layout:
        raise SystemExit(f"{name} partition layout mismatch")

if by_name["ota_0"][3] + by_name["ota_0"][4] != by_name["ota_1"][3]:
    raise SystemExit("OTA application slots overlap or are not contiguous")
if by_name["ota_1"][3] + by_name["ota_1"][4] != by_name["littlefs0"][3]:
    raise SystemExit("Application slots overlap LittleFS")
if by_name["littlefs0"][3] + by_name["littlefs0"][4] != by_name["littlefs1"][3]:
    raise SystemExit("A/B LittleFS partitions are not contiguous")
if by_name["littlefs1"][3] + by_name["littlefs1"][4] != 0x400000:
    raise SystemExit("Partition layout does not end at the 4 MiB flash boundary")

sdkconfig = Path("sdkconfig.custom").read_text(encoding="utf-8")
main_source = Path("src/main.cpp").read_text(encoding="utf-8")
if 'extern "C" bool verifyRollbackLater(void) { return true; }' not in main_source:
    raise SystemExit("Arduino core OTA confirmation is not deferred to application health checks")

if "CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE=y" not in sdkconfig:
    raise SystemExit("OTA application rollback is not enabled")

ota = Path("src/ota.cpp").read_text(encoding="utf-8")
web = Path("src/web.cpp").read_text(encoding="utf-8")
html = Path("data/index.html").read_text(encoding="utf-8")
workflow = Path(".github/workflows/build.yml").read_text(encoding="utf-8")
for token in (
    "esp_ota_get_next_update_partition", "esp_partition_erase_range",
    "esp_partition_write", "Update.end(true)", "validPartitionTable()",
    "receivedBytes != FLASH_IMAGE_SIZE", "targetApp->subtype", "uploadError", "lastError()",
):
    if token not in ota:
        raise SystemExit(f"Full-flash OTA validation missing: {token}")
if "Ota::lastError()" not in web or "otaRequestError" not in web:
    raise SystemExit("OTA upload failure details are not returned to the WebUI")
if "Image size mismatch: expected exactly 4 MiB." not in ota:
    raise SystemExit("OTA image-size validation does not expose a useful failure reason")
if "Ota::beginUpload()" not in web or "Ota::writeChunk(index, data, len)" not in web:
    raise SystemExit("Upload handler does not pass full-image size and ordered offsets")
if 'server.on("/api/update", HTTP_POST' not in web or "REQUIRE_AUTH(req)" not in web:
    raise SystemExit("OTA endpoint or session authentication is missing")
if 'xhr.open("POST", "/api/update", true)' not in html or 'id="otaUploadBtn"' not in html:
    raise SystemExit("WebUI upload button is not wired to OTA")
if "full-flash-4MB.bin" not in html:
    raise SystemExit("WebUI does not specify the single full-flash image")
if workflow.count("uses: actions/upload-artifact@v4") != 1:
    raise SystemExit("Exactly one build artifact must be published: full-flash")
if "name: full-flash-4MB" not in workflow or "path: full-flash-4MB.bin" not in workflow:
    raise SystemExit("Single full-flash artifact step is missing")
if "ota-migration-4MB" in workflow:
    raise SystemExit("Obsolete OTA migration artifact must not be built or published")
if "esp32-home-controller-debug" in workflow:
    raise SystemExit("Extra build artifacts are still configured")
if "0x3A0000" not in workflow:
    raise SystemExit("The build does not populate both LittleFS slots")

print("Full-flash OTA, A/B LittleFS, partition layout, rollback and single-artifact guards passed.")
