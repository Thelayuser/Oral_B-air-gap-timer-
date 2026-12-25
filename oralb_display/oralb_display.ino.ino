// Oral-B iO standalone quadrant display for the LCDWiki E32R28T (ESP32-32E, 2.8" 320x240 landscape)
// Standalone: no server, no Wi-Fi, no phone. Listens to the brush's Bluetooth advertisements.
//
// STATUS: display confirmed working by the user (PANEL_ST7789 0). Ring layout and beeps are
// new and UNTESTED. The Bluetooth parsing is untested until the iO6 is available.
// Put this file in a folder named "oralb_display".
// Libraries (Library Manager): "NimBLE-Arduino" by h2zero (2.x) and "LovyanGFX" by lovyan03.
// Board: ESP32 Dev Module.
//
// DEMO_MODE = 1 simulates a brushing session so you can test the display and sound without the iO6.
// Set it to 0 once the brush is available.

#define LGFX_USE_V1
#include <LovyanGFX.hpp>
#include <NimBLEDevice.h>

// ------------------------------ settings -----------------------------------
#define DEMO_MODE      1      // 1 = fake brushing session, 0 = real iO6 via Bluetooth
#define DEMO_SPEED     4      // demo runs this many times faster than real time
#define DEBUG_RAW      1      // print raw Oral-B bytes over serial (115200 baud)
#define PANEL_ST7789   0      // 0 = ILI9341 (works on the user's board), 1 = ST7789P3 (E32R28T-1)
#define INVERT_COLORS  0      // flip if black and white look swapped
#define SWAP_RB        0      // set 1 if red and blue look swapped
#define ROTATION       3      // 1 = landscape, 3 = landscape upside down
#define USE_LED        0      // 1 = rear RGB LED shows the quadrant colour
#define TOTAL_SECONDS  120
#define QUADRANTS      4
#define SECS_PER_QUAD  (TOTAL_SECONDS / QUADRANTS)
#define IDLE_RESET_MS  10000  // brush not running this long -> ready for the next session
#define USE_PRESSURE   1      // 1 = active quadrant turns orange while you press too hard
#define PRESSURE_HIGH_VALUE 178  // pressure byte meaning "too hard" - UNVERIFIED, check the RAW output (byte 4 of the payload)

// ------------------------------ sound --------------------------------------
// Default: the board's own speaker connector (IO26 -> amplifier, enabled by IO4 = LOW).
// A small piezo disc or speaker on that 2-pin connector will work.
// Alternative: piezo straight on a free pin (e.g. 27) and GND, with BEEP_EN_PIN set to -1.
#define BEEP_ENABLED   1
#define BEEP_PIN       26
#define BEEP_EN_PIN    4

struct BeepState {
  int left = 0, freq = 0, onMs = 0, gapMs = 0;
  bool on = false;
  uint32_t next = 0;
} beepState;

void startBeeps(int count, int freq, int onMs, int gapMs) {
#if BEEP_ENABLED
  beepState.left = count; beepState.freq = freq;
  beepState.onMs = onMs;  beepState.gapMs = gapMs;
  beepState.on = false;   beepState.next = 0;
#endif
}

void beepTick(uint32_t now) {
#if BEEP_ENABLED
  if (beepState.on) {
    if (now >= beepState.next) {
      noTone(BEEP_PIN);
      if (BEEP_EN_PIN >= 0) digitalWrite(BEEP_EN_PIN, HIGH);   // amplifier off (no hiss)
      beepState.on = false;
      beepState.next = now + beepState.gapMs;
    }
    return;
  }
  if (beepState.left > 0 && now >= beepState.next) {
    if (BEEP_EN_PIN >= 0) digitalWrite(BEEP_EN_PIN, LOW);      // amplifier on
    tone(BEEP_PIN, beepState.freq);
    beepState.on = true;
    beepState.next = now + beepState.onMs;
    beepState.left--;
  }
#endif
}

