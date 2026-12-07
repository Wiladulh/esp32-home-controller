# LED Clock Specification

Status: **approved design; implementation pending**  
Target hardware: ESP32 classic (Wemos D1 mini ESP32 / ESP-WROOM-32, 4 MB flash, no PSRAM)  
LED module: WS2812B addressable RGB matrix  
Related work: optional OLED clock in PR #14. LED Clock must remain independent and may run at the same time as OLED.

## 1. Goals and non-goals

- Add an optional RGB LED clock module without changing relay, fan, sensor, iTag, MQTT, or OLED behavior.
- Keep the module disabled by default.
- Do not initialize the WS2812B driver or allocate its LED frame buffer while disabled.
- Reuse the controller's existing NTP-synchronized local clock. Do not add an RTC or a second time-sync service.
- Do not require a weather API key.
- Do not perform hardware auto-detection or I2C-style probing for the LED matrix.
- This document records the agreed product behavior; it does not claim that the firmware feature has been implemented.

## 2. Matrix hardware and geometry

- Use WS2812B RGB LEDs.
- The user configures matrix **Columns** and **Rows** in Config. Do not hardcode an 8x15 matrix.
- Total LED count is calculated as columns × rows and displayed as read-only information.
- Firmware must validate dimensions and total LED count against a conservative ESP32 memory/driver limit before allocating the buffer. The final numeric maximum must be selected during implementation and justified by RAM use; do not accept arbitrary dimensions.
- Data GPIO is configurable and must pass the shared GPIO conflict validator.
- The module is independent of OLED. Both modules may be enabled concurrently if their GPIO assignments do not conflict.
- Matrix orientation is selectable: **Vertical (Portrait)** or **Horizontal (Landscape)**. This changes the page layout, not the configured physical Rows/Columns or LED count.
- The matrix mapper must handle the supported wiring order deterministically (including serpentine/zig-zag mapping if required by the selected physical matrix). Do not silently assume that rotating the UI also changes the physical wiring order.

## 3. Page sequence and timing

The page order is fixed:

1. **Clock**
2. **Date**
3. **Weather** (only when Weather Display is ON)
4. Repeat from Clock.

When Weather Display is OFF, the sequence is Clock → Date → Clock. The weather page is skipped, not rendered as a blank page.

Each page has an independent duration field in Config, measured in whole seconds:
- Clock duration
- Date duration
- Weather duration

The user may choose values such as 15, 30, or 60 seconds. Validate values as positive integers within a safe implementation-defined upper bound. A disabled weather page retains its configured duration for when it is enabled again.

Page transitions must be non-blocking and use elapsed-time scheduling (millis or equivalent); they must not stall relay, fan, sensor, MQTT, WebUI, or NTP processing.

## 4. Clock and date page layouts

### Clock page

Display three vertically stacked numeric rows:
- HH
- MM
- SS

Use 24-hour time from the existing NTP/local-time configuration. Seconds are seconds (SS), not milliseconds (Ms). Layout must adapt to Portrait and Landscape and to configured matrix dimensions. If the matrix is too small for the preferred font/layout, use a legible compact layout or scrolling rather than clipping digits silently.

### Date page

Display three vertically stacked numeric rows:
- DD
- MM
- YY

Use the local date from the same system clock. Layout must adapt to orientation and matrix dimensions.

## 5. Weather page and source

- Weather Display has an ON/OFF toggle in Config.
- Weather source: Open-Meteo, with no API key for the intended free non-commercial use.
- Latitude and longitude are manually configurable. Do not make location permission mandatory.
- Cache weather data in RAM and refresh on a configurable interval; do not call the network on every page transition.
- Obtain current/today conditions and tomorrow's forecast.
- On a Portrait matrix, show today's weather icon in the upper area and tomorrow's icon in the lower area.
- On a Landscape matrix, arrange both icons so that both remain legible; do not merely rotate the portrait bitmap.
- Provide a weather content style selector: icon, numeric temperature, or icon + numeric temperature, subject to available matrix dimensions. The agreed default visual is the two-icon today/tomorrow layout.
- Weather icons must be purpose-designed low-resolution pixel patterns, not downloaded raster images.
- If Wi-Fi or the weather service is unavailable, keep clock/date operational and show last-known weather or a clear unavailable state. Never block the main loop waiting for weather.
- When Weather Display is OFF, skip weather polling where possible to reduce network activity.
- Document Open-Meteo attribution and applicable usage terms in the user documentation.

