"""Checks MQTT state/command topics, ignored retained commands, and command rate limiting."""
from pathlib import Path

root = Path(__file__).resolve().parents[1]
src = (root / "src" / "mqtt.cpp").read_text(encoding="utf-8")

sub = src.split("void subscribeAll() {", 1)[1].split("\n}\n", 1)[0]
assert 'subscribeTopic("r" + n + "/set");' in sub, "relay commands must use rN/set"
assert 'subscribeTopic("f" + n + "/set");' in sub, "fan commands must use fN/set"
assert 'subscribeTopic("r" + n);' not in sub, "bare rN is no longer used and must not be subscribed"
assert 'subscribeTopic("f" + n);' not in sub, "bare fN is no longer used and must not be subscribed"

assert 'snprintf(suffix, sizeof(suffix), "r%u/set", index + 1);' in src, "relay state must publish on rN/set"
assert 'snprintf(suffix, sizeof(suffix), "f%u/set", index);' in src, "fan state must publish on fN/set"
assert "  if (retained) return;" in src, "retained messages must never execute as commands"
state_header = (root / "src" / "mqtt_state_queue.h").read_text(encoding="utf-8")
assert "char suffix[16] = {};" in state_header, "state queue suffix must fit rN/set"

assert "constexpr uint32_t COMMAND_MIN_INTERVAL_MS = 500;" in src, "command debounce interval missing"
assert "bool commandAllowed(size_t slot)" in src, "command debounce helper missing"
assert "if (!commandAllowed(index)) {" in src, "relay commands must pass the debounce"
assert "isRecentSelfEcho(index, requestedState)" in src, "recent self-published state echoes must be ignored"
assert "MQTT_SELF_ECHO_WINDOW_MS = 500" in src, "self-echo suppression window must remain bounded"
assert "Relay::set(index, requestedState);" in src, "same-state MQTT commands must reach Relay::set and record manual override"
assert "if (value < 0) return;" in src, "invalid relay payloads must be rejected before state handling"
assert "if (!commandAllowed(MAX_RELAYS + speed - 1)) {" in src, "fan commands must pass the debounce"

print("PASS MQTT retained/self echoes are ignored; same-state manual commands persist; commands are rate-limited")
