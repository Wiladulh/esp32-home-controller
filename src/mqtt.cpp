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
    char suffix[4] = {};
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
  if (messageId < 0) Serial.printf("[mqtt] subscribe failed: topic=%s result=%d\n", t.c_str(), messageId);
}

void subscribeAll() {
  for (uint8_t i = 0; i < MAX_RELAYS; i++) {
    if (!Relay::isEnabled(i)) continue;
    const String n = String(i + 1);
    subscribeTopic("r" + n);
    subscribeTopic("relay" + n);
  }
  if (Fan::isEnabled()) {
    for (uint8_t speed = 1; speed <= Fan::maxSpeed(); speed++) {
      const String n = String(speed);
      subscribeTopic("f" + n);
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

  const bool relayTopic = rest.length() == 2 && rest[0] == 'r' &&
                          rest[1] >= '1' && rest[1] <= '8';
  const bool legacyRelayTopic = rest.length() == 6 && rest.startsWith("relay") &&
                                rest[5] >= '1' && rest[5] <= '8';
  if (relayTopic || legacyRelayTopic) {
    const uint8_t index = (relayTopic ? rest[1] : rest[5]) - '1';
    if (!Relay::isEnabled(index)) return;
    const int value = parseOnOff(d, dlen);
    if (value >= 0 && Relay::get(index) != (value == 1)) {
      Serial.printf("[mqtt] command relay %u -> %s on topic %s\n",
                    index + 1, value ? "ON" : "OFF", tb);
      Relay::set(index, value == 1);
    }
    return;
  }

  const bool fanTopic = rest.length() == 2 && rest[0] == 'f' &&
                        rest[1] >= '1' && rest[1] <= '3';
  const bool legacyFanTopic = rest.length() == 4 && rest.startsWith("fan") &&
                              rest[3] >= '1' && rest[3] <= '3';
  if (fanTopic || legacyFanTopic) {
    const uint8_t speed = (fanTopic ? rest[1] : rest[3]) - '0';
    if (!Fan::isEnabled() || speed > Fan::maxSpeed()) return;
    const int value = parseOnOff(d, dlen);
    if (value == 1 && Fan::getCommandedSpeed() != speed) Fan::setSpeed(speed);
    else if (value == 0 && Fan::getCommandedSpeed() == speed) Fan::setSpeedIfCurrent(speed, 0);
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

void publishRelay(uint8_t index, bool on) {
  if (index >= MAX_RELAYS) return;
  char suffix[4];
  snprintf(suffix, sizeof(suffix), "r%u", index + 1);
  queueState(index, suffix, on ? "on" : "off");
}

void publishFan(uint8_t speed) {
  const uint8_t maximum = Fan::maxSpeed();
  for (uint8_t index = 1; index <= maximum && index <= FAN_MAX_SPEEDS; ++index) {
    char suffix[4];
    snprintf(suffix, sizeof(suffix), "f%u", index);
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
