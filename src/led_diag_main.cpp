// LED matrix diagnostic firmware (env: led_diag). Not the production firmware.
//
// Hardware baseline (proven by led_test): Adafruit NeoPixel 1.15.6, GRB, 800 kHz, GPIO 27, 192 LEDs.
// Brightness is capped at 10 % (raw 25) in firmware, whatever the WebUI sends.
//
// Connect to the Wi-Fi network "LEDDIAG" (open, no password) and open http://192.168.4.1.
// Nothing runs until you press Mulai (Start). Until then the LEDs stay off.
//
// Threading: the web handlers only store validated parameters under portMUX. All LED work
// happens in loop(), so the NeoPixel object is never touched from two tasks.

#include <Adafruit_NeoPixel.h>
#include <ESPAsyncWebServer.h>
#include <WiFi.h>
#include <string.h>

#include "diag/led_diag_logic.h"

namespace {

constexpr uint8_t LED_PIN = 27;
constexpr uint16_t LED_COUNT = 192;
constexpr uint32_t SWEEP_HOLD_STEPS = 2;  // extra steps the index sweep waits before it restarts
constexpr int DEFAULT_PERCENT = 5;
constexpr uint16_t DEFAULT_INTERVAL_MS = 1000;

Adafruit_NeoPixel strip(LED_COUNT, LED_PIN, NEO_GRB + NEO_KHZ800);
AsyncWebServer server(80);

// Colours selectable in the WebUI. Index 3 is white.
constexpr uint32_t PALETTE[8] = {0xFF0000, 0x00FF00, 0x0000FF, 0xFFFFFF, 0xFFFF00, 0x00FFFF, 0xFF00FF, 0xFF8000};
constexpr uint32_t COLOR_WHITE = 0xFFFFFF;

// Index-sweep markers, same colours as led_test, so the chain can be compared with that test.
struct Marker {
  uint16_t index;
  uint32_t color;
};
constexpr Marker MARKERS[] = {
  {0, 0xFF0000}, {7, 0x00FF00}, {8, 0x0000FF}, {63, 0xFFFF00}, {64, 0x00FFFF}, {191, 0xFF00FF},
};

enum TestId : uint8_t {
  T_OFF = 0,
  T_MAPPING = 1,
  T_ORIENTATION = 2,
  T_INDEX_SWEEP = 3,
  T_PANEL = 4,
  T_FONT = 5,
  T_DIGITS = 6,
  T_RENDERING = 7,
  T_LAYOUT = 8,
  T_FRAMEBUFFER = 9,
  T_DYNAMIC = 10,
  T_COLOR = 11,
  T_BRIGHTNESS = 12,
  T_CLOCK = 13,
  T_COUNT = 14,
};

const char* const TEST_NAMES[T_COUNT] = {
  "Berhenti",
  "1. Pemetaan (4 sudut + LED 0)",
  "2. Orientasi (tepi)",
  "3. Sweep indeks chain",
  "4. Panel fisik",
  "5. Font (satu digit)",
  "6. Digit 0-9",
  "7. Rendering (posisi)",
  "8. Layout waktu statis",
  "9. Framebuffer (sisa piksel)",
  "10. Dynamic update",
  "11. Warna",
  "12. Brightness",
  "13. Logika jam",
};

struct Params {
  uint8_t test = T_OFF;
  DiagLogic::Mapping map;
  uint8_t panel = 0;          // T_PANEL: 0..2
  uint8_t digit = 0;          // T_FONT, T_RENDERING
  uint8_t font = DiagLogic::FONT_4X7;  // 24-column layout: 4x7 keeps 1-column gaps around the colon
  bool colon = true;          // T_LAYOUT
  char timeText[6] = "12:34";
  uint8_t color = 3;          // index into PALETTE
  bool clearBefore = true;    // T_FRAMEBUFFER: clear before each draw; T_INDEX_SWEEP: single LED mode
  bool dynamic = true;        // T_DYNAMIC: redraw each step (true) or draw once (false)
  int8_t offX = 0;            // -24..24
  int8_t offY = 0;            // -24..24
  uint8_t percent = DEFAULT_PERCENT;  // 0..10
  uint16_t intervalMs = DEFAULT_INTERVAL_MS;  // 50..5000
};

// Shared with the web handlers. Only read or written under controlMux.
portMUX_TYPE controlMux = portMUX_INITIALIZER_UNLOCKED;
Params active;
bool activeChanged = false;
char statusBuf[160] = "Siap. LED mati sampai Mulai ditekan.";

// Loop-task state.
uint32_t fb[LED_COUNT];
bool drawn = false;
uint32_t step = 0;
uint32_t lastStepMs = 0;

void setStatus(const char* text) {
  char copy[sizeof(statusBuf)];
  strncpy(copy, text, sizeof(copy) - 1);
  copy[sizeof(copy) - 1] = '\0';
  portENTER_CRITICAL(&controlMux);
  strncpy(statusBuf, copy, sizeof(statusBuf));
  portEXIT_CRITICAL(&controlMux);
}

String readStatus() {
  char copy[sizeof(statusBuf)];
  portENTER_CRITICAL(&controlMux);
  strncpy(copy, statusBuf, sizeof(copy));
  portEXIT_CRITICAL(&controlMux);
  copy[sizeof(copy) - 1] = '\0';
  return String(copy);
}

// ----- Drawing helpers (loop task only) -------------------------------------------------

void fbClear() { memset(fb, 0, sizeof(fb)); }

void fbFill(uint32_t color) {
  for (uint16_t i = 0; i < LED_COUNT; ++i) fb[i] = color;
}

void fbShow() {
  for (uint16_t i = 0; i < LED_COUNT; ++i) strip.setPixelColor(i, fb[i]);
  strip.show();
}

void setLogical(const DiagLogic::Mapping& map, int x, int y, uint32_t color) {
  const int index = DiagLogic::ledIndex(map, x, y);
  if (index >= 0 && index < LED_COUNT) fb[index] = color;
}

void drawGlyph(const Params& p, int digit, int x0, int y0, uint32_t color) {
  const int width = DiagLogic::glyphWidth(p.font);
  for (int row = 0; row < DiagLogic::GLYPH_HEIGHT; ++row) {
    for (int col = 0; col < width; ++col) {
      if (DiagLogic::glyphPixel(p.font, digit, row, col)) {
        setLogical(p.map, x0 + col, y0 + row, color);
      }
    }
  }
}

// HH:MM across the 24-column landscape frame. 5x7 positions: 0, 6, colon 11, 13, 19.
// 4x7 uses one column more on the left and one less before the last digit, to stay centred.
void drawTime(const Params& p, const char* text, bool colonOn, uint32_t color) {
  const bool narrow = p.font == DiagLogic::FONT_4X7;
  const int h1 = (narrow ? 1 : 0) + p.offX;
  const int h2 = 6 + p.offX;
  const int colonX = 11 + p.offX;
  const int m1 = 13 + p.offX;
  const int m2 = (narrow ? 18 : 19) + p.offX;
  const int y = p.offY;
  drawGlyph(p, text[0] - '0', h1, y, color);
  drawGlyph(p, text[1] - '0', h2, y, color);
  drawGlyph(p, text[3] - '0', m1, y, color);
  drawGlyph(p, text[4] - '0', m2, y, color);
  if (colonOn) {
    setLogical(p.map, colonX, 2 + p.offY, color);
    setLogical(p.map, colonX, 4 + p.offY, color);
  }
}

// Centred glyph in the current frame, shifted by the offsets.
void drawCentredGlyph(const Params& p, int digit, uint32_t color) {
  const int w = DiagLogic::frameWidth(p.map);
  const int h = DiagLogic::frameHeight(p.map);
  const int x0 = (w - DiagLogic::glyphWidth(p.font)) / 2 + p.offX;
  const int y0 = (h - DiagLogic::GLYPH_HEIGHT) / 2 + p.offY;
  drawGlyph(p, digit, x0, y0, color);
}

uint32_t markerColor(uint32_t index) {
  for (const Marker& m : MARKERS) {
    if (m.index == index) return m.color;
  }
  return COLOR_WHITE;
}

// Tests whose content changes with time or with the step counter.
bool isAnimated(const Params& p) {
  switch (p.test) {
    case T_INDEX_SWEEP:
    case T_DIGITS:
    case T_FRAMEBUFFER:
    case T_CLOCK:
      return true;
    case T_DYNAMIC:
      return p.dynamic;
    default:
      return false;
  }
}

// Draws one frame of the selected test into fb. `s` is the step counter.
void renderFrame(const Params& p, uint32_t s) {
  const int w = DiagLogic::frameWidth(p.map);
  const int h = DiagLogic::frameHeight(p.map);
  const uint32_t colour = PALETTE[p.color];

  switch (p.test) {
    case T_MAPPING: {
      // Corners in four colours, and the pixel that chain index 0 lands on (white).
      fbClear();
      setLogical(p.map, 0, 0, 0xFF0000);
      setLogical(p.map, w - 1, 0, 0x00FF00);
      setLogical(p.map, 0, h - 1, 0x0000FF);
      setLogical(p.map, w - 1, h - 1, 0xFFFF00);
      for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
          if (DiagLogic::ledIndex(p.map, x, y) == 0) setLogical(p.map, x, y, COLOR_WHITE);
        }
      }
      break;
    }
    case T_ORIENTATION: {
      // Top row red, bottom row blue, left column green, right column white.
      fbClear();
      for (int x = 0; x < w; ++x) {
        setLogical(p.map, x, 0, 0xFF0000);
        setLogical(p.map, x, h - 1, 0x0000FF);
      }
      for (int y = 0; y < h; ++y) {
        setLogical(p.map, 0, y, 0x00FF00);
        setLogical(p.map, w - 1, y, COLOR_WHITE);
      }
      break;
    }
    case T_INDEX_SWEEP: {
      // Walks the physical chain 0..191. Only the LED index is used here, not the mapping.
      const uint32_t phase = s % (LED_COUNT + SWEEP_HOLD_STEPS);
      if (phase == 0) fbClear();
      if (phase < LED_COUNT) {
        if (p.clearBefore) fbClear();
        fb[phase] = markerColor(phase);
      }
      break;
    }
    case T_PANEL: {
      // Lights one physical panel: chain indices 64*panel .. 64*panel+63.
      fbClear();
      const uint16_t first = static_cast<uint16_t>(p.panel) * 64;
      for (uint16_t i = first; i < first + 64 && i < LED_COUNT; ++i) fb[i] = colour;
      break;
    }
    case T_FONT:
      fbClear();
      drawCentredGlyph(p, p.digit, colour);
      break;
    case T_DIGITS:
      fbClear();
      drawCentredGlyph(p, static_cast<int>(s % 10), colour);
      break;
    case T_RENDERING:
      // Same glyph as test 5, but at the exact offset, without centring.
      fbClear();
      drawGlyph(p, p.digit, p.offX, p.offY, colour);
      break;
    case T_LAYOUT:
      fbClear();
      drawTime(p, p.timeText, p.colon, colour);
      break;
    case T_FRAMEBUFFER: {
      // Alternates between the chosen time and 88:88. With "Bersihkan buffer" off, pixels of the
      // previous frame stay behind, which shows leftover-pixel bugs.
      if (p.clearBefore) fbClear();
      drawTime(p, (s % 2 == 0) ? p.timeText : "88:88", true, colour);
      break;
    }
    case T_DYNAMIC:
      // Dynamic: colon blinks each step. Static: the same frame is drawn once.
      fbClear();
      drawTime(p, p.timeText, p.dynamic ? (s % 2 == 0) : true, colour);
      break;
    case T_COLOR:
      fbFill(colour);
      break;
    case T_BRIGHTNESS:
      fbFill(COLOR_WHITE);
      break;
    case T_CLOCK: {
      // Starts at the chosen time and advances one second per step.
      const int base = (p.timeText[0] - '0') * 36000 + (p.timeText[1] - '0') * 3600 +
                       (p.timeText[3] - '0') * 600 + (p.timeText[4] - '0') * 60;
      const int sec = static_cast<int>((base + s) % 86400);
      char text[6];
      snprintf(text, sizeof(text), "%02d:%02d", sec / 3600, (sec % 3600) / 60);
      fbClear();
      drawTime(p, text, sec % 2 == 0, colour);
      break;
    }
    default:
      fbClear();
      break;
  }
}

