#include "web.h"
#include <ESPAsyncWebServer.h>
#include <LittleFS.h>
#include <ArduinoJson.h>
#include <esp_heap_caps.h>
#include <esp_system.h>
#include <atomic>
#include <algorithm>
#include <cstring>
#include <new>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include "config.h"
#include "gpio_map.h"
#include "relay.h"
#include "fan.h"
#include "sensor.h"
#include "temperature_fan.h"
#include "presence.h"
#include "itag.h"
#include "mqtt.h"
#include "led_clock.h"
#include "ota.h"
#include "alarm.h"

namespace {
AsyncWebServer server(80);

constexpr uint32_t SESSION_IDLE_MS = 5UL * 60UL * 1000UL;
constexpr uint8_t MAX_FAILS = 5;
constexpr uint32_t LOCKOUT_MS = 5UL * 60UL * 1000UL;
constexpr size_t MAX_BODY = 4096;
constexpr const char* DEFAULT_PIN = "123456";

struct Session {
  String token;
  uint32_t lastMs = 0;
};
Session session;
SemaphoreHandle_t authMutex = nullptr;

uint8_t failCount = 0;
uint32_t lockoutUntilMs = 0;

uint32_t restartAt = 0;
bool restartPending = false;
SemaphoreHandle_t restartMutex = nullptr;

String randomToken() {
  char out[33];
  for (int i = 0; i < 4; i++) {
    snprintf(out + i * 8, 9, "%08lx", (unsigned long)esp_random());
  }
  return String(out);
}

// Only the config (PIN-protected) endpoints check the session.
bool sessionValid(AsyncWebServerRequest* req) {
  if (!authMutex || !req->hasHeader("Authorization")) return false;
  String header = req->header("Authorization");
  if (!header.startsWith("Bearer ")) return false;
  const String supplied = header.substring(7);

  // The token is compared under the mutex (login rewrites it) and without an early exit.
  xSemaphoreTake(authMutex, portMAX_DELAY);
  uint8_t difference = session.token.length() == supplied.length() ? 0 : 1;
  const size_t length = std::min(supplied.length(), session.token.length());
  for (size_t i = 0; i < length; ++i) {
    difference |= static_cast<uint8_t>(supplied[i] ^ session.token[i]);
  }
  bool valid = session.token.length() > 0 && difference == 0;
  if (valid && millis() - session.lastMs > SESSION_IDLE_MS) {
    session.token = "";
    valid = false;
  }
  if (valid) session.lastMs = millis();
  xSemaphoreGive(authMutex);
  return valid;
}

void sendJson(AsyncWebServerRequest* req, int code, const String& body) {
  req->send(code, "application/json", body);
}

void sendError(AsyncWebServerRequest* req, int code, const char* msg) {
  JsonDocument d;
  d["error"] = msg;
  String out;
  serializeJson(d, out);
  sendJson(req, code, out);
}

#define REQUIRE_AUTH(req)                                  \
  do {                                                     \
    if (!sessionValid(req)) {                              \
      sendError(req, 401, "unauthorized");                 \
      return;                                              \
    }                                                      \
  } while (0)

// Each request owns its body buffer. A small concurrency cap bounds heap use.
struct RequestBody {
  char data[MAX_BODY + 1]{};
  size_t length = 0;
  bool tooLarge = false;
  uint32_t ticket = 0;  // identifies the current owner; stale releases are ignored
};

// Body buffers live in static storage, not on the heap. A 4 KB heap allocation per
// request failed once the WSS/TLS connection had fragmented the heap, and the
// device then answered 503 "request body capacity unavailable".
constexpr uint8_t MAX_ACTIVE_BODIES = 2;
RequestBody bodyPool[MAX_ACTIVE_BODIES];
std::atomic<bool> bodyInUse[MAX_ACTIVE_BODIES]{};

std::atomic<uint32_t> nextBodyTicket{1};

RequestBody* acquireRequestBody() {
  for (uint8_t i = 0; i < MAX_ACTIVE_BODIES; i++) {
    bool expected = false;
    if (bodyInUse[i].compare_exchange_strong(expected, true, std::memory_order_acq_rel)) {
      bodyPool[i].data[0] = '\0';
      bodyPool[i].length = 0;
      bodyPool[i].tooLarge = false;
      bodyPool[i].ticket = nextBodyTicket.fetch_add(1, std::memory_order_relaxed);
      return &bodyPool[i];
    }
  }
  return nullptr;
}

// Releases a slot only if `ticket` still owns it. A late disconnect callback for an
// earlier request therefore cannot free a slot that another request now holds.
void releaseBodySlot(RequestBody* body, uint32_t ticket) {
  if (!body) return;
  for (uint8_t i = 0; i < MAX_ACTIVE_BODIES; i++) {
    if (&bodyPool[i] == body) {
      if (bodyPool[i].ticket == ticket) {
        bodyPool[i].ticket = 0;
        bodyInUse[i].store(false, std::memory_order_release);
      }
      return;
    }
  }
}

SemaphoreHandle_t bodyMutex = nullptr;

RequestBody* requestBody(AsyncWebServerRequest* req) {
  return static_cast<RequestBody*>(req->_tempObject);
}

RequestBody* takeRequestBody(AsyncWebServerRequest* req) {
  if (!bodyMutex) return nullptr;
  xSemaphoreTake(bodyMutex, portMAX_DELAY);
  auto* body = requestBody(req);
  req->_tempObject = nullptr;
  xSemaphoreGive(bodyMutex);
  return body;
}

struct RequestBodyGuard {
  RequestBody* body;
  uint32_t ticket;
  explicit RequestBodyGuard(RequestBody* b) : body(b), ticket(b ? b->ticket : 0) {}
  ~RequestBodyGuard() { releaseBodySlot(body, ticket); }
  RequestBodyGuard(const RequestBodyGuard&) = delete;
  RequestBodyGuard& operator=(const RequestBodyGuard&) = delete;
};

enum class ConfigJobState : uint8_t { Idle, Queued, Processing, Succeeded, Failed };
enum class ConfigJobType : uint8_t { Save, FactoryReset };

struct ConfigJob {
  char body[MAX_BODY + 1]{};
  char error[128]{};
  ConfigJobType type = ConfigJobType::Save;
  ConfigJobState state = ConfigJobState::Idle;
  bool verified = false;
  bool restartNeeded = false;
};

ConfigJob configJob;
SemaphoreHandle_t configJobMutex = nullptr;

struct LedControlSave {
  int mode = 0;
  uint32_t color = 0xFFFFFF;
  uint8_t brightness = 50;
  uint8_t gradientSpeed = 5;
  uint32_t changedAtMs = 0;
  bool pending = false;
};

LedControlSave ledControlSave;
SemaphoreHandle_t ledControlSaveMutex = nullptr;
constexpr uint32_t LED_CONTROL_AUTOSAVE_DELAY_MS = 5000;

void queueLedControlSave() {
  if (!ledControlSaveMutex) return;
  xSemaphoreTake(ledControlSaveMutex, portMAX_DELAY);
  LedControlSave next;
  LedClock::dashboardControls(next.mode, next.color, next.brightness, next.gradientSpeed);
  next.changedAtMs = millis();
  next.pending = true;
  ledControlSave = next;
  xSemaphoreGive(ledControlSaveMutex);
}

void processLedControlSave() {
  if (!ledControlSaveMutex || xSemaphoreTake(ledControlSaveMutex, 0) != pdTRUE) return;
  if (!ledControlSave.pending ||
      millis() - ledControlSave.changedAtMs < LED_CONTROL_AUTOSAVE_DELAY_MS) {
    xSemaphoreGive(ledControlSaveMutex);
    return;
  }

  const LedControlSave snapshot = ledControlSave;
  ledControlSave.pending = false;
  xSemaphoreGive(ledControlSaveMutex);

  if (Config::loadFailed()) {
    Serial.println("[led-clock] dashboard auto-save skipped: configuration load failed");
    return;
  }

  static AppConfig nextConfig;
  nextConfig = Config::get();
  nextConfig.ledClock.colorMode = static_cast<LedColorMode>(snapshot.mode);
  nextConfig.ledClock.manualColor = snapshot.color;
  nextConfig.ledClock.brightness = snapshot.brightness;
  nextConfig.ledClock.smoothGradientSpeed = snapshot.gradientSpeed;

  if (Config::save(nextConfig)) {
    Serial.printf("[led-clock] dashboard controls saved to NVS: mode=%d color=#%06lX brightness=%u%%\n",
                  snapshot.mode, static_cast<unsigned long>(snapshot.color),
                  static_cast<unsigned>(snapshot.brightness));
    return;
  }

  Serial.println("[led-clock] dashboard auto-save failed; retrying in 5 seconds");
  xSemaphoreTake(ledControlSaveMutex, portMAX_DELAY);
  if (!ledControlSave.pending) {
    ledControlSave = snapshot;
    ledControlSave.changedAtMs = millis();
    ledControlSave.pending = true;
  }
  xSemaphoreGive(ledControlSaveMutex);
}
constexpr size_t CONFIG_RESPONSE_CAPACITY = 6144;
constexpr uint32_t CONFIG_RESPONSE_TIMEOUT_MS = 10000;
char configResponseBuffer[CONFIG_RESPONSE_CAPACITY];
size_t configResponseLength = 0;
bool configResponseBusy = false;
uint32_t configResponseGeneration = 0;
uint32_t configResponseStartedAt = 0;
portMUX_TYPE configResponseMux = portMUX_INITIALIZER_UNLOCKED;

// Ends the busy state only for the response that still owns the buffer.
void finishConfigResponse(uint32_t generation) {
  portENTER_CRITICAL(&configResponseMux);
  if (generation == configResponseGeneration) configResponseBusy = false;
  portEXIT_CRITICAL(&configResponseMux);
}

bool queueConfigSave(const RequestBody* body) {
  if (!configJobMutex || !body) return false;
  xSemaphoreTake(configJobMutex, portMAX_DELAY);
  if (configJob.state == ConfigJobState::Queued || configJob.state == ConfigJobState::Processing ||
      (configJob.state == ConfigJobState::Succeeded && configJob.restartNeeded)) {
    xSemaphoreGive(configJobMutex);
    return false;
  }
  memcpy(configJob.body, body->data, body->length + 1);
  configJob.type = ConfigJobType::Save;
  configJob.error[0] = '\0';
  configJob.verified = false;
  configJob.restartNeeded = false;
  configJob.state = ConfigJobState::Queued;
  xSemaphoreGive(configJobMutex);
  return true;
}

bool queueFactoryReset() {
  if (!configJobMutex) return false;
  xSemaphoreTake(configJobMutex, portMAX_DELAY);
  if (configJob.state == ConfigJobState::Queued || configJob.state == ConfigJobState::Processing ||
      (configJob.state == ConfigJobState::Succeeded && configJob.restartNeeded)) {
    xSemaphoreGive(configJobMutex);
    return false;
  }
  configJob.type = ConfigJobType::FactoryReset;
  configJob.body[0] = '\0';
  configJob.error[0] = '\0';
  configJob.verified = false;
  configJob.restartNeeded = false;
  configJob.state = ConfigJobState::Queued;
  xSemaphoreGive(configJobMutex);
  return true;
}

bool jsonContentType(AsyncWebServerRequest* req) {
  if (!req->hasHeader("Content-Type")) return false;
  String contentType = req->header("Content-Type");
  const int parameterStart = contentType.indexOf(';');
  if (parameterStart >= 0) contentType = contentType.substring(0, parameterStart);
  contentType.trim();
  return contentType.equalsIgnoreCase("application/json");
}

void bodyChunk(AsyncWebServerRequest* req, uint8_t* data, size_t len, size_t index, size_t total) {
  if (!bodyMutex) return;
  if (index == 0) {
    // Only JSON bodies reserve a slot. Other content types are rejected by bodyUsable().
    if (!jsonContentType(req)) return;
    // The config save needs the PIN session. Without it the handler answers 401 and must not find
    // a slot held by an anonymous upload.
    if (req->url().equals("/api/config") && !sessionValid(req)) return;
    RequestBody* state = acquireRequestBody();
    if (!state) return;  // both slots busy: the handler answers 503 for this request
    state->tooLarge = total > MAX_BODY;
    const uint32_t ticket = state->ticket;
    xSemaphoreTake(bodyMutex, portMAX_DELAY);
    req->_tempObject = state;
    // Captures only the slot and its ticket, never the request object.
    req->onDisconnect([state, ticket]() { releaseBodySlot(state, ticket); });
    xSemaphoreGive(bodyMutex);
  }

  xSemaphoreTake(bodyMutex, portMAX_DELAY);
  auto* state = requestBody(req);
  if (state && !state->tooLarge) {
    if (index != state->length || state->length + len > MAX_BODY) {
      state->tooLarge = true;
    } else {
      memcpy(state->data + state->length, data, len);
      state->length += len;
      state->data[state->length] = '\0';
    }
  }
  xSemaphoreGive(bodyMutex);
}

// POST bodies must be application/json. A cross-site form or text/plain request cannot
// send that type without a CORS preflight, and this device never answers preflights,
// so other websites cannot drive the public relay and fan endpoints.
bool bodyUsable(AsyncWebServerRequest* req, const RequestBody* body) {
  const size_t received = body ? body->length : 0;
  Serial.printf("[web] %s content-length=%u received=%u\n", req->url().c_str(),
                (unsigned)req->contentLength(), (unsigned)received);
  if (!jsonContentType(req)) {
    sendError(req, 415, "content-type must be application/json");
    return false;
  }
  if (!body) {
    sendError(req, req->contentLength() == 0 ? 400 : 503,
              req->contentLength() == 0 ? "empty request body" : "request body capacity unavailable");
    return false;
  }
  if (body->tooLarge) {
    sendError(req, 413, "body too large");
    return false;
  }
  if (received == 0 || req->contentLength() != received) {
    sendError(req, 400, received == 0 ? "empty request body" : "incomplete body");
    return false;
  }
  return true;
}

constexpr size_t STATUS_JSON_CAPACITY = 4096;
char statusJsonBuffer[STATUS_JSON_CAPACITY];
portMUX_TYPE statusJsonMux = portMUX_INITIALIZER_UNLOCKED;
bool statusJsonBusy = false;
uint32_t statusJsonGeneration = 0;
uint32_t statusJsonStartedMs = 0;
constexpr uint32_t STATUS_RESPONSE_TIMEOUT_MS = 5000;

// A stalled stream is superseded after the timeout; the older stream then sees a different
// generation and ends instead of sending bytes from a buffer that is being rebuilt.
bool acquireStatusJsonBuffer(uint32_t& generation) {
  const uint32_t nowMs = millis();
  bool acquired = false;
  portENTER_CRITICAL(&statusJsonMux);
  if (!statusJsonBusy || nowMs - statusJsonStartedMs >= STATUS_RESPONSE_TIMEOUT_MS) {
    statusJsonBusy = true;
    statusJsonStartedMs = nowMs;
    ++statusJsonGeneration;
    generation = statusJsonGeneration;
    acquired = true;
  }
  portEXIT_CRITICAL(&statusJsonMux);
  return acquired;
}

bool statusStreamOwner(uint32_t generation) {
  portENTER_CRITICAL(&statusJsonMux);
  const bool owner = statusJsonBusy && statusJsonGeneration == generation;
  portEXIT_CRITICAL(&statusJsonMux);
  return owner;
}

void releaseStatusJsonBuffer(uint32_t generation) {
  portENTER_CRITICAL(&statusJsonMux);
  if (statusJsonBusy && statusJsonGeneration == generation) statusJsonBusy = false;
  portEXIT_CRITICAL(&statusJsonMux);
}

bool buildStatusJson(char* output, size_t capacity, size_t& length) {
  const uint32_t statusStartedAtUs = micros();
  const AppConfig& cfg = Config::get();
  JsonDocument d;
  d["heapInternal"] = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
  d["heapLargest"] = heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL);
  d["mqtt"] = Mqtt::connected();
  d["mqttSubscriptionsReady"] = Mqtt::subscriptionsReady();
  d["mqttSubscriptionsExpected"] = Mqtt::subscriptionsExpected();
  d["mqttSubscriptionsAcked"] = Mqtt::subscriptionsAcknowledged();
  d["mqttSubscriptionFailures"] = Mqtt::subscriptionFailureCount();
  d["itag"] = ITag::connected();
  d["itagEnabled"] = cfg.itagEnabled;
  JsonObject led = d["ledClock"].to<JsonObject>();
  led["enabled"] = LedClock::enabled();
  int dashboardMode = 0;
  uint32_t dashboardColor = 0;
  uint8_t dashboardBrightness = 0;
  uint8_t dashboardGradientSpeed = 5;
  LedClock::dashboardControls(dashboardMode, dashboardColor, dashboardBrightness, dashboardGradientSpeed);
  led["mode"] = dashboardMode;
  led["color"] = dashboardColor;
  led["brightness"] = dashboardBrightness;
  led["gradientSpeed"] = dashboardGradientSpeed;
  JsonObject alarm = d["alarm"].to<JsonObject>();
  alarm["enabled"] = cfg.alarm.enabled;
  alarm["ready"] = Alarm::enabled();
  alarm["active"] = Alarm::active();
  alarm["time"] = cfg.alarm.time;
  led["effectiveBrightness"] = LedClock::effectiveBrightness();
  led["thermalEnabled"] = LedClock::thermalProtectionEnabled();
  led["thermalSensorReady"] = LedClock::thermalSensorReady();
  led["thermalTripped"] = LedClock::thermalTripped();
  led["thermalSensorType"] = (uint8_t)cfg.ledThermalSensor.type;
  led["ledSensorReady"] = Sensor::ledThermalIsFresh();
  if (Sensor::ledThermalIsFresh()) led["ledSensorTemperatureC"] = Sensor::ledThermalTemperature();
  if (LedClock::thermalSensorReady()) led["temperatureC"] = LedClock::thermalTemperature();

