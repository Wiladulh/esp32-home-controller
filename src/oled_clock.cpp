#include "oled_clock.h"

#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#include <time.h>
#include <memory>
#include <new>

namespace {
std::unique_ptr<Adafruit_SSD1306> display;
bool ready = false;
int lastDrawKey = -1;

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

void drawDigit(int16_t x, int16_t y, char digit) {
  const uint8_t segments = (digit >= '0' && digit <= '9') ? DIGITS[digit - '0'] : SEG_G;
  constexpr int16_t w = 15;
  constexpr int16_t h = 62;
  constexpr int16_t t = 4;
  const int16_t middleY = y + (h - t) / 2;
  const int16_t lowerY = y + (h + t) / 2;
  if (segments & SEG_A) display->fillRect(x + t, y, w - 2 * t, t, SSD1306_WHITE);
  if (segments & SEG_B) display->fillRect(x + w - t, y + t, t, (h - 3 * t) / 2, SSD1306_WHITE);
  if (segments & SEG_C) display->fillRect(x + w - t, lowerY, t, (h - 3 * t) / 2, SSD1306_WHITE);
  if (segments & SEG_D) display->fillRect(x + t, y + h - t, w - 2 * t, t, SSD1306_WHITE);
  if (segments & SEG_E) display->fillRect(x, lowerY, t, (h - 3 * t) / 2, SSD1306_WHITE);
  if (segments & SEG_F) display->fillRect(x, y + t, t, (h - 3 * t) / 2, SSD1306_WHITE);
  if (segments & SEG_G) display->fillRect(x + t, middleY, w - 2 * t, t, SSD1306_WHITE);
}

void drawClock(const tm& local) {
  display->clearDisplay();
  display->drawFastVLine(77, 1, 62, SSD1306_WHITE);

  char timeText[6];
  snprintf(timeText, sizeof(timeText), "%02d%02d", local.tm_hour, local.tm_min);
  drawDigit(2, 1, timeText[0]);
  drawDigit(18, 1, timeText[1]);
  display->fillRect(35, 20, 4, 4, SSD1306_WHITE);
  display->fillRect(35, 42, 4, 4, SSD1306_WHITE);
  drawDigit(42, 1, timeText[2]);
  drawDigit(58, 1, timeText[3]);

  static const char* const days[] = {"MIN", "SEN", "SEL", "RAB", "KAM", "JUM", "SAB"};
  char dateText[6];
  char yearText[5];
  snprintf(dateText, sizeof(dateText), "%02d/%02d", local.tm_mday, local.tm_mon + 1);
  snprintf(yearText, sizeof(yearText), "%04d", local.tm_year + 1900);

  display->setTextSize(1);
  display->setTextColor(SSD1306_WHITE);
  display->setCursor(91, 5);
  display->print(days[local.tm_wday]);
  display->setCursor(82, 28);
  display->print(dateText);
  display->setCursor(88, 51);
  display->print(yearText);
  display->display();
}

void drawUnsynced() {
  display->clearDisplay();
  display->drawFastVLine(77, 1, 62, SSD1306_WHITE);
  drawDigit(2, 1, '-');
  drawDigit(18, 1, '-');
  display->fillRect(35, 20, 4, 4, SSD1306_WHITE);
  display->fillRect(35, 42, 4, 4, SSD1306_WHITE);
  drawDigit(42, 1, '-');
  drawDigit(58, 1, '-');
  display->setTextSize(1);
  display->setTextColor(SSD1306_WHITE);
  display->setCursor(91, 5);
  display->print("---");
  display->setCursor(82, 28);
  display->print("--/--");
  display->setCursor(88, 51);
  display->print("----");
  display->display();
}
}  // namespace

namespace OledClock {

bool begin(int8_t sda, int8_t scl, uint8_t address, uint8_t width, uint8_t height) {
  if (sda < 0 || scl < 0 || sda == scl || width != 128 ||
      (height != 64 && height != 32)) {
    Serial.println("[oled] invalid OLED pin or panel configuration; display disabled");
    return false;
  }

  if (!Wire.begin(sda, scl, 100000)) {
    Serial.println("[oled] I2C initialization failed");
    return false;
  }
  Wire.setClock(100000);
  Wire.beginTransmission(address);
  if (Wire.endTransmission() != 0) {
    Serial.printf("[oled] no I2C display at 0x%02X (SDA=%d SCL=%d)\n",
                  address, sda, scl);
    return false;
  }

  display.reset(new (std::nothrow) Adafruit_SSD1306(width, height, &Wire, -1));
  if (!display || !display->begin(SSD1306_SWITCHCAPVCC, address, true, false)) {
    Serial.println("[oled] SSD1306-compatible display initialization failed");
    display.reset();
    return false;
  }

  ready = true;
  if (height == 64) drawUnsynced();
  else {
    display->clearDisplay();
    display->setTextColor(SSD1306_WHITE);
    display->setTextSize(1);
    display->setCursor(0, 0);
    display->print("Waiting for NTP");
    display->display();
  }
  Serial.printf("[oled] ready: SSD1306-compatible, %ux%u, I2C=0x%02X, SDA=%d, SCL=%d\n",
                width, height, address, sda, scl);
  return true;
}

void tick() {
  if (!ready) return;
  const time_t now = time(nullptr);
  if (now < 1700000000) return;
  tm local{};
  if (!localtime_r(&now, &local)) return;
  const int key = (local.tm_year * 1000) + (local.tm_yday * 24 * 60) +
                  (local.tm_hour * 60) + local.tm_min;
  if (key == lastDrawKey) return;
  lastDrawKey = key;
  if (display->height() == 64) drawClock(local);
  else {
    display->clearDisplay();
    display->setTextColor(SSD1306_WHITE);
    display->setTextSize(1);
    char timeText[6];
    char dateText[11];
    snprintf(timeText, sizeof(timeText), "%02d:%02d", local.tm_hour, local.tm_min);
    snprintf(dateText, sizeof(dateText), "%02d/%02d/%04d",
             local.tm_mday, local.tm_mon + 1, local.tm_year + 1900);
    display->setCursor(0, 0);
    display->print(timeText);
    display->setCursor(0, 16);
    display->print(dateText);
    display->display();
  }
}

}  // namespace OledClock
