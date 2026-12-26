# Dual-Core Readiness

## Current execution model

The Arduino `loop()` remains the single owner of control-plane work. The project pins AsyncTCP to Core 1 with `CONFIG_ASYNC_TCP_RUNNING_CORE=1`; therefore Core 1 already hosts both the Arduino loop and the AsyncTCP service task. Wi-Fi/lwIP system tasks must not be displaced by an application task with an aggressive priority.

No application task is created by this preparation change. The goal is to establish safe data ownership and collect timing evidence before creating a second task.

## Proposed ownership

### Core 1 — control and service loop

Keep these operations in the existing loop initially:

- Relay and fan state transitions and GPIO writes.
- Presence/PIR and schedule arbitration.
- MQTT client servicing and outbound publication.
- WebUI service callbacks and configuration jobs.
- OLED and WS2812B rendering.
- NVS configuration writes.

The loop remains the sole application owner for relay/fan GPIO and display peripherals. Do not move NVS writes into a new task.

### Candidate background task — sensor acquisition

The first candidate for a dedicated task is `Sensor::tick()`. It owns the DHT/DS18B20/NTC driver instances and sensor scheduling. It must not call MQTT, WebUI, relay, fan, display, or NVS APIs directly.

The candidate may be pinned to Core 0 at a priority below networking/system work, but the exact core/priority/stack must be finalized from device measurements. Core 0 is not idle: Wi-Fi and network system tasks use CPU time there.

## Cross-task boundary already established

- A one-element FreeRTOS queue is created for room-sensor telemetry.
- `Sensor::onReading()` overwrites the mailbox with the newest temperature/humidity sample.
- The loop drains the mailbox and calls `Mqtt::publishSensor()`.
- This is a bounded latest-value-wins handoff; a slow MQTT consumer cannot create an unbounded sensor backlog.
- If queue allocation fails, the current same-task direct callback remains as a compatibility fallback. A future sensor task must not be started unless the mailbox exists.

The Sensor module already protects shared reading state with its mutex. Its public getters (`isFresh()`, `lastTemp()`, `lastHumidity()`, `hasHumidity()`, and LED thermal getters) take that mutex, so WebUI, TemperatureFan, and LED consumers can read snapshots while the sensor task owns acquisition. Driver objects and the sensor tick scheduler must remain exclusively owned by one task.

## Runtime measurements

The loop now records average and maximum execution time for each module `tick()`, plus the loop task's core ID and stack high-water mark. The AsyncTCP stack high-water mark is also retained.

Collect measurements on the physical board with:
- normal Wi-Fi and MQTT traffic;
- WebUI dashboard polling and configuration saves;
- active sensor reads, including NTC if configured;
- OLED/WS2812B enabled if installed;
- relay/fan state changes.

Use those results to select task stack size, priority, and core affinity. The measurements do not yet report per-core idle percentage or full CPU utilization.

## Conditions before creating the task

1. Verify the telemetry queue is allocated; otherwise keep the current loop-only sensor path.
2. Create exactly one sensor acquisition task; never call `Sensor::tick()` from both task contexts.
3. Keep all sensor driver instances and scheduling state owned by that task.
4. Keep MQTT publication in the loop through the queue consumer.
5. Keep relay/fan GPIO, displays, and NVS writes in the loop.
6. Measure stack high-water mark and task runtime under worst-case Wi-Fi/TLS and sensor load.
7. Test watchdog behavior, stale sensor handling, and queue overwrite semantics on hardware before enabling the task by default.