  // Default names must outlive serialization: ArduinoJson keeps the pointer, not a copy.
  char defaultRelayNames[MAX_RELAYS][10];
  JsonArray rel = d["relays"].to<JsonArray>();
  for (uint8_t i = 0; i < MAX_RELAYS; i++) {
    if (!Relay::isEnabled(i)) continue;
    JsonObject o = rel.add<JsonObject>();
    o["index"] = i + 1;
    snprintf(defaultRelayNames[i], sizeof(defaultRelayNames[i]), "Relay %u", static_cast<unsigned>(i + 1));
    o["name"] = cfg.relays[i].name[0] ? static_cast<const char*>(cfg.relays[i].name)
                                      : static_cast<const char*>(defaultRelayNames[i]);
    o["on"] = Relay::get(i);
    if (cfg.relays[i].schedule.enabled) {
      JsonObject schedule = o["schedule"].to<JsonObject>();
      schedule["enabled"] = true;
      schedule["on"] = cfg.relays[i].schedule.on;
      schedule["off"] = cfg.relays[i].schedule.off;
    }
    if (cfg.relays[i].humanDetector.enabled) {
      JsonObject detector = o["humanDetector"].to<JsonObject>();
      detector["enabled"] = true;
      detector["holdSec"] = cfg.relays[i].humanDetector.holdSec;
      detector["detected"] = Presence::detected(i);
    }
  }

