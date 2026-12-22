# LED Clock Specification

Status: current development target is a single Landscape HH:MM clock page on three stacked 8×8 WS2812B modules. Seconds, date pages, and alternate display orientations are excluded from this phase. Hardware acceptance remains pending.
Target: ESP32 classic (Wemos D1 mini ESP32 / ESP-WROOM-32, 4 MB flash, no PSRAM).
LED hardware: WS2812B RGB matrix.
Related feature: OLED clock in PR #14. LED Clock is independent and may run concurrently with OLED if GPIO assignments do not conflict.

## Goals and constraints

- LED Clock is optional and disabled by default.
- When disabled, do not initialize the LED driver or allocate its frame buffer.
- Reuse the controller's existing NTP/local clock. Do not add an RTC or a second time-sync mechanism.
- No hardware auto-detection.
- Weather display and weather-based color modes are out of scope.

## Matrix

- User enters Columns and Rows as two numeric fields in Config. Do not hardcode 8x15 or use preset dimension dropdowns.
- Calculate and display total LEDs as Columns × Rows.
- Validate dimensions and total LED count against a conservative ESP32 RAM/driver limit before allocating memory. The first implementation requires at least 3 columns, 3 rows, and 5 pixels on one side, and caps the matrix at 256 LEDs (maximum raw RGB framebuffer is 768 bytes, excluding driver/object overhead); these limits are enforced in firmware and host-tested.
- Data GPIO is configurable and validated against the board pin map and every enabled GPIO consumer.
- Display orientation is fixed to Landscape for this phase. The physical matrix remains 8 columns × 24 rows; orientation changes drawing coordinates, not physical LED count.
- Implement deterministic physical pixel mapping independently of screen orientation. Config must expose the first LED module (Block 1 or Block 3); wiring is fixed to the user's serpentine/zig-zag installation. Do not assume that changing screen orientation changes the wiring topology.

## Clock layout

The only display in this phase is 24-hour local time as HH:MM. Seconds and date are not displayed. The colon occupies logical column 12 and alternates on/off once per second.

The target hardware is three vertically stacked 8×8 modules, configured as 8 physical columns × 24 physical rows (192 LEDs). Landscape transforms this physical matrix into a 24×8 logical drawing area before the existing physical serpentine mapping.

Use distinct 4×8 digit glyphs. The four digits occupy logical columns 1–4, 6–9, 14–17, and 19–22. The red colon uses logical column 12 with pixels at rows 2 and 5. Keep at least one dark column on both sides of the colon.

Only Landscape is exposed in this phase. The firmware and WebUI reject dimensions other than 8×24 while this hardware-specific layout is active. Date pages, seconds, Portrait, and any other display mode are deferred.

## RGB color and brightness

Two modes:
1. Manual: selected RGB/HEX color.
2. Automatic: change colors at a configurable interval.

Brightness is adjustable from 3% to 100%. The Dashboard slider controls the manual baseline. An optional daily brightness schedule (one start/end range, including overnight ranges) temporarily selects its configured percentage; outside that range the manual Dashboard percentage is restored. This brightness schedule is independent of the LED operating ON/OFF schedule. Thermal protection has priority over both and can force output to zero.

Optional LED thermal monitoring uses a dedicated sensor configuration independent from the room/fan sensor. DHT11 and DHT22 may be selected for temperature telemetry, but only DS18B20 is accepted for the 75°C safety cutoff. Place the DS18B20 probe close to the hottest area of the LED matrix. At or above 75°C, firmware latches a thermal cutoff and clears the LED output. After that over-temperature trip, output resumes only after the reading remains at or below 70°C for 30 seconds. If the dedicated LED DS18B20 is absent, disconnected, invalid, or stale, firmware fails safe by keeping LED output off until a fresh valid reading is available. A room sensor failure does not affect LED protection; a sensor fault alone does not create an over-temperature latch. This is a software output cutoff, not electrical isolation of the LED supply. The 75°C threshold is a design cutoff, not a guarantee of LED junction temperature.

Instant color controls belong on the main Dashboard, not Config:
- Direct RGB/HEX color selection
- Quick color choices
- Color mode selection (Manual / Automatic)
- Brightness control

Manual color changes apply immediately without opening Config or requiring a device restart. Runtime color controls must not be hidden in Config.

## Operating schedule and power

Provide Always On, Scheduled, and Always Off modes. Scheduled mode has start/end times and supports crossing midnight. Outside the active window, send an all-off LED frame so stale pixels are cleared.