void describeStatus(const Params& p, uint32_t s) {
  char text[sizeof(statusBuf)];
  snprintf(text, sizeof(text), "%s | step %lu | brightness %d%% (raw %d, maks 25)",
           TEST_NAMES[p.test], static_cast<unsigned long>(s), p.percent,
           DiagLogic::rawFromPercent(p.percent));
  setStatus(text);
}

// Applies new parameters from the WebUI: brightness, clear, and restart the test.
void startRun(const Params& p) {
  const int raw = DiagLogic::rawFromPercent(p.percent);
  strip.setBrightness(static_cast<uint8_t>(raw < 0 ? 0 : raw));
  fbClear();
  fbShow();
  drawn = false;
  step = 0;
  lastStepMs = 0;
  if (p.test == T_OFF) setStatus("Berhenti. LED mati.");
}

void runTest(const Params& p) {
  if (p.test == T_OFF) {
    if (!drawn) {
      strip.clear();
      strip.show();
      drawn = true;
    }
    return;
  }

  const uint32_t now = millis();
  if (isAnimated(p)) {
    if (drawn && now - lastStepMs < p.intervalMs) return;
    lastStepMs = now;
  } else if (drawn) {
    return;
  }

  renderFrame(p, step);
  fbShow();
  describeStatus(p, step);
  drawn = true;
  if (isAnimated(p)) ++step;
}

