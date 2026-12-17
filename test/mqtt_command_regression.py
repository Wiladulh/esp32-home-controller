"""Checks that MQTT commands and state use different topics, and that commands are rate-limited."""
from pathlib import Path

root = Path(__file__).resolve().parents[1]
src = (root / "src" / "mqtt.cpp").read_text(encoding="utf-8")

sub = src.split("void subscribeAll() {", 1)[1].split("\n}\n", 1)[0]
assert 'subscribeTopic("r" + n + "/set");' in sub, "relay commands must use rN/set"
assert 'subscribeTopic("f" + n + "/set");' in sub, "fan commands must use fN/set"
assert 'subscribeTopic("r" + n);' not in sub, "bare rN is a state topic and must not be subscribed"
assert 'subscribeTopic("f" + n);' not in sub, "bare fN is a state topic and must not be subscribed"

assert "constexpr uint32_t COMMAND_MIN_INTERVAL_MS = 500;" in src, "command debounce interval missing"
assert "bool commandAllowed(size_t slot)" in src, "command debounce helper missing"
assert "if (!commandAllowed(index)) {" in src, "relay commands must pass the debounce"
assert "if (!commandAllowed(MAX_RELAYS + speed - 1)) {" in src, "fan commands must pass the debounce"

print("PASS MQTT command topics are separate from state, and commands are rate-limited")
