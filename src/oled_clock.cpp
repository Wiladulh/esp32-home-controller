#include "oled_clock.h"

#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#include <Adafruit_SH110X.h>
#include <time.h>
#include <memory>
#include <new>

namespace {
std::unique_ptr<Adafruit_SSD1306> ssdDisplay;
std::unique_ptr<Adafruit_SH1106G> sh1106Display;
Adafruit_GFX* canvas = nullptr;
bool useSh1106 = false;
bool ready = false;
int lastDrawKey = -1;
uint8_t oledAddress = 0x3C;
uint8_t i2cFailures = 0;
// Three failed frames in a row disable the OLED. Without this, Adafruit's display() retries
// every 1 KB transfer and blocks loop() for seconds on a missing or miswired panel.
constexpr uint8_t OLED_MAX_FAILURES = 3;

constexpr uint8_t SEG_A = 0x01;
constexpr uint8_t SEG_B = 0x02;
constexpr uint8_t SEG_C = 0x04;
constexpr uint8_t SEG_D = 0x08;
constexpr uint8_t SEG_E = 0x10;
constexpr uint8_t SEG_F = 0x20;
constexpr uint8_t SEG_G = 0x40;
constexpr uint8_t DIGITS[] = {
  SEG_A | SEG_B | SEG_C | SEG_D | SEG_E | SEG_F,
  SEG_B | SEG_C,
  SEG_A | SEG_B | SEG_D | SEG_E | SEG_G,
  SEG_A | SEG_B | SEG_C | SEG_D | SEG_G,
  SEG_B | SEG_C | SEG_F | SEG_G,
  SEG_A | SEG_C | SEG_D | SEG_F | SEG_G,
  SEG_A | SEG_C | SEG_D | SEG_E | SEG_F | SEG_G,
  SEG_A | SEG_B | SEG_C,
  SEG_A | SEG_B | SEG_C | SEG_D | SEG_E | SEG_F | SEG_G,
  SEG_A | SEG_B | SEG_C | SEG_D | SEG_F | SEG_G
};

void clearCanvas() {
  if (canvas) canvas->fillScreen(0);
}

void flushDisplay() {
  if (!ready) return;
  // Adafruit's display() ignores I2C errors, so probe the panel first.
  Wire.beginTransmission(oledAddress);
  if (Wire.endTransmission() != 0) {
    if (++i2cFailures >= OLED_MAX_FAILURES) {
      ready = false;
      Serial.println("[oled] disabled: panel did not answer on I2C; check SDA/SCL, pull-ups and address");
    }
    return;
  }
  i2cFailures = 0;
  if (useSh1106 && sh1106Display) sh1106Display->display();
  else if (ssdDisplay) ssdDisplay->display();
}

void drawDigit(int16_t x, int16_t y, char digit) {
  const uint8_t segments = (digit >= '0' && digit <= '9') ? DIGITS[digit - '0'] : SEG_G;
  constexpr int16_t w = 15;
  constexpr int16_t h = 62;
  constexpr int16_t t = 4;
  const int16_t middleY = y + (h - t) / 2;
  const int16_t lowerY = y + (h + t) / 2;
  if (segments & SEG_A) canvas->fillRect(x + t, y, w - 2 * t, t, 1);
  if (segments & SEG_B) canvas->fillRect(x + w - t, y + t, t, (h - 3 * t) / 2, 1);
  if (segments & SEG_C) canvas->fillRect(x + w - t, lowerY, t, (h - 3 * t) / 2, 1);
  if (segments & SEG_D) canvas->fillRect(x + t, y + h - t, w - 2 * t, t, 1);
  if (segments & SEG_E) canvas->fillRect(x, lowerY, t, (h - 3 * t) / 2, 1);
  if (segments & SEG_F) canvas->fillRect(x, y + t, t, (h - 3 * t) / 2, 1);
  if (segments & SEG_G) canvas->fillRect(x + t, middleY, w - 2 * t, t, 1);
}

void drawClock(const tm& local) {
  clearCanvas();
  canvas->drawFastVLine(77, 1, 62, 1);

  char timeText[5];
  snprintf(timeText, sizeof(timeText), "%02d%02d", local.tm_hour, local.tm_min);
  drawDigit(2, 1, timeText[0]);
  drawDigit(18, 1, timeText[1]);
  canvas->fillRect(35, 20, 4, 4, 1);
  canvas->fillRect(35, 42, 4, 4, 1);
  drawDigit(42, 1, timeText[2]);
  drawDigit(58, 1, timeText[3]);

  static const char* const days[] = {"MIN", "SEN", "SEL", "RAB", "KAM", "JUM", "SAB"};
  char dateText[6];
  char yearText[5];
  snprintf(dateText, sizeof(dateText), "%02d/%02d", local.tm_mday, local.tm_mon + 1);
  snprintf(yearText, sizeof(yearText), "%04d", local.tm_year + 1900);

  canvas->setTextSize(1);
  canvas->setTextColor(1);
  canvas->setCursor(91, 5);
  canvas->print(days[local.tm_wday]);
  canvas->setCursor(82, 28);
  canvas->print(dateText);
  canvas->setCursor(88, 51);
  canvas->print(yearText);
  flushDisplay();
}

void drawUnsynced() {
  clearCanvas();
  canvas->drawFastVLine(77, 1, 62, 1);
  drawDigit(2, 1, '-');
  drawDigit(18, 1, '-');
  canvas->fillRect(35, 20, 4, 4, 1);
  canvas->fillRect(35, 42, 4, 4, 1);
  drawDigit(42, 1, '-');
  drawDigit(58, 1, '-');
  canvas->setTextSize(1);
  canvas->setTextColor(1);
  canvas->setCursor(91, 5);
  canvas->print("---");
  canvas->setCursor(82, 28);
  canvas->print("--/--");
  canvas->setCursor(88, 51);
  canvas->print("----");
  flushDisplay();
}

void drawCompact(const tm* local) {
  clearCanvas();
  canvas->setTextColor(1);
  canvas->setTextSize(1);
  if (!local) {
    canvas->setCursor(0, 0);
    canvas->print("Waiting for NTP");
  } else {
    char timeText[6];
    char dateText[11];
    snprintf(timeText, sizeof(timeText), "%02d:%02d", local->tm_hour, local->tm_min);
    snprintf(dateText, sizeof(dateText), "%02d/%02d/%04d",
             local->tm_mday, local->tm_mon + 1, local->tm_year + 1900);
    canvas->setCursor(0, 0);
    canvas->print(timeText);
    canvas->setCursor(0, 16);
    canvas->print(dateText);
  }
  flushDisplay();
}
}  // namespace