  if (cfg.fan.enabled) {
    JsonObject f = d["fan"].to<JsonObject>();
    f["name"] = cfg.fan.name;
    f["speed"] = Fan::getSpeed();
    f["maxSpeed"] = Fan::maxSpeed();
    f["temperatureAutoEnabled"] = cfg.fan.temperature.enabled;
    f["temperatureAutoActive"] = TemperatureFan::active();
    f["temperatureAutoTarget"] = TemperatureFan::targetSpeed();
    f["manualOverride"] = Fan::manualOverride();
  }

  if (cfg.sensor.type != SensorType::None) {
    JsonObject s = d["sensor"].to<JsonObject>();
    s["valid"] = Sensor::isFresh();
    s["stale"] = !Sensor::isFresh();
    s["temp"] = Sensor::lastTemp();
    s["hasHumidity"] = Sensor::hasHumidity();
    s["humidity"] = Sensor::lastHumidity();
  }

  // Serialize directly into the bounded static response buffer.
  d["statusBuildUs"] = micros() - statusStartedAtUs;
  if (d.overflowed()) {
    Serial.printf("[web] /api/status JSON document overflow (capacity=%u)\n",
                  static_cast<unsigned>(capacity));
    return false;
  }
  const size_t written = serializeJson(d, output, capacity);
  if (written == 0 || written >= capacity) {
    Serial.printf("[web] /api/status JSON output overflow (written=%u capacity=%u)\n",
                  static_cast<unsigned>(written), static_cast<unsigned>(capacity));
    return false;
  }
  length = written;
  return true;
}


