# Dual-Core Readiness

## Current execution model

The Arduino `loop()` remains the single owner of control-plane work. AsyncTCP is pinned to Core 1 with `CONFIG_ASYNC_TCP_RUNNING_CORE=1`, so Core 1 already hosts both the Arduino loop and AsyncTCP service task. Wi-Fi/network system tasks also need CPU time; do not displace them with an application task at an aggressive priority.

The sensor acquisition task is now pinned to Core 0 at priority 1 with a 6144-byte stack and a 10 ms cooperative period. The main loop stays on Core 1 as configured for Arduino/AsyncTCP. These are conservative initial settings, not proven optimal values; validate stack high-water mark, execution time, watchdog behavior, and Wi-Fi stability on the physical board.

## Active task ownership

### Core 1 — control and service loop

Keep these operations in the existing loop initially:

- Relay and fan state transitions and GPIO writes.
- Presence/PIR and schedule arbitration.
- MQTT client servicing and outbound publication.
- WebUI configuration jobs.
- OLED and WS2812B rendering (Smooth Gradient is throttled to 25 frames/s).
- Local buzzer alarm scheduling and buzzer GPIO output.
- NVS configuration writes.

The loop remains the sole application owner for relay/fan GPIO and display peripherals. Do not move NVS writes into a new task.

### Core 0 — sensor acquisition task

The first candidate for a dedicated task is `Sensor::tick()`. It owns the DHT/DS18B20/NTC driver instances and sensor scheduling. It must not call MQTT, WebUI, relay, fan, display, or NVS APIs directly.

The task is pinned to Core 0 at priority 1, below Wi-Fi/network system work. It starts only when the telemetry queue exists and safe mode is inactive. Initial stack is 6144 bytes; the task yields every 10 ms. Core 0 is not idle: Wi-Fi and network system tasks use CPU time there.

## Cross-task boundary already established

- A one-element FreeRTOS queue is created for room-sensor telemetry.
- `Sensor::onReading()` overwrites the mailbox with the newest temperature/humidity sample.
- The loop drains the mailbox and calls `Mqtt::publishSensor()`.
- This is a bounded latest-value-wins handoff; a slow MQTT consumer cannot create an unbounded sensor backlog.
- If queue allocation fails, the current same-task direct callback remains as a compatibility fallback. A future sensor task must not be started unless the mailbox exists.

The Sensor module already protects shared reading state with its mutex. Its public reading getters take that mutex, so WebUI, TemperatureFan, and LED consumers can read while the sensor task owns acquisition. Driver objects and sensor tick scheduling state must remain exclusively owned by one task.

## Runtime measurements

The loop records average and maximum execution time for its modules, including the local alarm scheduler. The WebUI status endpoint reports server-side JSON build time, and the browser displays status/config round-trip timings. The sensor task has separate average/maximum `Sensor::tick()` timing, its core ID, and its stack high-water mark; the loop and AsyncTCP stack high-water marks are also retained.

Collect measurements on the physical board with normal Wi-Fi/MQTT traffic, WebUI polling/configuration saves, active sensor reads, and installed displays enabled. Use those results to choose task stack size, priority, and core affinity. The current diagnostics do not report per-core idle percentage or full CPU utilization.

## Runtime validation requirements

1. Confirm exactly one execution context calls `Sensor::tick()`; the loop fallback is active only when task creation fails.
2. Confirm the telemetry queue exists before task creation; queue-allocation failure keeps sensor acquisition on the loop.
3. Keep sensor driver instances and scheduling state exclusively owned by the Core 0 task.
4. Keep MQTT publication in the loop through the queue consumer.
5. Keep relay/fan GPIO, displays, and NVS writes in the loop.
6. Measure stack high-water mark and task runtime under worst-case Wi-Fi/TLS and sensor load.
7. Confirm watchdog behavior, stale sensor handling, queue overwrite semantics, alarm timing/output, and Wi-Fi stability on hardware before treating the migration as validated.

## Command and output ownership

- AsyncWebServer and MQTT event callbacks do not call direct relay/fan setters. They validate and enqueue requests using zero-wait FreeRTOS queue sends.
- Relay commands use a 16-entry FIFO; the loop drains at most 8 per iteration. Fan commands use an 8-entry FIFO; the loop drains at most 4 per iteration.
- Queue-full or disabled-output requests are rejected instead of blocking network callbacks or writing GPIO from those tasks.
- `Relay::tick()` and `Fan::tick()` are the only runtime consumers of those queues. Direct setters remain loop-only for scheduler, temperature automation, buttons, and iTag click handling.
- The loop owns relay/fan GPIO, alarm GPIO/LEDC, display rendering, and NVS writes. MQTT publication callbacks are triggered after loop-owned state changes.
- Queue capacity is bounded by design; bursts beyond capacity can be rejected and must be retried by the caller. There is no unbounded command backlog.

## Explicit limits

- Only sensor acquisition is moved to Core 0. Async network callbacks remain on their library-managed tasks, but they enqueue commands; relay/fan/alarm GPIO, display rendering, and NVS writes are owned by the loop/Core 1 path.
- Core 0 is shared with Wi-Fi/network system work; no claim of per-core CPU utilization or worst-case latency is made from host CI.
- The buzzer stop request is atomic, but physical GPIO/LEDC changes are executed by the loop task only.
- No wireless audio, phone-triggered alarm, or remote phone alarm integration is included.