// ------------------------------ display ------------------------------------
class LGFX : public lgfx::LGFX_Device {
#if PANEL_ST7789
  lgfx::Panel_ST7789 _panel;
#else
  lgfx::Panel_ILI9341 _panel;
#endif
  lgfx::Bus_SPI _bus;
  lgfx::Light_PWM _light;
public:
  LGFX() {
    {
      auto cfg = _bus.config();
      cfg.spi_host = SPI2_HOST;
      cfg.spi_mode = 0;
      cfg.freq_write = 40000000;   // lower to 27000000 if the picture glitches
      cfg.pin_sclk = 14;           // TFT_SCK
      cfg.pin_mosi = 13;           // TFT_MOSI
      cfg.pin_miso = -1;           // IO12 is a boot pin and we never read from the display
      cfg.pin_dc   = 2;            // TFT_RS
      _bus.config(cfg);
      _panel.setBus(&_bus);
    }
    {
      auto cfg = _panel.config();
      cfg.pin_cs = 15;             // TFT_CS
      cfg.pin_rst = -1;            // LCD reset is tied to the ESP32 EN pin
      cfg.pin_busy = -1;
      cfg.panel_width = 240;
      cfg.panel_height = 320;
      cfg.offset_x = 0;
      cfg.offset_y = 0;
      cfg.readable = false;
      cfg.invert = INVERT_COLORS;
      cfg.rgb_order = SWAP_RB;
      cfg.bus_shared = false;
      _panel.config(cfg);
    }
    {
      auto cfg = _light.config();
      cfg.pin_bl = 21;             // TFT_BL
      cfg.invert = false;
      cfg.freq = 44100;
      cfg.pwm_channel = 7;
      _light.config(cfg);
      _panel.setLight(&_light);
    }
    setPanel(&_panel);
  }
};
LGFX lcd;

static constexpr uint16_t C(uint8_t r, uint8_t g, uint8_t b) {
  return ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3);
}
static const uint16_t COL_BG     = C(0, 0, 0);
static const uint16_t COL_TODO   = C(40, 44, 52);
static const uint16_t COL_ACTIVE = C(0, 200, 90);    // current quadrant: bright green
static const uint16_t COL_DONEQ  = C(0, 90, 45);     // finished quadrants: dark green
static const uint16_t COL_ALLOK  = C(0, 200, 90);    // all done: everything bright green
static const uint16_t COL_WARN   = C(255, 170, 0);
static const uint16_t COL_WHITE  = C(255, 255, 255);

// Quadrant 1..4 -> position on screen. This is a GUESS: change it so that it
// matches the order your brush really uses (clockwise from top left here).
static const int   QUAD_COL[4]  = {0, 1, 1, 0};
static const int   QUAD_ROW[4]  = {0, 0, 1, 1};
static const char* QUAD_NAME[4] = {"Oben links", "Oben rechts", "Unten rechts", "Unten links"};

// Landscape layout (320 x 240): four quadrants form a rectangular ring, text and timer in the centre.
enum UiState { UI_IDLE = 0, UI_BRUSHING = 1, UI_DONE = 2 };
struct UiCache { int state = -1, cur = -2, left = -1, bar = -1; bool flash = false; bool press = false; } ui;

// Ring geometry
#define RING_X  6
#define RING_Y  6
#define RING_W  308                       // 6 + 308 = 314
#define RING_H  228                       // 6 + 228 = 234
#define RING_T  40                        // thickness of the ring
#define RING_GAP 4                        // gap between the quadrants
#define CX      (RING_X + RING_W / 2)     // 160 = centre of the screen
#define HALF_W  ((RING_W - RING_GAP) / 2)
#define HALF_H  ((RING_H - RING_GAP) / 2)

// One quadrant = an L-shaped piece: a horizontal bar plus a vertical bar meeting in the corner.
void drawCell(int q, uint16_t fill) {
  int c = QUAD_COL[q], r = QUAD_ROW[q];

  int hx = c ? RING_X + HALF_W + RING_GAP : RING_X;
  int hy = r ? RING_Y + RING_H - RING_T   : RING_Y;
  lcd.fillRoundRect(hx, hy, HALF_W, RING_T, 10, fill);

  int vx = c ? RING_X + RING_W - RING_T   : RING_X;
  int vy = r ? RING_Y + HALF_H + RING_GAP : RING_Y;
  lcd.fillRoundRect(vx, vy, RING_T, HALF_H, 10, fill);

  // number in the corner square
  int cx = c ? RING_X + RING_W - RING_T / 2 : RING_X + RING_T / 2;
  int cy = r ? RING_Y + RING_H - RING_T / 2 : RING_Y + RING_T / 2;
  char num[2] = { (char)('1' + q), 0 };
  lcd.setFont(&fonts::Font4);
  lcd.setTextSize(1);
  lcd.setTextPadding(0);
  lcd.setTextColor(COL_WHITE, fill);
  lcd.drawCenterString(num, cx, cy - 13);
}