void sendStatusJson(AsyncWebServerRequest* req) {
  uint32_t generation = 0;
  if (!acquireStatusJsonBuffer(generation)) {
    sendError(req, 503, "status response busy");
    return;
  }

  size_t length = 0;
  if (!buildStatusJson(statusJsonBuffer, sizeof(statusJsonBuffer), length)) {
    releaseStatusJsonBuffer(generation);
    sendError(req, 500, "status serialization failed");
    return;
  }

  AsyncWebServerResponse* response = req->beginChunkedResponse(
      "application/json",
      [generation, length](uint8_t* buffer, size_t maxLen, size_t index) -> size_t {
        if (!statusStreamOwner(generation)) return 0;  // superseded after a stall
        if (index >= length) {
          releaseStatusJsonBuffer(generation);
          return 0;
        }
        const size_t count = std::min(maxLen, length - index);
        memcpy(buffer, statusJsonBuffer + index, count);
        if (index + count >= length) releaseStatusJsonBuffer(generation);
        return count;
      });
  if (!response) {
    releaseStatusJsonBuffer(generation);
    sendError(req, 503, "status response unavailable");
    return;
  }

  req->onDisconnect([generation]() { releaseStatusJsonBuffer(generation); });
  req->send(response);
}

// Config as shown in the Config tab: secrets blanked, plus board profile and PIN state.
bool configJson(size_t& length) {
  if (!Config::writeJson(false, configResponseBuffer, sizeof(configResponseBuffer), length) ||
      length == 0 || configResponseBuffer[length - 1] != '}') return false;
  --length;

  size_t remaining = sizeof(configResponseBuffer) - length;
  size_t used = snprintf(configResponseBuffer + length, remaining,
                         ",\"defaultPin\":%s,\"board\":{\"name\":\"%s\",\"pins\":[",
                         strcmp(Config::get().pin, DEFAULT_PIN) == 0 ? "true" : "false",
                         GpioMap::boardName());
  if (used >= remaining) return false;
  length += used;
  for (size_t i = 0; i < GpioMap::allowedCount(); i++) {
    remaining = sizeof(configResponseBuffer) - length;
    const int written = snprintf(configResponseBuffer + length, remaining, "%s%d",
                                 i ? "," : "", (int)GpioMap::allowedPin(i));
    if (written < 0 || (size_t)written >= remaining) return false;
    length += (size_t)written;
  }
  remaining = sizeof(configResponseBuffer) - length;
  const int written = snprintf(configResponseBuffer + length, remaining, "]}}");
  if (written < 0 || (size_t)written >= remaining) return false;
  length += (size_t)written;
  return true;
}