namespace OledClock {

bool begin(OledDriver driver, int8_t sda, int8_t scl, uint8_t address,
           uint8_t width, uint8_t height) {
  if (sda < 0 || scl < 0 || sda == scl || width != 128 ||
      (height != 64 && height != 32) ||
      (address != 0x3C && address != 0x3D)) {
    Serial.println("[oled] invalid OLED configuration; display disabled");
    return false;
  }

#if defined(HC_BOARD_ESP8266)
  // The ESP8266 core returns void from Wire.begin(sda, scl); there is no bus error to check.
  Wire.begin(sda, scl);
#else
  if (!Wire.begin(sda, scl, 100000)) {
    Serial.println("[oled] I2C initialization failed");
    return false;
  }
#endif
  Wire.setClock(100000);

  useSh1106 = driver == OledDriver::Sh1106;
  oledAddress = address;
  i2cFailures = 0;
  if (useSh1106) {
    sh1106Display.reset(new (std::nothrow) Adafruit_SH1106G(width, height, &Wire, -1));
    if (!sh1106Display || !sh1106Display->begin(address, false)) {
      Serial.println("[oled] SH1106 initialization failed");
      sh1106Display.reset();
      return false;
    }
    canvas = sh1106Display.get();
  } else {
    ssdDisplay.reset(new (std::nothrow) Adafruit_SSD1306(width, height, &Wire, -1));
    if (!ssdDisplay || !ssdDisplay->begin(SSD1306_SWITCHCAPVCC, address, true, false)) {
      Serial.println("[oled] SSD1306-compatible initialization failed");
      ssdDisplay.reset();
      return false;
    }
    canvas = ssdDisplay.get();
  }

  ready = true;
  lastDrawKey = -1;
  if (height == 64) drawUnsynced();
  else drawCompact(nullptr);

  const char* driverName = driver == OledDriver::Sh1106 ? "SH1106" :
                           driver == OledDriver::Ssd1315 ? "SSD1315-compatible" : "SSD1306";
  Serial.printf("[oled] ready: %s, %ux%u, I2C=0x%02X, SDA=%d, SCL=%d\n",
                driverName, width, height, address, sda, scl);
  return true;
}

void tick() {
  if (!ready || !canvas) return;
  const time_t now = time(nullptr);
  if (now < 1700000000) return;
  tm local{};
  if (!localtime_r(&now, &local)) return;
  const int key = (local.tm_year * 1000) + (local.tm_yday * 24 * 60) +
                  (local.tm_hour * 60) + local.tm_min;
  if (key == lastDrawKey) return;
  lastDrawKey = key;
  if (canvas->height() == 64) drawClock(local);
  else drawCompact(&local);
}

}  // namespace OledClock
