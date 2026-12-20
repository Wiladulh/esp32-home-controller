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
- The clock is always drawn in Landscape (24 x 8). There is no orientation selector; corner and wiring settings still map the panels.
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

## Clock layout

The matrix is fixed at 8 columns x 24 rows (three 8x8 panels, 192 LEDs), drawn in landscape as a 24 x 8 display. Columns and Rows are not user-editable.

The display shows HH:MM in 5x7 digits across the full width:
- H1 at columns 0-4, H2 at 6-10, colon at column 11, M1 at 13-17, M2 at 19-23. Column 12 is blank.
- The colon is two dots at rows 2 and 4. It is always red and blinks once per second (on for even seconds).
- Digits occupy rows 0-6; row 7 is blank.
- Hours use 24-hour local time from the NTP clock (WIB, UTC+7).

With 5x7 digits, 24 columns leave no room for a blank column on both sides of the colon, so the colon touches H2 on its left. Moving the colon to column 12 is a one-constant change (`BIG_COLON_X`).

The date is not shown. Corner and wiring settings still apply, so the panels can be mounted rotated or upside down.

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
- Fixed 8 x 24 matrix (three 8x8 panels); the LED count is shown as read-only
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
- Digits use 5×7 glyphs and a 2-dot colon, as described under Clock layout.
- Digit style is selectable in Config (Digit style): Standar 5×7, Tebal 5×7 (bold), Membulat 5×7 (rounded corners), Titik-titik 5×7 (dotted), 7-segmen, and Kecil 3×5. The colon position and color do not change. Changing the style needs a restart, like the other LED Config fields.
- Physical mapping is configurable in Config: starting corner (Top Left/Top Right/Bottom Left/Bottom Right), wiring pattern (Serpentine/Zigzag or Progressive/Straight rows), and Reverse LED Order. Defaults preserve the original Top Left + Serpentine mapping. Landscape applies its display coordinate transform before the physical mapping, so orientation and wiring topology remain independent. This first version supports row-wise wiring; column-wise serpentine routing is not a selectable pattern.
- Dashboard controls update mode, color, and manual brightness immediately. They are saved to NVS 10 seconds after the last change, without a restart. The Config page still holds the startup values. Brightness schedule and thermal-protection settings are persisted in NVS.
- Automatic mode cycles one palette for both lines. The date uses the palette entry half a cycle away from the time, so the two colors never match at the same moment.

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
- Data GPIO, starting corner, wiring pattern, and reverse order are configurable without reflashing. Columns and Rows are fixed.
- Clock shows HH:MM with a blinking red colon.
- Clock and date pages alternate with their independently configured durations.
- Dashboard color changes apply immediately; Manual and Automatic modes work.
- Schedule turns LEDs off outside active hours, including overnight ranges.
- LED Clock and OLED work concurrently with non-conflicting GPIOs.
- Existing relay, fan, sensor, MQTT, iTag, and WebUI behavior remains unchanged.
- CI host-tests matrix dimensions, all four starting corners, serpentine and progressive mapping, whole-chain reversal, landscape mapping coverage, and schedules including midnight crossing. A manual workflow run can execute host-side checks only by setting `build_firmware=false`; normal push and pull-request workflows still build firmware. CI does not replace physical hardware acceptance.
- Hardware requires a separate regulated 5 V supply sized for the actual LED count, common ground with ESP32, and a suitable 3.3 V-to-5 V data level shifter where required by the strip. Do not power a large matrix from the ESP32 board's 5 V pin.
