#include "mqtt.h"
#include <mqtt_client.h>
#include "mqtt_ca.h"
#include <string.h>
#include <strings.h>
#include <algorithm>
#include <esp_heap_caps.h>
#include <atomic>
#include <errno.h>
#include <freertos/FreeRTOS.h>
#include "mqtt_state_queue.h"
#include <esp_err.h>
#include "config.h"
#include "fan.h"
#include "relay.h"

namespace {

// esp-mqtt retries every fixed interval, and each attempt is a full WSS/TLS handshake.
// Those attempts fragment the heap, so the client reconnects on its own schedule:
// 5 s, doubling up to 5 min. The backoff is reset after a successful connection.
constexpr uint32_t MQTT_RETRY_MIN_MS = 5000;
constexpr uint32_t MQTT_RETRY_MAX_MS = 300000;
uint32_t reconnectBackoffMs = MQTT_RETRY_MIN_MS;  // touched only from the MQTT event task
std::atomic<uint32_t> reconnectAtMs{0};
std::atomic<bool> reconnectPending{false};

void scheduleReconnect() {
  reconnectAtMs.store(millis() + reconnectBackoffMs, std::memory_order_release);
  reconnectPending.store(true, std::memory_order_release);
  reconnectBackoffMs = std::min(reconnectBackoffMs * 2, MQTT_RETRY_MAX_MS);
}
esp_mqtt_client_handle_t client = nullptr;
std::atomic<bool> isConnected{false};
String prefix;
constexpr std::size_t PENDING_STATE_COUNT = MAX_RELAYS + FAN_MAX_SPEEDS;
MqttPendingStateQueue<PENDING_STATE_COUNT> pendingStates;
portMUX_TYPE pendingStatesMux = portMUX_INITIALIZER_UNLOCKED;
uint32_t lastPendingRetryMs = 0;
char pendingSensorTemp[16] = {};
char pendingSensorHumidity[16] = {};
bool sensorTempPending = false;
bool sensorHumidityPending = false;
bool hasPublishedRelayState[2][MAX_RELAYS]{};
bool lastPublishedRelayState[2][MAX_RELAYS]{};
uint32_t lastPublishedRelayAtMs[2][MAX_RELAYS]{};
constexpr uint32_t MQTT_SELF_ECHO_WINDOW_MS = 500;

struct PendingSubscription {
  int messageId = -1;
  char topic[128]{};
};
constexpr size_t MAX_PENDING_SUBSCRIPTIONS = MAX_RELAYS * 2 + FAN_MAX_SPEEDS * 2;
PendingSubscription pendingSubscriptions[MAX_PENDING_SUBSCRIPTIONS]{};
std::atomic<uint16_t> expectedSubscriptions{0};
std::atomic<uint16_t> acknowledgedSubscriptions{0};
std::atomic<uint16_t> subscriptionFailures{0};

void resetSubscriptionTracking() {
  for (auto& pending : pendingSubscriptions) {
    pending.messageId = -1;
    pending.topic[0] = '\0';
  }
  expectedSubscriptions.store(0, std::memory_order_release);
  acknowledgedSubscriptions.store(0, std::memory_order_release);
  subscriptionFailures.store(0, std::memory_order_release);
}

void trackSubscription(int messageId, const String& subscribedTopic) {
  for (auto& pending : pendingSubscriptions) {
    if (pending.messageId < 0) {
      pending.messageId = messageId;
      strlcpy(pending.topic, subscribedTopic.c_str(), sizeof(pending.topic));
      expectedSubscriptions.fetch_add(1, std::memory_order_acq_rel);
      return;
    }
  }
  subscriptionFailures.fetch_add(1, std::memory_order_acq_rel);
  Serial.printf("[mqtt] subscription tracking table full: topic=%s id=%d\\n",
                subscribedTopic.c_str(), messageId);
}

void logSubscriptionAck(esp_mqtt_event_handle_t event) {
  char subscribedTopic[128] = "(unmatched)";
  bool matched = false;
  for (auto& pending : pendingSubscriptions) {
    if (pending.messageId == event->msg_id) {
      strlcpy(subscribedTopic, pending.topic, sizeof(subscribedTopic));
      pending.messageId = -1;
      pending.topic[0] = '\0';
      matched = true;
      break;
    }
  }

  bool accepted = matched && event->data != nullptr && event->data_len > 0;
  for (int i = 0; accepted && i < event->data_len; ++i) {
    const uint8_t grant = static_cast<uint8_t>(event->data[i]);
    if (grant > 2U) accepted = false;
  }

  if (accepted) {
    acknowledgedSubscriptions.fetch_add(1, std::memory_order_acq_rel);
  } else {
    subscriptionFailures.fetch_add(1, std::memory_order_acq_rel);
  }

  Serial.printf("[mqtt] SUBACK id=%d topic=%s accepted=%s grants=",
                event->msg_id, subscribedTopic, accepted ? "yes" : "no");
  if (!event->data || event->data_len <= 0) {
    Serial.print("none");
  } else {
    for (int i = 0; i < event->data_len; ++i) {
      Serial.printf("%s0x%02X", i ? "," : "", static_cast<uint8_t>(event->data[i]));
    }
  }
  Serial.println();
}

String topic(const char* suffix) {
  String base = prefix;
  while (base.endsWith("/")) base.remove(base.length() - 1);
  String leaf = suffix;
  while (leaf.startsWith("/")) leaf.remove(0, 1);
  if (base.length() == 0) return leaf;
  if (leaf.length() == 0) return base;
  return base + "/" + leaf;
}

void flushPendingState(std::size_t index) {
  if (!client || !isConnected.load(std::memory_order_acquire)) return;
  while (true) {
    char suffix[16] = {};
    char payload[4] = {};
    std::uint32_t revision = 0;
    portENTER_CRITICAL(&pendingStatesMux);
    const bool ready = pendingStates.beginSend(index, suffix, sizeof(suffix),
                                                payload, sizeof(payload), revision);
    portEXIT_CRITICAL(&pendingStatesMux);
    if (!ready) return;

    const String t = topic(suffix);
    const int messageId = esp_mqtt_client_enqueue(client, t.c_str(), payload, 0, 1, 1, true);
    portENTER_CRITICAL(&pendingStatesMux);
    const bool stillPending = pendingStates.finishSend(index, revision, messageId >= 0);
    if (messageId >= 0 && index < MAX_RELAYS) {
      hasPublishedRelayState[1][index] = hasPublishedRelayState[0][index];
      lastPublishedRelayState[1][index] = lastPublishedRelayState[0][index];
      lastPublishedRelayAtMs[1][index] = lastPublishedRelayAtMs[0][index];
      hasPublishedRelayState[0][index] = true;
      lastPublishedRelayState[0][index] = payload[0] == 'o' && payload[1] == 'n';
      lastPublishedRelayAtMs[0][index] = millis();
    }
    portEXIT_CRITICAL(&pendingStatesMux);

    if (messageId < 0) {
      Serial.printf("[mqtt] state enqueue deferred: topic=%s result=%d\n", t.c_str(), messageId);
      return;
    }
    if (!stillPending) return;
  }
}

void flushPendingStates() {
  for (std::size_t i = 0; i < PENDING_STATE_COUNT; ++i) flushPendingState(i);
}

void flushPendingSensors() {
  if (!client || !isConnected.load(std::memory_order_acquire)) return;
  if (sensorTempPending) {
    const String t = topic("sensor/temp");
    const int messageId = esp_mqtt_client_enqueue(client, t.c_str(), pendingSensorTemp, 0, 0, 1, true);
    if (messageId >= 0) {
      sensorTempPending = false;
    } else {
      Serial.printf("[mqtt] sensor enqueue deferred: topic=%s result=%d\n", t.c_str(), messageId);
    }
  }
  if (sensorHumidityPending) {
    const String t = topic("sensor/humidity");
    const int messageId = esp_mqtt_client_enqueue(client, t.c_str(), pendingSensorHumidity, 0, 0, 1, true);
    if (messageId >= 0) {
      sensorHumidityPending = false;
    } else {
      Serial.printf("[mqtt] sensor enqueue deferred: topic=%s result=%d\n", t.c_str(), messageId);
    }
  }
}

void queueState(std::size_t index, const char* suffix, const char* payload) {
  portENTER_CRITICAL(&pendingStatesMux);
  const bool updated = pendingStates.update(index, suffix, payload);
  portEXIT_CRITICAL(&pendingStatesMux);
  if (updated) flushPendingState(index);
}

void subscribeTopic(const String& name) {
  String t = topic(name.c_str());
  const int messageId = esp_mqtt_client_subscribe(client, t.c_str(), 1);
  if (messageId < 0) {
    subscriptionFailures.fetch_add(1, std::memory_order_acq_rel);
    Serial.printf("[mqtt] subscribe request failed: topic=%s result=%d\\n", t.c_str(), messageId);
    return;
  }
  trackSubscription(messageId, t);
}

// Status and commands share rN/set and fN/set for compatibility. Retained messages are
// ignored, and recently enqueued state publications are suppressed as local echoes. A same-state
// command outside that short echo window is still a manual command and must persist its override.
// Legacy relayN and fanN are still accepted as commands.
void subscribeAll() {
  for (uint8_t i = 0; i < MAX_RELAYS; i++) {
    if (!Relay::isEnabled(i)) continue;
    const String n = String(i + 1);
    subscribeTopic("r" + n + "/set");
    subscribeTopic("relay" + n);
  }
  if (Fan::isEnabled()) {
    for (uint8_t speed = 1; speed <= Fan::maxSpeed(); speed++) {
      const String n = String(speed);
      subscribeTopic("f" + n + "/set");
      subscribeTopic("fan" + n);
    }
  }
}

void publishAllStates() {
  for (uint8_t i = 0; i < MAX_RELAYS; i++) {
    if (Relay::isEnabled(i)) Mqtt::publishRelay(i, Relay::get(i));
  }
  if (Fan::isEnabled()) Mqtt::publishFan(Fan::getSpeed());
}

// Payload parsing: on/1 -> true, off/0 -> false, anything else -> -1
int parseOnOff(const char* p, int len) {
  if (len == 2 && strncasecmp(p, "on", 2) == 0) return 1;
  if (len == 1 && p[0] == '1') return 1;
  if (len == 3 && strncasecmp(p, "off", 3) == 0) return 0;
  if (len == 1 && p[0] == '0') return 0;
  return -1;
}

// Minimum time between two accepted commands for the same output. A command faster than this is
// dropped, so a fast toggle loop from any sender cannot flip a relay or fan many times per second.
constexpr uint32_t COMMAND_MIN_INTERVAL_MS = 500;
uint32_t lastCommandMs[MAX_RELAYS + FAN_MAX_SPEEDS] = {};

bool commandAllowed(size_t slot) {
  const uint32_t now = millis();
  if (lastCommandMs[slot] != 0 && now - lastCommandMs[slot] < COMMAND_MIN_INTERVAL_MS) return false;
  lastCommandMs[slot] = now == 0 ? 1 : now;
  return true;
}

bool isRecentSelfEcho(uint8_t index, bool value) {
  if (index >= MAX_RELAYS) return false;
  const uint32_t now = millis();
  bool echo = false;
  portENTER_CRITICAL(&pendingStatesMux);
  echo = (hasPublishedRelayState[0][index] &&
          lastPublishedRelayState[0][index] == value &&
          now - lastPublishedRelayAtMs[0][index] < MQTT_SELF_ECHO_WINDOW_MS) ||
         (hasPublishedRelayState[1][index] &&
          lastPublishedRelayState[1][index] == value &&
          now - lastPublishedRelayAtMs[1][index] < MQTT_SELF_ECHO_WINDOW_MS);
  portEXIT_CRITICAL(&pendingStatesMux);
  return echo;
}

// rN/set or legacy relayN, N = 1..8
bool isRelayCommand(const String& rest, uint8_t& index) {
  if (rest.length() == 6 && rest.startsWith("r") && rest.endsWith("/set") &&
      rest[1] >= '1' && rest[1] <= '8') {
    index = rest[1] - '1';
    return true;
  }
  if (rest.length() == 6 && rest.startsWith("relay") && rest[5] >= '1' && rest[5] <= '8') {
    index = rest[5] - '1';
    return true;
  }
  return false;
}

// fN/set or legacy fanN, N = 1..3 (speed)
bool isFanCommand(const String& rest, uint8_t& speed) {
  if (rest.length() == 6 && rest.startsWith("f") && rest.endsWith("/set") &&
      rest[1] >= '1' && rest[1] <= '3') {
    speed = rest[1] - '0';
    return true;
  }
  if (rest.length() == 4 && rest.startsWith("fan") && rest[3] >= '1' && rest[3] <= '3') {
    speed = rest[3] - '0';
    return true;
  }
  return false;
}

void handleCommand(const char* t, int tlen, const char* d, int dlen, bool retained) {
  // Never execute broker-retained commands replayed during (re)subscription.
  if (retained) return;
  // MQTT event topic/data buffers are length-delimited, not null-terminated.
  char tb[128];
  if (tlen <= 0 || tlen >= (int)sizeof(tb)) return;
  memcpy(tb, t, tlen);
  tb[tlen] = '\0';

  String root = prefix;
  while (root.endsWith("/")) root.remove(root.length() - 1);
  String sTopic(tb);
  String topicRoot = root.length() ? root + "/" : "";
  if (!sTopic.startsWith(topicRoot)) return;
  String rest = sTopic.substring(topicRoot.length());

  // Bare rN / fN are state topics, not commands. Only rN/set, fN/set and the legacy relayN / fanN count.
  uint8_t index = 0;
  if (isRelayCommand(rest, index)) {
    if (!Relay::isEnabled(index)) return;
    const int value = parseOnOff(d, dlen);
    if (value < 0) return;
    const bool requestedState = value == 1;
    if (isRecentSelfEcho(index, requestedState)) return;
    if (!commandAllowed(index)) {
      Serial.printf("[mqtt] command relay %u ignored: faster than %u ms\n", index + 1, COMMAND_MIN_INTERVAL_MS);
      return;
    }
    Serial.printf("[mqtt] command relay %u -> %s on topic %s\n", index + 1, value ? "ON" : "OFF", tb);
    if (!Relay::requestSet(index, requestedState)) {
      Serial.printf("[mqtt] relay %u command queue full or relay disabled\n", index + 1);
    }
    return;
  }

  uint8_t speed = 0;
  if (isFanCommand(rest, speed)) {
    if (!Fan::isEnabled() || speed > Fan::maxSpeed()) return;
    const int value = parseOnOff(d, dlen);
    if (value < 0) return;
    if (!commandAllowed(MAX_RELAYS + speed - 1)) {
      Serial.printf("[mqtt] command fan %u ignored: faster than %u ms\n", speed, COMMAND_MIN_INTERVAL_MS);
      return;
    }
    const bool queued = value == 1 ? Fan::requestSpeed(speed)
                                   : Fan::requestSpeedIfCurrent(speed, 0);
    if (!queued) Serial.printf("[mqtt] fan %u command queue full or fan disabled\n", speed);
  }
}

void logMqttError(const esp_mqtt_error_codes_t* error) {
  if (!error) {
    Serial.println("[mqtt] error event without error details");
    return;
  }
  Serial.printf("[mqtt] error type=%d", (int)error->error_type);
  if (error->error_type == MQTT_ERROR_TYPE_TCP_TRANSPORT) {
    Serial.printf(" esp_err=%s tls_stack=%d cert_flags=0x%x socket_errno=%d (%s)",
                  esp_err_to_name(error->esp_tls_last_esp_err),
                  error->esp_tls_stack_err,
                  error->esp_tls_cert_verify_flags,
                  error->esp_transport_sock_errno,
                  strerror(error->esp_transport_sock_errno));
  } else if (error->error_type == MQTT_ERROR_TYPE_CONNECTION_REFUSED) {
    Serial.printf(" broker_return_code=%d", (int)error->connect_return_code);
  }
  Serial.println();
}

void eventHandler(void*, esp_event_base_t, int32_t id, void* data) {
  esp_mqtt_event_handle_t e = (esp_mqtt_event_handle_t)data;
  switch (id) {
    case MQTT_EVENT_CONNECTED: {
      resetSubscriptionTracking();
      Serial.printf("[mqtt] connected heap=%u largest=%u\n",
                    (unsigned)heap_caps_get_free_size(MALLOC_CAP_8BIT),
                    (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT));
      isConnected = true;
      reconnectBackoffMs = MQTT_RETRY_MIN_MS;
      reconnectPending.store(false, std::memory_order_release);
      String st = topic("status");
      const int statusId = esp_mqtt_client_enqueue(client, st.c_str(), "online", 0, 1, 1, true);
      if (statusId < 0) Serial.printf("[mqtt] status enqueue failed: result=%d\n", statusId);
      // Publish state before subscribing to the same command topics. This prevents
      // the initial state snapshot from being reflected back as a live command.
      publishAllStates();
      flushPendingStates();
      subscribeAll();
      break;
    }
    case MQTT_EVENT_DISCONNECTED:
      Serial.printf("[mqtt] disconnected; next attempt in %u s, heap=%u largest=%u\n",
                    (unsigned)(reconnectBackoffMs / 1000), (unsigned)ESP.getFreeHeap(),
                    (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT));
      isConnected = false;
      scheduleReconnect();
      break;
    case MQTT_EVENT_ERROR:
      logMqttError(e->error_handle);
      // A failed connect or TLS handshake may be reported only as an error event. Retry
      // from here too, unless a retry is already scheduled.
      if (!isConnected.load(std::memory_order_acquire) &&
          !reconnectPending.load(std::memory_order_acquire)) {
        scheduleReconnect();
      }
      break;
    case MQTT_EVENT_SUBSCRIBED:
      logSubscriptionAck(e);
      break;
    case MQTT_EVENT_DATA:
      handleCommand(e->topic, e->topic_len, e->data, e->data_len, e->retain);
      break;
    default:
      break;
  }
}

String buildUri(const MqttCfg& m) {
  // wss://host:port/path  (scheme chosen in config: "wss" or "ws" or "mqtt" for TCP)
  String scheme = m.scheme;
  String path = m.path;
  if (path.length() == 0) path = "/";
  if (!path.startsWith("/")) path = "/" + path;
  return scheme + "://" + m.host + ":" + String(m.port) + path;
}
}  // namespace

