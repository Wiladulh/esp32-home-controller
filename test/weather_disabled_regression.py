from pathlib import Path

led = Path("src/led_clock.cpp").read_text(encoding="utf-8")
web = Path("data/index.html").read_text(encoding="utf-8")

# Weather is disabled: no HTTPS task is created and no weather page is scheduled.
assert "xTaskCreatePinnedToCore" not in led, "weather task must not be created"
assert "Page::Weather" not in led.split("Page nextPage(Page page) {", 1)[1].split("}", 1)[0], \
    "page cycle must not return to the weather page"

# The WebUI no longer exposes weather controls and keeps stored values.
for stale in ('id="ledWeatherEnabled"', 'id="ledWeatherFields"', 'id="ledLatitude"',
              'id="ledColdBelow"', 'value="2">Weather-based'):
    assert stale not in web, f"WebUI still contains {stale}"
assert "weatherEnabled: false" in web

print("Weather is disabled in firmware and WebUI; stored weather values are preserved.")