static uint8_t otaRejectedTag;
static uint8_t otaAcceptedTag;
static uint8_t otaFinishedTag;
static const char* otaRequestError = nullptr;

void otaUploadChunk(AsyncWebServerRequest* req, String filename, size_t index,
                    uint8_t* data, size_t len, bool final) {
  if (index == 0) {
    otaRequestError = nullptr;
    if (!sessionValid(req)) {
      req->_tempObject = &otaRejectedTag;
      return;
    }
    String contentType = req->header("Content-Type");
    if (!contentType.startsWith("multipart/form-data")) {
      otaRequestError = "Request is not a multipart file upload.";
      req->_tempObject = &otaRejectedTag;
      return;
    }
    if (!filename.endsWith(".bin")) {
      otaRequestError = "Select the full-flash-4MB.bin firmware file.";
      req->_tempObject = &otaRejectedTag;
      return;
    }
    if (!Ota::beginUpload()) {
      otaRequestError = Ota::lastError();
      req->_tempObject = &otaRejectedTag;
      return;
    }
    req->_tempObject = &otaAcceptedTag;
    req->onDisconnect([]() { Ota::abortUpload(); });
  }

  if (req->_tempObject != &otaAcceptedTag) return;
  if (!sessionValid(req)) {
    otaRequestError = "PIN session expired during firmware upload.";
    Ota::abortUpload();
    req->_tempObject = &otaRejectedTag;
    return;
  }
  if (!Ota::writeChunk(index, data, len)) {
    otaRequestError = Ota::lastError();
    Ota::abortUpload();
    req->_tempObject = &otaRejectedTag;
    return;
  }
  if (final) {
    const bool finished = Ota::finishUpload();
    if (!finished) otaRequestError = Ota::lastError();
    req->_tempObject = finished ? &otaFinishedTag : &otaRejectedTag;
  }
}

