# DS3231 RTC and secondary Wi-Fi

## Time source

- The DS3231 is optional and enabled in Config > Displays.
- If OLED is enabled, both devices use the OLED-configured SDA/SCL pins on the same global `Wire` bus.
- If OLED is disabled, the RTC uses the SDA/SCL pins configured in the RTC section (defaults: GPIO21/GPIO22).
- RTC time is stored/read as UTC. The ESP32 applies `WIB-7` for local schedule/alarm/display calculations.
- At boot, a DS3231 date is accepted only when its oscillator-stop flag is clear and the year is 2023–2099.
- NTP is the fallback when the RTC is absent, invalid, or has lost power. Successful NTP synchronization writes UTC back to the RTC.
- An unavailable RTC must not prevent relay, fan, MQTT, WebUI, or alarm subsystem initialization. The alarm runs whenever the system clock is valid, whether it came from RTC or NTP.

Use a 3.3 V-compatible I2C connection. Do not allow a breakout's SDA/SCL pull-ups to drive ESP32 pins to 5 V. Keep common ground and suitable I2C pull-ups.

## Wi-Fi priority

1. Try the primary SSID.
2. If it does not connect within 30 seconds, cancel that attempt and try the backup SSID.
3. If both fail, expose the setup AP on the same channel as the last working network (or the configured network, found by a short scan) and retry the primary (or the only configured network) every 60 seconds.
4. When connected to the backup, perform a filtered asynchronous scan for the primary every 60 seconds. If found, switch back to the primary.
5. No blocking `WiFiMulti.run()` call is used in the main loop. AP fallback remains available while station retries continue.

The WebUI never returns either Wi-Fi password. Blank password fields preserve saved values; explicit clear controls erase them. Clearing the backup SSID also clears its saved password. Credentials are not logged or compiled into build-time macros.

## Validation still required

CI can verify compilation, configuration parsing guards and integration regressions. Hardware testing is still required for DS3231 battery retention, RTC/NTP correction, alarm operation without Wi-Fi, primary-to-backup failover, primary restoration, and setup AP recovery.