void drawCountdown(int secsLeft) {
  char buf[8];
  snprintf(buf, sizeof(buf), "%d:%02d", secsLeft / 60, secsLeft % 60);
  lcd.setFont(&fonts::Font7);
  lcd.setTextSize(1.8f);                // timer size: 1.8 fills the centre; max about 1.9
  lcd.setTextPadding(220);
  lcd.setTextColor(COL_WHITE, COL_BG);
  lcd.drawCenterString(buf, CX, 77);    // vertically centred in the ring (move up/down if needed)
}

// state: UiState, cur: 0..3 current quadrant (or -1), left: seconds left, inQuad: seconds in this quadrant
void drawUI(int state, int cur, int left, int inQuad, bool flash, bool press) {
  bool full = (state != ui.state) || (cur != ui.cur) || (press != ui.press);
  if (full) {
    for (int q = 0; q < QUADRANTS; q++) {
      uint16_t col = COL_TODO;
      if (state == UI_DONE) col = COL_ALLOK;
      else if (state == UI_BRUSHING) col = (q < cur) ? COL_DONEQ : (q == cur ? (press ? COL_WARN : COL_ACTIVE) : COL_TODO);
      drawCell(q, col);
    }
  }
  if (left != ui.left || full) drawCountdown(left);
  ui.state = state; ui.cur = cur; ui.left = left; ui.flash = flash; ui.press = press;
}

// ------------------------------ rear RGB LED --------------------------------
// Common anode: LOW = on, HIGH = off. R = IO22, G = IO16, B = IO17.
void setLed(bool r, bool g, bool b) {
  digitalWrite(22, !r); digitalWrite(16, !g); digitalWrite(17, !b);
}

// ------------------------------ Bluetooth -----------------------------------
// Layout of the Oral-B advertisement (from memory of the oralb-ble parser, VERIFY with your iO6):
// manufacturer data from NimBLE = [0..1] company ID (0xDC 0x00), then payload:
//  [3] state (3 = running, 2 = idle, 4 = charging)  [4] pressure  [5..6] minutes, seconds
//  [7] mode  [8] sector (1..4 normally)  [9] sector timer  [10] number of sectors
const uint8_t STATE_RUNNING = 3;

struct BrushStatus {
  bool     valid = false;
  uint8_t  state = 0, pressure = 0, mode = 0, sector = 0;
  uint16_t seconds = 0;
  uint32_t lastSeenMs = 0;
} brush;

class AdvCallbacks : public NimBLEScanCallbacks {
  void onResult(const NimBLEAdvertisedDevice* dev) override {
    if (!dev->haveManufacturerData()) return;
    auto md = dev->getManufacturerData();
    const uint8_t* p = (const uint8_t*)md.data();
    size_t n = md.size();
    if (n < 13 || p[0] != 0xDC || p[1] != 0x00) return;   // not Oral-B
    // TODO: filter on your brush's MAC address once you know it.
#if DEBUG_RAW
    Serial.print("RAW: ");
    for (size_t i = 0; i < n; i++) Serial.printf("%02X ", p[i]);
    Serial.println();
#endif
    const uint8_t* d = p + 2;
    brush.state    = d[3];
    brush.pressure = d[4];
    brush.seconds  = d[5] * 60 + d[6];
    brush.mode     = d[7];
    brush.sector   = d[8];
    brush.lastSeenMs = millis();
    brush.valid = true;
  }
} advCallbacks;

// ------------------------------ demo mode -----------------------------------
// Fake brush: waits 3 s, "brushes" for 2 minutes (sped up), lingers, then restarts.
void demoTick(uint32_t now) {
  static uint32_t t0 = 0;
  static int phase = 0;                 // 0 waiting, 1 brushing, 2 pause
  brush.valid = true;
  brush.lastSeenMs = now;
  brush.pressure = 0;
  if (phase == 0) {
    brush.state = 2; brush.seconds = 0; brush.sector = 0xFF;
    if (now > 3000) { phase = 1; t0 = now; }
  } else if (phase == 1) {
    uint32_t el = (now - t0) * DEMO_SPEED / 1000;
    brush.state = STATE_RUNNING;
    brush.seconds = el;
    brush.pressure = ((el % 30) >= 12 && (el % 30) < 16) ? PRESSURE_HIGH_VALUE : 114;   // fake "too hard" moments
    brush.sector = (el < TOTAL_SECONDS) ? (el / SECS_PER_QUAD + 1) : 0xFE;
    if (el > TOTAL_SECONDS + 10 * DEMO_SPEED) { phase = 2; t0 = now; }
  } else {
    brush.state = 2; brush.sector = 0xFF;
    if (now - t0 > IDLE_RESET_MS + 4000) { phase = 0; brush.seconds = 0; t0 = now; }
  }
}

