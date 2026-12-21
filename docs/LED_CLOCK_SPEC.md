# LED Clock Specification

Status: current firmware supports clock/date pages, manual/automatic colors, schedules, and thermal protection. Weather functionality has been removed. Hardware acceptance remains pending.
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
- Orientation selector: Vertical (Portrait) or Horizontal (Landscape). Orientation changes layout, not physical Rows/Columns or LED count.
- Implement deterministic physical pixel mapping independently of screen orientation. Config must expose the first-LED starting corner (four corners), serpentine/zig-zag versus progressive/straight row wiring, and a whole-chain reverse-order toggle. Do not assume that changing screen orientation changes the wiring topology.

## Page order and independent durations

Fixed cycle:
1. Clock
2. Date
3. Repeat.

Provide two independent integer duration inputs in Config, in seconds:
- Clock duration
- Date duration

Values such as 15, 30, or 60 seconds must be accepted. Reject empty, zero, negative, non-integer, or excessively large values.

Page changes must be non-blocking (elapsed-time scheduling, not delay-based) so relay, fan, sensor, MQTT, WebUI, and NTP continue operating.

## Clock and date layouts

The first supported target is three vertically stacked 8×8 modules, configured as 8 physical columns × 24 physical rows, with Landscape orientation. Landscape transforms this physical 8×24 matrix into a 24×8 logical drawing area before physical serpentine mapping.

Clock page displays 24-hour local time as HH:MM using distinct 5×8 digits. The colon occupies its own logical column and alternates on/off every second. Seconds are intentionally not displayed in this Landscape phase.

Date page displays DD/MM/YY using the compact 3×5 font and slash separators. Page durations and non-blocking page scheduling remain unchanged.

The Landscape renderer must not clip the 24×8 clock layout. Other matrix sizes retain the compact fallback renderer; Portrait-specific improvements and any additional horizontal display mode are deferred until the 8×24 Landscape layout passes hardware acceptance.

## RGB color and brightness

Two modes:
1. Manual: selected RGB/HEX color.
2. Automatic: change colors at a configurable interval.

Brightness is adjustable from 25% to 100%. The Dashboard slider controls the manual baseline. An optional daily brightness schedule (one start/end range, including overnight ranges) temporarily selects its configured percentage; outside that range the manual Dashboard percentage is restored. This brightness schedule is independent of the LED operating ON/OFF schedule. Thermal protection has priority over both and can force output to zero.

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
- Columns and Rows (only two user-entered dimension fields); calculated LED count is read-only
- Orientation: Portrait / Landscape
- Separate Clock and Date duration inputs (seconds)
- Schedule mode and start/end times
- Automatic color interval

### Main Dashboard

- Instant manual color picker and quick colors
- Active color mode selector
- Manual brightness slider: 25–100%.
- Optional brightness schedule: enabled toggle, start/end time, and scheduled brightness percentage (25–100%); outside the range, return to the manual Dashboard setting.
- Optional thermal protection: DS18B20 required; 75°C cutoff and recovery at or below 70°C for 30 seconds; sensor fault/stale reading forces LED output off.

- Driver: Adafruit NeoPixel 1.15.6, pinned in PlatformIO. User brightness percentages (25–100%) are mapped to the library's 8-bit 0–255 output range; thermal protection can force output to 0.
- Data GPIO is selected from the existing board GPIO profile and checked against active relay, fan, sensor, OLED, button, and PIR assignments.
- The first supported hardware profile uses three stacked 8×8 modules (8 physical columns × 24 physical rows), Landscape orientation, a 24×8 logical canvas, 5×8 HH:MM digits with a one-second blinking colon, and compact DD/MM/YY on the date page.
- Physical mapping is configurable in Config: starting corner (Top Left/Top Right/Bottom Left/Bottom Right), wiring pattern (Serpentine/Zigzag or Progressive/Straight rows), and Reverse LED Order. Defaults preserve the original Top Left + Serpentine mapping. Landscape applies its display coordinate transform before the physical mapping, so orientation and wiring topology remain independent. This first version supports row-wise wiring; column-wise serpentine routing is not a selectable pattern.
- Dashboard controls update mode, manual RGB color, and manual brightness in RAM immediately; they are intentionally not written to NVS. The saved startup color mode and manual color remain in Config. Brightness schedule and thermal-protection settings are persisted in NVS.

## Configuration, validation and lifecycle

- Persist settings in NVS using the existing configuration JSON mechanism.
- Older stored JSON without LED Clock keys must load safe defaults with LED Clock disabled.
- Validate GPIO conflicts against relays, fan, sensor, OLED, buttons, and PIR.
- Validate dimensions, LED count, page durations, schedule times, brightness, and color values before accepting settings.
- Initialize driver and allocate LED buffer only after enabled config has passed validation. Release resources on disable where supported.
- Avoid repeated dynamic allocation in the render loop.
- Invalid LED configuration must not cause unrelated controller functions to enter unsafe state.

## Acceptance criteria

- Fresh defaults leave LED Clock OFF and allocate no LED buffer.
- Columns, Rows, data GPIO, orientation, starting corner, wiring pattern, and reverse order are configurable without reflashing.
- Clock shows HH/MM/SS; date shows DD/MM/YY.
- Clock and date pages alternate with their independently configured durations.
- Dashboard color changes apply immediately; Manual and Automatic modes work.
- Schedule turns LEDs off outside active hours, including overnight ranges.
- LED Clock and OLED work concurrently with non-conflicting GPIOs.
- Existing relay, fan, sensor, MQTT, iTag, and WebUI behavior remains unchanged.
- CI host-tests matrix dimensions, all four starting corners, serpentine and progressive mapping, whole-chain reversal, Portrait/Landscape mapping coverage, and schedules including midnight crossing. A manual workflow run can execute host-side checks only by setting `build_firmware=false`; normal push and pull-request workflows still build firmware. CI does not replace physical hardware acceptance.
- Hardware requires a separate regulated 5 V supply sized for the actual LED count, common ground with ESP32, and a suitable 3.3 V-to-5 V data level shifter where required by the strip. Do not power a large matrix from the ESP32 board's 5 V pin.