// ----- Web handlers ---------------------------------------------------------------------

// Reads an integer parameter when present. Returns false and fills `err` when out of range.
bool readInt(AsyncWebServerRequest* req, const char* name, int lo, int hi, int& out, String& err) {
  if (!req->hasParam(name)) return true;
  const int value = req->getParam(name)->value().toInt();
  if (value < lo || value > hi) {
    err = String(name) + " di luar batas";
    return false;
  }
  out = value;
  return true;
}

void handleApply(AsyncWebServerRequest* req) {
  Params next;
  portENTER_CRITICAL(&controlMux);
  next = active;
  portEXIT_CRITICAL(&controlMux);

  String err;
  String action = req->hasParam("action") ? req->getParam("action")->value() : String("start");

  int test = next.test, panel = next.panel, digit = next.digit, font = next.font;
  int colon = next.colon, color = next.color, clearBefore = next.clearBefore, dynamic = next.dynamic;
  int offX = next.offX, offY = next.offY, percent = next.percent, interval = next.intervalMs;
  int portrait = next.map.portrait, mirrorX = next.map.mirrorX, mirrorY = next.map.mirrorY;
  int serpentine = next.map.serpentine, evenRows = next.map.evenRowsReversed, chainRev = next.map.chainReversed;
  int ntpXY = next.map.ntpXY;

  bool ok = readInt(req, "test", 0, T_COUNT - 1, test, err) &&
            readInt(req, "panel", 0, 2, panel, err) &&
            readInt(req, "digit", 0, 9, digit, err) &&
            readInt(req, "font", 0, 1, font, err) &&
            readInt(req, "colon", 0, 1, colon, err) &&
            readInt(req, "color", 0, 7, color, err) &&
            readInt(req, "clearBefore", 0, 1, clearBefore, err) &&
            readInt(req, "dynamic", 0, 1, dynamic, err) &&
            readInt(req, "offX", -24, 24, offX, err) &&
            readInt(req, "offY", -24, 24, offY, err) &&
            readInt(req, "percent", 0, 10, percent, err) &&
            readInt(req, "interval", 50, 5000, interval, err) &&
            readInt(req, "portrait", 0, 1, portrait, err) &&
            readInt(req, "mirrorX", 0, 1, mirrorX, err) &&
            readInt(req, "mirrorY", 0, 1, mirrorY, err) &&
            readInt(req, "serpentine", 0, 1, serpentine, err) &&
            readInt(req, "evenRows", 0, 1, evenRows, err) &&
            readInt(req, "chainRev", 0, 1, chainRev, err) &&
            readInt(req, "ntpXY", 0, 1, ntpXY, err);
  if (!ok) {
    req->send(400, "text/plain", err);
    return;
  }

  if (req->hasParam("time")) {
    const String t = req->getParam("time")->value();
    if (!DiagLogic::validTime(t.c_str())) {
      req->send(400, "text/plain", "waktu harus HH:MM");
      return;
    }
    strncpy(next.timeText, t.c_str(), sizeof(next.timeText) - 1);
    next.timeText[sizeof(next.timeText) - 1] = '\0';
  }

  next.test = static_cast<uint8_t>(test);
  next.panel = static_cast<uint8_t>(panel);
  next.digit = static_cast<uint8_t>(digit);
  next.font = static_cast<uint8_t>(font);
  next.colon = colon != 0;
  next.color = static_cast<uint8_t>(color);
  next.clearBefore = clearBefore != 0;
  next.dynamic = dynamic != 0;
  next.offX = static_cast<int8_t>(offX);
  next.offY = static_cast<int8_t>(offY);
  next.percent = static_cast<uint8_t>(percent);
  next.intervalMs = static_cast<uint16_t>(interval);
  next.map.portrait = portrait != 0;
  next.map.mirrorX = mirrorX != 0;
  next.map.mirrorY = mirrorY != 0;
  next.map.serpentine = serpentine != 0;
  next.map.evenRowsReversed = evenRows != 0;
  next.map.chainReversed = chainRev != 0;
  next.map.ntpXY = ntpXY != 0;

  if (action == "stop" || action == "clear") next.test = T_OFF;
  if (action != "start" && action != "stop" && action != "clear") {
    req->send(400, "text/plain", "aksi tidak dikenal");
    return;
  }

  portENTER_CRITICAL(&controlMux);
  active = next;
  activeChanged = true;
  portEXIT_CRITICAL(&controlMux);

  req->send(200, "text/plain", readStatus());
}