namespace Mqtt {

bool begin() {
  const AppConfig cfg = Config::get();
  if (!cfg.mqtt.enabled) return true;
  if (cfg.mqtt.host[0] == '\0') {
    Serial.println("[mqtt] broker host is empty; MQTT remains inactive");
    return true;
  }
  if (client) return true;

  prefix = cfg.mqtt.topicPrefix;
  String uri = buildUri(cfg.mqtt);

  esp_mqtt_client_config_t mc = {};
  mc.broker.address.uri = uri.c_str();
  // Sizes are explicit: esp-mqtt takes these blocks from the same heap as the WebUI.
  mc.task.stack_size = 6144;   // the TLS handshake runs on this stack; do not lower it
  mc.buffer.size = 1024;       // receive buffer
  mc.buffer.out_size = 512;    // publish buffer; the payloads here are short
  // Verify the broker with the pinned ISRG Root X1. The built-in bundle could not validate
  // the current Let's Encrypt YE1 chain (signature check failed on the bundle entry).
  if (uri.startsWith("wss://") || uri.startsWith("mqtts://")) {
    mc.broker.verification.certificate = kMqttBrokerCaPem;
    mc.broker.verification.certificate_len = sizeof(kMqttBrokerCaPem);
  }
  if (cfg.mqtt.user[0] != '\0') {
    mc.credentials.username = cfg.mqtt.user;
    mc.credentials.authentication.password = cfg.mqtt.pass;
  }
  String willTopic = topic("status");
  mc.session.last_will.topic = willTopic.c_str();
  mc.session.last_will.msg = "offline";
  mc.session.last_will.msg_len = 7;
  mc.session.last_will.qos = 1;
  mc.session.last_will.retain = 1;
  mc.session.keepalive = 30;
  // Reconnects are driven by Mqtt::tick() with backoff; esp-mqtt must not retry on its own.
  mc.network.disable_auto_reconnect = true;

  {
    const time_t epoch = time(nullptr);
    struct tm wall{};
    localtime_r(&epoch, &wall);
    Serial.printf("[time] MQTT start clock %04d-%02d-%02d %02d:%02d:%02d\n",
                  wall.tm_year + 1900, wall.tm_mon + 1, wall.tm_mday,
                  wall.tm_hour, wall.tm_min, wall.tm_sec);
  }
  Serial.printf("[mqtt] starting scheme=%s host=%s port=%u path=%s prefix=%s\n",
                cfg.mqtt.scheme, cfg.mqtt.host, cfg.mqtt.port,
                cfg.mqtt.path, cfg.mqtt.topicPrefix);
  Serial.printf("[mqtt] heap before start=%u largest=%u\n",
                (unsigned)heap_caps_get_free_size(MALLOC_CAP_8BIT),
                (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT));
  client = esp_mqtt_client_init(&mc);
  if (!client) {
    Serial.println("[mqtt] esp_mqtt_client_init failed");
    return false;
  }
  const esp_err_t registerResult = esp_mqtt_client_register_event(
      client, (esp_mqtt_event_id_t)ESP_EVENT_ANY_ID, eventHandler, nullptr);
  if (registerResult != ESP_OK) {
    Serial.printf("[mqtt] event registration failed: %s\n", esp_err_to_name(registerResult));
    esp_mqtt_client_destroy(client);
    client = nullptr;
    return false;
  }
  const esp_err_t startResult = esp_mqtt_client_start(client);
  if (startResult != ESP_OK) {
    Serial.printf("[mqtt] client start failed: %s\n", esp_err_to_name(startResult));
    esp_mqtt_client_destroy(client);
    client = nullptr;
    return false;
  }
  return true;
}

void stop() {
  if (client) {
    esp_mqtt_client_stop(client);
    esp_mqtt_client_destroy(client);
    client = nullptr;
  }
  isConnected = false;
}

bool connected() { return isConnected.load(std::memory_order_acquire); }
bool subscriptionsReady() {
  return isConnected.load(std::memory_order_acquire) &&
         expectedSubscriptions.load(std::memory_order_acquire) ==
             acknowledgedSubscriptions.load(std::memory_order_acquire) &&
         subscriptionFailures.load(std::memory_order_acquire) == 0;
}
uint16_t subscriptionsExpected() { return expectedSubscriptions.load(std::memory_order_acquire); }
uint16_t subscriptionsAcknowledged() { return acknowledgedSubscriptions.load(std::memory_order_acquire); }
uint16_t subscriptionFailureCount() { return subscriptionFailures.load(std::memory_order_acquire); }

void publishRelay(uint8_t index, bool on) {
  if (index >= MAX_RELAYS) return;
  // Status and commands share rN/set: the firmware publishes the retained state here, and the
  // app reads and writes the same topic. Retained and unchanged messages are ignored on receive.
  char suffix[16];
  snprintf(suffix, sizeof(suffix), "r%u/set", index + 1);
  queueState(index, suffix, on ? "on" : "off");
}

void publishFan(uint8_t speed) {
  const uint8_t maximum = Fan::maxSpeed();
  for (uint8_t index = 1; index <= maximum && index <= FAN_MAX_SPEEDS; ++index) {
    char suffix[16];
    snprintf(suffix, sizeof(suffix), "f%u/set", index);
    queueState(MAX_RELAYS + index - 1, suffix, speed == index ? "on" : "off");
  }
}

void tick() {
  if (client && reconnectPending.load(std::memory_order_acquire) &&
      static_cast<int32_t>(millis() - reconnectAtMs.load(std::memory_order_acquire)) >= 0) {
    reconnectPending.store(false, std::memory_order_release);
    Serial.printf("[mqtt] reconnecting heap=%u largest=%u\n", (unsigned)ESP.getFreeHeap(),
                  (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT));
    esp_mqtt_client_reconnect(client);
  }
  if (!client || !isConnected.load(std::memory_order_acquire)) return;
  const uint32_t now = millis();
  if (now - lastPendingRetryMs < 1000) return;
  lastPendingRetryMs = now;
  flushPendingStates();
  flushPendingSensors();
}

void publishSensor(float tempC, float humidity, bool hasHumidity) {
  snprintf(pendingSensorTemp, sizeof(pendingSensorTemp), "%.1f", tempC);
  sensorTempPending = true;
  if (hasHumidity) {
    snprintf(pendingSensorHumidity, sizeof(pendingSensorHumidity), "%.1f", humidity);
    sensorHumidityPending = true;
  }
  flushPendingSensors();
}

}  // namespace Mqtt