void registerRoutes(bool filesystemReady) {
  // ---- Public: dashboard (works without PIN, so family can switch things when MQTT or iTag fails)
  server.on("/api/login", HTTP_POST, [](AsyncWebServerRequest* req) {
    RequestBodyGuard bodyGuard(takeRequestBody(req));
    if (!bodyUsable(req, bodyGuard.body)) return;
    JsonDocument in;
    if (deserializeJson(in, bodyGuard.body->data) || !in["pin"].is<const char*>()) {
      sendError(req, 400, "bad request");
      return;
    }

    const AppConfig cfg = Config::get();
    int errorCode = 0;
    const char* errorMessage = nullptr;
    String token;
    xSemaphoreTake(authMutex, portMAX_DELAY);
    const uint32_t now = millis();
    if (lockoutUntilMs && static_cast<int32_t>(now - lockoutUntilMs) < 0) {
      errorCode = 429;
      errorMessage = "locked out, try again later";
    } else {
      lockoutUntilMs = 0;
      if (strcmp(in["pin"], cfg.pin) != 0) {
        ++failCount;
        if (failCount >= MAX_FAILS) {
          lockoutUntilMs = now + LOCKOUT_MS;
          failCount = 0;
          errorCode = 429;
          errorMessage = "too many attempts, locked for 5 minutes";
        } else {
          errorCode = 401;
          errorMessage = "wrong pin";
        }
      } else {
        failCount = 0;
        session.token = randomToken();
        session.lastMs = now;
        token = session.token;
      }
    }
    xSemaphoreGive(authMutex);

    if (errorCode) {
      sendError(req, errorCode, errorMessage);
      return;
    }
    JsonDocument out;
    out["token"] = token;
    String response;
    serializeJson(out, response);
    sendJson(req, 200, response);
  }, nullptr, bodyChunk);

  server.on("/api/status", HTTP_GET, [](AsyncWebServerRequest* req) {
    sendStatusJson(req);
  });

  server.on("/api/relay", HTTP_POST, [](AsyncWebServerRequest* req) {
    RequestBodyGuard bodyGuard(takeRequestBody(req));
    if (!bodyUsable(req, bodyGuard.body)) return;
    JsonDocument in;
    if (deserializeJson(in, bodyGuard.body->data)) return sendError(req, 400, "bad json");
    int idx = in["index"] | 0;
    if (idx < 1 || idx > MAX_RELAYS || !in["on"].is<bool>()) return sendError(req, 400, "bad relay");
    if (!Relay::requestSet(idx - 1, in["on"].as<bool>())) return sendError(req, 409, "relay disabled or command queue full");
    sendJson(req, 200, "{\"ok\":true}");
  }, nullptr, bodyChunk);

  server.on("/api/alarm/stop", HTTP_POST, [](AsyncWebServerRequest* req) {
    REQUIRE_AUTH(req);
    Alarm::stop();
    sendJson(req, 200, "{\"ok\":true}");
  });

  server.on("/api/fan", HTTP_POST, [](AsyncWebServerRequest* req) {
    RequestBodyGuard bodyGuard(takeRequestBody(req));
    if (!bodyUsable(req, bodyGuard.body)) return;
    JsonDocument in;
    if (deserializeJson(in, bodyGuard.body->data)) return sendError(req, 400, "bad json");
    int sp = in["speed"] | -1;
    if (sp < 0 || sp > 3) return sendError(req, 400, "speed must be 0..3");
    if (!Fan::requestSpeed(sp)) return sendError(req, 409, "fan disabled, invalid speed, or command queue full");
    sendJson(req, 200, "{\"ok\":true}");
  }, nullptr, bodyChunk);

  server.on("/api/fan/auto", HTTP_POST, [](AsyncWebServerRequest* req) {
    RequestBodyGuard bodyGuard(takeRequestBody(req));
    if (!bodyUsable(req, bodyGuard.body)) return;
    const AppConfig cfg = Config::get();
    if (!cfg.fan.enabled || !cfg.fan.temperature.enabled || !Fan::requestResumeAuto()) {
      return sendError(req, 409, "temperature-based fan automation is not enabled");
    }
    sendJson(req, 200, "{\"ok\":true}");
  }, nullptr, bodyChunk);

  // Dashboard LED appearance controls apply immediately and persist after 5 seconds of inactivity.
  server.on("/api/led-control", HTTP_POST, [](AsyncWebServerRequest* req) {
    RequestBodyGuard bodyGuard(takeRequestBody(req));
    if (!bodyUsable(req, bodyGuard.body)) return;
    JsonDocument in;
    if (deserializeJson(in, bodyGuard.body->data)) return sendError(req, 400, "bad json");
    const bool hasMode = !in["mode"].isNull();
    const bool hasColor = !in["color"].isNull();
    const bool hasBrightness = !in["brightness"].isNull();
    const bool hasGradientSpeed = !in["gradientSpeed"].isNull();
    if ((!hasMode && !hasColor && !hasBrightness && !hasGradientSpeed) ||
        (hasMode && !in["mode"].is<int>()) ||
        (hasColor && !in["color"].is<uint32_t>()) ||
        (hasBrightness && !in["brightness"].is<int>()) ||
        (hasGradientSpeed && !in["gradientSpeed"].is<int>())) {
      return sendError(req, 400, "invalid LED control fields");
    }
    String error;
    if (!LedClock::setDashboardControls(
          in["mode"] | 0, in["color"] | 0U, in["brightness"] | 0,
          hasMode, hasColor, hasBrightness, hasGradientSpeed,
          in["gradientSpeed"] | 5, error)) {
      return sendError(req, 409, error.c_str());
    }
    queueLedControlSave();
    sendJson(req, 200, "{\"ok\":true}");
  }, nullptr, bodyChunk);

  // ---- PIN protected: config, factory reset, iTag tools
  // Firmware upload is PIN/session protected and writes only the inactive OTA slot.
  server.on("/api/update", HTTP_POST, [](AsyncWebServerRequest* req) {
    if (req->_tempObject == &otaFinishedTag) {
      sendJson(req, 200, "{\"ok\":true,\"restarting\":true}");
      Web::requestRestart(2500);
      return;
    }
    if (req->_tempObject == &otaAcceptedTag) {
      Ota::abortUpload();
      otaRequestError = "Upload ended before all file chunks were received.";
    }
    REQUIRE_AUTH(req);
    sendError(req, 400, otaRequestError ? otaRequestError : "Firmware upload failed before completion.");
    return;
  }, otaUploadChunk);

  server.on("/api/config", HTTP_GET, [](AsyncWebServerRequest* req) {
    REQUIRE_AUTH(req);
    // A newer request supersedes a stalled stream after the timeout. The older stream
    // sees a different generation and ends, so two responses never share the buffer.
    uint32_t generation = 0;
    bool busy = false;
    portENTER_CRITICAL(&configResponseMux);
    busy = configResponseBusy && millis() - configResponseStartedAt < CONFIG_RESPONSE_TIMEOUT_MS;
    if (!busy) {
      generation = ++configResponseGeneration;
      configResponseBusy = true;
      configResponseStartedAt = millis();
    }
    portEXIT_CRITICAL(&configResponseMux);
    if (busy) return sendError(req, 503, "configuration response is already in progress");

    if (!configJson(configResponseLength)) {
      finishConfigResponse(generation);
      Serial.printf("[web] config response serialization failed, heap=%u largest=%u\n",
                    (unsigned)ESP.getFreeHeap(),
                    (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT));
      return sendError(req, 503, "configuration could not be serialized");
    }
    AsyncWebServerResponse* response = req->beginChunkedResponse(
        "application/json", [generation](uint8_t* buffer, size_t maxLen, size_t index) -> size_t {
          portENTER_CRITICAL(&configResponseMux);
          const bool owner = generation == configResponseGeneration;
          portEXIT_CRITICAL(&configResponseMux);
          if (!owner) return 0;
          if (index >= configResponseLength) {
            finishConfigResponse(generation);
            return 0;
          }
          const size_t count = std::min(maxLen, configResponseLength - index);
          memcpy(buffer, configResponseBuffer + index, count);
          if (index + count >= configResponseLength) finishConfigResponse(generation);
          return count;
        });
    if (!response) {
      finishConfigResponse(generation);
      return sendError(req, 503, "configuration response could not be started");
    }
    req->send(response);
  });

  server.on("/api/config", HTTP_POST, [](AsyncWebServerRequest* req) {
    REQUIRE_AUTH(req);  // before the body slot is taken, so anonymous requests cannot hold it
    RequestBodyGuard bodyGuard(takeRequestBody(req));
    if (!bodyUsable(req, bodyGuard.body)) return;
    if (!queueConfigSave(bodyGuard.body)) {
      sendError(req, 503, "configuration save queue busy");
      return;
    }
    sendJson(req, 202, "{\"queued\":true}");
  }, nullptr, bodyChunk);

  server.on("/api/config/status", HTTP_GET, [](AsyncWebServerRequest* req) {
    REQUIRE_AUTH(req);
    if (!configJobMutex) return sendError(req, 503, "configuration worker unavailable");
    xSemaphoreTake(configJobMutex, portMAX_DELAY);
    const char* state = "idle";
    switch (configJob.state) {
      case ConfigJobState::Queued: state = "queued"; break;
      case ConfigJobState::Processing: state = "processing"; break;
      case ConfigJobState::Succeeded: state = "succeeded"; break;
      case ConfigJobState::Failed: state = "failed"; break;
      default: break;
    }
    JsonDocument out;
    out["state"] = state;
    out["verified"] = configJob.verified;
    out["restartRequired"] = configJob.restartNeeded;
    if (configJob.state == ConfigJobState::Failed) out["error"] = configJob.error;
    String response;
    serializeJson(out, response);
    xSemaphoreGive(configJobMutex);
    sendJson(req, 200, response);
  });

  server.on("/api/factory-reset", HTTP_POST, [](AsyncWebServerRequest* req) {
    REQUIRE_AUTH(req);
    if (!queueFactoryReset()) {
      sendError(req, 503, "configuration save queue busy");
      return;
    }
    sendJson(req, 202, "{\"queued\":true}");
  });

  server.on("/api/ble/scan", HTTP_POST, [](AsyncWebServerRequest* req) {
    REQUIRE_AUTH(req);
    ITag::startScan(5000);
    sendJson(req, 200, "{\"ok\":true}");
  });

  server.on("/api/ble/results", HTTP_GET, [](AsyncWebServerRequest* req) {
    REQUIRE_AUTH(req);
    JsonDocument d;
    d["scanning"] = ITag::scanning();
    JsonArray arr = d["devices"].to<JsonArray>();
    for (auto& f : ITag::scanResults()) {
      JsonObject o = arr.add<JsonObject>();
      o["name"] = f.name;
      o["addr"] = f.addr;
      o["rssi"] = f.rssi;
    }
    String s;
    serializeJson(d, s);
    sendJson(req, 200, s);
  });

  // Learn mode: raw notification bytes to identify what the single-button iTag sends
  server.on("/api/ble/raw", HTTP_GET, [](AsyncWebServerRequest* req) {
    REQUIRE_AUTH(req);
    JsonDocument d;
    JsonArray arr = d["events"].to<JsonArray>();
    for (auto& e : ITag::recentRaw()) {
      JsonObject o = arr.add<JsonObject>();
      o["ms"] = e.ms;
      o["hex"] = e.hex;
    }
    String s;
    serializeJson(d, s);
    sendJson(req, 200, s);
  });

  if (filesystemReady && LittleFS.exists("/index.html")) {
    server.on("/", HTTP_GET, [](AsyncWebServerRequest* req) {
      const String acceptEncoding = req->header("Accept-Encoding");
      AsyncWebServerResponse* response = nullptr;
      bool gzipResponse = false;
      if (acceptEncoding.indexOf("gzip") >= 0 && LittleFS.exists("/index.html.gz")) {
        File compressedFile = LittleFS.open("/index.html.gz", "r");
        response = req->beginResponse(compressedFile, String("/index.html"), "text/html");
        gzipResponse = true;
      } else {
        response = req->beginResponse(LittleFS, "/index.html", "text/html");
      }
      if (!response) {
        sendError(req, 503, "WebUI file response unavailable");
        return;
      }
      response->addHeader("Vary", "Accept-Encoding");
      response->addHeader("Cache-Control", "no-store, no-cache, must-revalidate, max-age=0");
      response->addHeader("X-Content-Type-Options", "nosniff");
      if (gzipResponse) response->addHeader("Content-Encoding", "gzip");
      req->send(response);
    });
    server.serveStatic("/", LittleFS, "/").setDefaultFile("index.html");
  } else {
    auto sendFallback = [](AsyncWebServerRequest* req) {
      req->send(503, "text/html",
                "<!doctype html><html lang=\"en\"><meta charset=\"utf-8\">"
                "<meta name=\"viewport\" content=\"width=device-width,initial-scale=1\">"
                "<title>WebUI unavailable</title><body style=\"font-family:sans-serif;padding:20px\">"
                "<h2>WebUI unavailable</h2>"
                "<p>LittleFS could not be mounted or <code>/index.html</code> is missing.</p>"
                "<p>Build and flash the LittleFS image, then restart the device.</p>"
                "</body></html>");
    };
    server.on("/", HTTP_GET, sendFallback);
    server.on("/index.html", HTTP_GET, sendFallback);
  }
  server.onNotFound([](AsyncWebServerRequest* req) { req->send(404, "text/plain", "not found"); });
}
void processConfigJob() {
  if (!configJobMutex || xSemaphoreTake(configJobMutex, 0) != pdTRUE) return;
  if (configJob.state != ConfigJobState::Queued) {
    xSemaphoreGive(configJobMutex);
    return;
  }
  const ConfigJobType type = configJob.type;
  configJob.state = ConfigJobState::Processing;
  xSemaphoreGive(configJobMutex);

  Serial.printf("[cfg] job started: type=%s, free_heap=%u\n",
                type == ConfigJobType::Save ? "save" : "factory-reset",
                (unsigned)ESP.getFreeHeap());
  String err;
  bool saved = false;
  bool restartNeeded = false;
  if (type == ConfigJobType::FactoryReset) {
    saved = Config::resetToDefaults();
    if (saved) Alarm::resetHistory();
    restartNeeded = saved;  // a reset returns every setting to its boot-time value
    if (!saved) err = "factory reset failed";
  } else if (Config::loadFailed()) {
    err = "stored configuration could not be read; use factory reset before saving";
  } else {
    AppConfig next = Config::get();
    Serial.println("[cfg] parsing submitted configuration");
    if (!Config::fromJson(configJob.body, next, err)) {
      Serial.printf("[cfg] configuration rejected: %s\n", err.c_str());
    } else {
      Serial.println("[cfg] configuration parsed; validating GPIO map");
      std::vector<String> warnings;
      if (!GpioMap::validate(next, err, warnings)) {
        Serial.printf("[cfg] GPIO validation failed: %s\n", err.c_str());
      } else {
        Serial.println("[cfg] validation passed; writing and verifying NVS");
        restartNeeded = Config::needsRestart(Config::ref(), next);
        saved = Config::save(next);
        Serial.printf("[cfg] NVS save result: %s, restart %s\n", saved ? "success" : "failure",
                      restartNeeded ? "required" : "not required");
        if (!saved) err = "save failed, config not changed";
      }
    }
  }

  xSemaphoreTake(configJobMutex, portMAX_DELAY);
  configJob.verified = saved;
  configJob.restartNeeded = saved && restartNeeded;
  if (saved) {
    configJob.state = ConfigJobState::Succeeded;
    configJob.error[0] = '\0';
  } else {
    configJob.state = ConfigJobState::Failed;
    strlcpy(configJob.error, err.c_str(), sizeof(configJob.error));
  }
  xSemaphoreGive(configJobMutex);
  if (saved && restartNeeded) Web::requestRestart(8000);
}

}  // namespace

