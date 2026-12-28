#include "time_service.h"

#include <Arduino.h>
#include <Wire.h>
#include <RTClib.h>
#include <atomic>
#include <esp_sntp.h>
#include <sys/time.h>
#include <time.h>

namespace {
constexpr time_t MIN_VALID_EPOCH = 1700000000;
RTC_DS3231 rtc;
bool rtcReady = false;
bool synchronizedByNtp = false;
std::atomic<bool> ntpSyncPending{false};

void onNtpTimeSync(struct timeval*) {
  ntpSyncPending.store(true, std::memory_order_release);
}

bool validRtcDate(const DateTime& value) {
  return value.year() >= 2023 && value.year() <= 2099;
}
}  // namespace

namespace TimeService {

void begin(const RtcCfg& cfg, bool i2cBusReady) {
  setenv("TZ", "WIB-7", 1);
  tzset();
  sntp_set_time_sync_notification_cb(onNtpTimeSync);

  rtcReady = false;
  synchronizedByNtp = false;
  ntpSyncPending.store(false, std::memory_order_release);
  if (!cfg.enabled) {
    Serial.println("[rtc] disabled");
    return;
  }
  if (!i2cBusReady) {
    Serial.println("[rtc] I2C bus unavailable; continuing with NTP fallback");
    return;
  }
  if (!rtc.begin(&Wire)) {
    Serial.println("[rtc] DS3231 not detected at 0x68; continuing with NTP fallback");
    return;
  }
  if (rtc.lostPower()) {
    Serial.println("[rtc] oscillator-stop flag is set; waiting for NTP to set RTC");
    rtcReady = true;
    return;
  }

  const DateTime value = rtc.now();
  if (!validRtcDate(value)) {
    Serial.println("[rtc] stored date is outside the accepted range; waiting for NTP");
    rtcReady = true;
    return;
  }

  const time_t epoch = static_cast<time_t>(value.unixtime());
  if (epoch < MIN_VALID_EPOCH) {
    Serial.println("[rtc] stored time is invalid; waiting for NTP");
    rtcReady = true;
    return;
  }
  timeval clockValue{};
  clockValue.tv_sec = epoch;
  clockValue.tv_usec = 0;
  if (settimeofday(&clockValue, nullptr) == 0) {
    rtcReady = true;
    Serial.printf("[rtc] DS3231 time restored (UTC epoch %ld); local timezone is WIB\n",
                  static_cast<long>(epoch));
  } else {
    Serial.println("[rtc] could not set system clock; NTP fallback remains active");
    rtcReady = true;
  }
}

void startNtp() {
  configTzTime("WIB-7", "pool.ntp.org", "time.google.com");
}

void tick() {
  if (!ntpSyncPending.exchange(false, std::memory_order_acq_rel)) return;
  synchronizedByNtp = true;
  const time_t epoch = time(nullptr);
  if (!rtcReady || epoch < MIN_VALID_EPOCH) {
    Serial.println("[time] NTP synchronized; RTC unavailable or invalid");
    return;
  }
  rtc.adjust(DateTime(static_cast<uint32_t>(epoch)));
  Serial.println("[rtc] DS3231 updated from NTP (UTC)");
}

bool rtcAvailable() { return rtcReady; }
bool ntpSynced() { return synchronizedByNtp; }

}  // namespace TimeService