void handleStatus(AsyncWebServerRequest* req) { req->send(200, "text/plain", readStatus()); }

const char PAGE[] PROGMEM = R"HTML(<!doctype html>
<html lang="id"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>LED Diagnostik</title>
<style>
body{font-family:system-ui,sans-serif;margin:16px;max-width:680px;color:#111}
fieldset{margin:12px 0;border:1px solid #bbb;border-radius:6px}
label{display:block;margin:6px 0}
.row{display:flex;gap:10px;flex-wrap:wrap;align-items:center}
.row>label{flex:1;min-width:130px}
button{padding:8px 12px;margin:4px 4px 4px 0}
input[type=number],input[type=text],select{width:100%;box-sizing:border-box}
pre,textarea{background:#f4f4f4;padding:8px;white-space:pre-wrap;width:100%;box-sizing:border-box}
#desc{color:#444}
</style></head><body>
<h2>LED Diagnostik 8×24</h2>
<p>Batas brightness 10 %. Jalankan satu pengujian, amati LED, lalu salin laporan.</p>
<label>Pengujian<select id="test"></select></label>
<p id="desc"></p>
<fieldset><legend>Geometri (pemetaan koordinat)</legend>
<div class="row">
<label><input type="checkbox" id="portrait"> Portrait 8×24</label>
<label><input type="checkbox" id="mirrorX"> Mirror kiri-kanan</label>
<label><input type="checkbox" id="mirrorY"> Mirror atas-bawah</label>
</div>
<div class="row">
<label><input type="checkbox" id="serpentine" checked> Serpentine</label>
<label><input type="checkbox" id="evenRows" checked> Baris genap mundur</label>
<label><input type="checkbox" id="chainRev"> Urutan chain dibalik</label>
</div>
<div class="row">
<label><input type="checkbox" id="ntpXY" checked> Rumus repo NTP (XY kolom, landscape)</label>
</div>
</fieldset>
<fieldset><legend>Parameter</legend>
<div class="row">
<label>Panel (0-2)<input type="number" id="panel" min="0" max="2" value="0"></label>
<label>Digit (0-9)<input type="number" id="digit" min="0" max="9" value="8"></label>
<label>Font<select id="font"><option value="0">5×7</option><option value="1" selected>4×7</option></select></label>
</div>
<label>Waktu HH:MM<input type="text" id="time" value="12:34" maxlength="5"></label>
<div class="row">
<button type="button" onclick="setTime('12:34')">12:34</button>
<button type="button" onclick="setTime('00:00')">00:00</button>
<button type="button" onclick="setTime('11:11')">11:11</button>
<button type="button" onclick="setTime('22:22')">22:22</button>
<button type="button" onclick="setTime('88:88')">88:88</button>
<button type="button" onclick="setTime('23:59')">23:59</button>
</div>
<div class="row">
<label><input type="checkbox" id="colon" checked> Colon</label>
<label><input type="checkbox" id="clearBefore" checked> Bersihkan buffer</label>
<label><input type="checkbox" id="dynamic" checked> Dinamis</label>
</div>
<div class="row">
<label>Offset X<input type="number" id="offX" min="-24" max="24" value="0"></label>
<label>Offset Y<input type="number" id="offY" min="-24" max="24" value="0"></label>
<label>Interval ms<input type="number" id="interval" min="50" max="5000" value="1000"></label>
</div>
<label>Warna<select id="color">
<option value="0">Merah</option><option value="1">Hijau</option><option value="2">Biru</option>
<option value="3" selected>Putih</option><option value="4">Kuning</option><option value="5">Cyan</option>
<option value="6">Magenta</option><option value="7">Oranye</option>
</select></label>
<label>Brightness <span id="pctOut"></span><input type="range" id="percent" min="0" max="10" value="5"></label>
</fieldset>
<div class="row">
<button type="button" onclick="act('start')">Mulai</button>
<button type="button" onclick="act('stop')">Berhenti</button>
<button type="button" onclick="act('clear')">Bersihkan</button>
</div>
<pre id="status">Siap.</pre>
<h3>Laporan</h3>
<label>Hasil yang saya lihat<textarea id="note" rows="3"></textarea></label>
<button type="button" onclick="buildReport()">Buat laporan</button>
<textarea id="report" rows="12" readonly></textarea>
<script>
const TESTS=[
["Berhenti","LED mati."],
["1. Pemetaan","Pojok merah/hijau/biru/kuning, LED 0 putih. Cek apakah pojok sesuai posisi fisik."],
["2. Orientasi","Baris atas merah, bawah biru, kolom kiri hijau, kanan putih."],
["3. Sweep indeks","Menyala berurutan 0..191 sepanjang chain. Mode single/kumulatif lewat Bersihkan buffer."],
["4. Panel fisik","Hanya satu panel (64 LED) menyala. Pilih Panel 0-2 (panel 1 = LED 0-63)."],
["5. Font","Satu digit di tengah dengan font yang dipilih."],
["6. Digit 0-9","Digit 0 sampai 9 bergantian tiap interval, font dipilih."],
["7. Rendering","Satu digit di posisi offset X/Y yang persis, tanpa pemusatan."],
["8. Layout statis","Waktu dari kolom HH:MM, digambar sekali. Colon bisa dimatikan."],
["9. Framebuffer","Bergantian waktu dan 88:88. Bersihkan buffer mati = sisa piksel terlihat."],
["10. Dynamic update","Dinamis: colon berkedip tiap interval. Statis: digambar sekali."],
["11. Warna","Seluruh LED satu warna."],
["12. Brightness","Putih penuh pada brightness yang dipilih (maks 10 %, raw maks 25)."],
["13. Logika jam","Jam berjalan 1 detik per langkah dari waktu yang dipilih."]
];
const $=id=>document.getElementById(id);
const ck=id=>$(id).checked?1:0;
const testSel=$("test");
TESTS.forEach((t,i)=>{const o=document.createElement("option");o.value=i;o.textContent=t[0];testSel.appendChild(o);});
testSel.onchange=()=>$("desc").textContent=TESTS[testSel.value][1];
$("desc").textContent=TESTS[0][1];
function rawOf(p){return Math.min(25,Math.floor(p*255/100));}
function pctLabel(){const p=Number($("percent").value);$("pctOut").textContent=p+"% (raw "+rawOf(p)+", maks 25)";}
$("percent").oninput=pctLabel; pctLabel();
function setTime(t){$("time").value=t;}
function query(action){
  const q=new URLSearchParams();
  q.set("action",action);
  q.set("test",testSel.value);
  q.set("portrait",ck("portrait"));q.set("mirrorX",ck("mirrorX"));q.set("mirrorY",ck("mirrorY"));
  q.set("serpentine",ck("serpentine"));q.set("evenRows",ck("evenRows"));q.set("chainRev",ck("chainRev"));q.set("ntpXY",ck("ntpXY"));
  q.set("panel",$("panel").value);q.set("digit",$("digit").value);q.set("font",$("font").value);
  q.set("colon",ck("colon"));q.set("clearBefore",ck("clearBefore"));q.set("dynamic",ck("dynamic"));
  q.set("offX",$("offX").value);q.set("offY",$("offY").value);q.set("interval",$("interval").value);
  q.set("color",$("color").value);q.set("percent",$("percent").value);q.set("time",$("time").value);
  return q;
}
async function act(action){
  const r=await fetch("/apply?"+query(action));
  $("status").textContent=(r.ok?"":"GAGAL: ")+await r.text();
}
setInterval(async()=>{try{const r=await fetch("/status");$("status").textContent=await r.text();}catch(e){}},1000);
function buildReport(){
  const q=query("");q.delete("action");
  const lines=["LED diagnostik - laporan","Pengujian: "+TESTS[testSel.value][0],"Parameter: "+decodeURIComponent(q.toString()).split("&").join(", "),
    "Status: "+$("status").textContent,"Hasil yang terlihat: "+$("note").value];
  $("report").value=lines.join("\n");
  $("report").select();
}
</script>
</body></html>
)HTML";

}  // namespace

void setup() {
  Serial.begin(115200);
  strip.begin();
  strip.setBrightness(0);
  strip.clear();
  strip.show();

  WiFi.mode(WIFI_AP);
  WiFi.softAP("LEDDIAG");

  server.on("/", HTTP_GET, [](AsyncWebServerRequest* req) { req->send(200, "text/html", PAGE); });
  server.on("/apply", HTTP_GET, handleApply);
  server.on("/status", HTTP_GET, handleStatus);
  server.begin();

  Serial.printf("[led-diag] WebUI: http://%s\n", WiFi.softAPIP().toString().c_str());
}

void loop() {
  Params current;
  bool changed = false;
  portENTER_CRITICAL(&controlMux);
  current = active;
  changed = activeChanged;
  activeChanged = false;
  portEXIT_CRITICAL(&controlMux);

  if (changed) startRun(current);
  runTest(current);
  delay(2);
}