namespace Web {

bool begin(bool filesystemReady) {
  bodyMutex = xSemaphoreCreateMutex();
  configJobMutex = xSemaphoreCreateMutex();
  ledControlSaveMutex = xSemaphoreCreateMutex();
  authMutex = xSemaphoreCreateMutex();
  restartMutex = xSemaphoreCreateMutex();
  if (!bodyMutex || !configJobMutex || !ledControlSaveMutex || !authMutex || !restartMutex) {
    Serial.println("[web] failed to create required mutexes; server not started");
    return false;
  }
  registerRoutes(filesystemReady);
  server.begin();
  return true;
}

void requestRestart(uint32_t delayMs) {
  if (!restartMutex) return;
  xSemaphoreTake(restartMutex, portMAX_DELAY);
  restartAt = millis() + delayMs;
  restartPending = true;
  xSemaphoreGive(restartMutex);
}

void tick() {
  processConfigJob();
  processLedControlSave();
  bool shouldRestart = false;
  if (restartMutex) {
    xSemaphoreTake(restartMutex, portMAX_DELAY);
    if (restartPending && static_cast<int32_t>(millis() - restartAt) >= 0) {
      restartPending = false;
      shouldRestart = true;
    }
    xSemaphoreGive(restartMutex);
  }
  if (shouldRestart) ESP.restart();
}

}  // namespace Web
