#pragma once
// ESP8266 compatibility layer. Force-included in every translation unit of the esp8266 env
// (-include src/compat/esp8266_compat.h). It supplies the few ESP-IDF / FreeRTOS names the
// shared code uses. The ESP8266 runs the Arduino loop and the network callbacks on one
// cooperative context, so mutexes are no-ops and critical sections only mask interrupts.

#if defined(HC_BOARD_ESP8266) && defined(__cplusplus)

#include <Arduino.h>
#include <stdint.h>

// ---- Critical sections (portMUX) -------------------------------------------------------
struct hc_portmux_t {
  uint8_t unused;
};
using portMUX_TYPE = hc_portmux_t;
#define portMUX_INITIALIZER_UNLOCKED {0}
#define portENTER_CRITICAL(mux) noInterrupts()
#define portEXIT_CRITICAL(mux) interrupts()

// ---- Heap --------------------------------------------------------------------------------
#define MALLOC_CAP_8BIT 0
#define MALLOC_CAP_INTERNAL 0
inline size_t heap_caps_get_free_size(uint32_t) { return ESP.getFreeHeap(); }
inline size_t heap_caps_get_largest_free_block(uint32_t) { return ESP.getMaxFreeBlockSize(); }
inline bool psramFound() { return false; }
// Hardware random word (ESP-IDF esp_random). Two 31-bit draws from the core's RNG.
inline uint32_t esp_random() {
  return (static_cast<uint32_t>(random(0x7FFFFFFF)) << 1) ^ static_cast<uint32_t>(random(0x7FFFFFFF));
}

// ---- FreeRTOS (only what the shared code touches) ---------------------------------------
using SemaphoreHandle_t = void*;
using TaskHandle_t = void*;
using StackType_t = uint32_t;
using UBaseType_t = unsigned int;
#define pdTRUE 1
#define pdFALSE 0
#define portMAX_DELAY 0xFFFFFFFFUL
#define pdMS_TO_TICKS(ms) (ms)
inline SemaphoreHandle_t xSemaphoreCreateMutex() { return reinterpret_cast<SemaphoreHandle_t>(1); }
inline int xSemaphoreTake(SemaphoreHandle_t, uint32_t) { return pdTRUE; }
inline int xSemaphoreGive(SemaphoreHandle_t) { return pdTRUE; }
inline void vSemaphoreDelete(SemaphoreHandle_t) {}
inline TaskHandle_t xTaskGetHandle(const char*) { return nullptr; }
inline UBaseType_t uxTaskGetStackHighWaterMark(TaskHandle_t) { return 0; }

// ---- ESP-IDF error type ------------------------------------------------------------------
using esp_err_t = int;
#define ESP_OK 0
#define ESP_FAIL -1
inline const char* esp_err_to_name(esp_err_t) { return "ESP8266 error"; }

// ---- GPIO (driver/gpio.h) ----------------------------------------------------------------
// GPIO numbers on the ESP8266 are plain integers; the level call maps to digitalWrite.
using gpio_num_t = int;
inline esp_err_t gpio_set_level(gpio_num_t pin, uint32_t level) {
  digitalWrite(pin, level ? HIGH : LOW);
  return ESP_OK;
}

// ---- ADC ---------------------------------------------------------------------------------
// The ESP8266 has one analog input (A0, 0-1 V, 10 bit). Attenuation does not exist there.
#define ADC_11db 0
inline void analogSetPinAttenuation(uint8_t, uint8_t) {}
inline uint32_t analogReadMilliVolts(uint8_t pin) {
  return static_cast<uint32_t>(analogRead(pin)) * 1000U / 1023U;
}

#endif  // HC_BOARD_ESP8266