## 6. Color, RGB and brightness

Color modes:
1. **Manual** — user-selected RGB/HEX color.
2. **Automatic** — cycle/change colors at a configurable interval.
3. **Weather-based** — color follows current weather/temperature category.

Weather-based color should support categories such as very hot, hot, normal, cool, cold, rain, and storm. Temperature thresholds and category colors must be configurable; avoid baking unexplained fixed thresholds into the firmware. A hot condition must be able to use red.

- Brightness is adjustable and must be constrained to a safe range.
- Manual color controls belong on the main Dashboard, not in Config. Include direct color selection and quick color choices; applying a change should update the LEDs immediately without requiring a visit to Config.
- Dashboard controls should expose the active color mode and brightness.
- Keep the Dashboard control path separate from hardware configuration fields. Persisting the selected runtime color/mode must not require a user to navigate to Config.

## 7. Operating schedule and power behavior

Provide an operating mode:
- Always On
- Scheduled (start and end time)
- Always Off

Scheduled mode must support ranges crossing midnight. Outside the active period, send an actual all-off frame to the LEDs. Do not only compute a black color while leaving stale pixels visible.

Software-off does not electrically disconnect the WS2812B power rail. The documentation must state that true power isolation requires an external load switch/MOSFET; do not add an unapproved hardware switching circuit or GPIO for it.

## 8. WebUI placement

### Config (PIN-protected)

Provide concise settings for:
- LED Clock enable/disable
- Data GPIO
- Columns and Rows (two numeric inputs only; calculated LED count is read-only)
- Orientation: Portrait / Landscape
- Clock, Date, and Weather page durations (seconds; separate inputs)
- Weather Display ON/OFF
- Weather content style: icon / numeric / both
- Latitude / Longitude and weather refresh interval
- Operating schedule mode and start/end time
- Color automation interval and weather temperature thresholds/category colors, where applicable

Do not add preset matrix-size dropdowns. The user enters Columns and Rows directly.

### Main Dashboard

Provide runtime controls for:
- Immediate manual color selection and quick colors
- Color mode (Manual / Automatic / Weather-based)
- Brightness

Do not place the instant color picker only in Config.

## 9. Configuration, validation and resource lifecycle

- Persist module configuration in NVS using the existing configuration JSON mechanism.
- Preserve backward compatibility: missing LED Clock keys in older stored JSON must resolve to safe defaults (disabled).
- Disabled by default.
- Validate GPIO against board-supported pins and all enabled relay, fan, sensor, OLED, button, and PIR assignments.
- Validate dimensions, total LED count, page durations, schedule times, coordinates, brightness, and color values before accepting configuration.
- Allocate the LED buffer and initialize the LED driver only after the module is enabled and the configuration is validated.
- Release/deinitialize driver resources when the module is disabled where the driver supports it.
- Avoid dynamic allocation in the frequent render loop. Reuse bounded buffers.
- Weather HTTP requests must have finite connect/read timeouts and bounded response parsing. Do not persist live weather readings to LittleFS or NVS.
- A bad LED configuration must be rejected at save/validation time; it must not put unrelated controller functions into an unsafe state.

## 10. Acceptance criteria

- Fresh/default configuration leaves LED Clock disabled and allocates no LED frame buffer.
- User can configure Columns, Rows, data GPIO, and orientation without reflashing.
- Clock renders HH/MM/SS; date renders DD/MM/YY.
- Page durations are independently configurable in seconds.
- Weather ON produces Clock → Date → Weather → repeat; Weather OFF produces Clock → Date → repeat.
- Portrait weather page shows today above tomorrow; Landscape shows both legibly.
- Weather style supports icon, numeric temperature, and both.
- Manual color changes take effect immediately from Dashboard; Automatic and Weather-based modes work independently of page timing.
- Schedule turns the LEDs off outside configured hours, including overnight schedules.
- Weather/network failure never blocks clock/date or the controller main loop.
- LED Clock and OLED can run simultaneously with non-conflicting GPIO assignments.
- Existing relay, fan, sensor, MQTT, iTag, and WebUI behavior remains unchanged.
- CI covers pure layout/mapping/schedule logic where practical; hardware acceptance remains separate and must not be claimed from CI alone.
