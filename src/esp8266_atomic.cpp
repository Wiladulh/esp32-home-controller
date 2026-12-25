// ESP8266 only. The xtensa-lx106 libgcc has no out-of-line __atomic_* helpers for 1- and 4-byte
// operations, but the shared code uses std::atomic<bool> and std::atomic<uint32_t>. The ESP8266
// runs on one core, so these helpers only need to mask interrupts for the duration of the access.

#if defined(HC_BOARD_ESP8266)

#include <Arduino.h>
#include <stdint.h>

namespace {
// Interrupts stay masked only across a single read-modify-write.
struct AtomicGuard {
  AtomicGuard() { noInterrupts(); }
  ~AtomicGuard() { interrupts(); }
};
}  // namespace

extern "C" {

bool __atomic_compare_exchange_1(volatile void* ptr, void* expected, uint8_t desired, bool, int, int) {
  AtomicGuard guard;
  uint8_t* p = reinterpret_cast<uint8_t*>(const_cast<void*>(ptr));
  uint8_t* e = reinterpret_cast<uint8_t*>(expected);
  if (*p == *e) {
    *p = desired;
    return true;
  }
  *e = *p;
  return false;
}

bool __atomic_compare_exchange_4(volatile void* ptr, void* expected, uint32_t desired, bool, int, int) {
  AtomicGuard guard;
  uint32_t* p = reinterpret_cast<uint32_t*>(const_cast<void*>(ptr));
  uint32_t* e = reinterpret_cast<uint32_t*>(expected);
  if (*p == *e) {
    *p = desired;
    return true;
  }
  *e = *p;
  return false;
}

uint8_t __atomic_load_1(const volatile void* ptr, int) {
  AtomicGuard guard;
  return *reinterpret_cast<const volatile uint8_t*>(ptr);
}

uint32_t __atomic_load_4(const volatile void* ptr, int) {
  AtomicGuard guard;
  return *reinterpret_cast<const volatile uint32_t*>(ptr);
}

void __atomic_store_1(volatile void* ptr, uint8_t value, int) {
  AtomicGuard guard;
  *reinterpret_cast<volatile uint8_t*>(ptr) = value;
}

void __atomic_store_4(volatile void* ptr, uint32_t value, int) {
  AtomicGuard guard;
  *reinterpret_cast<volatile uint32_t*>(ptr) = value;
}

uint8_t __atomic_exchange_1(volatile void* ptr, uint8_t value, int) {
  AtomicGuard guard;
  uint8_t* p = reinterpret_cast<uint8_t*>(const_cast<void*>(ptr));
  const uint8_t old = *p;
  *p = value;
  return old;
}

uint32_t __atomic_exchange_4(volatile void* ptr, uint32_t value, int) {
  AtomicGuard guard;
  uint32_t* p = reinterpret_cast<uint32_t*>(const_cast<void*>(ptr));
  const uint32_t old = *p;
  *p = value;
  return old;
}

uint8_t __atomic_fetch_add_1(volatile void* ptr, uint8_t value, int) {
  AtomicGuard guard;
  uint8_t* p = reinterpret_cast<uint8_t*>(const_cast<void*>(ptr));
  const uint8_t old = *p;
  *p = static_cast<uint8_t>(old + value);
  return old;
}

uint32_t __atomic_fetch_add_4(volatile void* ptr, uint32_t value, int) {
  AtomicGuard guard;
  uint32_t* p = reinterpret_cast<uint32_t*>(const_cast<void*>(ptr));
  const uint32_t old = *p;
  *p = old + value;
  return old;
}

uint32_t __atomic_fetch_sub_4(volatile void* ptr, uint32_t value, int) {
  AtomicGuard guard;
  uint32_t* p = reinterpret_cast<uint32_t*>(const_cast<void*>(ptr));
  const uint32_t old = *p;
  *p = old - value;
  return old;
}

}  // extern "C"

#endif  // HC_BOARD_ESP8266
