from pathlib import Path

root = Path(__file__).resolve().parents[1]
config_h = (root / "src" / "config.h").read_text(encoding="utf-8")
config_cpp = (root / "src" / "config.cpp").read_text(encoding="utf-8")
main = (root / "src" / "main.cpp").read_text(encoding="utf-8")
time_service = (root / "src" / "time_service.cpp").read_text(encoding="utf-8")
oled = (root / "src" / "oled_clock.cpp").read_text(encoding="utf-8")
gpio = (root / "src" / "gpio_map.cpp").read_text(encoding="utf-8")
html = (root / "data" / "index.html").read_text(encoding="utf-8")

assert "char ssid2[33]" in config_h and "char pass2[SECRET_LEN]" in config_h
assert 'w["pass2"] = includeSecrets ? cfg.wifi.pass2 : "";' in config_cpp
assert 'w["clearPass2"] =' not in config_cpp
assert 'w["pass2"].is<const char*>()' in config_cpp
assert 'before.wifi.ssid2' in config_cpp and 'before.wifi.pass2' in config_cpp
assert 'struct RtcCfg' in config_h and 'RtcCfg rtc' in config_h
assert 'rtc.begin(&Wire)' in time_service and 'rtc.lostPower()' in time_service
assert 'settimeofday(&clockValue, nullptr)' in time_service
assert 'rtc.adjust(DateTime(static_cast<uint32_t>(epoch)))' in time_service
assert 'setenv("TZ", "WIB-7", 1)' in time_service
assert 'TimeService::startNtp()' in main and 'TimeService::tick()' in main
assert 'WiFi.setAutoReconnect(false)' in main
assert 'WiFi.scanNetworks(true, true, false, 120, 0, cfg.wifi.ssid)' in main
assert 'WIFI_CONNECT_TIMEOUT_MS' in main and 'WIFI_RETRY_MS' in main
assert 'WiFiMulti' not in main
assert 'Wire.begin(sda, scl, 100000)' in main
assert 'Wire.begin(sda, scl, 100000)' not in oled
assert 'cfg.rtc.enabled && !cfg.oled.enabled' in gpio
assert 'id="wifiSsid2"' in html and 'id="wifiPass2"' in html
assert 'id="rtcEn"' in html and 'data-shared-i2c="true"' in html
assert 'if neither RTC nor NTP provides valid time' in html
print("PASS DS3231 time source, shared I2C, secondary Wi-Fi and failover integration guards")