// ------------------------------ main ----------------------------------------
void setup() {
  Serial.begin(115200);
  pinMode(22, OUTPUT); pinMode(16, OUTPUT); pinMode(17, OUTPUT);
  setLed(false, false, false);
#if BEEP_ENABLED
  pinMode(BEEP_PIN, OUTPUT);
  if (BEEP_EN_PIN >= 0) { pinMode(BEEP_EN_PIN, OUTPUT); digitalWrite(BEEP_EN_PIN, HIGH); }  // amp off
#endif

  lcd.init();
  lcd.setRotation(ROTATION);            // landscape
  lcd.setBrightness(255);
  lcd.fillScreen(COL_BG);

#if !DEMO_MODE
  NimBLEDevice::init("");
  NimBLEScan* scan = NimBLEDevice::getScan();
  scan->setScanCallbacks(&advCallbacks, true);   // true = also report duplicates (data changes!)
  scan->setActiveScan(false);
  scan->setInterval(100);
  scan->setWindow(99);
  scan->setDuplicateFilter(0);
  scan->start(0, false);
  Serial.println("Listening for Oral-B...");
#else
  Serial.println("DEMO MODE: simulated brushing session");
#endif
}

void loop() {
  static bool inSession = false;
  static uint32_t accMs = 0, lastLoop = 0, idleSince = 0, flashUntil = 0;
  static int lastCur = -1, lastUiState = -1;

  uint32_t now = millis();
  uint32_t dt = now - lastLoop;
  lastLoop = now;

#if DEMO_MODE
  demoTick(now);
#endif

  bool running = brush.valid && brush.state == STATE_RUNNING && (now - brush.lastSeenMs < 3000);

  if (running) {
    idleSince = 0;
    if (!inSession) { inSession = true; accMs = 0; lastCur = -1; }
    accMs += dt;                         // own clock, only counts while the brush runs
  } else if (inSession) {
    if (idleSince == 0) idleSince = now;
    if (now - idleSince > IDLE_RESET_MS) { inSession = false; idleSince = 0; }
  }

  int state = UI_IDLE, cur = -1, left = TOTAL_SECONDS, inQuad = 0;
  if (inSession) {
    int elapsed = (brush.seconds > 0) ? (int)brush.seconds : (int)(accMs / 1000);
    if (elapsed > TOTAL_SECONDS) elapsed = TOTAL_SECONDS;
    left = TOTAL_SECONDS - elapsed;
    if (elapsed >= TOTAL_SECONDS) {
      state = UI_DONE;
    } else {
      state = UI_BRUSHING;
      int q = (brush.sector >= 1 && brush.sector <= QUADRANTS)
                ? brush.sector
                : (elapsed / SECS_PER_QUAD + 1);
      cur = q - 1;
      inQuad = elapsed % SECS_PER_QUAD;
      if (lastCur >= 0 && cur > lastCur) {            // quadrant changed
        flashUntil = now + 2500;                      // "Wechseln!"
        startBeeps(1, 2000, 150, 0);                  // one beep
      }
      lastCur = cur;
    }
  }

  if (state == UI_DONE && lastUiState != UI_DONE) {   // finished
    startBeeps(2, 2600, 150, 120);                    // double beep
  }
  if (state != lastUiState) {
    lcd.setBrightness(state == UI_IDLE ? 90 : 255);
    lastUiState = state;
  }

  bool press = USE_PRESSURE && state == UI_BRUSHING && brush.pressure == PRESSURE_HIGH_VALUE;
  drawUI(state, cur, left, inQuad, now < flashUntil, press);
  beepTick(now);

#if USE_LED
  if (state == UI_BRUSHING) {
    static const bool LR[4] = {true, false, false, true};
    static const bool LG[4] = {false, true, false, true};
    static const bool LB[4] = {false, false, true, false};
    setLed(LR[cur], LG[cur], LB[cur]);
  } else if (state == UI_DONE) setLed(false, true, false);
  else setLed(false, false, false);
#endif
  delay(10);
}