Software-off does not electrically isolate the WS2812B supply. Document that true power isolation requires an external load switch/MOSFET. Do not add an unapproved switching circuit or GPIO.

## WebUI fields

### Config (PIN-protected)

- Enable/disable LED Clock
- Data GPIO
- Columns and Rows (8×24 for this phase); calculated LED count is read-only
- Landscape only for the 8×24 target matrix
- Schedule mode and start/end times
- Automatic color interval

### Main Dashboard

- Instant manual color picker and quick colors
- Active color mode selector
- Manual brightness slider: 3–100%.
- Optional brightness schedule: enabled toggle, start/end time, and scheduled brightness percentage (3–100%); outside the range, return to the manual Dashboard setting.
- Optional thermal protection: DS18B20 required; 75°C cutoff and recovery at or below 70°C for 30 seconds; sensor fault/stale reading forces LED output off.

- Driver: Adafruit NeoPixel 1.15.6, pinned in PlatformIO. User brightness percentages (3–100%) are mapped to the library's 8-bit 0–255 output range; thermal protection can force output to 0.
- Data GPIO is selected from the existing board GPIO profile and checked against active relay, fan, sensor, OLED, button, and PIR assignments.
- The first supported hardware profile uses three stacked 8×8 modules (8 physical columns × 24 physical rows), Landscape orientation, a 24×8 logical canvas, and 4×8 HH:MM digits with a one-second blinking colon. No seconds or date display is implemented in this phase.
- Physical chain order is configurable in Config as the actual data-in module: Block 1 → Block 2 → Block 3, or Block 3 → Block 2 → Block 1. LED index 0 is always the first LED after the physical data-in connection. Firmware indices are chain-relative and must not reverse the pixel order or row order inside a module when Block 3 is selected.
- Each 8×8 module follows the supplied wiring table: physical row 1 scans LED 0 at the rightmost position through LED 7 at the left; row 2 scans LED 8 at the left through LED 15 at the right; this alternates for all eight rows and repeats independently for each module. In Landscape, logical X advances through the 24 chain rows, while logical Y selects one of the eight LEDs in the current row. The index formula is x * 8 + (x is odd ? 7 - y : y).
- The Block 1 / Block 3 setting describes which physical module is connected to data-in first. It cannot change the physical wiring; the ESP32's LED index 0 is necessarily determined by the module receiving the data signal.
- Dashboard controls update mode, manual RGB color, and manual brightness immediately. After 10 seconds without further changes, the firmware saves all three values to NVS and restores them at boot. Brightness schedule and thermal-protection settings are persisted in NVS.

## Configuration, validation and lifecycle

- Persist settings in NVS using the existing configuration JSON mechanism.
- Older stored JSON without LED Clock keys must load safe defaults with LED Clock disabled.
- Validate GPIO conflicts against relays, fan, sensor, OLED, buttons, and PIR.
- Validate the fixed 8×24 dimensions, LED count, schedule times, brightness, and color values before accepting settings.
- Initialize driver and allocate LED buffer only after enabled config has passed validation. Release resources on disable where supported.
- Avoid repeated dynamic allocation in the render loop.
- Invalid LED configuration must not cause unrelated controller functions to enter unsafe state.

## Acceptance criteria

- Fresh defaults leave LED Clock OFF and allocate no LED buffer.
- Columns, Rows, data GPIO, Landscape orientation, and first LED module order (Block 1 or Block 3) are configurable without reflashing.
- Clock continuously shows HH:MM; red colon blinks once per second. Seconds and date are not displayed.
- Clock continuously shows HH:MM; no date or seconds page is cycled.
- Dashboard color changes apply immediately; Manual and Automatic modes work.
- Schedule turns LEDs off outside active hours, including overnight ranges.
- LED Clock and OLED work concurrently with non-conflicting GPIOs.
- Existing relay, fan, sensor, MQTT, iTag, and WebUI behavior remains unchanged.
- CI host-tests matrix dimensions, both module orders, all 192 mapped pixel indices, digit glyph geometry, brightness conversion, and schedules including midnight crossing. A manual workflow run can execute host-side checks only by setting `build_firmware=false`; normal push and pull-request workflows still build firmware. CI does not replace physical hardware acceptance.
- Hardware requires a separate regulated 5 V supply sized for the actual LED count, common ground with ESP32, and a suitable 3.3 V-to-5 V data level shifter where required by the strip. Do not power a large matrix from the ESP32 board's 5 V pin.
