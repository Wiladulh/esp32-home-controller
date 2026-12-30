from pathlib import Path

root = Path(__file__).resolve().parents[1]
alarm = (root / "src" / "alarm.cpp").read_text(encoding="utf-8")
alarm_header = (root / "src" / "alarm.h").read_text(encoding="utf-8")
alarm_logic = (root / "src" / "alarm_logic.h").read_text(encoding="utf-8")
config = (root / "src" / "config.cpp").read_text(encoding="utf-8")
config_header = (root / "src" / "config.h").read_text(encoding="utf-8")
gpio = (root / "src" / "gpio_map.cpp").read_text(encoding="utf-8")
main = (root / "src" / "main.cpp").read_text(encoding="utf-8")
web = (root / "src" / "web.cpp").read_text(encoding="utf-8")
html = (root / "data" / "index.html").read_text(encoding="utf-8")
led = (root / "src" / "led_clock.cpp").read_text(encoding="utf-8")
led_header = (root / "src" / "led_clock.h").read_text(encoding="utf-8")
gradient_logic = (root / "src" / "led_gradient_logic.h").read_text(encoding="utf-8")
relay = (root / "src" / "relay.cpp").read_text(encoding="utf-8")
validation = (root / "src" / "config_validation_logic.h").read_text(encoding="utf-8")

assert "if (epoch < MIN_VALID_EPOCH) return;" in alarm
assert "AlarmLogic::matchesMinute" in alarm and "AlarmLogic::shouldTriggerToday" in alarm
assert "saveLastTriggeredDay(today)" in alarm and "startAlarm(nowMs)" in alarm
assert "ledcAttach(gpio, toneHz, 10)" in alarm and "ledcWriteTone(gpio" in alarm
assert "digitalWrite(gpio, (on == activeHigh)" in alarm
assert "void stop()" in alarm_header and "bool active()" in alarm_header
assert "alarmstate" in alarm and "lastday" in alarm
assert "Local alarm" in gpio and "cfg.alarm.gpio" in gpio
assert "Alarm::begin();" in main and "Alarm::tick();" in main
assert 'server.on("/api/alarm/stop", HTTP_POST' in web
assert 'alarm["active"]' in web
assert "alarmStopBtn" in html and "alarmTime" in html and "alarmGpio" in html
assert "if neither RTC nor NTP provides valid time, the alarm remains inactive" in html
assert "struct AlarmCfg" in config_header and "AlarmCfg alarm" in config_header
assert 'alarm["daysMask"]' in config and 'out.alarm.daysMask' in config
assert 'alarm["pattern"]' in config and "AlarmPattern" in config_header
assert "AlarmLogic::phaseDurationMs(pattern, phaseOn)" in alarm
assert "alarmPattern" in html
assert "Retro 8-bit game melody (passive buzzer)" in html
assert "retro 8-bit melody requires a passive buzzer" in config
assert "alarmPattern" in html and "num(\"alarmPattern\") === 3" in html
assert "AlarmPattern::Retro8Bit" in alarm and "driveTone" in alarm
assert "RETRO_MELODY_COUNT" in alarm_logic and "retroMelodyNote" in alarm_logic
assert "Original retro-game fanfare" in alarm_logic
assert 'checkInt(doc["alarm"]["pattern"], 0, 3' in config
assert 'checkInt(doc["sensor"]["ntcNominalOhms"]' in config
assert "validNtcParameters" in config and "validLandscapeMatrix" in config
assert "validAlarmPattern(alarmPattern, buzzerType)" in config
assert "validAlarmPattern" in validation
assert "ConfigJobState::Succeeded && configJob.restartNeeded" in web
assert "MQTT_EVENT_SUBSCRIBED" in (root / "src" / "mqtt.cpp").read_text(encoding="utf-8")
assert "bool matched = false;" in (root / "src" / "mqtt.cpp").read_text(encoding="utf-8")
assert "SUBACK id=%d topic=%s accepted=%s" in (root / "src" / "mqtt.cpp").read_text(encoding="utf-8")
assert "mqttSubscriptionsReady" in web and "Online (subscribe failed)" in html
assert "restartRequired" in web and "result.restartRequired === true" in html
assert "columns >= 8" in validation and "rows >= 22" in validation
assert 'id="ledOrientation"' in html and 'id="ledStartCorner"' not in html
assert 'option value="0">Vertical (Portrait)</option>' in html
assert 'option value="1">Horizontal (Landscape)</option>' in html
assert 'orientation: num("ledOrientation")' in html and "startCorner: 0" in html
assert "First panel (panel 1)" not in html and "Third panel (panel 3)" not in html
assert "LedClockLogic::portraitLayout(activeCfg.rows)" in led
assert "Save configuration" in html and "Some settings require a restart" in html
assert 'select id="alarmGpio" data-pin data-owner="alarmEn"' in html
assert "Local alarm buzzer" in gpio and 'claim(used, cfg.alarm.gpio' in gpio
assert "const pinSels = Array.from(document.querySelectorAll(\"select[data-pin]\"))" in html
assert "opt.disabled = !((selIsPir && isPirOnly(others))" in html
assert "SmoothGradient = 2" in config_header
assert "LedGradientLogic::hueAt" in led and ">= 40U" in led
assert "smoothGradientSpeed" in config and "hasGradientSpeed" in led
assert "ledDashGradientSpeed" in html and "ledGradientSpeed" in html
assert "cycleDurationMs" in gradient_logic
assert 'd["statusBuildUs"]' in web and "micros() - statusStartedAtUs" in web
assert 'performance.now()' in html and 'id="webUiPerf"' in html
assert 'getEntriesByType("navigation")' in html and "nav.transferSize" in html
assert 'Cache-Control", "no-store, no-cache, must-revalidate, max-age=0"' in web and 'Content-Encoding", "gzip"' in web
cutoff = relay.split("const bool clearAtDailyCutoff", 1)[1].split("if (restoreCallback)", 1)[0]
assert "stateWritePending = true;" in cutoff
assert "clearPersistedRelayState()" not in cutoff, "cutoff must not delete old NVS before writing the replacement snapshot"
assert "fonts.googleapis.com" not in html and "fonts.gstatic.com" not in html

print("PASS local alarm, smooth gradient, relay cutoff persistence, and WebUI integration guards")
