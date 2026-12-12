#include <WiFi.h>
#include <WebServer.h>
#include <DNSServer.h>
#include <ArduinoOTA.h>
#include <Preferences.h>
#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#include <Adafruit_NeoPixel.h>
#include <time.h>

// Definice typu pro znelky MUSI byt uplne nahore v souboru - Arduino IDE
// vklada automaticky generovane prototypy funkci hned za #include radky,
// takze kdyby struct Jingle byl definovany niz, prototyp startJingle()
// by na nej odkazoval drive, nez je znamy (chyba "does not name a type").
struct JingleNote { uint16_t f; uint16_t d; };
struct Jingle { const JingleNote* notes; uint8_t len; };

// --- WI-FI A OTA ---
const char* WIFI_SSID     = "changeme";
const char* WIFI_PASSWORD = "changeme";
const char* OTA_HOSTNAME  = "changeme";

// --- RTC A CASOVE PASMO (CR: CET / CEST s automatickou zmenou) ---
#define RTC_I2C_ADDR      0x68
const char* TZ_EUROPE_PRAGUE = "CET-1CEST,M3.5.0,M10.5.0/3";
bool rtcPresent = false;
bool ntpSynced = false;
unsigned long lastTimeSyncAttempt = 0;

// --- MULTIPLAYER AP A PORTAL ---
const char* AP_SSID       = "ESP32-ARCADE";
WebServer webServer(80);
DNSServer dnsServer;
bool mpNetworkActive = false;

// --- PINY ---
#define I2C_SDA       8
#define I2C_SCL       9
#define NEOPIXEL_PIN  11
#define NUM_PIXELS    8
#define BUZZER_PIN    21

const int btnPins[4] = {4, 5, 6, 7}; // 0:VLEVO, 1:VPRAVO, 2:DOLU, 3:NAHORU
enum Btn { BTN_LEFT = 0, BTN_RIGHT = 1, BTN_DOWN = 2, BTN_UP = 3 };

#define SCREEN_WIDTH  128
#define SCREEN_HEIGHT 64
Adafruit_SSD1306 display(SCREEN_WIDTH, SCREEN_HEIGHT, &Wire, -1);
Adafruit_NeoPixel strip(NUM_PIXELS, NEOPIXEL_PIN, NEO_GRB + NEO_KHZ800);
Preferences prefs;

// Otoceni LED pasku: logicka LED 0 = fyzicka posledni
inline void setPx(int i, uint32_t c) {
  strip.setPixelColor(NUM_PIXELS - 1 - i, c);
}

// --- STAV KONZOLE ---
bool soundEnabled = true;
bool diagMode = false;
uint8_t ledBrightness = 8; // Jemny jas proti oslneni (0-255)
unsigned long exitHoldStart = 0;

enum AppState {
  STATE_MENU,
  STATE_PLAYING,
  STATE_GAMEOVER,
  STATE_DIAG,
  STATE_MP_MENU,
  STATE_MP_PAIRING,
  STATE_MP_COUNTDOWN,
  STATE_MP_PLAYING,
  STATE_MP_GAMEOVER,
  STATE_UTIL_MENU,
  STATE_UTIL_RUN
};
AppState appState = STATE_MENU;

// Hlavni menu: 8 singleplayer her + MULTIPLAYER + NASTROJE
const int NUM_GAMES = 8;
const int MENU_ITEMS = NUM_GAMES + 2;
const char* gameNames[NUM_GAMES] = {
  "1. TETRIS",
  "2. PACMAN",
  "3. DINOSAUR",
  "4. INVADERS",
  "5. BREAKOUT",
  "6. HAD",
  "7. MARIO",
  "8. AUTA"
};

const char* gameHint[NUM_GAMES] = {
  "< > ^ v",
  "< > ^ v",
  "^  v",
  "< >  ^",
  "< >",
  "< > ^ v",
  "^ skok v",
  "^v <brz >tur"
};

// Multiplayer hry (P1 = D-pad, P2 = Mobil)
const int NUM_MP_GAMES = 3;
const char* mpGameNames[NUM_MP_GAMES] = {
  "1. PONG 2P",
  "2. TRON DUEL",
  "3. TANKY 1v1"
};
const char* mpGameHints[NUM_MP_GAMES] = {
  "D-Pad vs Mobil palka",
  "Kdo narazi, prohra",
  "Sestrel soupere!"
};

// ============================================================================
// ZNELKY (JINGLES)
// ============================================================================
const JingleNote jTetris[] = {
  {659, 280}, {494, 140}, {523, 140}, {587, 280}, {523, 140}, {494, 140},
  {440, 280}, {440, 140}, {523, 140}, {659, 280}, {587, 140}, {523, 140},
  {494, 420}, {523, 140}, {587, 280}, {659, 280}, {523, 280}, {440, 280}, {440, 280},
  {0, 120},
  {587, 320}, {698, 160}, {880, 280}, {784, 140}, {698, 140},
  {659, 420}, {523, 140}, {659, 280}, {587, 140}, {523, 140},
  {494, 280}, {494, 140}, {523, 140}, {587, 280}, {659, 280}, {523, 280}, {440, 280}, {440, 320}
};

const JingleNote jPacman[] = {
  {494, 100}, {988, 100}, {740, 100}, {622, 100}, {988, 60}, {740, 140}, {622, 200},
  {523, 100}, {1047, 100}, {784, 100}, {659, 100}, {1047, 60}, {784, 140}, {659, 200},
  {494, 100}, {988, 100}, {740, 100}, {622, 100}, {988, 60}, {740, 140}, {622, 180},
  {740, 80}, {784, 80}, {831, 80}, {0, 40}, {831, 80}, {880, 80}, {932, 80}, {0, 40}, {932, 80}, {988, 240}
};

const JingleNote jDino[] = {
  {523, 85}, {659, 85}, {784, 110}, {0, 40}, {1047, 150},
  {784, 85}, {880, 85}, {988, 110}, {0, 40}, {784, 140},
  {659, 85}, {784, 85}, {880, 85}, {784, 85}, {659, 120}, {523, 200}
};

const JingleNote jInvaders[] = {
  {131, 150}, {123, 150}, {117, 150}, {110, 180},
  {131, 150}, {123, 150}, {117, 150}, {110, 180},
  {147, 150}, {139, 150}, {131, 150}, {123, 180},
  {117, 140}, {110, 140}, {104, 140}, {98, 240}
};

const JingleNote jBreakout[] = {
  {523, 75}, {659, 75}, {784, 75}, {1047, 75}, {784, 75}, {659, 75}, {784, 140},
  {587, 75}, {740, 75}, {880, 75}, {1175, 75}, {880, 75}, {740, 75}, {880, 140},
  {659, 75}, {784, 75}, {988, 75}, {1319, 90}, {1047, 90}, {784, 90}, {1047, 220}
};

const JingleNote jSnake[] = {
  {659,125},{587,125},{370,250},{415,250},{554,125},{494,125},{294,250},{330,250},
  {494,125},{440,125},{277,250},{330,250},{440,500}
};

const JingleNote jMario2[] = {
  {659, 110}, {0, 40}, {659, 110}, {0, 140}, {659, 110}, {0, 140},
  {523, 110}, {659, 140}, {0, 140}, {784, 240}, {0, 240}, {392, 240}, {0, 240},
  {523, 160}, {0, 120}, {392, 160}, {0, 120}, {330, 160}, {0, 100},
  {440, 130}, {0, 70}, {494, 130}, {0, 70}, {466, 110}, {440, 150},
  {392, 180}, {659, 180}, {784, 180}, {880, 150}, {0, 70}, {698, 120}, {784, 140}
};

const JingleNote jCars[] = {
  {466, 250}, {0, 75},  {466, 250}, {0, 75},  {466, 250}, {0, 75},  {466, 250}, {0, 75},
  {466, 333}, {494, 333}, {622, 250}, {0, 75},
  {466, 250}, {0, 75},  {466, 250}, {0, 175},
  {466, 333}, {494, 333}, {622, 250}, {0, 75},
  {466, 250}, {0, 75},  {466, 250}, {0, 175},
  {466, 333}, {494, 333}, {622, 250}, {0, 75},
  {466, 250}, {0, 75},  {466, 250}, {0, 175},
  {466, 333}, {494, 333}, {622, 250}, {0, 75},
  {698, 250}, {0, 75},  {698, 250}, {0, 75},
  {831, 333}, {740, 333}, {698, 250}, {0, 75},
  {466, 250}, {0, 75},  {466, 250}, {0, 75},
  {831, 333}, {740, 333}, {698, 250}, {0, 75},
  {466, 250}, {0, 75},  {466, 250}, {0, 175},
  {466, 333}, {494, 333}, {622, 250}, {0, 75},
  {466, 250}, {0, 75},  {466, 250}, {0, 75},
  {466, 333}, {494, 333}, {622, 250}, {0, 75},
  {466, 250}, {0, 75},  {466, 250}, {0, 75},
  {0, 1300}
};

const JingleNote jPong[] = {
  {988, 55}, {0, 130}, {784, 55}, {0, 130},
  {988, 55}, {0, 110}, {784, 55}, {0, 110},
  {1047, 55}, {0, 90}, {659, 55}, {0, 160},
  {523, 180}, {0, 60}, {392, 240}
};

const JingleNote jTron[] = {
  {220, 95}, {220, 95}, {262, 95}, {330, 95}, {294, 95}, {262, 95}, {220, 160},
  {196, 95}, {196, 95}, {247, 95}, {294, 95}, {262, 95}, {247, 95}, {196, 160},
  {220, 95}, {262, 95}, {330, 95}, {392, 95}, {440, 130}, {392, 130}, {330, 240}
};

const JingleNote jTanks[] = {
  {262, 100}, {330, 100}, {392, 100}, {523, 130}, {0, 50}, {392, 100}, {523, 180},
  {294, 100}, {349, 100}, {440, 100}, {587, 130}, {0, 50}, {440, 100}, {587, 180},
  {330, 100}, {392, 100}, {494, 100}, {659, 130}, {0, 50}, {587, 100}, {523, 240}
};

const Jingle gameJingles[NUM_GAMES] = {
  {jTetris,   sizeof(jTetris)   / sizeof(JingleNote)},
  {jPacman,   sizeof(jPacman)   / sizeof(JingleNote)},
  {jDino,     sizeof(jDino)     / sizeof(JingleNote)},
  {jInvaders, sizeof(jInvaders) / sizeof(JingleNote)},
  {jBreakout, sizeof(jBreakout) / sizeof(JingleNote)},
  {jSnake,    sizeof(jSnake)    / sizeof(JingleNote)},
  {jMario2,   sizeof(jMario2)   / sizeof(JingleNote)},
  {jCars,     sizeof(jCars)     / sizeof(JingleNote)}
};

const Jingle mpJingles[NUM_MP_GAMES] = {
  {jPong,  sizeof(jPong)  / sizeof(JingleNote)},
  {jTron,  sizeof(jTron)  / sizeof(JingleNote)},
  {jTanks, sizeof(jTanks) / sizeof(JingleNote)}
};

bool jingleActive = false;
const Jingle* currentJingle = nullptr;
int jinglePos = 0;
unsigned long jingleNoteEnd = 0;

void startJingle(const Jingle* j) {
  currentJingle = j;
  jinglePos = 0;
  jingleNoteEnd = 0;
  jingleActive = true;
}

void stopJingle() {
  jingleActive = false;
  currentJingle = nullptr;
  noTone(BUZZER_PIN);
}

void updateJingle() {
  if (!jingleActive || currentJingle == nullptr) return;
  if (!soundEnabled) { noTone(BUZZER_PIN); return; }
  if (millis() >= jingleNoteEnd) {
    JingleNote n = currentJingle->notes[jinglePos];
    if (n.f > 0) tone(BUZZER_PIN, n.f, (unsigned long)(n.d * 0.92f));
    else noTone(BUZZER_PIN);
    jingleNoteEnd = millis() + n.d;
    jinglePos = (jinglePos + 1) % currentJingle->len;
  }
}

int selectedGame = 0;
int selectedMpGame = 0;
int lastScore = 0;
int topScores[NUM_GAMES][3] = {0};

bool btnState[4] = {false, false, false, false};
bool btnLast[4]  = {false, false, false, false};
bool btnJustPressed[4] = {false, false, false, false};
bool btnJustReleased[4] = {false, false, false, false};

bool anyBtnJustPressed() {
  return btnJustPressed[BTN_LEFT] || btnJustPressed[BTN_RIGHT] ||
         btnJustPressed[BTN_DOWN] || btnJustPressed[BTN_UP];
}

// Stav mobilniho ovladace (Hrac 2)
struct MobilePad {
  bool connected;
  bool up;
  bool down;
  bool left;
  bool right;
  bool action;
  unsigned long lastSeen;
};
MobilePad p2Pad = {false, false, false, false, false, false, 0};

unsigned long countdownStart = 0;
int lastCountdownSec = -1;
int mpWinner = 0;
int mpScore1 = 0, mpScore2 = 0;

// ============================================================================
// RTC (I2C DS3231 / DS1307) + NTP + AUTOMATICKY LETNI / ZIMNI CAS
// ============================================================================
uint8_t decToBcd(int val) {
  return (uint8_t)(((val / 10) << 4) | (val % 10));
}

int bcdToDec(uint8_t val) {
  return (int)(((val >> 4) * 10) + (val & 0x0F));
}

bool probeRtc() {
  Wire.beginTransmission(RTC_I2C_ADDR);
  rtcPresent = (Wire.endTransmission() == 0);
  return rtcPresent;
}

bool writeLocalTimeToRtc(const struct tm& t) {
  if (!probeRtc()) return false;
  int yr = t.tm_year + 1900;
  if (yr < 2000) yr = 2000;
  int wday = (t.tm_wday == 0) ? 7 : t.tm_wday;

  Wire.beginTransmission(RTC_I2C_ADDR);
  Wire.write(0x00);
  Wire.write(decToBcd(t.tm_sec) & 0x7F);
  Wire.write(decToBcd(t.tm_min));
  Wire.write(decToBcd(t.tm_hour));
  Wire.write(decToBcd(wday));
  Wire.write(decToBcd(t.tm_mday));
  Wire.write(decToBcd(t.tm_mon + 1));
  Wire.write(decToBcd(yr - 2000));
  return (Wire.endTransmission() == 0);
}

bool readRtcToSystemTime() {
  if (!probeRtc()) return false;
  Wire.beginTransmission(RTC_I2C_ADDR);
  Wire.write(0x00);
  if (Wire.endTransmission() != 0) return false;

  if (Wire.requestFrom((uint8_t)RTC_I2C_ADDR, (uint8_t)7) < 7) return false;
  int sec   = bcdToDec(Wire.read() & 0x7F);
  int min   = bcdToDec(Wire.read() & 0x7F);
  int hour  = bcdToDec(Wire.read() & 0x3F);
  (void)Wire.read();
  int mday  = bcdToDec(Wire.read() & 0x3F);
  int month = bcdToDec(Wire.read() & 0x1F);
  int year  = bcdToDec(Wire.read()) + 2000;

  if (year < 2024 || month < 1 || month > 12 || mday < 1 || mday > 31) return false;

  setenv("TZ", TZ_EUROPE_PRAGUE, 1);
  tzset();

  struct tm tmRtc = {0};
  tmRtc.tm_year = year - 1900;
  tmRtc.tm_mon  = month - 1;
  tmRtc.tm_mday = mday;
  tmRtc.tm_hour = hour;
  tmRtc.tm_min  = min;
  tmRtc.tm_sec  = sec;
  tmRtc.tm_isdst = -1;

  time_t epoch = mktime(&tmRtc);
  if (epoch <= 0) return false;

  struct timeval tv = { epoch, 0 };
  settimeofday(&tv, nullptr);
  return true;
}

bool syncTimeFromWifiToRtc(uint32_t timeoutMs = 6000) {
  lastTimeSyncAttempt = millis();
  if (mpNetworkActive) return false;

  setenv("TZ", TZ_EUROPE_PRAGUE, 1);
  tzset();

  bool wasConnected = (WiFi.status() == WL_CONNECTED);
  if (!wasConnected) {
    WiFi.mode(WIFI_STA);
    WiFi.setHostname(OTA_HOSTNAME);
    WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
    uint32_t startMs = millis();
    while (WiFi.status() != WL_CONNECTED && millis() - startMs < timeoutMs) {
      delay(100);
    }
  }

  if (WiFi.status() != WL_CONNECTED) {
    if (!wasConnected) WiFi.mode(WIFI_OFF);
    return false;
  }

  configTzTime(TZ_EUROPE_PRAGUE, "pool.ntp.org", "time.nist.gov", "cz.pool.ntp.org");

  struct tm timeinfo = {0};
  bool gotNtp = false;
  uint32_t ntpStart = millis();
  while (millis() - ntpStart < 4500) {
    if (getLocalTime(&timeinfo, 250) && (timeinfo.tm_year + 1900) >= 2025) {
      gotNtp = true;
      break;
    }
  }

  if (gotNtp) {
    ntpSynced = true;
    writeLocalTimeToRtc(timeinfo);
  }

  if (!wasConnected && !diagMode) {
    WiFi.disconnect(true);
    WiFi.mode(WIFI_OFF);
  }
  return gotNtp;
}

bool getCurrentLocalTime(struct tm& outTm) {
  setenv("TZ", TZ_EUROPE_PRAGUE, 1);
  tzset();

  if (rtcPresent && !ntpSynced) {
    readRtcToSystemTime();
  }

  time_t now = time(nullptr);
  if (now > 1700000000) {
    localtime_r(&now, &outTm);
    return true;
  }

  if (readRtcToSystemTime()) {
    now = time(nullptr);
    localtime_r(&now, &outTm);
    return true;
  }

  outTm.tm_hour = 12;
  outTm.tm_min  = 0;
  outTm.tm_sec  = (millis() / 1000) % 60;
  outTm.tm_mday = 1;
  outTm.tm_mon  = 0;
  outTm.tm_year = 2026 - 1900;
  outTm.tm_isdst = 0;
  return false;
}

// ============================================================================
// WEBOVY OVLADAC PRO HRACE 2 (MOBIL)
// ============================================================================
const char CONTROLLER_HTML[] PROGMEM = R"rawliteral(
<!DOCTYPE html>
<html lang="cs">
<head>
<meta charset="UTF-8">
<meta name="viewport" content="width=device-width,initial-scale=1,maximum-scale=1,user-scalable=no">
<title>ESP32 Ovladac - Hrac 2</title>
<style>
  *{box-sizing:border-box;user-select:none;-webkit-user-select:none;touch-action:none;}
  body{margin:0;background:#111;color:#fff;font-family:sans-serif;display:flex;flex-direction:column;height:100vh;overflow:hidden;}
  #topBar{display:flex;justify-content:space-between;align-items:center;padding:10px 16px;background:#1d1d1d;font-size:15px;border-bottom:2px solid #ff3355;}
  #controls{flex:1;display:flex;justify-content:space-between;align-items:center;padding:14px;}
  .dpad{display:grid;grid-template-columns:repeat(3,72px);grid-template-rows:repeat(3,72px);gap:6px;}
  .btn{background:#2a2a2a;border:2px solid #555;border-radius:14px;color:#fff;font-size:26px;font-weight:bold;display:flex;align-items:center;justify-content:center;}
  .btn:active,.btn.active{background:#ff3355;border-color:#fff;color:#fff;}
  .actBtn{width:120px;height:120px;border-radius:50%;background:#ff3355;border:3px solid #fff;color:#fff;font-size:20px;font-weight:bold;display:flex;align-items:center;justify-content:center;}
  .actBtn:active,.actBtn.active{background:#ffaa00;color:#000;}
</style>
</head>
<body>
<div id="topBar">
  <span style="font-weight:bold;color:#ff5577">HRAC 2 (MOBIL)</span>
  <span style="color:#0f0">PRIPOJENO</span>
</div>
<div id="controls">
  <div class="dpad">
    <div></div><div class="btn" data-k="u">▲</div><div></div>
    <div class="btn" data-k="l">◀</div><div></div><div class="btn" data-k="r">▶</div>
    <div></div><div class="btn" data-k="d">▼</div><div></div>
  </div>
  <div class="actBtn" data-k="a">PALBA</div>
</div>
<script>
let keys = {u:0, d:0, l:0, r:0, a:0};
function sendState(){
  fetch(`/in?u=${keys.u}&d=${keys.d}&l=${keys.l}&r=${keys.r}&a=${keys.a}`).catch(()=>{});
}
sendState();
setInterval(sendState, 110);

document.querySelectorAll('[data-k]').forEach(el=>{
  const k = el.getAttribute('data-k');
  const setK = (val, e) => {
    if(e) e.preventDefault();
    if(keys[k] !== val){
      keys[k] = val;
      el.classList.toggle('active', val===1);
      sendState();
    }
  };
  el.addEventListener('touchstart', e=>setK(1,e), {passive:false});
  el.addEventListener('touchend', e=>setK(0,e), {passive:false});
  el.addEventListener('touchcancel', e=>setK(0,e), {passive:false});
  el.addEventListener('mousedown', e=>setK(1,e));
  el.addEventListener('mouseup', e=>setK(0,e));
  el.addEventListener('mouseleave', e=>setK(0,e));
});
</script>
</body>
</html>
)rawliteral";

// ============================================================================
// ZAKLADNI FUNKCE PRO SKORE, ZVUK A LED
// ============================================================================
void loadTopScores() {
  prefs.begin("arcade_6g", true);
  for (int g = 0; g < NUM_GAMES; g++) {
    for (int r = 0; r < 3; r++) {
      char key[12];
      snprintf(key, sizeof(key), "g%d_r%d", g, r);
      topScores[g][r] = prefs.getInt(key, 0);
    }
  }
  prefs.end();
}

void saveTopScoresForGame(int g) {
  prefs.begin("arcade_6g", false);
  for (int r = 0; r < 3; r++) {
    char key[12];
    snprintf(key, sizeof(key), "g%d_r%d", g, r);
    prefs.putInt(key, topScores[g][r]);
  }
  prefs.end();
}

void clearGameScores(int g) {
  if (g < 0 || g >= NUM_GAMES) return;
  for (int r = 0; r < 3; r++) topScores[g][r] = 0;
  saveTopScoresForGame(g);
}

void recordScore(int gameIdx, int score) {
  if (score <= 0 || gameIdx >= NUM_GAMES) return;
  int* arr = topScores[gameIdx];
  bool changed = false;

  if (score > arr[0]) {
    arr[2] = arr[1]; arr[1] = arr[0]; arr[0] = score; changed = true;
  } else if (score > arr[1]) {
    arr[2] = arr[1]; arr[1] = score; changed = true;
  } else if (score > arr[2]) {
    arr[2] = score; changed = true;
  }
  if (changed) saveTopScoresForGame(gameIdx);
}

void updateButtons() {
  for (int i = 0; i < 4; i++) {
    btnLast[i] = btnState[i];
    btnState[i] = (digitalRead(btnPins[i]) == LOW);
    btnJustPressed[i]  = (btnState[i] && !btnLast[i]);
    btnJustReleased[i] = (!btnState[i] && btnLast[i]);
  }
}

void playTone(int freq, int dur) {
  if (soundEnabled && freq > 0) tone(BUZZER_PIN, freq, dur);
}

void playMelody(const int* notes, const int* durs, int count) {
  if (!soundEnabled) return;
  for (int i = 0; i < count; i++) {
    if (notes[i] > 0) tone(BUZZER_PIN, notes[i], durs[i]);
    delay(durs[i] + 15);
  }
  noTone(BUZZER_PIN);
}

void triggerGameOver(int score) {
  stopJingle();
  lastScore = score;
  recordScore(selectedGame, score);
  appState = STATE_GAMEOVER;
  const int notes[] = {330, 294, 247, 196};
  const int durs[]  = {90, 90, 90, 220};
  playMelody(notes, durs, 4);
}

void showSmoothRainbow(uint16_t baseHue, bool highlightSelected, int selectedIdx) {
  for (int i = 0; i < NUM_PIXELS; i++) {
    uint16_t hue = baseHue + (uint16_t)((uint32_t)i * 65535UL / NUM_PIXELS);
    uint32_t c = strip.gamma32(strip.ColorHSV(hue));
    uint8_t r = (uint8_t)((c >> 16) & 0xFF);
    uint8_t g = (uint8_t)((c >> 8) & 0xFF);
    uint8_t b = (uint8_t)(c & 0xFF);

    if (highlightSelected && i != selectedIdx) {
      r /= 5; g /= 5; b /= 5;
    }
    setPx(i, strip.Color(r, g, b));
  }
  strip.show();
}

void showProgressLeds(float pct, uint8_t r, uint8_t g, uint8_t b) {
  float pos = pct * NUM_PIXELS / 100.0f;
  for (int i = 0; i < NUM_PIXELS; i++) {
    float f = pos - i;
    if (f <= 0) { setPx(i, 0); continue; }
    if (f > 1) f = 1;
    setPx(i, strip.Color((uint8_t)(r * f), (uint8_t)(g * f), (uint8_t)(b * f)));
  }
  strip.show();
}

// ============================================================================
// NASTROJE
// ============================================================================
const int NUM_UTILS = 9;
const char* utilNames[NUM_UTILS] = {
  "1. HODINY",
  "2. BUDIK",
  "3. STOPKY",
  "4. CASOVAC",
  "5. KOSTKA/MINCE",
  "6. KALKULACKA",
  "7. LED EFEKTY",
  "8. MELODIE",
  "9. NOCNI STOLEK"
};
const char* utilHints[NUM_UTILS] = {
  "<> styl  ^ sync  v lad",
  "<> pole  ^/v nastav",
  "^ start/stop  > kolo",
  "<> min  ^ start  v rst",
  "^ hodit  <> rezim",
  "< > ^ OK  v smaz",
  "< > zmena efektu",
  "^v vyber  > PLAY",
  "^ lampa  > budiky  v vyp"
};
int selectedUtil = 0;

// --- 1. HODINY ---
const int NUM_CLOCK_STYLES = 4;
const char* clockStyleNames[NUM_CLOCK_STYLES] = {
  "DIGITAL", "ANALOG", "BINARNI", "VELKE+LED"
};
int clockStyle = 0;
int clockAdjustMode = 0;

void drawClockStyleDigital(const struct tm& t, bool hasTime) {
  char buf[16];
  snprintf(buf, sizeof(buf), "%02d:%02d:%02d", t.tm_hour, t.tm_min, t.tm_sec);
  display.setTextSize(2);
  display.setCursor(16, 15);
  display.print(buf);

  display.setTextSize(1);
  char dateBuf[20];
  snprintf(dateBuf, sizeof(dateBuf), "%02d.%02d.%04d", t.tm_mday, t.tm_mon + 1, t.tm_year + 1900);
  display.setCursor(0, 38);
  display.print(dateBuf);

  display.setCursor(74, 38);
  if (!hasTime) display.print(F("NO-RTC"));
  else if (t.tm_isdst > 0) display.print(F("LETNI"));
  else display.print(F("ZIMNI"));

  display.setCursor(0, 52);
  if (clockAdjustMode == 1) display.print(F("LADIS HODINY (^/v)"));
  else if (clockAdjustMode == 2) display.print(F("LADIS MINUTY (^/v)"));
  else {
    display.print(rtcPresent ? F("RTC:OK ") : F("RTC:NE "));
    display.print(ntpSynced ? F("NTP:OK") : F("NTP:-"));
  }
}

void drawClockStyleAnalog(const struct tm& t) {
  int cx = 36, cy = 36, r = 23;
  display.drawCircle(cx, cy, r, SSD1306_WHITE);
  for (int h = 0; h < 12; h++) {
    float ang = h * 30.0f * 0.01745329f;
    int x1 = cx + (int)(sin(ang) * (r - 3));
    int y1 = cy - (int)(cos(ang) * (r - 3));
    int x2 = cx + (int)(sin(ang) * r);
    int y2 = cy - (int)(cos(ang) * r);
    display.drawLine(x1, y1, x2, y2, SSD1306_WHITE);
  }

  float secAng  = t.tm_sec * 6.0f * 0.01745329f;
  float minAng  = (t.tm_min + t.tm_sec / 60.0f) * 6.0f * 0.01745329f;
  float hourAng = ((t.tm_hour % 12) + t.tm_min / 60.0f) * 30.0f * 0.01745329f;

  display.drawLine(cx, cy, cx + (int)(sin(hourAng) * 11), cy - (int)(cos(hourAng) * 11), SSD1306_WHITE);
  display.drawLine(cx, cy, cx + (int)(sin(minAng) * 17),  cy - (int)(cos(minAng) * 17),  SSD1306_WHITE);
  display.drawLine(cx, cy, cx + (int)(sin(secAng) * 19),  cy - (int)(cos(secAng) * 19),  SSD1306_WHITE);
  display.fillCircle(cx, cy, 2, SSD1306_WHITE);

  char hm[8];
  snprintf(hm, sizeof(hm), "%02d:%02d", t.tm_hour, t.tm_min);
  display.setTextSize(2);
  display.setCursor(66, 18);
  display.print(hm);

  char sc[8];
  snprintf(sc, sizeof(sc), ":%02d", t.tm_sec);
  display.setTextSize(1);
  display.setCursor(82, 38);
  display.print(sc);
  display.setCursor(66, 50);
  display.print(t.tm_isdst > 0 ? F("CEST +2") : F("CET +1"));
}

void drawClockStyleBinary(const struct tm& t) {
  int vals[3] = {t.tm_hour, t.tm_min, t.tm_sec};
  const char* lbl[3] = {"H", "M", "S"};
  int colsX[3] = {24, 58, 92};

  display.setTextSize(1);
  for (int c = 0; c < 3; c++) {
    display.setCursor(colsX[c] + 2, 13);
    display.print(lbl[c]);
    for (int b = 0; b < 6; b++) {
      int bitVal = (vals[c] >> (5 - b)) & 1;
      int bx = colsX[c];
      int by = 22 + b * 6;
      if (bitVal) display.fillRect(bx, by, 5, 4, SSD1306_WHITE);
      else        display.drawRect(bx, by, 5, 4, SSD1306_WHITE);
    }
  }
}

void drawClockStyleBigLed(const struct tm& t) {
  char buf[16];
  snprintf(buf, sizeof(buf), "%02d:%02d", t.tm_hour, t.tm_min);
  display.setTextSize(3);
  display.setCursor(19, 16);
  display.print(buf);

  display.setTextSize(1);
  char sub[24];
  snprintf(sub, sizeof(sub), "SEK %02d  %s", t.tm_sec, (t.tm_isdst > 0) ? "LETNI" : "ZIMNI");
  display.setCursor(16, 48);
  display.print(sub);
}

void updateClockUtil() {
  if (btnJustPressed[BTN_LEFT]) {
    clockStyle = (clockStyle - 1 + NUM_CLOCK_STYLES) % NUM_CLOCK_STYLES;
    clockAdjustMode = 0;
    playTone(550, 20);
  }
  if (btnJustPressed[BTN_RIGHT]) {
    clockStyle = (clockStyle + 1) % NUM_CLOCK_STYLES;
    clockAdjustMode = 0;
    playTone(650, 20);
  }
  if (btnJustPressed[BTN_DOWN]) {
    clockAdjustMode = (clockAdjustMode + 1) % 3;
    playTone(460, 20);
  }

  struct tm curTm;
  bool hasTime = getCurrentLocalTime(curTm);

  if (btnJustPressed[BTN_UP]) {
    if (clockAdjustMode == 1) {
      curTm.tm_hour = (curTm.tm_hour + 1) % 24;
      curTm.tm_isdst = -1;
      time_t ep = mktime(&curTm);
      struct timeval tv = { ep, 0 };
      settimeofday(&tv, nullptr);
      writeLocalTimeToRtc(curTm);
      playTone(800, 25);
    } else if (clockAdjustMode == 2) {
      curTm.tm_min = (curTm.tm_min + 1) % 60;
      curTm.tm_sec = 0;
      curTm.tm_isdst = -1;
      time_t ep = mktime(&curTm);
      struct timeval tv = { ep, 0 };
      settimeofday(&tv, nullptr);
      writeLocalTimeToRtc(curTm);
      playTone(800, 25);
    } else {
      playTone(880, 30);
      syncTimeFromWifiToRtc(5000);
      getCurrentLocalTime(curTm);
    }
  }

  display.clearDisplay();
  display.setTextColor(SSD1306_WHITE);
  display.setTextSize(1);
  display.setCursor(0, 0);
  display.print(F("HODINY: "));
  display.print(clockStyleNames[clockStyle]);
  display.drawLine(0, 10, 128, 10, SSD1306_WHITE);

  switch (clockStyle) {
    case 0: drawClockStyleDigital(curTm, hasTime); break;
    case 1: drawClockStyleAnalog(curTm); break;
    case 2: drawClockStyleBinary(curTm); break;
    case 3: drawClockStyleBigLed(curTm); break;
  }
  display.display();

  strip.clear();
  int secIdx = (curTm.tm_sec * NUM_PIXELS) / 60;
  setPx(secIdx, strip.Color(0, 200, 255));
  if (curTm.tm_isdst > 0) setPx(0, strip.Color(255, 180, 0));
  strip.show();
}

// --- 2. BUDIK ---
int alarmHour = 7, alarmMin = 0;
bool alarmEnabled = false;
bool alarmRinging = false;
int alarmField = 0;
int lastAlarmTriggeredMin = -1;
unsigned long lastAlarmBeepMs = 0;

void loadAlarmPrefs() {
  prefs.begin("utils_cfg", true);
  alarmHour    = constrain(prefs.getInt("alm_h", 7), 0, 23);
  alarmMin     = constrain(prefs.getInt("alm_m", 0), 0, 59);
  alarmEnabled = prefs.getBool("alm_en", false);
  prefs.end();
}

void saveAlarmPrefs() {
  prefs.begin("utils_cfg", false);
  prefs.putInt("alm_h", alarmHour);
  prefs.putInt("alm_m", alarmMin);
  prefs.putBool("alm_en", alarmEnabled);
  prefs.end();
}

void checkAlarmTrigger() {
  struct tm curTm;
  getCurrentLocalTime(curTm);
  int nowKey = curTm.tm_hour * 60 + curTm.tm_min;

  if (!alarmEnabled) {
    alarmRinging = false;
    return;
  }

  if (curTm.tm_hour == alarmHour && curTm.tm_min == alarmMin && curTm.tm_sec < 5) {
    if (lastAlarmTriggeredMin != nowKey) {
      lastAlarmTriggeredMin = nowKey;
      alarmRinging = true;
    }
  } else if (nowKey != lastAlarmTriggeredMin) {
    lastAlarmTriggeredMin = -1;
  }

  if (alarmRinging) {
    if (anyBtnJustPressed()) {
      alarmRinging = false;
      noTone(BUZZER_PIN);
      playTone(523, 80);
      return;
    }
    if (millis() - lastAlarmBeepMs >= 350) {
      lastAlarmBeepMs = millis();
      static bool alt = false;
      alt = !alt;
      playTone(alt ? 1046 : 784, 180);
      strip.fill(alt ? strip.Color(255, 60, 0) : strip.Color(255, 220, 0));
      strip.show();
    }
  }
}

void updateAlarmUtil() {
  if (alarmRinging && anyBtnJustPressed()) {
    alarmRinging = false;
    noTone(BUZZER_PIN);
    playTone(523, 80);
    return;
  }

  if (btnJustPressed[BTN_LEFT]) {
    alarmField = (alarmField - 1 + 3) % 3;
    playTone(520, 15);
  }
  if (btnJustPressed[BTN_RIGHT]) {
    alarmField = (alarmField + 1) % 3;
    playTone(620, 15);
  }

  int delta = 0;
  if (btnJustPressed[BTN_UP])   delta = 1;
  if (btnJustPressed[BTN_DOWN]) delta = -1;

  if (delta != 0) {
    if (alarmField == 0) {
      alarmHour = (alarmHour + delta + 24) % 24;
    } else if (alarmField == 1) {
      alarmMin = (alarmMin + delta + 60) % 60;
    } else {
      alarmEnabled = !alarmEnabled;
    }
    saveAlarmPrefs();
    playTone(740, 20);
  }

  struct tm curTm;
  getCurrentLocalTime(curTm);

  display.clearDisplay();
  display.setTextColor(SSD1306_WHITE);
  display.setTextSize(1);
  display.setCursor(0, 0);
  display.print(F("BUDIK  "));
  char curBuf[12];
  snprintf(curBuf, sizeof(curBuf), "NYNI %02d:%02d", curTm.tm_hour, curTm.tm_min);
  display.setCursor(62, 0);
  display.print(curBuf);
  display.drawLine(0, 10, 128, 10, SSD1306_WHITE);

  char almBuf[8];
  snprintf(almBuf, sizeof(almBuf), "%02d:%02d", alarmHour, alarmMin);
  display.setTextSize(3);
  display.setCursor(16, 16);
  display.print(almBuf);

  if (alarmField == 0) display.drawLine(16, 41, 50, 41, SSD1306_WHITE);
  else if (alarmField == 1) display.drawLine(70, 41, 104, 41, SSD1306_WHITE);

  display.setTextSize(1);
  display.setCursor(0, 45);
  display.print(F("STAV: "));
  display.print(alarmRinging ? F("ZVONI!") : (alarmEnabled ? F("ZAPNUT") : F("VYPNUT")));

  display.setCursor(0, 56);
  display.print(F("<> pole  ^/v zmena"));
  display.display();

  strip.clear();
  if (alarmEnabled) {
    for (int i = 0; i < NUM_PIXELS; i++) setPx(i, strip.Color(255, 150, 0));
  }
  strip.show();
}

// --- 3. STOPKY ---
bool swRunning = false;
unsigned long swAccumMs = 0;
unsigned long swStartMs = 0;
unsigned long swLaps[3] = {0, 0, 0};
int swLapCount = 0;

unsigned long getStopwatchMs() {
  if (swRunning) return swAccumMs + (millis() - swStartMs);
  return swAccumMs;
}

void updateStopwatchUtil() {
  if (btnJustPressed[BTN_UP]) {
    if (!swRunning) {
      swStartMs = millis();
      swRunning = true;
      playTone(880, 35);
    } else {
      swAccumMs += millis() - swStartMs;
      swRunning = false;
      playTone(587, 35);
    }
  }

  if (btnJustPressed[BTN_DOWN]) {
    swRunning = false;
    swAccumMs = 0;
    swLapCount = 0;
    swLaps[0] = swLaps[1] = swLaps[2] = 0;
    playTone(360, 40);
  }

  if (btnJustPressed[BTN_RIGHT]) {
    unsigned long cur = getStopwatchMs();
    for (int i = 2; i > 0; i--) swLaps[i] = swLaps[i - 1];
    swLaps[0] = cur;
    if (swLapCount < 3) swLapCount++;
    playTone(1046, 25);
  }

  unsigned long ms = getStopwatchMs();
  int tenths = (ms / 100) % 10;
  int secs   = (ms / 1000) % 60;
  int mins   = (ms / 60000) % 100;

  display.clearDisplay();
  display.setTextColor(SSD1306_WHITE);
  display.setTextSize(1);
  display.setCursor(0, 0);
  display.print(F("STOPKY "));
  display.print(swRunning ? F("[BEZI]") : F("[PAUZA]"));
  display.drawLine(0, 10, 128, 10, SSD1306_WHITE);

  char mainBuf[16];
  snprintf(mainBuf, sizeof(mainBuf), "%02d:%02d.%d", mins, secs, tenths);
  display.setTextSize(2);
  display.setCursor(12, 14);
  display.print(mainBuf);

  display.setTextSize(1);
  for (int i = 0; i < swLapCount; i++) {
    unsigned long lm = swLaps[i];
    char lBuf[24];
    snprintf(lBuf, sizeof(lBuf), "L%d %02lu:%02lu.%lu",
             i + 1, (lm / 60000) % 100, (lm / 1000) % 60, (lm / 100) % 10);
    display.setCursor(0, 34 + i * 9);
    display.print(lBuf);
  }
  if (swLapCount == 0) {
    display.setCursor(0, 42);
    display.print(F("^ start/stop  > kolo"));
    display.setCursor(0, 52);
    display.print(F("v nulovat"));
  }
  display.display();

  strip.clear();
  if (swRunning) {
    setPx(secs % NUM_PIXELS, strip.Color(0, 255, 120));
  } else if (ms > 0) {
    for (int i = 0; i < NUM_PIXELS; i++) setPx(i, strip.Color(255, 160, 0));
  }
  strip.show();
}

// --- 4. CASOVAC (MINUTKA) ---
int timerSetMinutes = 5;
unsigned long timerRemainingMs = 300000UL;
unsigned long timerLastTickMs = 0;
bool timerRunning = false;
bool timerFinished = false;

void updateTimerUtil() {
  if (timerFinished && anyBtnJustPressed()) {
    timerFinished = false;
    timerRemainingMs = (unsigned long)timerSetMinutes * 60000UL;
    noTone(BUZZER_PIN);
    playTone(523, 60);
    return;
  }

  if (!timerRunning) {
    if (btnJustPressed[BTN_LEFT]) {
      timerSetMinutes = max(1, timerSetMinutes - 1);
      timerRemainingMs = (unsigned long)timerSetMinutes * 60000UL;
      playTone(500, 15);
    }
    if (btnJustPressed[BTN_RIGHT]) {
      timerSetMinutes = min(99, timerSetMinutes + 1);
      timerRemainingMs = (unsigned long)timerSetMinutes * 60000UL;
      playTone(620, 15);
    }
  }

  if (btnJustPressed[BTN_UP]) {
    if (!timerRunning) {
      if (timerRemainingMs == 0) timerRemainingMs = (unsigned long)timerSetMinutes * 60000UL;
      timerRunning = true;
      timerLastTickMs = millis();
      playTone(880, 30);
    } else {
      timerRunning = false;
      playTone(587, 30);
    }
  }

  if (btnJustPressed[BTN_DOWN]) {
    timerRunning = false;
    timerFinished = false;
    timerRemainingMs = (unsigned long)timerSetMinutes * 60000UL;
    playTone(360, 35);
  }

  if (timerRunning) {
    unsigned long now = millis();
    unsigned long dt = now - timerLastTickMs;
    timerLastTickMs = now;
    if (dt >= timerRemainingMs) {
      timerRemainingMs = 0;
      timerRunning = false;
      timerFinished = true;
      playMelody((const int[]){1046, 784, 1046, 1318}, (const int[]){120, 120, 120, 250}, 4);
    } else {
      timerRemainingMs -= dt;
    }
  }

  unsigned long totalSec = (timerRemainingMs + 999) / 1000;
  int dispMin = (totalSec / 60) % 100;
  int dispSec = totalSec % 60;

  display.clearDisplay();
  display.setTextColor(SSD1306_WHITE);
  display.setTextSize(1);
  display.setCursor(0, 0);
  display.print(F("CASOVAC "));
  display.print(timerFinished ? F("KONEC!") : (timerRunning ? F("BEZI") : F("NASTAV")));
  display.drawLine(0, 10, 128, 10, SSD1306_WHITE);

  char tBuf[12];
  snprintf(tBuf, sizeof(tBuf), "%02d:%02d", dispMin, dispSec);
  display.setTextSize(3);
  display.setCursor(19, 16);
  display.print(tBuf);

  display.setTextSize(1);
  display.setCursor(0, 52);
  display.print(F("<> min  ^ start  v rst"));
  display.display();

  unsigned long fullMs = max(1UL, (unsigned long)timerSetMinutes * 60000UL);
  float pct = (float)timerRemainingMs * 100.0f / (float)fullMs;
  if (timerFinished) strip.fill(strip.Color(255, 40, 40));
  else showProgressLeds(pct, 0, 220, 140);
  strip.show();
}

// --- 5. KOSTKA & MINCE ---
bool diceMode = true;
int diceValue = 6;
bool coinHeads = true;
int rollAnimFrames = 0;

void updateDiceCoinUtil() {
  if (btnJustPressed[BTN_LEFT] || btnJustPressed[BTN_RIGHT]) {
    diceMode = !diceMode;
    playTone(620, 20);
  }
  if (btnJustPressed[BTN_UP]) {
    rollAnimFrames = 10;
    playTone(784, 25);
  }

  if (rollAnimFrames > 0) {
    rollAnimFrames--;
    if (diceMode) diceValue = random(1, 7);
    else coinHeads = (random(0, 2) == 0);
    if (rollAnimFrames == 0) playTone(1046, 70);
  }

  display.clearDisplay();
  display.setTextColor(SSD1306_WHITE);
  display.setTextSize(1);
  display.setCursor(0, 0);
  display.print(diceMode ? F("KOSTKA (D6)") : F("MINCE"));
  display.drawLine(0, 10, 128, 10, SSD1306_WHITE);

  if (diceMode) {
    display.drawRoundRect(46, 15, 36, 32, 5, SSD1306_WHITE);
    display.setTextSize(3);
    display.setCursor(55, 20);
    display.print(diceValue);
  } else {
    display.drawCircle(64, 31, 16, SSD1306_WHITE);
    display.setTextSize(2);
    display.setCursor(coinHeads ? 40 : 34, 24);
    display.print(coinHeads ? F("PANNA") : F("OREL"));
  }

  display.setTextSize(1);
  display.setCursor(0, 54);
  display.print(F("^ hodit   <> kostka/mince"));
  display.display();

  strip.clear();
  if (diceMode) {
    for (int i = 0; i < diceValue && i < NUM_PIXELS; i++) setPx(i, strip.Color(120, 180, 255));
  } else {
    for (int i = 0; i < NUM_PIXELS; i++) {
      setPx(i, coinHeads ? strip.Color(255, 200, 0) : strip.Color(0, 220, 255));
    }
  }
  strip.show();
}

// --- 6. KALKULACKA ---
const char calcKeys[] = "0123456789+-*/.=C";
const int NUM_CALC_KEYS = 17;
String calcExpr = "", calcResult = "";
int calcCursor = 0;
bool calcJustEvaled = false;

bool isOpChar(char c) { return c == '+' || c == '-' || c == '*' || c == '/'; }

bool evalExpr(const String& s, double& out) {
  double nums[12]; char ops[12]; int n = 0, o = 0;
  String buf = "";
  for (unsigned i = 0; i < s.length(); i++) {
    char c = s[i];
    if ((c >= '0' && c <= '9') || c == '.') buf += c;
    else if (isOpChar(c)) {
      if (buf == "") { if (c == '-') buf = "-"; else return false; }
      else if (buf == "-") return false;
      else {
        if (n >= 11) return false;
        nums[n++] = buf.toDouble(); buf = ""; ops[o++] = c;
      }
    }
  }
  if (buf == "" || buf == "-") return false;
  nums[n++] = buf.toDouble();

  double vals[12]; char ops2[12]; int m = 0, q = 0;
  vals[0] = nums[0];
  for (int k = 0; k < o; k++) {
    if (ops[k] == '*') vals[m] *= nums[k + 1];
    else if (ops[k] == '/') { if (nums[k + 1] == 0) return false; vals[m] /= nums[k + 1]; }
    else { ops2[q++] = ops[k]; vals[++m] = nums[k + 1]; }
  }
  out = vals[0];
  for (int k = 0; k < q; k++) out += (ops2[k] == '+') ? vals[k + 1] : -vals[k + 1];
  return true;
}

String fmtNum(double r) {
  if (isnan(r) || isinf(r)) return "ERR";
  if (fabs(r) < 1e9 && r == floor(r)) return String((long)r);
  char buf[24]; snprintf(buf, sizeof(buf), "%.6g", r);
  return String(buf);
}

void calcPress(char k) {
  if (k == 'C') { calcExpr = ""; calcResult = ""; return; }
  if (k == '=') {
    double r;
    if (evalExpr(calcExpr, r)) { calcResult = fmtNum(r); if (calcResult != "ERR") { calcExpr = calcResult; calcJustEvaled = true; } }
    else calcResult = "ERR";
    return;
  }
  bool numKey = (k >= '0' && k <= '9') || k == '.';
  if (calcJustEvaled && numKey) calcExpr = "";
  calcJustEvaled = false;
  if (calcExpr.length() >= 24) return;

  if (isOpChar(k)) {
    if (calcExpr == "") { if (k == '-') calcExpr = "-"; return; }
    char last = calcExpr[calcExpr.length() - 1];
    if (isOpChar(last)) {
      if (calcExpr.length() == 1) return;
      calcExpr.remove(calcExpr.length() - 1);
    }
    calcExpr += k;
  } else if (k == '.') {
    int i = calcExpr.length() - 1;
    while (i >= 0 && !isOpChar(calcExpr[i])) { if (calcExpr[i] == '.') return; i--; }
    calcExpr += k;
  } else {
    calcExpr += k;
  }
}

void initCalc() { calcExpr = ""; calcResult = ""; calcCursor = 0; calcJustEvaled = false; }

void updateCalcUtil() {
  if (btnJustPressed[BTN_LEFT])  { calcCursor = (calcCursor - 1 + NUM_CALC_KEYS) % NUM_CALC_KEYS; playTone(500, 10); }
  if (btnJustPressed[BTN_RIGHT]) { calcCursor = (calcCursor + 1) % NUM_CALC_KEYS; playTone(520, 10); }
  if (btnJustPressed[BTN_UP])    { calcPress(calcKeys[calcCursor]); playTone(800, 15); }
  if (btnJustPressed[BTN_DOWN])  { if (calcExpr.length()) calcExpr.remove(calcExpr.length() - 1); calcJustEvaled = false; playTone(350, 15); }

  display.clearDisplay();
  display.setTextColor(SSD1306_WHITE);
  display.setTextSize(1);
  display.setCursor(0, 0); display.print(F("KALKULACKA"));
  display.drawLine(0, 9, 128, 9, SSD1306_WHITE);

  display.drawRoundRect(0, 11, 128, 19, 3, SSD1306_WHITE);
  String shown = calcExpr.length() ? calcExpr : "0";
  if (shown.length() > 11) shown = shown.substring(shown.length() - 11);
  display.setTextSize(2);
  display.setCursor(4, 14);
  display.print(shown);
  display.setTextSize(1);
  if (calcResult.length()) {
    String res = "=" + calcResult;
    int rw = res.length() * 6;
    display.setCursor(124 - rw, 24);
    display.print(res);
  }

  for (int i = 0; i <= 9; i++) {
    int x = 2 + i * 12;
    int y = 34;
    bool sel = (i == calcCursor);
    if (sel) { display.fillRoundRect(x, y, 10, 10, 2, SSD1306_WHITE); display.setTextColor(SSD1306_BLACK); }
    else { display.drawRoundRect(x, y, 10, 10, 2, SSD1306_WHITE); display.setTextColor(SSD1306_WHITE); }
    display.setCursor(x + 3, y + 2);
    display.print(calcKeys[i]);
  }
  display.setTextColor(SSD1306_WHITE);

  const char* opLabels[7] = {"+", "-", "x", "/", ".", "=", "C"};
  for (int i = 0; i < 7; i++) {
    int idx = 10 + i;
    int x = 1 + i * 18;
    int y = 48;
    bool sel = (idx == calcCursor);
    if (sel) { display.fillRoundRect(x, y, 16, 13, 3, SSD1306_WHITE); display.setTextColor(SSD1306_BLACK); }
    else { display.drawRoundRect(x, y, 16, 13, 3, SSD1306_WHITE); display.setTextColor(SSD1306_WHITE); }
    display.setCursor(x + 5, y + 3);
    display.print(opLabels[i]);
  }
  display.setTextColor(SSD1306_WHITE);
  display.display();

  strip.clear();
  setPx(calcCursor * NUM_PIXELS / NUM_CALC_KEYS, strip.Color(0, 200, 255));
  strip.show();
}

// --- 7. LED EFEKTY ---
const int NUM_FX = 24;
const char* fxNames[NUM_FX] = {
  "DUHA", "KITT", "POLICIE", "OHEN", "DECH", "JISKRY", "CHASE", "WIPE",
  "PLAZMA", "KOMETA", "STROBO", "VLNA", "KYVADLO", "MAJAK",
  "METEOR", "BLESK", "PULZ", "SCAN", "SKOK", "SPIRALA",
  "DUHA CH", "OHNOST", "SONAR", "SYNTH"
};
int fxMode = 0;

const int NUM_SPEEDS = 6;
const float fxSpeedVals[NUM_SPEEDS] = {0.25f, 0.5f, 1.0f, 1.5f, 2.0f, 3.0f};
const char* fxSpeedLabels[NUM_SPEEDS] = {"0.25x", "0.5x", "1.0x", "1.5x", "2.0x", "3.0x"};
int fxSpeedIdx = 2;

unsigned long lastFxRealMs = 0;
double fxVirtualMs = 0.0;

uint8_t sparks[NUM_PIXELS];
unsigned long lastFireMs = 0;
unsigned long lastFlashMs = 0;
uint8_t flashVal = 0;

void runLedFx(unsigned long t) {
  int maxIdx = (NUM_PIXELS > 1) ? (NUM_PIXELS - 1) : 1;

  switch (fxMode) {
    case 0:
      showSmoothRainbow((uint16_t)(t * 20), false, 0);
      return;
    case 1: {
      int p = (t / 70) % (maxIdx * 2);
      if (p > maxIdx) p = maxIdx * 2 - p;
      strip.clear();
      for (int i = 0; i < NUM_PIXELS; i++) {
        int v = 255 - abs(i - p) * 90;
        if (v > 0) setPx(i, strip.Color(v, 0, 0));
      }
      break;
    }
    case 2: {
      int ph = (t / 85) % 8;
      int half = NUM_PIXELS / 2;
      strip.clear();
      if (ph == 0 || ph == 2) {
        for (int i = 0; i < half; i++) setPx(i, strip.Color(0, 40, 255));
      }
      if (ph == 4 || ph == 6) {
        for (int i = half; i < NUM_PIXELS; i++) setPx(i, strip.Color(255, 0, 20));
      }
      break;
    }
    case 3: {
      if (t - lastFireMs >= 45) {
        lastFireMs = t;
        for (int i = 0; i < NUM_PIXELS; i++) {
          int b = random(90, 256);
          setPx(i, strip.Color(b, b * random(15, 45) / 100, 0));
        }
      }
      break;
    }
    case 4: {
      float s = (sin(t / 350.0) + 1.0) * 0.5;
      int v = (int)(s * s * 255.0);
      strip.fill(strip.Color(v, v / 4, v));
      break;
    }
    case 5: {
      for (int i = 0; i < NUM_PIXELS; i++) sparks[i] = sparks[i] * 7 / 10;
      if (random(0, 4) == 0) sparks[random(0, NUM_PIXELS)] = 255;
      for (int i = 0; i < NUM_PIXELS; i++) {
        setPx(i, strip.Color(sparks[i], sparks[i] * 6 / 10, sparks[i] / 3));
      }
      break;
    }
    case 6: {
      strip.clear();
      for (int i = 0; i < NUM_PIXELS; i++) {
        if (((i + (int)(t / 110)) % 3) == 0) setPx(i, strip.Color(255, 140, 0));
      }
      break;
    }
    case 7: {
      int span = NUM_PIXELS * 2;
      int pos = (t / 105) % span;
      uint32_t c = strip.gamma32(strip.ColorHSV((uint16_t)((t / 1800.0) * 65535.0)));
      strip.clear();
      for (int i = 0; i < NUM_PIXELS; i++) {
        bool on = (pos < NUM_PIXELS) ? (i <= pos) : (i > pos - NUM_PIXELS);
        if (on) setPx(i, c);
      }
      break;
    }
    case 8: {
      for (int i = 0; i < NUM_PIXELS; i++) {
        double w1 = sin(i * 0.65 + t / 240.0);
        double w2 = cos(i * 0.40 - t / 370.0);
        uint16_t hue = (uint16_t)(((w1 + w2) * 0.25 + 0.5) * 65535.0);
        setPx(i, strip.gamma32(strip.ColorHSV(hue, 240, 230)));
      }
      break;
    }
    case 9: {
      int head = (t / 80) % NUM_PIXELS;
      strip.clear();
      for (int trail = 0; trail < NUM_PIXELS; trail++) {
        int idx = (head - trail + NUM_PIXELS) % NUM_PIXELS;
        int fade = 255 - trail * (255 / max(1, NUM_PIXELS));
        if (fade < 0) fade = 0;
        fade = (fade * fade) / 255;
        setPx(idx, strip.Color(fade / 4, fade * 3 / 4, fade));
      }
      break;
    }
    case 10: {
      int ph = (t / 40) % 16;
      if (ph == 0 || ph == 2) strip.fill(strip.Color(255, 255, 255));
      else strip.clear();
      break;
    }
    case 11: {
      strip.clear();
      float wave = (sin(t / 220.0) + 1.0) * 0.5 * maxIdx;
      for (int i = 0; i < NUM_PIXELS; i++) {
        float dist = fabs(i - wave);
        int b = (int)((1.0 - min(dist / 2.5f, 1.0f)) * 255);
        if (b > 0) setPx(i, strip.Color(0, b, b));
      }
      break;
    }
    case 12: {
      float swing = sin(t / 320.0);
      float p1 = ((swing + 1.0) * 0.5) * maxIdx;
      float p2 = ((1.0 - swing) * 0.5) * maxIdx;
      strip.clear();
      for (int i = 0; i < NUM_PIXELS; i++) {
        int r = (int)((1.0 - min(fabs(i - p1) / 1.8f, 1.0f)) * 255);
        int g = (int)((1.0 - min(fabs(i - p2) / 1.8f, 1.0f)) * 220);
        int b = (int)((1.0 - min(fabs(i - p2) / 1.8f, 1.0f)) * 255);
        setPx(i, strip.Color(max(0, r), max(0, g), max(0, b)));
      }
      break;
    }
    case 13: {
      strip.clear();
      int beam = (t / 95) % NUM_PIXELS;
      int opp  = (beam + NUM_PIXELS / 2) % NUM_PIXELS;
      setPx(beam, strip.Color(255, 210, 120));
      setPx((beam - 1 + NUM_PIXELS) % NUM_PIXELS, strip.Color(90, 65, 20));
      setPx((beam + 1) % NUM_PIXELS, strip.Color(90, 65, 20));
      setPx(opp, strip.Color(80, 50, 10));
      break;
    }
    case 14: {
      int head = (t / 55) % (NUM_PIXELS + 4);
      for (int i = 0; i < NUM_PIXELS; i++) {
        uint32_t cur = strip.getPixelColor(i);
        uint8_t r = ((cur >> 16) & 0xFF) * 3 / 4;
        uint8_t g = ((cur >> 8) & 0xFF) * 3 / 4;
        uint8_t b = (cur & 0xFF) * 3 / 4;
        setPx(i, strip.Color(r, g, b));
      }
      for (int k = 0; k < 3; k++) {
        int idx = head - k;
        if (idx >= 0 && idx < NUM_PIXELS && random(0, 6) != 0) {
          int dim = (3 - k) * 85;
          setPx(idx, strip.Color(dim, dim * 2 / 3, 255));
        }
      }
      break;
    }
    case 15: {
      if (t - lastFlashMs >= 120) {
        lastFlashMs = t;
        flashVal = (random(0, 7) == 0) ? 255 : (uint8_t)(flashVal / 2);
      }
      strip.fill(strip.Color(flashVal * 3 / 4, flashVal * 4 / 5, flashVal));
      break;
    }
    case 16: {
      float phase = fmod(t / 1000.0, 1.0);
      float p1 = exp(-pow((phase - 0.15) * 14.0, 2));
      float p2 = exp(-pow((phase - 0.35) * 16.0, 2)) * 0.7;
      int v = (int)(min(1.0f, p1 + p2) * 255.0f);
      strip.fill(strip.Color(v, 0, v / 2));
      break;
    }
    case 17: {
      int p = (t / 65) % (maxIdx * 2);
      if (p > maxIdx) p = maxIdx * 2 - p;
      strip.clear();
      for (int i = 0; i < NUM_PIXELS; i++) {
        int d = abs(i - p);
        if (d == 0) setPx(i, strip.Color(0, 255, 80));
        else if (d == 1) setPx(i, strip.Color(0, 80, 25));
      }
      break;
    }
    case 18: {
      float raw = fabs(sin(t / 420.0));
      float pos = raw * maxIdx;
      uint16_t hue = (uint16_t)((t / 25) % 65536);
      uint32_t c = strip.gamma32(strip.ColorHSV(hue, 255, 240));
      strip.clear();
      int center = (int)round(pos);
      if (center >= 0 && center < NUM_PIXELS) setPx(center, c);
      break;
    }
    case 19: {
      int a = (t / 75) % NUM_PIXELS;
      int b = (NUM_PIXELS - 1 - (int)((t / 75) % NUM_PIXELS));
      strip.clear();
      setPx(a, strip.Color(255, 40, 150));
      setPx(b, strip.Color(30, 180, 255));
      if (a == b) setPx(a, strip.Color(255, 255, 255));
      break;
    }
    case 20: {
      int shift = (int)(t / 80);
      for (int i = 0; i < NUM_PIXELS; i++) {
        uint16_t hue = (uint16_t)(((i - shift) * (65536 / max(1, NUM_PIXELS))) & 0xFFFF);
        setPx(i, strip.gamma32(strip.ColorHSV(hue, 255, 220)));
      }
      break;
    }
    case 21: {
      int mid = NUM_PIXELS / 2;
      int step = (t / 90) % (mid + 3);
      strip.clear();
      for (int d = 0; d <= step && d <= mid; d++) {
        int fade = 255 - d * (200 / max(1, mid));
        uint32_t col = strip.Color(fade, fade * 2 / 3, fade / 4);
        if (mid - d >= 0) setPx(mid - d, col);
        if (mid + d < NUM_PIXELS) setPx(mid + d, col);
      }
      break;
    }
    case 22: {
      float r = fmod(t / 120.0, (float)(NUM_PIXELS + 2));
      strip.clear();
      for (int i = 0; i < NUM_PIXELS; i++) {
        float diff = fabs(i - r);
        if (diff < 1.2f) {
          int b = (int)((1.0f - diff / 1.2f) * 255);
          setPx(i, strip.Color(0, b, b / 2));
        }
      }
      break;
    }
    case 23: {
      for (int i = 0; i < NUM_PIXELS; i++) {
        float lvl = (sin(t / 110.0 + i * 1.1) + cos(t / 170.0 - i * 0.7)) * 0.25 + 0.5;
        int v = (int)(lvl * lvl * 255);
        setPx(i, strip.Color(v, v / 6, (255 - v / 3)));
      }
      break;
    }
  }
  strip.show();
}

void updateLedFxUtil() {
  if (btnJustPressed[BTN_LEFT])  { fxMode = (fxMode - 1 + NUM_FX) % NUM_FX; playTone(500, 15); }
  if (btnJustPressed[BTN_RIGHT]) { fxMode = (fxMode + 1) % NUM_FX; playTone(600, 15); }

  if (btnJustPressed[BTN_UP]) {
    if (fxSpeedIdx < NUM_SPEEDS - 1) {
      fxSpeedIdx++;
      playTone(750, 15);
    }
  }
  if (btnJustPressed[BTN_DOWN]) {
    if (fxSpeedIdx > 0) {
      fxSpeedIdx--;
      playTone(400, 15);
    }
  }

  unsigned long now = millis();
  if (lastFxRealMs == 0) lastFxRealMs = now;
  unsigned long dt = now - lastFxRealMs;
  lastFxRealMs = now;
  fxVirtualMs += dt * fxSpeedVals[fxSpeedIdx];

  runLedFx((unsigned long)fxVirtualMs);

  display.clearDisplay();
  display.setTextColor(SSD1306_WHITE);
  display.setTextSize(1);

  display.setCursor(0, 0);
  display.print(F("FX "));
  display.print(fxMode + 1);
  display.print(F("/"));
  display.print(NUM_FX);

  int spdW = strlen(fxSpeedLabels[fxSpeedIdx]) * 6;
  display.setCursor(128 - spdW, 0);
  display.print(fxSpeedLabels[fxSpeedIdx]);

  display.drawLine(0, 9, 128, 9, SSD1306_WHITE);

  display.setTextSize(2);
  display.setCursor(64 - (int)strlen(fxNames[fxMode]) * 6, 14);
  display.print(fxNames[fxMode]);

  for (int i = 0; i < NUM_PIXELS; i++) {
    bool lit = strip.getPixelColor(NUM_PIXELS - 1 - i) != 0;
    if (lit) display.fillCircle(8 + i * 16, 42, 5, SSD1306_WHITE);
    else     display.drawCircle(8 + i * 16, 42, 5, SSD1306_WHITE);
  }

  display.setTextSize(1);
  display.setCursor(0, 56);
  display.print(F("</> efekt  ^/v rychl"));
  display.display();
}

// --- 8. MELODIE ---
struct Note { uint16_t f; uint16_t d; };

const Note mImpMarch[] = {
  {392,460},{392,460},{392,460},{311,330},{466,165},{392,460},{311,330},{466,165},{392,700},
  {587,460},{587,460},{587,460},{622,330},{466,165},{370,460},{311,330},{466,165},{392,700},
  {784,460},{392,330},{392,165},{784,460},{740,330},{698,165},{659,165},{622,165},{659,330},
  {0,130},{415,330},{554,460},{523,330},{494,165},{466,165},{440,165},{466,330},
  {0,130},{311,330},{370,460},{311,330},{466,165},{392,460},{311,330},{466,165},{392,580},{0,115}
};

const Note mBday[] = {
  {262,270},{262,155},{294,415},{262,415},{349,415},{330,740},
  {262,270},{262,155},{294,415},{262,415},{392,415},{349,740},
  {262,270},{262,155},{523,415},{440,415},{349,415},{330,415},{294,710},
  {466,270},{466,155},{440,415},{349,415},{392,415},{349,610},{0,115}
};

const Note mOdeJoy[] = {
  {659,310},{659,310},{698,310},{784,310},{784,310},{698,310},{659,310},{587,310},
  {523,310},{523,310},{587,310},{659,310},{659,465},{587,170},{587,620},
  {659,310},{659,310},{698,310},{784,310},{784,310},{698,310},{659,310},{587,310},
  {523,310},{523,310},{587,310},{659,310},{587,465},{523,170},{523,620},
  {587,310},{587,310},{659,310},{523,310},{587,310},{659,170},{698,170},{659,310},{523,310},
  {587,310},{659,170},{698,170},{659,310},{587,310},{523,310},{587,310},{392,490},
  {659,310},{659,310},{698,310},{784,310},{784,310},{698,310},{659,310},{587,310},
  {523,310},{523,310},{587,310},{659,310},{587,465},{523,170},{587,490},{0,105}
};

const Note mJingle[] = {
  {659,235},{659,235},{659,465},{659,235},{659,235},{659,465},
  {659,235},{784,235},{523,270},{587,170},{659,700},
  {698,235},{698,235},{698,350},{698,140},{698,235},{659,235},{659,235},{659,140},{659,140},
  {659,235},{587,235},{587,235},{659,235},{587,465},{784,465},
  {659,235},{659,235},{659,465},{659,235},{659,235},{659,465},
  {659,235},{784,235},{523,270},{587,170},{659,585},{0,115}
};

const Note mTwinkle[] = {
  {523,310},{523,310},{784,310},{784,310},{880,310},{880,310},{784,620},
  {698,310},{698,310},{659,310},{659,310},{587,310},{587,310},{523,620},
  {784,310},{784,310},{698,310},{698,310},{659,310},{659,310},{587,620},
  {784,310},{784,310},{698,310},{698,310},{659,310},{659,310},{587,620},
  {523,310},{523,310},{784,310},{784,310},{880,310},{880,310},{784,620},
  {698,310},{698,310},{659,310},{659,310},{587,310},{587,310},{523,530},{0,115}
};

const Note mElise[] = {
  {659,170},{622,170},{659,170},{622,170},{659,170},{494,170},{587,170},{523,170},{440,440},
  {262,170},{330,170},{440,170},{494,440},{330,170},{415,170},{494,170},{523,440},
  {330,170},{659,170},{622,170},{659,170},{622,170},{659,170},{494,170},{587,170},{523,170},{440,440},
  {262,170},{330,170},{440,170},{494,440},{330,170},{523,170},{494,170},{440,560},
  {494,170},{523,170},{587,170},{659,440},{392,170},{698,170},{659,170},{587,440},
  {349,170},{659,170},{587,170},{523,440},{330,170},{587,170},{523,170},{494,440},
  {330,170},{659,170},{622,170},{659,170},{622,170},{659,170},{494,170},{587,170},{523,170},{440,415},{0,105}
};

const Note mPirates[] = {
  {220,170},{262,170},{330,300},{330,155},{330,170},{392,170},{440,300},{440,155},
  {440,170},{494,170},{392,300},{392,155},{330,170},{294,170},{330,465},
  {220,170},{262,170},{330,300},{330,155},{330,170},{392,170},{440,300},{440,155},
  {494,170},{523,300},{494,155},{440,170},{392,170},{440,300},{440,155},
  {440,170},{523,170},{587,300},{587,155},{523,170},{494,170},{523,300},{523,155},
  {494,170},{440,170},{392,300},{330,155},{294,170},{330,440},{0,105}
};

const Note mPanther[] = {
  {277,210},{294,350},{0,105},{311,210},{330,350},{0,105},
  {440,180},{392,180},{330,180},{294,180},{277,180},{220,415},{0,115},
  {277,210},{294,350},{0,105},{311,210},{330,350},{0,105},
  {440,180},{494,180},{523,180},{587,180},{440,210},{392,375},{0,105},
  {277,210},{294,350},{0,105},{311,210},{330,350},{0,105},
  {440,180},{392,180},{330,180},{294,180},{277,180},{220,365},{0,115}
};

const Note mMission[] = {
  {196,270},{196,270},{233,155},{262,155},{196,270},{196,270},{175,155},{185,155},
  {196,440},{0,130},{294,270},{294,270},{349,155},{392,155},{294,440},{0,130},
  {196,270},{196,270},{233,155},{262,155},{196,270},{196,270},{175,155},{185,155},
  {196,440},{0,130},{392,270},{392,270},{466,155},{523,155},{196,415},{0,130}
};

const Note mBond[] = {
  {330,180},{392,270},{415,155},{415,310},{392,310},{392,310},
  {330,180},{392,270},{415,155},{415,310},{392,155},{370,155},{330,505},{0,130},
  {440,180},{494,270},{523,155},{523,310},{494,310},{494,310},
  {440,180},{494,270},{523,155},{523,310},{494,155},{440,155},{330,465},{0,130}
};

const Note mCountdwn[] = {
  {698,220},{659,155},{698,400},{523,465},
  {784,220},{740,155},{784,400},{587,465},
  {880,220},{784,155},{880,400},{784,220},{698,220},
  {880,465},{698,400},{523,440},
  {698,220},{659,155},{698,400},{523,465},
  {784,220},{740,155},{784,400},{880,220},{988,220},
  {1047,465},{880,400},{698,375},{0,115}
};

const Note mAxelF[] = {
  {349,260},{0,105},{415,180},{349,155},{349,140},{466,180},{349,180},{330,180},
  {349,260},{0,105},{523,180},{349,155},{349,140},{554,180},{523,180},{392,180},
  {349,180},{523,180},{698,180},{369,155},{330,180},{294,430},{0,115},
  {349,260},{0,105},{415,180},{349,155},{349,140},{466,180},{349,180},{330,180},
  {349,260},{0,105},{523,180},{349,155},{349,140},{554,180},{523,180},{392,180},
  {349,180},{523,180},{698,180},{587,155},{466,180},{349,415},{0,115}
};

const Note m7Nation[] = {
  {330,310},{330,170},{392,245},{330,170},{294,170},{262,430},{247,430},
  {330,310},{330,170},{392,245},{330,170},{294,170},{262,245},{294,170},{262,245},{247,440},
  {330,310},{330,170},{392,245},{330,170},{294,170},{262,430},{247,400},{0,105}
};

const Note mSmoke[] = {
  {392,270},{466,270},{523,400},{0,105},
  {392,270},{466,270},{554,195},{523,400},{0,105},
  {392,270},{466,270},{523,400},{466,270},{392,490},{0,115},
  {392,270},{466,270},{523,400},{0,105},
  {392,270},{466,270},{554,195},{523,400},{0,105},
  {392,270},{466,270},{523,400},{466,270},{392,440},{0,115}
};

const Note mBella[] = {
  {330,220},{440,220},{494,170},{523,170},{440,310},
  {330,220},{440,220},{494,170},{523,170},{440,310},
  {523,220},{587,220},{659,170},{659,170},{587,300},
  {523,170},{587,170},{523,220},{494,220},{440,440},
  {330,220},{440,220},{494,170},{523,170},{440,310},
  {523,220},{587,220},{659,170},{587,170},{523,220},{494,220},{440,400},{0,105}
};

const Note mCucarac[] = {
  {262,170},{262,170},{262,170},{349,350},{440,415},
  {262,170},{262,170},{262,170},{349,505},{0,115},
  {349,170},{349,170},{330,170},{330,170},{294,170},{294,170},{262,440},
  {349,170},{349,170},{330,170},{330,170},{294,170},{294,170},{262,415},{0,115}
};

const Note mFrere[] = {
  {262,260},{294,260},{330,260},{262,260},
  {262,260},{294,260},{330,260},{262,260},
  {330,260},{349,260},{392,490},
  {330,260},{349,260},{392,490},
  {392,170},{440,170},{392,170},{349,170},{330,260},{262,260},
  {392,170},{440,170},{392,170},{349,170},{330,260},{262,260},
  {262,260},{196,260},{262,490},
  {262,260},{196,260},{262,440},{0,105}
};

const Note mGreens[] = {
  {440,245},{523,440},{587,210},{659,300},{698,195},{659,440},
  {587,210},{523,300},{494,195},{440,440},{370,210},{440,300},{494,195},{523,415},
  {494,210},{440,300},{370,195},{330,440},{370,210},{415,440},
  {440,245},{523,440},{587,210},{659,300},{698,195},{659,440},
  {784,210},{698,300},{659,195},{587,440},{523,210},{494,300},{440,195},{415,400},{0,105}
};

const Note mCanonD[] = {
  {740,310},{659,310},{587,310},{554,310},
  {494,310},{440,310},{494,310},{554,310},
  {587,310},{554,310},{494,310},{440,310},
  {392,310},{494,310},{440,310},{392,310},
  {370,310},{494,310},{440,310},{494,310},
  {587,310},{554,310},{587,310},{659,310},
  {740,310},{659,310},{587,310},{554,310},
  {494,310},{440,310},{494,310},{554,310},
  {587,440},{0,105}
};

const Note mTakeOn[] = {
  {740,155},{740,155},{587,155},{440,155},{0,105},{440,180},{0,105},{659,180},{0,105},{659,180},
  {0,105},{659,155},{880,155},{880,155},{988,155},{988,155},{880,155},{880,155},{659,155},
  {0,105},{659,180},{0,105},{659,180},{0,105},{587,155},{587,155},{587,155},{740,155},{0,105},{440,270},{0,105},
  {740,155},{740,155},{587,155},{440,155},{0,105},{440,180},{0,105},{659,180},{0,105},{659,180},
  {0,105},{659,155},{880,155},{880,155},{988,155},{988,155},{880,155},{880,155},{659,155},
  {0,105},{659,180},{0,105},{659,180},{0,105},{740,155},{659,155},{587,155},{440,285},{0,115}
};

struct Melody { const char* name; const Note* notes; uint16_t len; };
const int NUM_MEL = 20;
const Melody melodies[NUM_MEL] = {
  {"IMP MARCH", mImpMarch, sizeof(mImpMarch) / sizeof(Note)},
  {"BIRTHDAY",  mBday,     sizeof(mBday)     / sizeof(Note)},
  {"ODE JOY",   mOdeJoy,   sizeof(mOdeJoy)   / sizeof(Note)},
  {"JINGLE",    mJingle,   sizeof(mJingle)   / sizeof(Note)},
  {"TWINKLE",   mTwinkle,  sizeof(mTwinkle)  / sizeof(Note)},
  {"ELISE",     mElise,    sizeof(mElise)    / sizeof(Note)},
  {"PIRATES",   mPirates,  sizeof(mPirates)  / sizeof(Note)},
  {"PANTHER",   mPanther,  sizeof(mPanther)  / sizeof(Note)},
  {"MISSION",   mMission,  sizeof(mMission)  / sizeof(Note)},
  {"BOND",      mBond,     sizeof(mBond)     / sizeof(Note)},
  {"COUNTDWN",  mCountdwn, sizeof(mCountdwn) / sizeof(Note)},
  {"AXEL F",    mAxelF,    sizeof(mAxelF)    / sizeof(Note)},
  {"7 NATION",  m7Nation,  sizeof(m7Nation)  / sizeof(Note)},
  {"SMOKE",     mSmoke,    sizeof(mSmoke)    / sizeof(Note)},
  {"BELLA",     mBella,    sizeof(mBella)    / sizeof(Note)},
  {"CUCARAC",   mCucarac,  sizeof(mCucarac)  / sizeof(Note)},
  {"FRERE",     mFrere,    sizeof(mFrere)    / sizeof(Note)},
  {"GREENS",    mGreens,   sizeof(mGreens)   / sizeof(Note)},
  {"CANON D",   mCanonD,   sizeof(mCanonD)   / sizeof(Note)},
  {"TAKE ON",   mTakeOn,   sizeof(mTakeOn)   / sizeof(Note)}
};

int melSel = 0, melPos = 0;
bool melPlaying = false;
unsigned long melNoteEnd = 0;

void drawMelodyAnim(int sel) {
  unsigned long t = millis();
  int cx = 116, cy = 30;
  switch (sel) {
    case 0: {
      int by = (int)(4 * fabs(sin(t / 180.0)));
      display.fillRect(cx - 5, cy - by, 10, 8, SSD1306_WHITE);
      display.drawPixel(cx - 7, cy - by + 3, SSD1306_WHITE);
      display.drawPixel(cx + 7, cy - by + 3, SSD1306_WHITE);
      break;
    }
    case 1: {
      int fy = (int)((t / 18) % 24);
      display.fillRect(cx - 4, cy - 12 + fy, 8, 8, SSD1306_WHITE);
      break;
    }
    case 2: {
      int r = 5 + (int)(2 * sin(t / 150.0));
      display.drawCircle(cx, cy, r, SSD1306_WHITE);
      display.drawCircle(cx, cy, max(1, r - 3), SSD1306_WHITE);
      break;
    }
    case 3: {
      int jig = ((t / 60) % 2) ? -1 : 1;
      display.drawRoundRect(cx - 4 + jig, cy - 7, 9, 14, 2, SSD1306_WHITE);
      display.fillRect(cx - 2 + jig, cy - 5, 5, 8, SSD1306_WHITE);
      break;
    }
    case 4: {
      display.fillRect(cx - 9, cy, 18, 7, SSD1306_WHITE);
      display.drawLine(cx - 9, cy, cx + 9, cy, SSD1306_BLACK);
      display.fillRect(cx - 1, cy - 8, 2, 8, SSD1306_WHITE);
      if (((t / 150) % 2) == 0) display.fillCircle(cx, cy - 10, 2, SSD1306_WHITE);
      break;
    }
    case 5: {
      int ny = (int)(4 * sin(t / 240.0));
      display.fillCircle(cx - 3, cy + 6 + ny, 3, SSD1306_WHITE);
      display.drawLine(cx, cy + 6 + ny, cx, cy - 6 + ny, SSD1306_WHITE);
      display.drawLine(cx, cy - 6 + ny, cx + 4, cy - 4 + ny, SSD1306_WHITE);
      break;
    }
    case 6: {
      for (int i = 0; i < 4; i++) {
        int sx = cx - 8 + i * 6;
        int sy = (int)((t / 10 + i * 17) % 24);
        display.drawPixel(sx, cy - 12 + sy, SSD1306_WHITE);
      }
      break;
    }
    case 7: {
      if (((t / 300) % 2) == 0) {
        display.drawLine(cx - 6, cy, cx + 6, cy, SSD1306_WHITE);
        display.drawLine(cx, cy - 6, cx, cy + 6, SSD1306_WHITE);
        display.drawLine(cx - 4, cy - 4, cx + 4, cy + 4, SSD1306_WHITE);
        display.drawLine(cx - 4, cy + 4, cx + 4, cy - 4, SSD1306_WHITE);
      }
      break;
    }
  }
}

void updateMelodyUtil() {
  display.clearDisplay();
  display.setTextColor(SSD1306_WHITE);
  display.setTextSize(1);
  display.setCursor(0, 0); display.print(F("MELODIE"));
  display.drawLine(0, 9, 128, 9, SSD1306_WHITE);

  if (!melPlaying) {
    if (btnJustPressed[BTN_UP])   { melSel = (melSel - 1 + NUM_MEL) % NUM_MEL; playTone(600, 20); }
    if (btnJustPressed[BTN_DOWN]) { melSel = (melSel + 1) % NUM_MEL; playTone(500, 20); }
    if (btnJustPressed[BTN_RIGHT]) { melPlaying = true; melPos = 0; melNoteEnd = 0; }

    int startIdx = constrain(melSel - 1, 0, NUM_MEL - 4);
    for (int i = 0; i < 4; i++) {
      int idx = startIdx + i, y = 12 + i * 10;
      if (idx == melSel) { display.fillRect(0, y - 1, 128, 10, SSD1306_WHITE); display.setTextColor(SSD1306_BLACK); }
      else display.setTextColor(SSD1306_WHITE);
      display.setCursor(4, y); display.print(melodies[idx].name);
    }
    display.setTextColor(SSD1306_WHITE);
    display.setCursor(0, 56); display.print(F("^v vyber   > PREHRAJ"));
    display.display();
    strip.clear(); strip.show();
    return;
  }

  const Melody& m = melodies[melSel];
  if (btnJustPressed[BTN_LEFT]) { noTone(BUZZER_PIN); melPlaying = false; return; }

  if (millis() >= melNoteEnd) {
    if (melPos >= m.len) melPos = 0;
    Note n = m.notes[melPos++];
    if (n.f && soundEnabled) tone(BUZZER_PIN, n.f, (unsigned long)(n.d * 0.9f));
    melNoteEnd = millis() + n.d;
    strip.clear();
    if (n.f) {
      int level = constrain(map(n.f, 150, 1100, 1, 8), 1, 8);
      uint32_t c = strip.gamma32(strip.ColorHSV((uint16_t)(n.f * 60)));
      for (int i = 0; i < level; i++) setPx(i, c);
    }
    strip.show();
  }

  display.setCursor(0, 14); display.print(F("HRAJE:"));
  display.setTextSize(2);
  display.setCursor(0, 24); display.print(m.name);
  display.setTextSize(1);
  drawMelodyAnim(melSel);
  display.drawRect(4, 46, 120, 7, SSD1306_WHITE);
  display.fillRect(6, 48, (116 * melPos) / m.len, 3, SSD1306_WHITE);
  display.setCursor(0, 56); display.print(F("< STOP (loop)"));
  display.display();
}

// ============================================================================
// --- 9. NOCNI STOLEK (VELKE HODINY, 4 BUDIKY, 10MIN SUNRISE, LAMPICKA) ---
// ============================================================================
struct NightAlarm {
  uint8_t hour;
  uint8_t min;
  bool enabled;
};

const int NUM_NIGHT_ALARMS = 4;
NightAlarm nightAlarms[NUM_NIGHT_ALARMS] = {
  {6, 30, false},
  {7, 0,  false},
  {7, 30, false},
  {8, 0,  false}
};

bool nightLampOn = false;
uint8_t nightLampLevel = 45; // Ulozena intenzita lampicky (1..100 %)
int nightLampDir = 1;        // +1 zvysovani, -1 snizovani pri drzeni ^
unsigned long nightUpPressStart = 0;
bool nightUpHolding = false;
unsigned long nightLastDimStep = 0;

bool nightSetupMode = false; // false = velke hodiny, true = nastaveni 4 budiku
int nightEditSlot = 0;       // 0..3
int nightEditField = 0;      // 0 = hodina, 1 = minuta, 2 = ZAP/VYP

bool nightAlarmRinging = false;
int nightRingingSlot = -1;
int nightDismissedMinuteKey = -1;
int nightLastTriggeredKey = -1;
unsigned long nightLastBeepMs = 0;

void loadNightstandPrefs() {
  prefs.begin("nightstand", true);
  nightLampLevel = constrain(prefs.getUChar("lamp_lvl", 45), 5, 100);
  for (int i = 0; i < NUM_NIGHT_ALARMS; i++) {
    char kh[10], km[10], ke[10];
    snprintf(kh, sizeof(kh), "a%d_h", i);
    snprintf(km, sizeof(km), "a%d_m", i);
    snprintf(ke, sizeof(ke), "a%d_e", i);
    nightAlarms[i].hour    = constrain(prefs.getUChar(kh, 6 + i), 0, 23);
    nightAlarms[i].min     = constrain(prefs.getUChar(km, (i % 2) * 30), 0, 59);
    nightAlarms[i].enabled = prefs.getBool(ke, false);
  }
  prefs.end();
}

void saveNightstandPrefs() {
  prefs.begin("nightstand", false);
  prefs.putUChar("lamp_lvl", nightLampLevel);
  for (int i = 0; i < NUM_NIGHT_ALARMS; i++) {
    char kh[10], km[10], ke[10];
    snprintf(kh, sizeof(kh), "a%d_h", i);
    snprintf(km, sizeof(km), "a%d_m", i);
    snprintf(ke, sizeof(ke), "a%d_e", i);
    prefs.putUChar(kh, nightAlarms[i].hour);
    prefs.putUChar(km, nightAlarms[i].min);
    prefs.putBool(ke, nightAlarms[i].enabled);
  }
  prefs.end();
}

// Nastavi prijemne teple svetlo na LED pasek (0..100 %, ne moc svitive)
void renderWarmLight(uint8_t pct, bool alarmFlash) {
  if (alarmFlash) {
    strip.setBrightness(40);
    strip.fill(strip.Color(255, 130, 20));
    strip.show();
    return;
  }
  if (pct == 0) {
    strip.setBrightness(ledBrightness);
    strip.clear();
    strip.show();
    return;
  }

  // Max jas pro nocni stolek je omezen na 55 (z 255), aby neoslnoval ve tme
  uint8_t hwBright = map(pct, 1, 100, 3, 55);
  strip.setBrightness(hwBright);

  // Teple denni / vecerni svetlo (2700K-3000K charakter)
  uint8_t r = 255;
  uint8_t g = map(pct, 1, 100, 95, 165);
  uint8_t b = map(pct, 1, 100, 8, 42);
  strip.fill(strip.Color(r, g, b));
  strip.show();
}

// Vrati kolik sekund zbyva do nejblizsiho zapnuteho budiku (nebo -1 kdyz jsou vsechny VYP)
int getSecondsToNextNightAlarm(const struct tm& t, int& outSlot) {
  int nowSec = t.tm_hour * 3600 + t.tm_min * 60 + t.tm_sec;
  int bestDiff = 999999;
  outSlot = -1;

  for (int i = 0; i < NUM_NIGHT_ALARMS; i++) {
    if (!nightAlarms[i].enabled) continue;
    int almSec = nightAlarms[i].hour * 3600 + nightAlarms[i].min * 60;
    int diff = almSec - nowSec;
    if (diff < 0) diff += 86400; // zitra
    if (diff < bestDiff) {
      bestDiff = diff;
      outSlot = i;
    }
  }
  return (outSlot >= 0) ? bestDiff : -1;
}

void exitNightstandCleanup() {
  nightAlarmRinging = false;
  nightSetupMode = false;
  noTone(BUZZER_PIN);
  strip.setBrightness(ledBrightness);
  strip.clear();
  strip.show();
}

void updateNightstandUtil() {
  struct tm curTm;
  getCurrentLocalTime(curTm);
  int nowMinKey = curTm.tm_hour * 60 + curTm.tm_min;

  // 1. Kontrola spusteni nektereho ze 4 budiku
  for (int i = 0; i < NUM_NIGHT_ALARMS; i++) {
    if (!nightAlarms[i].enabled) continue;
    if (curTm.tm_hour == nightAlarms[i].hour && curTm.tm_min == nightAlarms[i].min && curTm.tm_sec < 5) {
      if (nightLastTriggeredKey != nowMinKey && nightDismissedMinuteKey != nowMinKey) {
        nightLastTriggeredKey = nowMinKey;
        nightAlarmRinging = true;
        nightRingingSlot = i;
      }
    }
  }
  if (nowMinKey != nightLastTriggeredKey && !nightAlarmRinging) {
    nightLastTriggeredKey = -1;
  }

  // 2. Zvoneni budiku -> vypnuti stiskem DOLU (v)
  if (nightAlarmRinging) {
    if (btnJustPressed[BTN_DOWN]) {
      nightAlarmRinging = false;
      nightDismissedMinuteKey = nowMinKey;
      noTone(BUZZER_PIN);
      playTone(440, 90);
    } else {
      if (millis() - nightLastBeepMs >= 420) {
        nightLastBeepMs = millis();
        static bool beepAlt = false;
        beepAlt = !beepAlt;
        playTone(beepAlt ? 988 : 784, 170);
        renderWarmLight(75, beepAlt);
      }
    }
  }

  // 3. Rezim nastaveni 4 budiku vs. hlavni obrazovka Nocni stolek
  if (nightSetupMode) {
    // V nastaveni budiku: <> prepina pole (Slot -> HH -> MM -> ZAP/VYP), ^/v meni hodnotu
    if (btnJustPressed[BTN_LEFT]) {
      if (nightEditField > 0) nightEditField--;
      else {
        nightEditSlot = (nightEditSlot - 1 + NUM_NIGHT_ALARMS) % NUM_NIGHT_ALARMS;
        nightEditField = 2;
      }
      playTone(520, 15);
    }
    if (btnJustPressed[BTN_RIGHT]) {
      if (nightEditField < 2) nightEditField++;
      else {
        // Po projiti 4. budiku se vratime na hodiny, jinak dalsi budik
        if (nightEditSlot == NUM_NIGHT_ALARMS - 1) {
          nightSetupMode = false;
          playTone(660, 25);
        } else {
          nightEditSlot++;
          nightEditField = 0;
          playTone(580, 15);
        }
      }
    }

    int delta = 0;
    if (btnJustPressed[BTN_UP])   delta = 1;
    if (btnJustPressed[BTN_DOWN]) delta = -1;
    if (delta != 0) {
      NightAlarm& a = nightAlarms[nightEditSlot];
      if (nightEditField == 0)      a.hour = (a.hour + delta + 24) % 24;
      else if (nightEditField == 1) a.min  = (a.min + delta + 60) % 60;
      else                          a.enabled = !a.enabled;
      nightDismissedMinuteKey = -1;
      saveNightstandPrefs();
      playTone(760, 20);
    }

    // Vykresleni obrazovky nastaveni 4 budiku
    display.clearDisplay();
    display.setTextColor(SSD1306_WHITE);
    display.setTextSize(1);
    display.setCursor(0, 0);
    display.print(F("BUDIKY (4 CASY)"));
    display.drawLine(0, 9, 128, 9, SSD1306_WHITE);

    for (int i = 0; i < NUM_NIGHT_ALARMS; i++) {
      int y = 12 + i * 10;
      bool rowSel = (i == nightEditSlot);
      display.setCursor(0, y);
      display.print(rowSel ? F(">B") : F(" B"));
      display.print(i + 1);
      display.print(F(": "));

      char hBuf[4], mBuf[4];
      snprintf(hBuf, sizeof(hBuf), "%02d", nightAlarms[i].hour);
      snprintf(mBuf, sizeof(mBuf), "%02d", nightAlarms[i].min);

      if (rowSel && nightEditField == 0) {
        display.fillRect(28, y - 1, 14, 9, SSD1306_WHITE);
        display.setTextColor(SSD1306_BLACK);
      }
      display.setCursor(29, y);
      display.print(hBuf);
      display.setTextColor(SSD1306_WHITE);

      display.print(F(":"));

      if (rowSel && nightEditField == 1) {
        display.fillRect(46, y - 1, 14, 9, SSD1306_WHITE);
        display.setTextColor(SSD1306_BLACK);
      }
      display.setCursor(47, y);
      display.print(mBuf);
      display.setTextColor(SSD1306_WHITE);

      if (rowSel && nightEditField == 2) {
        display.fillRect(74, y - 1, 28, 9, SSD1306_WHITE);
        display.setTextColor(SSD1306_BLACK);
      }
      display.setCursor(76, y);
      display.print(nightAlarms[i].enabled ? F("ZAP") : F("VYP"));
      display.setTextColor(SSD1306_WHITE);
    }

    display.setCursor(0, 56);
    display.print(F("<> pole  ^/v zmena"));
    display.display();

  } else {
    // --- HLAVNI REZIM NOCNI STOLEK ---

    // VPRAVO (>): otevrit nastaveni 4 budiku
    if (btnJustPressed[BTN_RIGHT]) {
      nightSetupMode = true;
      nightEditSlot = 0;
      nightEditField = 0;
      playTone(640, 20);
    }

    // VLEVO (<): rychly prepinac budiku (pokud je nejaky zapnuty -> vsechny VYP, jinak zapne B1)
    if (btnJustPressed[BTN_LEFT]) {
      bool anyOn = false;
      for (int i = 0; i < NUM_NIGHT_ALARMS; i++) {
        if (nightAlarms[i].enabled) anyOn = true;
      }
      if (anyOn) {
        for (int i = 0; i < NUM_NIGHT_ALARMS; i++) nightAlarms[i].enabled = false;
        playTone(420, 30);
      } else {
        nightAlarms[0].enabled = true;
        playTone(760, 30);
      }
      nightDismissedMinuteKey = -1;
      saveNightstandPrefs();
    }

    // NAHORU (^): kratky stisk zapne/vypne lampicku na posledni intenzitu,
    //             podrzeni plynule zvysuje/snizuje jas a ulozi do Preferences
    if (btnJustPressed[BTN_UP]) {
      nightUpPressStart = millis();
      nightUpHolding = false;
    }

    if (btnState[BTN_UP]) {
      if (!nightUpHolding && (millis() - nightUpPressStart > 350)) {
        nightUpHolding = true;
        if (!nightLampOn) {
          nightLampOn = true;
          nightLampDir = 1;
        }
        nightLastDimStep = millis();
      }
      if (nightUpHolding && (millis() - nightLastDimStep >= 35)) {
        nightLastDimStep = millis();
        int nextLvl = (int)nightLampLevel + nightLampDir * 2;
        if (nextLvl >= 100) {
          nextLvl = 100;
          nightLampDir = -1;
        } else if (nextLvl <= 5) {
          nextLvl = 5;
          nightLampDir = 1;
        }
        nightLampLevel = (uint8_t)nextLvl;
      }
    }

    if (btnJustReleased[BTN_UP]) {
      if (nightUpHolding) {
        // Konec drzeni -> ulozit novou intenzitu a otocit smer pro pristi drzeni
        nightLampDir = -nightLampDir;
        saveNightstandPrefs();
      } else {
        // Kratky stisk -> zapnout/vypnout lampicku na posledni ulozenou intenzitu
        nightLampOn = !nightLampOn;
        playTone(nightLampOn ? 780 : 480, 20);
      }
      nightUpHolding = false;
    }

    // Vypocet nejblizsiho budiku a 10minutoveho postupneho rozsviceni (Sunrise)
    int nextSlot = -1;
    int secToAlarm = getSecondsToNextNightAlarm(curTm, nextSlot);
    uint8_t sunrisePct = 0;

    if (!nightAlarmRinging && nextSlot >= 0 && secToAlarm > 0 && secToAlarm <= 600) {
      // Neaktivovat sunrise znovu ve stejne minute, kdy uz uzivatel budik vypnul
      if (nightDismissedMinuteKey != nowMinKey) {
        // 600s -> 1 %, 0s -> 85 % (prijemne teple, ne oslnuji)
        float progress = (600.0f - (float)secToAlarm) / 600.0f;
        // Kvadraticka krivka pro velmi jemny start ve tme
        sunrisePct = (uint8_t)(1 + progress * progress * 84.0f);
      }
    }

    // Rizeni LED pasku (pokud zrovna neblika zvonici budik)
    if (!nightAlarmRinging) {
      uint8_t targetPct = 0;
      if (nightLampOn) targetPct = nightLampLevel;
      if (sunrisePct > targetPct) targetPct = sunrisePct;
      renderWarmLight(targetPct, false);
    }

    // --- VYKRESLENI VELKYCH HODIN A STAVU BUDIKU ---
    display.clearDisplay();
    display.setTextColor(SSD1306_WHITE);
    display.setTextSize(1);

    // Horni radek: stav budiku vlevo, lampicka vpravo
    display.setCursor(0, 0);
    if (nightAlarmRinging) {
      display.print(F("! BUDIK B"));
      display.print(nightRingingSlot + 1);
      display.print(F(" (v VYP) !"));
    } else if (nextSlot >= 0) {
      char almStr[22];
      snprintf(almStr, sizeof(almStr), "BUDIK B%d %02d:%02d",
               nextSlot + 1, nightAlarms[nextSlot].hour, nightAlarms[nextSlot].min);
      display.print(almStr);
    } else {
      display.print(F("BUDIK: VYP"));
    }

    if (!nightAlarmRinging) {
      if (nightLampOn || nightUpHolding) {
        char lStr[10];
        snprintf(lStr, sizeof(lStr), "L:%d%%", nightLampLevel);
        int lw = strlen(lStr) * 6;
        display.setCursor(128 - lw, 0);
        display.print(lStr);
      } else if (sunrisePct > 0) {
        display.setCursor(104, 0);
        display.print(F("SVIT"));
      }
    }

    // Opravdu velke digitalni hodiny uprostred displeje (velikost 4 = 24x32 px na znak)
    char bigTime[8];
    snprintf(bigTime, sizeof(bigTime), "%02d:%02d", curTm.tm_hour, curTm.tm_min);
    display.setTextSize(4);
    display.setCursor(4, 17);
    display.print(bigTime);

    // Spodni decentni info radek (vteriny + indikatory 4 budiku)
    display.setTextSize(1);
    char secStr[10];
    snprintf(secStr, sizeof(secStr), ":%02d", curTm.tm_sec);
    display.setCursor(0, 56);
    display.print(secStr);

    // Prehled slotu 1-4 vpravo dole (plny ctverecek = zapnuty budik)
    for (int i = 0; i < NUM_NIGHT_ALARMS; i++) {
      int bx = 78 + i * 12;
      if (nightAlarms[i].enabled) {
        display.fillRect(bx, 56, 9, 8, SSD1306_WHITE);
        display.setTextColor(SSD1306_BLACK);
      } else {
        display.drawRect(bx, 56, 9, 8, SSD1306_WHITE);
        display.setTextColor(SSD1306_WHITE);
      }
      display.setCursor(bx + 2, 56);
      display.print(i + 1);
    }
    display.setTextColor(SSD1306_WHITE);
    display.display();
  }
}

void startSelectedUtil() {
  appState = STATE_UTIL_RUN;
  exitHoldStart = 0;
  playTone(880, 50);
  switch (selectedUtil) {
    case 0: clockAdjustMode = 0; break;
    case 2: swStartMs = millis(); break;
    case 3: timerLastTickMs = millis(); break;
    case 5: initCalc(); break;
    case 6: fxMode = 0; break;
    case 7: melPlaying = false; melSel = 0; break;
    case 8:
      nightSetupMode = false;
      nightUpHolding = false;
      break;
  }
}

void updateUtilRun() {
  switch (selectedUtil) {
    case 0: updateClockUtil(); break;
    case 1: updateAlarmUtil(); break;
    case 2: updateStopwatchUtil(); break;
    case 3: updateTimerUtil(); break;
    case 4: updateDiceCoinUtil(); break;
    case 5: updateCalcUtil(); break;
    case 6: updateLedFxUtil(); break;
    case 7: updateMelodyUtil(); break;
    case 8: updateNightstandUtil(); break;
  }
}

void drawUtilMenu() {
  if (btnJustPressed[BTN_UP]) {
    selectedUtil = (selectedUtil - 1 + NUM_UTILS) % NUM_UTILS;
    playTone(640, 25);
  }
  if (btnJustPressed[BTN_DOWN]) {
    selectedUtil = (selectedUtil + 1) % NUM_UTILS;
    playTone(540, 25);
  }
  if (btnJustPressed[BTN_LEFT]) {
    appState = STATE_MENU;
    playTone(420, 40);
    return;
  }
  if (btnJustPressed[BTN_RIGHT]) {
    startSelectedUtil();
    return;
  }

  display.clearDisplay();
  display.setTextColor(SSD1306_WHITE);
  display.setTextSize(1);
  display.setCursor(0, 0);
  display.print(F("< ZPET | NASTROJE"));
  display.drawLine(0, 10, 128, 10, SSD1306_WHITE);

  int startIdx = constrain(selectedUtil - 1, 0, NUM_UTILS - 3);
  for (int i = 0; i < 3; i++) {
    int idx = startIdx + i;
    int y = 14 + i * 12;
    if (idx == selectedUtil) {
      display.fillRoundRect(0, y - 1, 128, 11, 2, SSD1306_WHITE);
      display.setTextColor(SSD1306_BLACK);
    } else {
      display.setTextColor(SSD1306_WHITE);
    }
    display.setCursor(6, y + 1);
    display.print(utilNames[idx]);
  }

  display.setTextColor(SSD1306_WHITE);
  display.drawLine(0, 52, 128, 52, SSD1306_WHITE);
  display.setCursor(0, 55);
  display.print(utilHints[selectedUtil]);
  display.display();

  showSmoothRainbow((uint16_t)(millis() * 10), false, 0);
}

// ============================================================================
// MULTIPLAYER WI-FI AP + CAPTIVE PORTAL (PRO HRACE 2 NA MOBILU)
// ============================================================================
void startMultiplayerNetwork() {
  p2Pad = {false, false, false, false, false, false, 0};
  if (mpNetworkActive) return;

  WiFi.disconnect(true);
  WiFi.mode(WIFI_AP);
  WiFi.softAP(AP_SSID);
  delay(100);

  dnsServer.start(53, "*", WiFi.softAPIP());

  webServer.on("/", []() {
    if (!p2Pad.connected) {
      playTone(1046, 80);
    }
    p2Pad.connected = true;
    p2Pad.lastSeen = millis();
    webServer.send_P(200, "text/html", CONTROLLER_HTML);
  });

  webServer.on("/in", []() {
    if (!p2Pad.connected) {
      playTone(1046, 80);
    }
    p2Pad.connected = true;
    p2Pad.lastSeen = millis();
    p2Pad.up     = (webServer.arg("u") == "1");
    p2Pad.down   = (webServer.arg("d") == "1");
    p2Pad.left   = (webServer.arg("l") == "1");
    p2Pad.right  = (webServer.arg("r") == "1");
    p2Pad.action = (webServer.arg("a") == "1");
    webServer.send(200, "text/plain", "OK");
  });

  webServer.onNotFound([]() {
    webServer.sendHeader("Location", String("http://") + WiFi.softAPIP().toString() + "/", true);
    webServer.send(302, "text/plain", "");
  });

  webServer.begin();
  mpNetworkActive = true;
}

void stopMultiplayerNetwork() {
  if (!mpNetworkActive) return;
  webServer.stop();
  dnsServer.stop();
  WiFi.softAPdisconnect(true);
  WiFi.mode(WIFI_OFF);
  mpNetworkActive = false;
}

void handleMultiplayerNetwork() {
  if (!mpNetworkActive) return;
  dnsServer.processNextRequest();
  webServer.handleClient();

  if (p2Pad.connected && millis() - p2Pad.lastSeen > 4500) {
    p2Pad.connected = false;
    p2Pad.up = p2Pad.down = p2Pad.left = p2Pad.right = p2Pad.action = false;
  }
}

// ============================================================================
// MULTIPLAYER HRY (P1 = D-PAD NA KONZOLI, P2 = MOBIL)
// ============================================================================
float mpBallX, mpBallY, mpBallVx, mpBallVy;
int pongP1Y = 26, pongP2Y = 26;

void initMpPong() {
  mpScore1 = 0; mpScore2 = 0;
  pongP1Y = 26; pongP2Y = 26;
  mpBallX = 64; mpBallY = 36;
  mpBallVx = (random(0, 2) == 0) ? 1.8 : -1.8;
  mpBallVy = (random(0, 2) == 0) ? 1.1 : -1.1;
}

void updateMpPong() {
  if (btnState[BTN_UP])   pongP1Y = max(12, pongP1Y - 3);
  if (btnState[BTN_DOWN]) pongP1Y = min(48, pongP1Y + 3);

  if (p2Pad.up)   pongP2Y = max(12, pongP2Y - 3);
  if (p2Pad.down) pongP2Y = min(48, pongP2Y + 3);

  mpBallX += mpBallVx;
  mpBallY += mpBallVy;

  if (mpBallY <= 13 || mpBallY >= 61) {
    mpBallVy = -mpBallVy;
    playTone(450, 15);
  }

  if (mpBallX <= 7 && mpBallX >= 3 && mpBallY >= pongP1Y - 1 && mpBallY <= pongP1Y + 15) {
    mpBallVx = fabs(mpBallVx) * 1.05;
    mpBallVy += ((mpBallY - (pongP1Y + 7)) / 7.0) * 0.9;
    playTone(620, 25);
  }
  if (mpBallX >= 120 && mpBallX <= 124 && mpBallY >= pongP2Y - 1 && mpBallY <= pongP2Y + 15) {
    mpBallVx = -fabs(mpBallVx) * 1.05;
    mpBallVy += ((mpBallY - (pongP2Y + 7)) / 7.0) * 0.9;
    playTone(720, 25);
  }

  if (mpBallX < 0) {
    mpScore2++;
    playTone(260, 120);
    mpBallX = 64; mpBallY = 36; mpBallVx = 1.8; mpBallVy = 1.0;
  } else if (mpBallX > 128) {
    mpScore1++;
    playTone(260, 120);
    mpBallX = 64; mpBallY = 36; mpBallVx = -1.8; mpBallVy = -1.0;
  }

  if (mpScore1 >= 5 || mpScore2 >= 5) {
    stopJingle();
    mpWinner = (mpScore1 >= 5) ? 1 : 2;
    appState = STATE_MP_GAMEOVER;
    playMelody((const int[]){523, 659, 784, 1047}, (const int[]){80, 80, 80, 200}, 4);
    return;
  }

  display.clearDisplay();
  display.setTextSize(1);
  display.setCursor(8, 0);  display.print(F("PAD:")); display.print(mpScore1);
  display.setCursor(76, 0); display.print(F("MOB:")); display.print(mpScore2);
  display.drawLine(0, 10, 128, 10, SSD1306_WHITE);

  for (int y = 12; y < 64; y += 6) display.drawLine(64, y, 64, y + 2, SSD1306_WHITE);
  display.fillRect(4, pongP1Y, 3, 14, SSD1306_WHITE);
  display.fillRect(121, pongP2Y, 3, 14, SSD1306_WHITE);
  display.fillCircle((int)mpBallX, (int)mpBallY, 2, SSD1306_WHITE);
  display.display();

  strip.clear();
  for (int i = 0; i < min(4, mpScore1); i++) setPx(i, strip.Color(0, 120, 255));
  for (int i = 0; i < min(4, mpScore2); i++) setPx(7 - i, strip.Color(255, 40, 80));
  strip.show();
}

uint8_t tronGrid[32][13];
int t1X, t1Y, t1Dir;
int t2X, t2Y, t2Dir;
unsigned long tronTimer = 0;

void initMpTron() {
  memset(tronGrid, 0, sizeof(tronGrid));
  t1X = 6;  t1Y = 6; t1Dir = 1;
  t2X = 25; t2Y = 6; t2Dir = 0;
  tronGrid[t1X][t1Y] = 1;
  tronGrid[t2X][t2Y] = 2;
  tronTimer = millis();
}

void updateMpTron() {
  if (btnJustPressed[BTN_LEFT]  && t1Dir != 1) t1Dir = 0;
  if (btnJustPressed[BTN_RIGHT] && t1Dir != 0) t1Dir = 1;
  if (btnJustPressed[BTN_DOWN]  && t1Dir != 3) t1Dir = 2;
  if (btnJustPressed[BTN_UP]    && t1Dir != 2) t1Dir = 3;

  if (p2Pad.left  && t2Dir != 1) t2Dir = 0;
  if (p2Pad.right && t2Dir != 0) t2Dir = 1;
  if (p2Pad.down  && t2Dir != 3) t2Dir = 2;
  if (p2Pad.up    && t2Dir != 2) t2Dir = 3;

  if (millis() - tronTimer > 130) {
    tronTimer = millis();
    int dx[4] = {-1, 1, 0, 0};
    int dy[4] = {0, 0, 1, -1};
    t1X += dx[t1Dir]; t1Y += dy[t1Dir];
    t2X += dx[t2Dir]; t2Y += dy[t2Dir];

    bool dead1 = (t1X < 0 || t1X >= 32 || t1Y < 0 || t1Y >= 13 || tronGrid[t1X][t1Y] != 0);
    bool dead2 = (t2X < 0 || t2X >= 32 || t2Y < 0 || t2Y >= 13 || tronGrid[t2X][t2Y] != 0);
    if (t1X == t2X && t1Y == t2Y) { dead1 = true; dead2 = true; }

    if (dead1 || dead2) {
      stopJingle();
      if (dead1 && dead2) mpWinner = 0;
      else if (dead1) mpWinner = 2;
      else mpWinner = 1;
      appState = STATE_MP_GAMEOVER;
      playMelody((const int[]){440, 330, 220}, (const int[]){80, 80, 180}, 3);
      return;
    }

    tronGrid[t1X][t1Y] = 1;
    tronGrid[t2X][t2Y] = 2;
    playTone(300, 10);
  }

  display.clearDisplay();
  display.setTextSize(1);
  display.setCursor(0, 0);  display.print(F("PAD:PLNA"));
  display.setCursor(68, 0); display.print(F("MOB:DUTY"));
  display.drawRect(0, 11, 128, 53, SSD1306_WHITE);

  for (int x = 0; x < 32; x++) {
    for (int y = 0; y < 13; y++) {
      if (tronGrid[x][y] == 1) {
        display.fillRect(x * 4, 11 + y * 4, 4, 4, SSD1306_WHITE);
      } else if (tronGrid[x][y] == 2) {
        display.drawRect(x * 4, 11 + y * 4, 4, 4, SSD1306_WHITE);
      }
    }
  }
  display.display();

  for (int i = 0; i < 4; i++) setPx(i, strip.Color(0, 140, 255));
  for (int i = 4; i < 8; i++) setPx(i, strip.Color(255, 40, 80));
  strip.show();
}

float tk1X, tk1Y, tk2X, tk2Y;
int tk1Dir, tk2Dir;
float b1X, b1Y, b1Vx, b1Vy;
float b2X, b2Y, b2Vx, b2Vy;
int tk1Hp = 3, tk2Hp = 3;

void initMpTanks() {
  tk1X = 14; tk1Y = 34; tk1Dir = 1;
  tk2X = 106; tk2Y = 34; tk2Dir = 0;
  b1X = -1; b2X = -1;
  tk1Hp = 3; tk2Hp = 3;
}

void updateMpTanks() {
  if (btnState[BTN_LEFT])  { tk1X = max(2.0f, tk1X - 1.5f); tk1Dir = 0; }
  if (btnState[BTN_RIGHT]) { tk1X = min(56.0f, tk1X + 1.5f); tk1Dir = 1; }
  if (btnState[BTN_DOWN])  { tk1Y = min(54.0f, tk1Y + 1.5f); tk1Dir = 2; }
  if (btnState[BTN_UP])    { tk1Y = max(13.0f, tk1Y - 1.5f); tk1Dir = 3; }

  if (btnJustPressed[BTN_UP] && b1X < 0) {
    int dx[4] = {-1, 1, 0, 0}, dy[4] = {0, 0, 1, -1};
    b1X = tk1X + 4; b1Y = tk1Y + 4;
    b1Vx = dx[tk1Dir] * 3.5f; b1Vy = dy[tk1Dir] * 3.5f;
    playTone(950, 25);
  }

  if (p2Pad.left)  { tk2X = max(64.0f, tk2X - 1.5f); tk2Dir = 0; }
  if (p2Pad.right) { tk2X = min(118.0f, tk2X + 1.5f); tk2Dir = 1; }
  if (p2Pad.down)  { tk2Y = min(54.0f, tk2Y + 1.5f); tk2Dir = 2; }
  if (p2Pad.up)    { tk2Y = max(13.0f, tk2Y - 1.5f); tk2Dir = 3; }
  if (p2Pad.action && b2X < 0) {
    int dx[4] = {-1, 1, 0, 0}, dy[4] = {0, 0, 1, -1};
    b2X = tk2X + 4; b2Y = tk2Y + 4;
    b2Vx = dx[tk2Dir] * 3.5f; b2Vy = dy[tk2Dir] * 3.5f;
    playTone(1100, 25);
  }

  if (b1X >= 0) {
    b1X += b1Vx; b1Y += b1Vy;
    if (b1X < 0 || b1X > 128 || b1Y < 11 || b1Y > 64) b1X = -1;
    else if (b1X >= tk2X && b1X <= tk2X + 8 && b1Y >= tk2Y && b1Y <= tk2Y + 8) {
      b1X = -1; tk2Hp--; playTone(220, 110);
    }
  }
  if (b2X >= 0) {
    b2X += b2Vx; b2Y += b2Vy;
    if (b2X < 0 || b2X > 128 || b2Y < 11 || b2Y > 64) b2X = -1;
    else if (b2X >= tk1X && b2X <= tk1X + 8 && b2Y >= tk1Y && b2Y <= tk1Y + 8) {
      b2X = -1; tk1Hp--; playTone(220, 110);
    }
  }

  if (tk1Hp <= 0 || tk2Hp <= 0) {
    stopJingle();
    mpWinner = (tk1Hp <= 0) ? 2 : 1;
    appState = STATE_MP_GAMEOVER;
    playMelody((const int[]){523, 659, 784, 1047}, (const int[]){80, 80, 80, 200}, 4);
    return;
  }

  display.clearDisplay();
  display.setTextSize(1);
  display.setCursor(0, 0); display.print(F("PAD:"));
  for (int i = 0; i < tk1Hp; i++) display.print(F("*"));
  display.setCursor(76, 0); display.print(F("MOB:"));
  for (int i = 0; i < tk2Hp; i++) display.print(F("*"));
  display.drawLine(0, 10, 128, 10, SSD1306_WHITE);

  display.fillRect(62, 24, 4, 24, SSD1306_WHITE);

  display.fillRect((int)tk1X, (int)tk1Y, 8, 8, SSD1306_WHITE);
  int dx[4] = {-4, 11, 4, 4}, dy[4] = {4, 4, 11, -4};
  display.drawLine((int)tk1X + 4, (int)tk1Y + 4, (int)tk1X + dx[tk1Dir], (int)tk1Y + dy[tk1Dir], SSD1306_WHITE);

  display.drawRect((int)tk2X, (int)tk2Y, 8, 8, SSD1306_WHITE);
  display.drawLine((int)tk2X + 4, (int)tk2Y + 4, (int)tk2X + dx[tk2Dir], (int)tk2Y + dy[tk2Dir], SSD1306_WHITE);

  if (b1X >= 0) display.fillCircle((int)b1X, (int)b1Y, 2, SSD1306_WHITE);
  if (b2X >= 0) display.fillCircle((int)b2X, (int)b2Y, 2, SSD1306_WHITE);
  display.display();

  strip.clear();
  for (int i = 0; i < tk1Hp; i++) setPx(i, strip.Color(0, 150, 255));
  for (int i = 0; i < tk2Hp; i++) setPx(7 - i, strip.Color(255, 50, 80));
  strip.show();
}

void startSelectedMpGame() {
  appState = STATE_MP_PLAYING;
  exitHoldStart = 0;
  switch (selectedMpGame) {
    case 0: initMpPong(); break;
    case 1: initMpTron(); break;
    case 2: initMpTanks(); break;
  }
  startJingle(&mpJingles[selectedMpGame]);
}

// ============================================================================
// OBRAZOVKY PRO MULTIPLAYER (MENU, PAROVANI, ODPOCET 3-2-1, VYSLEDEK)
// ============================================================================
void drawMpMenu() {
  if (btnJustPressed[BTN_UP]) {
    selectedMpGame = (selectedMpGame - 1 + NUM_MP_GAMES) % NUM_MP_GAMES;
    playTone(640, 25);
  }
  if (btnJustPressed[BTN_DOWN]) {
    selectedMpGame = (selectedMpGame + 1) % NUM_MP_GAMES;
    playTone(540, 25);
  }
  if (btnJustPressed[BTN_LEFT]) {
    appState = STATE_MENU;
    playTone(420, 40);
    return;
  }
  if (btnJustPressed[BTN_RIGHT]) {
    startMultiplayerNetwork();
    appState = STATE_MP_PAIRING;
    playTone(880, 60);
    return;
  }

  display.clearDisplay();
  display.setTextSize(1);
  display.setCursor(0, 0);
  display.print(F("< ZPET | MULTIPLAYER"));
  display.drawLine(0, 10, 128, 10, SSD1306_WHITE);

  for (int i = 0; i < NUM_MP_GAMES; i++) {
    int y = 14 + i * 12;
    if (i == selectedMpGame) {
      display.fillRoundRect(0, y - 1, 128, 11, 2, SSD1306_WHITE);
      display.setTextColor(SSD1306_BLACK);
    } else {
      display.setTextColor(SSD1306_WHITE);
    }
    display.setCursor(6, y + 1);
    display.print(mpGameNames[i]);
  }

  display.setTextColor(SSD1306_WHITE);
  display.drawLine(0, 52, 128, 52, SSD1306_WHITE);
  display.setCursor(0, 55);
  display.print(mpGameHints[selectedMpGame]);
  display.display();

  for (int i = 0; i < 4; i++) setPx(i, strip.Color(0, 110, 255));
  for (int i = 4; i < 8; i++) setPx(i, strip.Color(255, 30, 80));
  strip.show();
}

void drawMpPairing() {
  handleMultiplayerNetwork();

  if (btnJustPressed[BTN_LEFT]) {
    stopMultiplayerNetwork();
    appState = STATE_MP_MENU;
    playTone(400, 40);
    return;
  }

  display.clearDisplay();
  display.setTextSize(1);
  display.setCursor(0, 0);
  display.print(F("P1:D-PAD  P2:MOBIL"));
  display.drawLine(0, 10, 128, 10, SSD1306_WHITE);

  display.setCursor(0, 13);
  display.print(F("1.WiFi: "));
  display.println(AP_SSID);

  display.setCursor(0, 23);
  display.println(F("2.Otevre se ovladac"));
  display.setCursor(0, 32);
  display.println(F("  (nebo 192.168.4.1)"));

  display.drawLine(0, 42, 128, 42, SSD1306_WHITE);
  display.setCursor(0, 45);
  display.print(F("P1:OK   P2:"));
  display.print(p2Pad.connected ? F("PRIPOJEN!") : F("CEKA"));

  display.setCursor(0, 56);
  display.print(F("< ZPET"));
  display.display();

  strip.clear();
  for (int i = 0; i < 4; i++) setPx(i, strip.Color(0, 255, 100));
  if (p2Pad.connected) {
    for (int i = 4; i < 8; i++) setPx(i, strip.Color(0, 255, 100));
  } else {
    setPx(7 - ((millis() / 150) % 4), strip.Color(255, 40, 80));
  }
  strip.show();

  if (p2Pad.connected) {
    appState = STATE_MP_COUNTDOWN;
    countdownStart = millis();
    lastCountdownSec = -1;
  }
}

void drawMpCountdown() {
  handleMultiplayerNetwork();
  unsigned long elapsed = millis() - countdownStart;

  display.clearDisplay();
  display.setTextColor(SSD1306_WHITE);
  display.setTextSize(1);
  display.setCursor(22, 4);
  display.print(mpGameNames[selectedMpGame]);
  display.drawLine(0, 15, 128, 15, SSD1306_WHITE);

  if (elapsed < 3000) {
    int sec = 3 - (elapsed / 1000);
    if (sec != lastCountdownSec) {
      lastCountdownSec = sec;
      playTone(660, 90);
    }
    display.setTextSize(4);
    display.setCursor(54, 24);
    display.print(sec);

    strip.fill(strip.Color(255, 160, 0));
    strip.show();
  } else if (elapsed < 3700) {
    if (lastCountdownSec != 0) {
      lastCountdownSec = 0;
      playTone(1046, 220);
    }
    display.setTextSize(3);
    display.setCursor(18, 28);
    display.print(F("START"));

    strip.fill(strip.Color(0, 255, 80));
    strip.show();
  } else {
    startSelectedMpGame();
    return;
  }

  display.display();
}

void drawMpGameOver() {
  handleMultiplayerNetwork();

  display.clearDisplay();
  display.setTextSize(1);
  display.setCursor(0, 0);
  display.print(F("KONEC - "));
  display.print(mpGameNames[selectedMpGame]);
  display.drawLine(0, 10, 128, 10, SSD1306_WHITE);

  display.setTextSize(2);
  display.setCursor(6, 24);
  if (mpWinner == 1) display.print(F("VYHRAL 1"));
  else if (mpWinner == 2) display.print(F("VYHRAL 2"));
  else display.print(F("REMIZA!"));

  display.setTextSize(1);
  display.drawLine(0, 52, 128, 52, SSD1306_WHITE);
  display.setCursor(0, 55);
  display.print(F("< MP MENU    ZNOVU >"));
  display.display();

  if (mpWinner == 1) strip.fill(strip.Color(0, 130, 255));
  else if (mpWinner == 2) strip.fill(strip.Color(255, 30, 80));
  else strip.fill(strip.Color(200, 200, 0));
  strip.show();

  if (btnJustPressed[BTN_LEFT]) {
    appState = STATE_MP_MENU;
    playTone(440, 40);
  } else if (btnJustPressed[BTN_RIGHT] || p2Pad.action) {
    appState = STATE_MP_COUNTDOWN;
    countdownStart = millis();
    lastCountdownSec = -1;
  }
}

// ============================================================================
// DIAGNOSTICKY MOD (WiFi + OTA + test tlacitek/LED + mazani TOP 3)
// ============================================================================
int diagLedStep = 0;
int diagScoreGame = 0;
unsigned long diagLedTimer = 0;

void initDiagMode() {
  diagMode = true;
  appState = STATE_DIAG;
  diagScoreGame = 0;

  display.clearDisplay();
  display.setTextSize(1);
  display.setTextColor(SSD1306_WHITE);
  display.setCursor(0, 0);
  display.println(F("DIAGNOSTIKA + OTA"));
  display.print(F("SSID: ")); display.println(WIFI_SSID);
  display.println(F("Pripojuji..."));
  display.display();

  for (int i = 0; i < NUM_PIXELS; i++) {
    strip.clear();
    setPx(i, strip.Color(0, 220, 255));
    strip.show();
    delay(50);
  }
  strip.clear();
  strip.show();

  WiFi.mode(WIFI_STA);
  WiFi.setHostname(OTA_HOSTNAME);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);

  unsigned long startWifi = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - startWifi < 10000) {
    delay(200);
  }

  ArduinoOTA.setHostname(OTA_HOSTNAME);
  ArduinoOTA.onStart([]() {
    noTone(BUZZER_PIN);
    display.clearDisplay();
    display.setTextSize(1);
    display.setCursor(30, 0);
    display.println(F("OTA UPDATE"));
    display.display();
    showProgressLeds(0, 0, 160, 255);
  });
  ArduinoOTA.onProgress([](unsigned int progress, unsigned int total) {
    static int lastPct = -1;
    int pct = total ? (int)((uint64_t)progress * 100 / total) : 0;
    if (pct == lastPct) return;
    lastPct = pct;

    display.clearDisplay();
    display.setTextColor(SSD1306_WHITE);
    display.setTextSize(1);
    display.setCursor(30, 0);
    display.print(F("OTA UPDATE"));
    display.setTextSize(3);
    display.setCursor(pct < 10 ? 45 : (pct < 100 ? 33 : 21), 18);
    display.print(pct);
    display.print(F("%"));
    display.drawRect(4, 52, 120, 8, SSD1306_WHITE);
    display.fillRect(6, 54, (116 * pct) / 100, 4, SSD1306_WHITE);
    display.display();

    showProgressLeds(pct, 0, 160, 255);
  });
  ArduinoOTA.onEnd([]() {
    strip.fill(strip.Color(0, 255, 0));
    strip.show();
    display.clearDisplay();
    display.setTextSize(2);
    display.setCursor(24, 24);
    display.print(F("HOTOVO!"));
    display.display();
  });
  ArduinoOTA.onError([](ota_error_t error) {
    strip.fill(strip.Color(255, 0, 0));
    strip.show();
  });
  ArduinoOTA.begin();

  playMelody((const int[]){659, 880, 1175}, (const int[]){60, 60, 100}, 3);
}

void updateDiagMode() {
  ArduinoOTA.handle();

  if (millis() - diagLedTimer > 120) {
    diagLedTimer = millis();
    strip.clear();
    setPx(diagLedStep, strip.Color(0, 255, 120));
    strip.show();
    diagLedStep = (diagLedStep + 1) % NUM_PIXELS;
  }

  if (btnJustPressed[BTN_UP]) {
    diagScoreGame = (diagScoreGame - 1 + NUM_GAMES) % NUM_GAMES;
    playTone(620, 25);
  }
  if (btnJustPressed[BTN_DOWN]) {
    diagScoreGame = (diagScoreGame + 1) % NUM_GAMES;
    playTone(520, 25);
  }
  if (btnJustPressed[BTN_RIGHT]) {
    clearGameScores(diagScoreGame);
    playMelody((const int[]){500, 300}, (const int[]){60, 100}, 2);
    strip.fill(strip.Color(255, 160, 0));
    strip.show();
    delay(120);
  }
  if (btnJustPressed[BTN_LEFT]) {
    playTone(440, 30);
  }

  display.clearDisplay();
  display.setTextSize(1);
  display.setTextColor(SSD1306_WHITE);
  display.setCursor(0, 0);
  display.print(F("Diagnostika, OTA:"));
  display.print(WiFi.status() == WL_CONNECTED ? F("ZAP") : F("CHYBA"));
  display.drawLine(0, 10, 128, 10, SSD1306_WHITE);

  display.setCursor(0, 13);
  display.print(F("SSID:")); display.print(WIFI_SSID);
  display.setCursor(0, 22);
  display.print(F("IP:"));
  if (WiFi.status() == WL_CONNECTED) display.print(WiFi.localIP());
  else display.print(F("NEPRIPOJENO"));

  const char* labels[4] = {"<", ">", "v", "^"};
  for (int i = 0; i < 4; i++) {
    int bx = i * 30;
    if (btnState[i]) {
      display.fillRect(bx, 32, 18, 11, SSD1306_WHITE);
      display.setTextColor(SSD1306_BLACK);
    } else {
      display.drawRect(bx, 32, 18, 11, SSD1306_WHITE);
      display.setTextColor(SSD1306_WHITE);
    }
    display.setCursor(bx + 6, 34);
    display.print(labels[i]);
  }
  display.setTextColor(SSD1306_WHITE);

  display.drawLine(0, 45, 128, 45, SSD1306_WHITE);
  display.setCursor(0, 48);
  display.print(gameNames[diagScoreGame]);
  display.print(F(" "));
  display.print(topScores[diagScoreGame][0]); display.print(F("/"));
  display.print(topScores[diagScoreGame][1]); display.print(F("/"));
  display.print(topScores[diagScoreGame][2]);

  display.setCursor(0, 56);
  display.print(F("^v vyber  > SMAZAT"));
  display.display();
}

// ============================================================================
// 1. TETRIS
// ============================================================================
const int TW = 10, TH = 13;
uint8_t tBoard[TH][TW];
int tType = 0, tRot = 0, tX = 3, tY = 0;
int tScore = 0, tLines = 0;
unsigned long tFallTimer = 0;

const uint16_t tetrominoes[7][4] = {
  {0x0F00, 0x2222, 0x00F0, 0x4444},
  {0x6600, 0x6600, 0x6600, 0x6600},
  {0x0E40, 0x4C40, 0x4E00, 0x4640},
  {0x06C0, 0x8C40, 0x6C00, 0x4620},
  {0x0C60, 0x4C80, 0xC600, 0x2640},
  {0x0E80, 0xC440, 0x2E00, 0x4460},
  {0x0E20, 0x44C0, 0x8E00, 0x6440}
};

bool tetCell(int type, int rot, int px, int py) {
  uint16_t mask = tetrominoes[type][rot & 3];
  return (mask >> (15 - (py * 4 + px))) & 1;
}

bool tetFits(int nx, int ny, int nrot) {
  for (int py = 0; py < 4; py++) {
    for (int px = 0; px < 4; px++) {
      if (tetCell(tType, nrot, px, py)) {
        int gx = nx + px, gy = ny + py;
        if (gx < 0 || gx >= TW || gy >= TH) return false;
        if (gy >= 0 && tBoard[gy][gx]) return false;
      }
    }
  }
  return true;
}

void spawnTetrisPiece() {
  tType = random(0, 7); tRot = 0; tX = 3; tY = 0;
  if (!tetFits(tX, tY, tRot)) triggerGameOver(tScore);
}

void lockAndClearTetris() {
  for (int py = 0; py < 4; py++)
    for (int px = 0; px < 4; px++)
      if (tetCell(tType, tRot, px, py)) {
        int gx = tX + px, gy = tY + py;
        if (gy >= 0 && gy < TH && gx >= 0 && gx < TW) tBoard[gy][gx] = 1;
      }

  int cleared = 0;
  for (int y = TH - 1; y >= 0; y--) {
    bool full = true;
    for (int x = 0; x < TW; x++) if (!tBoard[y][x]) { full = false; break; }
    if (full) {
      cleared++;
      for (int yy = y; yy > 0; yy--)
        for (int x = 0; x < TW; x++) tBoard[yy][x] = tBoard[yy - 1][x];
      for (int x = 0; x < TW; x++) tBoard[0][x] = 0;
      y++;
    }
  }
  if (cleared > 0) { tLines += cleared; tScore += cleared * cleared * 50; playTone(1046, 90); }
  else { tScore += 5; playTone(320, 25); }
  spawnTetrisPiece();
}

void initTetris() {
  memset(tBoard, 0, sizeof(tBoard));
  tScore = 0; tLines = 0;
  spawnTetrisPiece();
}

void updateTetris() {
  if (appState != STATE_PLAYING) return;
  if (btnJustPressed[BTN_LEFT]  && tetFits(tX - 1, tY, tRot)) { tX--; playTone(480, 15); }
  if (btnJustPressed[BTN_RIGHT] && tetFits(tX + 1, tY, tRot)) { tX++; playTone(520, 15); }
  if (btnJustPressed[BTN_UP]) {
    int nr = (tRot + 1) & 3;
    if (tetFits(tX, tY, nr)) { tRot = nr; playTone(680, 20); }
  }

  unsigned long fallInterval = btnState[BTN_DOWN] ? 70 : max(180, 520 - tLines * 25);
  if (millis() - tFallTimer > fallInterval) {
    tFallTimer = millis();
    if (tetFits(tX, tY + 1, tRot)) tY++;
    else { lockAndClearTetris(); if (appState != STATE_PLAYING) return; }
  }

  display.clearDisplay();
  display.setTextSize(1);
  display.setCursor(0, 0); display.print(F("TETRIS ")); display.print(tScore);
  display.drawLine(0, 10, 128, 10, SSD1306_WHITE);

  int ox = 4, oy = 12;
  display.drawRect(ox - 1, oy - 1, TW * 4 + 2, TH * 4 + 2, SSD1306_WHITE);
  for (int y = 0; y < TH; y++)
    for (int x = 0; x < TW; x++)
      if (tBoard[y][x]) display.fillRect(ox + x * 4, oy + y * 4, 3, 3, SSD1306_WHITE);

  for (int py = 0; py < 4; py++)
    for (int px = 0; px < 4; px++)
      if (tetCell(tType, tRot, px, py)) {
        int gx = tX + px, gy = tY + py;
        if (gy >= 0 && gy < TH) display.fillRect(ox + gx * 4, oy + gy * 4, 3, 3, SSD1306_WHITE);
      }

  display.setCursor(52, 16); display.print(F("RADY:")); display.print(tLines);
  display.setCursor(52, 32); display.print(F("^ OTOC"));
  display.setCursor(52, 46); display.print(F("< > v"));
  display.display();

  strip.clear();
  for (int i = 0; i < min(8, tLines); i++) setPx(i, strip.Color(0, 220, 255));
  strip.show();
}

// ============================================================================
// 2. PACMAN
// ============================================================================
int pacX = 1, pacY = 1, pacDir = 1, pacNextDir = 1, ghostX = 14, ghostY = 5, pacScore = 0, ghostMoveTick = 0;
uint8_t pacDots[7][16];
unsigned long pacTimer = 0, ghostTimer = 0;

const uint8_t pacMap[7][16] = {
  {1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1},
  {1,0,0,0,1,0,0,0,0,0,0,1,0,0,0,1},
  {1,0,1,0,0,0,1,1,1,1,0,0,0,1,0,1},
  {1,0,0,0,1,0,0,0,0,0,0,1,0,0,0,1},
  {1,0,1,0,0,0,1,1,1,1,0,0,0,1,0,1},
  {1,0,0,0,1,0,0,0,0,0,0,1,0,0,0,1},
  {1,1,1,1,1,1,1,1,1,1,1,1,1,1,1,1}
};

void resetPacDots() {
  for (int y = 0; y < 7; y++)
    for (int x = 0; x < 16; x++)
      pacDots[y][x] = (!pacMap[y][x]) ? 1 : 0;
  pacDots[1][1] = 0;
}

void initPacman() {
  pacX = 1; pacY = 1; pacDir = 1; pacNextDir = 1;
  ghostX = 14; ghostY = 5; pacScore = 0; ghostMoveTick = 0;
  resetPacDots();
}

void updatePacman() {
  if (btnJustPressed[BTN_LEFT])  pacNextDir = 0;
  if (btnJustPressed[BTN_RIGHT]) pacNextDir = 1;
  if (btnJustPressed[BTN_DOWN])  pacNextDir = 2;
  if (btnJustPressed[BTN_UP])    pacNextDir = 3;

  int dx[4] = {-1, 1, 0, 0}, dy[4] = {0, 0, 1, -1};
  if (millis() - pacTimer > 135) {
    pacTimer = millis();
    int nx = pacX + dx[pacNextDir], ny = pacY + dy[pacNextDir];
    if (!pacMap[ny][nx]) { pacDir = pacNextDir; pacX = nx; pacY = ny; }
    else {
      nx = pacX + dx[pacDir]; ny = pacY + dy[pacDir];
      if (!pacMap[ny][nx]) { pacX = nx; pacY = ny; }
    }
    if (pacDots[pacY][pacX]) { pacDots[pacY][pacX] = 0; pacScore += 10; playTone(760, 18); }
  }

  int dotsLeft = 0;
  for (int y = 0; y < 7; y++)
    for (int x = 0; x < 16; x++) if (pacDots[y][x]) dotsLeft++;

  if (dotsLeft == 0) {
    pacScore += 100; resetPacDots(); dotsLeft = 60;
    playMelody((const int[]){587, 784, 1046}, (const int[]){60, 60, 100}, 3);
  }

  if (millis() - ghostTimer > 310) {
    ghostTimer = millis(); ghostMoveTick++;
    int validDirs[4], validCount = 0;
    for (int d = 0; d < 4; d++)
      if (!pacMap[ghostY + dy[d]][ghostX + dx[d]]) validDirs[validCount++] = d;

    if (validCount > 0) {
      int chosen = validDirs[random(0, validCount)];
      if (ghostMoveTick % 2 == 0) {
        int bestDist = 9999;
        for (int i = 0; i < validCount; i++) {
          int d = validDirs[i];
          int dist = abs((ghostX + dx[d]) - pacX) + abs((ghostY + dy[d]) - pacY);
          if (dist < bestDist) { bestDist = dist; chosen = d; }
        }
      }
      ghostX += dx[chosen]; ghostY += dy[chosen];
    }
  }

  if (pacX == ghostX && pacY == ghostY) { triggerGameOver(pacScore); return; }

  display.clearDisplay();
  display.setTextSize(1);
  display.setCursor(0, 0); display.print(F("PACMAN ")); display.print(pacScore);
  display.drawLine(0, 10, 128, 10, SSD1306_WHITE);

  int cell = 7, ox = 8, oy = 13;
  for (int y = 0; y < 7; y++)
    for (int x = 0; x < 16; x++) {
      if (pacMap[y][x]) display.fillRect(ox + x * cell, oy + y * cell, cell, cell, SSD1306_WHITE);
      else if (pacDots[y][x]) display.drawPixel(ox + x * cell + 3, oy + y * cell + 3, SSD1306_WHITE);
    }
  display.fillCircle(ox + pacX * cell + 3, oy + pacY * cell + 3, 2, SSD1306_WHITE);
  display.drawRect(ox + ghostX * cell + 1, oy + ghostY * cell + 1, 5, 5, SSD1306_WHITE);
  display.display();

  strip.clear();
  for (int i = 0; i < constrain(map(dotsLeft, 0, 75, 0, 8), 0, 8); i++)
    setPx(i, strip.Color(255, 220, 0));
  strip.show();
}

// ============================================================================
// 3. DINOSAUR
// ============================================================================
float dinoY = 46, dinoVy = 0, dinoSpeed = 3.0;
bool dinoDuck = false;
int dinoObsX = 128, dinoObsType = 0, dinoScore = 0;

void initDino() {
  dinoY = 46; dinoVy = 0; dinoDuck = false;
  dinoObsX = 135; dinoObsType = 0; dinoSpeed = 3.0; dinoScore = 0;
}

void updateDino() {
  dinoDuck = btnState[BTN_DOWN] && (dinoY >= 45);
  if (btnJustPressed[BTN_UP] && dinoY >= 45) { dinoVy = -5.6; playTone(650, 45); }

  dinoY += dinoVy;
  if (dinoY < 46) dinoVy += 0.42;
  else { dinoY = 46; dinoVy = 0; }

  dinoObsX -= (int)dinoSpeed;
  if (dinoObsX < -12) {
    dinoObsX = 128 + random(15, 45);
    dinoObsType = random(0, 2);
    dinoScore += 10;
    dinoSpeed = min(6.5f, dinoSpeed + 0.15f);
    playTone(900, 25);
  }

  int dLeft = 12, dRight = dinoDuck ? 26 : 22;
  int dTop = dinoDuck ? 52 : (int)dinoY, dBot = dinoDuck ? 60 : ((int)dinoY + 14);
  int oLeft = dinoObsX, oRight = dinoObsX + ((dinoObsType == 0) ? 7 : 10);
  int oTop = (dinoObsType == 0) ? 49 : 41, oBot = (dinoObsType == 0) ? 60 : 49;

  if (oRight > dLeft && oLeft < dRight && dBot > oTop && dTop < oBot) { triggerGameOver(dinoScore); return; }

  display.clearDisplay();
  display.setTextSize(1);
  display.setCursor(0, 0); display.print(F("DINOSAUR ")); display.print(dinoScore);
  display.drawLine(0, 61, 128, 61, SSD1306_WHITE);

  if (dinoDuck) display.fillRect(12, 52, 14, 8, SSD1306_WHITE);
  else display.fillRect(12, (int)dinoY, 10, 14, SSD1306_WHITE);

  if (dinoObsType == 0) display.fillRect(dinoObsX, 49, 7, 11, SSD1306_WHITE);
  else display.fillTriangle(dinoObsX, 45, dinoObsX + 10, 42, dinoObsX + 10, 48, SSD1306_WHITE);
  display.display();

  strip.clear();
  setPx(7 - ((millis() / 80) % 8), strip.Color(120, 255, 0));
  if (dinoY < 45) setPx(1, strip.Color(0, 220, 255));
  strip.show();
}

// ============================================================================
// 4. SPACE INVADERS
// ============================================================================
int shipX = 60, bulletX = -1, bulletY = -1, invX = 10, invY = 14, invDir = 1, invScore = 0, laserFlash = 0;
uint16_t invMask = 0x0FFF;
unsigned long invStepTimer = 0;

void initInvaders() {
  shipX = 60; bulletX = -1; bulletY = -1;
  invX = 10; invY = 14; invDir = 1; invMask = 0x0FFF; invScore = 0; laserFlash = 0;
}

void updateInvaders() {
  if (btnState[BTN_LEFT])  shipX = max(4, shipX - 3);
  if (btnState[BTN_RIGHT]) shipX = min(114, shipX + 3);
  if (btnJustPressed[BTN_UP] && bulletY < 0) {
    bulletX = shipX + 4; bulletY = 55; laserFlash = 4; playTone(1100, 35);
  }
  if (bulletY >= 0) { bulletY -= 4; if (bulletY < 10) bulletY = -1; }

  if (millis() - invStepTimer > 280) {
    invStepTimer = millis(); invX += invDir * 4;
    if (invX > 36 || invX < 4) { invDir = -invDir; invY += 4; }
  }

  bool anyAlive = false;
  for (int r = 0; r < 2; r++) {
    for (int c = 0; c < 6; c++) {
      int idx = r * 6 + c;
      if (invMask & (1 << idx)) {
        anyAlive = true;
        int ex = invX + c * 15, ey = invY + r * 9;
        if (ey >= 52) { triggerGameOver(invScore); return; }
        if (bulletY >= 0 && bulletX >= ex && bulletX <= ex + 10 && bulletY >= ey && bulletY <= ey + 6) {
          invMask &= ~(1 << idx); bulletY = -1; invScore += 20; playTone(300, 50);
          strip.fill(strip.Color(255, 140, 0)); strip.show();
        }
      }
    }
  }
  if (!anyAlive) { invMask = 0x0FFF; invX = 10; invY = 14; invScore += 100; }

  display.clearDisplay();
  display.setTextSize(1);
  display.setCursor(0, 0); display.print(F("INVADERS ")); display.print(invScore);
  display.drawLine(0, 10, 128, 10, SSD1306_WHITE);

  for (int r = 0; r < 2; r++)
    for (int c = 0; c < 6; c++)
      if (invMask & (1 << (r * 6 + c))) {
        int ex = invX + c * 15, ey = invY + r * 9;
        display.fillRect(ex + 2, ey, 6, 4, SSD1306_WHITE);
        display.drawPixel(ex + 1, ey + 4, SSD1306_WHITE);
        display.drawPixel(ex + 8, ey + 4, SSD1306_WHITE);
      }

  if (bulletY >= 0) display.drawLine(bulletX, bulletY, bulletX, bulletY + 3, SSD1306_WHITE);
  display.fillTriangle(shipX, 62, shipX + 9, 62, shipX + 4, 56, SSD1306_WHITE);
  display.display();

  strip.clear();
  int ledPos = map(shipX, 4, 114, 0, 7);
  setPx(ledPos, strip.Color(0, 200, 255));
  if (laserFlash > 0) { setPx(ledPos, strip.Color(255, 255, 255)); laserFlash--; }
  strip.show();
}

// ============================================================================
// 5. BREAKOUT
// ============================================================================
float bx, by, bvx, bvy;
int paddleX = 52, brkLives = 3, brkScore = 0;
uint8_t brkGrid[3][8];

void resetBrkGrid() {
  for (int r = 0; r < 3; r++)
    for (int c = 0; c < 8; c++) brkGrid[r][c] = 1;
}

void initBreakout() {
  paddleX = 52; brkLives = 3; brkScore = 0;
  resetBrkGrid();
  bx = 64; by = 45; bvx = 1.6; bvy = -1.7;
}

void updateBreakout() {
  if (btnState[BTN_LEFT])  paddleX = max(2, paddleX - 4);
  if (btnState[BTN_RIGHT]) paddleX = min(102, paddleX + 4);

  bx += bvx; by += bvy;
  if (bx <= 2 || bx >= 125) { bvx = -bvx; playTone(400, 20); }
  if (by <= 12) { bvy = -bvy; playTone(450, 20); }

  if (by >= 58 && by <= 61 && bx >= paddleX - 2 && bx <= paddleX + 26) {
    bvy = -fabs(bvy);
    bvx = ((bx - (paddleX + 12)) / 12.0) * 2.4;
    if (fabs(bvx) < 0.6) bvx = (bvx >= 0 ? 0.8 : -0.8);
    playTone(550, 30);
  }

  if (by > 64) {
    brkLives--; playTone(180, 180);
    if (brkLives <= 0) { triggerGameOver(brkScore); return; }
    bx = 64; by = 45; bvx = 1.5; bvy = -1.6;
  }

  bool anyLeft = false;
  for (int r = 0; r < 3; r++)
    for (int c = 0; c < 8; c++)
      if (brkGrid[r][c]) {
        anyLeft = true;
        int rx = c * 16 + 1, ry = 14 + r * 6;
        if (bx >= rx && bx <= rx + 14 && by >= ry && by <= ry + 4) {
          brkGrid[r][c] = 0; bvy = -bvy; brkScore += (3 - r) * 10;
          playTone(700 + (3 - r) * 150, 35);
          setPx(c, strip.Color(255, 100, 0)); strip.show();
        }
      }
  if (!anyLeft) { resetBrkGrid(); bvy *= 1.1; }

  display.clearDisplay();
  display.setTextSize(1);
  display.setCursor(0, 0); display.print(F("BREAKOUT ")); display.print(brkScore);
  display.setCursor(100, 0); for (int i = 0; i < brkLives; i++) display.print(F("*"));
  display.drawLine(0, 10, 128, 10, SSD1306_WHITE);

  for (int r = 0; r < 3; r++)
    for (int c = 0; c < 8; c++)
      if (brkGrid[r][c]) display.fillRect(c * 16 + 1, 14 + r * 6, 14, 4, SSD1306_WHITE);

  display.fillRect(paddleX, 59, 24, 3, SSD1306_WHITE);
  display.fillCircle((int)bx, (int)by, 2, SSD1306_WHITE);
  display.display();

  strip.clear();
  for (int i = 0; i < min(8, brkLives * 2); i++) setPx(i, strip.Color(0, 190, 255));
  strip.show();
}

// ============================================================================
// 6. HAD
// ============================================================================
struct Pt { int8_t x, y; };
Pt snake[120];
int snakeLen = 4, snakeDir = 1, snakeFlash = 0;
Pt food;
unsigned long snakeTimer = 0;

void initSnake() {
  snakeLen = 4; snakeDir = 1;
  for (int i = 0; i < snakeLen; i++) snake[i] = {(int8_t)(10 - i), 9};
  food = {(int8_t)random(0, 32), (int8_t)random(3, 16)};
  snakeFlash = 0;
}

void updateSnake() {
  if (btnJustPressed[BTN_LEFT]  && snakeDir != 1) snakeDir = 0;
  if (btnJustPressed[BTN_RIGHT] && snakeDir != 0) snakeDir = 1;
  if (btnJustPressed[BTN_DOWN]  && snakeDir != 3) snakeDir = 2;
  if (btnJustPressed[BTN_UP]    && snakeDir != 2) snakeDir = 3;

  int speedMs = max(65, 160 - (snakeLen - 4) * 5);
  if (millis() - snakeTimer > (unsigned long)speedMs) {
    snakeTimer = millis();
    for (int i = snakeLen - 1; i > 0; i--) snake[i] = snake[i - 1];
    if (snakeDir == 0) snake[0].x--;
    if (snakeDir == 1) snake[0].x++;
    if (snakeDir == 2) snake[0].y++;
    if (snakeDir == 3) snake[0].y--;

    if (snake[0].x < 0) snake[0].x = 31;
    if (snake[0].x >= 32) snake[0].x = 0;
    if (snake[0].y < 3) snake[0].y = 15;
    if (snake[0].y >= 16) snake[0].y = 3;

    for (int i = 1; i < snakeLen; i++) {
      if (snake[0].x == snake[i].x && snake[0].y == snake[i].y) {
        triggerGameOver((snakeLen - 4) * 10);
        return;
      }
    }

    if (snake[0].x == food.x && snake[0].y == food.y) {
      if (snakeLen < 119) snakeLen++;
      snake[snakeLen - 1] = snake[snakeLen - 2];
      food = {(int8_t)random(0, 32), (int8_t)random(3, 16)};
      snakeFlash = 6; playTone(880, 60);
    }
  }

  display.clearDisplay();
  display.setTextSize(1);
  display.setCursor(0, 0); display.print(F("HAD  ")); display.print((snakeLen - 4) * 10);
  display.drawRect(0, 11, 128, 53, SSD1306_WHITE);

  display.fillCircle(food.x * 4 + 2, food.y * 4 + 2, 2, SSD1306_WHITE);
  for (int i = 0; i < snakeLen; i++) display.fillRect(snake[i].x * 4, snake[i].y * 4, 4, 4, SSD1306_WHITE);
  display.display();

  strip.clear();
  if (snakeFlash > 0) { strip.fill(strip.Color(255, 210, 0)); snakeFlash--; }
  else {
    for (int i = 0; i < min(8, 1 + (snakeLen - 4) / 2); i++) setPx(i, strip.Color(0, 255, 70));
  }
  strip.show();
}

// ============================================================================
// 7. MARIO
// ============================================================================
struct MObj { float x; float y; uint8_t type; uint8_t w; };
MObj mObj[6];
float marY = 44, marVy = 0, mSpeed = 2.0, mDist = 0;
bool marGround = true;
int mBonus = 0, mScore = 0, mAnim = 0, mGap = 60, mFlash = 0;
const int M_GROUND = 56;

void initMario() {
  marY = 44; marVy = 0; marGround = true;
  mSpeed = 2.0; mDist = 0; mBonus = 0; mScore = 0; mAnim = 0; mGap = 60; mFlash = 0;
  for (int i = 0; i < 6; i++) { mObj[i].type = 0; mObj[i].y = 0; }
}

void spawnMarioObj() {
  for (int i = 0; i < 6; i++) {
    if (mObj[i].type != 0) continue;
    int r = random(0, 100);
    mObj[i].x = 132;
    if (r < 28)      { mObj[i].type = 1; mObj[i].w = 10; }
    else if (r < 55) { mObj[i].type = 2; mObj[i].w = 8; }
    else if (r < 75) { mObj[i].type = 3; mObj[i].w = 20; }
    else             { mObj[i].type = 4; mObj[i].w = 6; mObj[i].y = random(26, 44); }
    mGap = random(50, 100) + (int)(mSpeed * 10);
    return;
  }
}

void updateMario() {
  const int mx0 = 20, mx1 = 28;

  if (btnJustPressed[BTN_UP] && marGround) { marVy = -5.4; marGround = false; playTone(700, 30); }
  if (!btnState[BTN_UP] && marVy < -2.5) marVy = -2.5;
  if (btnState[BTN_DOWN] && !marGround) marVy += 0.5;

  mSpeed = min(4.2f, 2.0f + mDist / 2500.0f);
  mDist += mSpeed;

  float rightmost = -100;
  for (int i = 0; i < 6; i++)
    if (mObj[i].type && mObj[i].x + mObj[i].w > rightmost) rightmost = mObj[i].x + mObj[i].w;
  if (rightmost < 132 - mGap) spawnMarioObj();

  for (int i = 0; i < 6; i++) {
    if (!mObj[i].type) continue;
    mObj[i].x -= mSpeed;
    if (mObj[i].type == 2) mObj[i].x -= 0.8f;
    if (mObj[i].x + mObj[i].w < -4) mObj[i].type = 0;
  }

  float prevFeet = marY + 12;
  marVy += 0.45f;
  marY += marVy;
  float feet = marY + 12;
  marGround = false;
  bool overPit = false, dead = false;

  for (int i = 0; i < 6; i++) {
    if (!mObj[i].type) continue;
    float ox0 = mObj[i].x, ox1 = mObj[i].x + mObj[i].w;
    switch (mObj[i].type) {
      case 1:
        if (ox1 > mx0 && ox0 < mx1) {
          if (prevFeet <= 41 && feet >= 40) { marY = 28; marVy = 0; marGround = true; feet = 40; }
          else if (feet > 41) dead = true;
        }
        break;
      case 2:
        if (ox1 > mx0 && ox0 < mx1 && feet > 48 && marY < 56) {
          if (marVy > 0 && prevFeet <= 50) {
            mObj[i].type = 0; marVy = -4; mBonus += 50; mFlash = 5; playTone(1200, 40);
          } else dead = true;
        }
        break;
      case 3:
        if (24 > ox0 + 2 && 24 < ox1 - 2) overPit = true;
        break;
      case 4:
        if (ox1 > mx0 && ox0 < mx1 && mObj[i].y + 6 > marY && mObj[i].y < marY + 12) {
          mObj[i].type = 0; mBonus += 10; mFlash = 3; playTone(1568, 30);
        }
        break;
    }
  }

  if (!marGround && !overPit && feet >= M_GROUND) { marY = 44; marVy = 0; marGround = true; }
  if (marY > 66) dead = true;

  mScore = (int)(mDist / 10) + mBonus;
  if (dead) { playTone(200, 200); triggerGameOver(mScore); return; }
  mAnim++;

  display.clearDisplay();
  display.setTextSize(1);
  display.setCursor(0, 0); display.print(F("MARIO ")); display.print(mScore);
  display.drawLine(0, 10, 128, 10, SSD1306_WHITE);

  display.fillRect(0, M_GROUND, 128, 8, SSD1306_WHITE);
  for (int i = 0; i < 6; i++) {
    if (!mObj[i].type) continue;
    int x = (int)mObj[i].x;
    switch (mObj[i].type) {
      case 1:
        display.fillRect(x, 40, 10, 16, SSD1306_WHITE);
        display.fillRect(x - 1, 40, 12, 4, SSD1306_WHITE);
        display.drawLine(x + 3, 46, x + 3, 55, SSD1306_BLACK);
        break;
      case 2:
        display.fillRect(x, 49, 8, 5, SSD1306_WHITE);
        display.fillRect(x + 2, 54, 4, 2, SSD1306_WHITE);
        display.drawPixel(x + 2, 51, SSD1306_BLACK);
        display.drawPixel(x + 5, 51, SSD1306_BLACK);
        break;
      case 3:
        display.fillRect(x, M_GROUND, mObj[i].w, 8, SSD1306_BLACK);
        break;
      case 4:
        display.drawCircle(x + 3, (int)mObj[i].y + 3, 3, SSD1306_WHITE);
        display.drawPixel(x + 3, (int)mObj[i].y + 3, SSD1306_WHITE);
        break;
    }
  }

  int my = (int)marY;
  display.fillRect(20, my, 8, 3, SSD1306_WHITE);
  display.fillRect(21, my + 3, 6, 4, SSD1306_WHITE);
  display.drawPixel(25, my + 4, SSD1306_BLACK);
  display.fillRect(20, my + 7, 8, 3, SSD1306_WHITE);
  if (marGround && (mAnim / 3) % 2 == 0) {
    display.fillRect(20, my + 10, 3, 2, SSD1306_WHITE);
    display.fillRect(25, my + 10, 3, 2, SSD1306_WHITE);
  } else {
    display.fillRect(21, my + 10, 6, 2, SSD1306_WHITE);
  }
  display.display();

  if (mFlash > 0) { strip.fill(strip.Color(255, 200, 0)); mFlash--; }
  else {
    strip.clear();
    int lit = constrain(map((int)(mSpeed * 10), 20, 42, 1, 8), 1, 8);
    for (int i = 0; i < lit; i++) setPx(i, strip.Color(255 - i * 25, i * 30, 0));
  }
  strip.show();
}

// ============================================================================
// 8. AUTA
// ============================================================================
struct Car { float x; float v; uint8_t lane; bool on; };
Car cars[6];
int carLane = 1, carPassed = 0, carSpawnCd = 20;
float carY = 0, carDist = 0, carDash = 0, carSpd = 3.0;

float laneY(int l) { return 11 + l * 13 + 2; }

void initCars() {
  carLane = 1; carY = laneY(1); carDist = 0; carDash = 0; carPassed = 0; carSpawnCd = 20; carSpd = 3.0;
  for (int i = 0; i < 6; i++) cars[i].on = false;
}

void drawCar(int x, int y, bool player) {
  if (player) {
    display.fillRoundRect(x, y, 16, 9, 2, SSD1306_WHITE);
    display.fillRect(x + 9, y + 2, 4, 5, SSD1306_BLACK);
  } else {
    display.drawRoundRect(x, y, 16, 9, 2, SSD1306_WHITE);
    display.fillRect(x + 3, y + 2, 4, 5, SSD1306_WHITE);
  }
  display.fillRect(x + 2, y - 1, 4, 2, SSD1306_WHITE);
  display.fillRect(x + 2, y + 8, 4, 2, SSD1306_WHITE);
  display.fillRect(x + 10, y - 1, 4, 2, SSD1306_WHITE);
  display.fillRect(x + 10, y + 8, 4, 2, SSD1306_WHITE);
}

void updateCars() {
  if (btnJustPressed[BTN_UP]   && carLane > 0) { carLane--; playTone(500, 12); }
  if (btnJustPressed[BTN_DOWN] && carLane < 3) { carLane++; playTone(450, 12); }
  float target = laneY(carLane);
  if (carY < target) carY = min(target, carY + 3.0f);
  else if (carY > target) carY = max(target, carY - 3.0f);

  float base = min(7.0f, 3.0f + carDist / 3000.0f);
  carSpd = base + (btnState[BTN_RIGHT] ? 2.0f : 0) - (btnState[BTN_LEFT] ? 1.5f : 0);
  if (carSpd < 2.0f) carSpd = 2.0f;
  carDist += carSpd;
  carDash += carSpd; if (carDash >= 20) carDash -= 20;

  if (--carSpawnCd <= 0) {
    int lane = random(0, 4);
    bool free = true;
    for (int i = 0; i < 6; i++) if (cars[i].on && cars[i].lane == lane && cars[i].x > 90) free = false;
    if (free) {
      for (int i = 0; i < 6; i++) if (!cars[i].on) {
        cars[i].on = true; cars[i].x = 132; cars[i].lane = lane;
        cars[i].v = random(5, 15) / 10.0f;
        break;
      }
    }
    carSpawnCd = max(10, (int)(40 - base * 4)) + random(0, 20);
  }

  for (int i = 0; i < 6; i++) {
    if (!cars[i].on) continue;
    cars[i].x -= (carSpd - cars[i].v);
    if (cars[i].x < -18) { cars[i].on = false; carPassed++; playTone(900, 15); continue; }
    float cy = laneY(cars[i].lane);
    if (cars[i].x < 26 && cars[i].x + 16 > 10 && cy < carY + 9 && cy + 9 > carY) {
      playTone(150, 250);
      triggerGameOver((int)(carDist / 50) + carPassed * 10);
      return;
    }
  }
  int score = (int)(carDist / 50) + carPassed * 10;

  display.clearDisplay();
  display.setTextSize(1);
  display.setCursor(0, 0); display.print(F("AUTA ")); display.print(score);
  display.setCursor(84, 0); display.print((int)(carSpd * 30)); display.print(F("km/h"));
  display.drawLine(0, 10, 128, 10, SSD1306_WHITE);
  display.drawLine(0, 63, 128, 63, SSD1306_WHITE);
  for (int k = 1; k <= 3; k++) {
    int y = 11 + k * 13;
    for (int x = -(int)carDash; x < 128; x += 20) display.drawLine(x, y, x + 9, y, SSD1306_WHITE);
  }
  for (int i = 0; i < 6; i++) if (cars[i].on) drawCar((int)cars[i].x, (int)laneY(cars[i].lane), false);
  drawCar(10, (int)carY, true);
  display.display();

  strip.clear();
  int lit = constrain(map((int)(carSpd * 10), 20, 90, 1, 8), 1, 8);
  for (int i = 0; i < lit; i++) setPx(i, strip.Color(i * 32, 255 - i * 32, 0));
  strip.show();
}

// ============================================================================
// HLAVNI MENU & KONEC HRY
// ============================================================================
void startSelectedGame() {
  if (selectedGame == NUM_GAMES) {
    appState = STATE_MP_MENU;
    selectedMpGame = 0;
    playTone(1046, 70);
    return;
  }
  if (selectedGame == NUM_GAMES + 1) {
    appState = STATE_UTIL_MENU;
    selectedUtil = 0;
    playTone(1046, 70);
    return;
  }

  appState = STATE_PLAYING;
  exitHoldStart = 0;
  playTone(988, 70);
  switch (selectedGame) {
    case 0: initTetris(); break;
    case 1: initPacman(); break;
    case 2: initDino(); break;
    case 3: initInvaders(); break;
    case 4: initBreakout(); break;
    case 5: initSnake(); break;
    case 6: initMario(); break;
    case 7: initCars(); break;
  }
  startJingle(&gameJingles[selectedGame]);
}

void drawMenu() {
  if (btnJustPressed[BTN_UP]) {
    selectedGame = (selectedGame - 1 + MENU_ITEMS) % MENU_ITEMS;
    playTone(600, 25);
  }
  if (btnJustPressed[BTN_DOWN]) {
    selectedGame = (selectedGame + 1) % MENU_ITEMS;
    playTone(500, 25);
  }
  if (btnJustPressed[BTN_LEFT]) {
    soundEnabled = !soundEnabled;
    if (soundEnabled) playTone(880, 50);
  }
  if (btnJustPressed[BTN_RIGHT]) {
    startSelectedGame();
    return;
  }

  display.clearDisplay();
  display.setTextSize(1);
  display.setCursor(0, 0);
  display.print(F("MENU |"));
  display.print(soundEnabled ? F(" ZVUK:ZAP") : F(" ZVUK:VYP"));

  struct tm tNow;
  getCurrentLocalTime(tNow);
  char clkTop[8];
  snprintf(clkTop, sizeof(clkTop), "%02d:%02d", tNow.tm_hour, tNow.tm_min);
  display.setCursor(96, 0);
  display.print(clkTop);
  display.drawLine(0, 10, 128, 10, SSD1306_WHITE);

  int startIdx = constrain(selectedGame - 1, 0, MENU_ITEMS - 3);
  for (int i = 0; i < 3; i++) {
    int idx = startIdx + i;
    int y = 14 + i * 12;

    if (idx == NUM_GAMES) {
      bool blink = ((millis() / 300) % 2 == 0);
      if (idx == selectedGame) {
        if (blink) {
          display.fillRect(0, y - 1, 122, 11, SSD1306_WHITE);
          display.setTextColor(SSD1306_BLACK);
        } else {
          display.drawRect(0, y - 1, 122, 11, SSD1306_WHITE);
          display.drawRect(2, y, 118, 9, SSD1306_WHITE);
          display.setTextColor(SSD1306_WHITE);
        }
      } else {
        display.drawRect(0, y - 1, 122, 11, SSD1306_WHITE);
        display.setTextColor(SSD1306_WHITE);
      }
      display.setCursor(8, y + 1);
      display.print(F(">> MULTIPLAYER <<"));
    } else if (idx == NUM_GAMES + 1) {
      if (idx == selectedGame) {
        display.fillRoundRect(0, y - 1, 122, 11, 2, SSD1306_WHITE);
        display.setTextColor(SSD1306_BLACK);
      } else {
        display.drawRoundRect(0, y - 1, 122, 11, 2, SSD1306_WHITE);
        display.setTextColor(SSD1306_WHITE);
      }
      display.setCursor(16, y + 1);
      display.print(F("* NASTROJE *"));
    } else {
      if (idx == selectedGame) {
        display.fillRoundRect(0, y - 1, 122, 11, 2, SSD1306_WHITE);
        display.setTextColor(SSD1306_BLACK);
      } else {
        display.setTextColor(SSD1306_WHITE);
      }
      display.setCursor(4, y + 1);
      display.print(gameNames[idx]);
    }
  }

  display.setTextColor(SSD1306_WHITE);
  display.drawRect(124, 13, 4, 36, SSD1306_WHITE);
  int barY = 14 + (selectedGame * 28) / (MENU_ITEMS - 1);
  display.fillRect(125, barY, 2, 6, SSD1306_WHITE);

  display.drawLine(0, 52, 128, 52, SSD1306_WHITE);
  display.setCursor(0, 55);
  if (selectedGame == NUM_GAMES) {
    display.print(F("PAD vs MOBIL > OTEVRI"));
  } else if (selectedGame == NUM_GAMES + 1) {
    display.print(F("Hodiny,Budik,Stolek.."));
  } else {
    display.print(gameHint[selectedGame]);
    display.setCursor(76, 55);
    display.print(F("#1:"));
    display.print(topScores[selectedGame][0]);
  }
  display.display();

  uint16_t baseHue = (uint16_t)(millis() * 14);
  showSmoothRainbow(baseHue, true, selectedGame % NUM_PIXELS);
}

void drawGameOver() {
  display.clearDisplay();
  display.setTextSize(1);
  display.setCursor(0, 0);
  display.print(F("KONEC  "));
  display.print(gameNames[selectedGame]);
  display.drawLine(0, 10, 128, 10, SSD1306_WHITE);

  display.setCursor(0, 16); display.print(F("SKORE:"));
  display.setTextSize(2);
  display.setCursor(0, 27); display.print(lastScore);

  display.setTextSize(1);
  display.setCursor(66, 14); display.print(F("1. ")); display.print(topScores[selectedGame][0]);
  display.setCursor(66, 25); display.print(F("2. ")); display.print(topScores[selectedGame][1]);
  display.setCursor(66, 36); display.print(F("3. ")); display.print(topScores[selectedGame][2]);

  display.drawLine(0, 52, 128, 52, SSD1306_WHITE);
  display.setCursor(2, 55); display.print(F("< MENU     ZNOVU >"));
  display.display();

  uint8_t pulse = (uint8_t)((sin(millis() / 180.0) + 1.0) * 90);
  strip.fill(strip.Color(pulse, 0, 0));
  strip.show();

  if (btnJustPressed[BTN_LEFT]) {
    appState = STATE_MENU;
    playTone(440, 40);
  } else if (btnJustPressed[BTN_RIGHT]) {
    startSelectedGame();
  }
}

// ============================================================================
// BOOT OBRAZOVKA
// ============================================================================
const char* bootMsgs[] = {
  "Brownout check OK",
  "PLL lock 240 MHz",
  "PSRAM octal init",
  "WDT armed",
  "CRC32 image OK",
  "Cache invalidate",
  "Interrupts enabled",
  "SPI bus & DMA up",
  "I2C scan complete",
  "UART0 115200 ready",
  "PWM & LEDC init",
  "RMT & NeoPixels up",
  "Buzzer timer ready",
  "NTP & RTC sync",
  "OTA rollback OK",
  "Loop running"
};

const int NUM_BOOT_MSGS = sizeof(bootMsgs) / sizeof(bootMsgs[0]);

void bootSequence() {
  float pct = 0;
  unsigned long lastFrame = 0;
  unsigned long lastMsgChange = 0;
  int frame = 0;
  int msgIdx = 0;
  int lastMsgIdx = -1;

  display.setTextWrap(false);
  while (pct < 100) {
    if (millis() - lastFrame < 45) continue;
    lastFrame = millis();
    frame++;

    if (random(0, 10) != 0) pct += random(10, 35) / 10.0f;
    if (pct > 100) pct = 100;
    int p = (int)pct;

    if (millis() - lastMsgChange > 550) {
      lastMsgChange = millis();
      int m;
      do { m = random(0, NUM_BOOT_MSGS); } while (m == lastMsgIdx);
      lastMsgIdx = m;
      msgIdx = m;
    }

    display.clearDisplay();
    display.setTextColor(SSD1306_WHITE);

    display.setTextSize(3);
    int pw = (p < 10 ? 1 : (p < 100 ? 2 : 3)) * 18 + 20;
    display.setCursor((128 - pw) / 2, 8);
    display.print(p); display.print(F("%"));

    display.setTextSize(1);
    display.setCursor(22, 36);
    display.print(F("simonkubik.cz"));

    const char* msg = bootMsgs[msgIdx];
    String line = String(msg) + "...";
    int mw = line.length() * 6;
    display.setCursor((128 - mw) / 2, 52);
    display.print(line);

    display.display();

    showProgressLeds(pct, 0, 200, 255);
    if (frame % 4 == 0) playTone(400 + p * 8, 8);
  }

  strip.fill(strip.Color(0, 255, 70));
  strip.show();
  delay(250);
  display.setTextWrap(true);
}

// ============================================================================
// SETUP & LOOP
// ============================================================================
void setup() {
  Serial.begin(115200);
  randomSeed(esp_random());
  loadTopScores();
  loadAlarmPrefs();
  loadNightstandPrefs();

  for (int i = 0; i < 4; i++) pinMode(btnPins[i], INPUT_PULLUP);
  pinMode(BUZZER_PIN, OUTPUT);

  strip.begin();
  strip.setBrightness(ledBrightness);
  strip.show();

  Wire.begin(I2C_SDA, I2C_SCL);
  probeRtc();
  if (rtcPresent) {
    readRtcToSystemTime();
  }

  if (!display.begin(SSD1306_SWITCHCAPVCC, 0x3C)) {
    while (true) {
      strip.fill(strip.Color(120, 0, 0)); strip.show(); delay(300);
      strip.clear(); strip.show(); delay(300);
    }
  }

  bool upHeldAtBoot = (digitalRead(btnPins[BTN_UP]) == LOW);
  if (upHeldAtBoot) {
    display.clearDisplay();
    display.setTextSize(1);
    display.setTextColor(SSD1306_WHITE);
    display.setCursor(10, 24);
    display.println(F("DRZ ^ PRO DIAG..."));
    display.display();

    unsigned long t0 = millis();
    bool stillUp = true;
    while (millis() - t0 < 700) {
      if (digitalRead(btnPins[BTN_UP]) != LOW) { stillUp = false; break; }
      delay(20);
    }
    if (stillUp) { initDiagMode(); return; }
  }

  bootSequence();

  syncTimeFromWifiToRtc(4500);

  const int bootNotes[] = {523, 659, 784, 1047};
  const int bootDurs[]  = {70, 70, 70, 140};
  playMelody(bootNotes, bootDurs, 4);
}

void loop() {
  updateButtons();

  if (diagMode) {
    updateDiagMode();
    delay(16);
    return;
  }

  if (!mpNetworkActive && (lastTimeSyncAttempt == 0 || millis() - lastTimeSyncAttempt > 3600000UL)) {
    syncTimeFromWifiToRtc(3500);
  }

  checkAlarmTrigger();
  updateJingle();

  if (appState == STATE_PLAYING || appState == STATE_MP_PLAYING || appState == STATE_UTIL_RUN) {
    if (btnState[BTN_LEFT] && btnState[BTN_RIGHT]) {
      if (exitHoldStart == 0) exitHoldStart = millis();
      else if (millis() - exitHoldStart > 1000) {
        if (appState == STATE_MP_PLAYING)    appState = STATE_MP_MENU;
        else if (appState == STATE_UTIL_RUN) {
          if (selectedUtil == 8) exitNightstandCleanup();
          appState = STATE_UTIL_MENU;
          melPlaying = false;
        }
        else                                 appState = STATE_MENU;
        stopJingle();
        playTone(350, 80);
        return;
      }
    } else {
      exitHoldStart = 0;
    }
  }

  switch (appState) {
    case STATE_MENU:
      drawMenu();
      break;
    case STATE_PLAYING:
      switch (selectedGame) {
        case 0: updateTetris(); break;
        case 1: updatePacman(); break;
        case 2: updateDino(); break;
        case 3: updateInvaders(); break;
        case 4: updateBreakout(); break;
        case 5: updateSnake(); break;
        case 6: updateMario(); break;
        case 7: updateCars(); break;
      }
      break;
    case STATE_GAMEOVER:
      drawGameOver();
      break;
    case STATE_MP_MENU:
      drawMpMenu();
      break;
    case STATE_MP_PAIRING:
      drawMpPairing();
      break;
    case STATE_MP_COUNTDOWN:
      drawMpCountdown();
      break;
    case STATE_MP_PLAYING:
      handleMultiplayerNetwork();
      switch (selectedMpGame) {
        case 0: updateMpPong(); break;
        case 1: updateMpTron(); break;
        case 2: updateMpTanks(); break;
      }
      break;
    case STATE_MP_GAMEOVER:
      drawMpGameOver();
      break;
    case STATE_UTIL_MENU:
      drawUtilMenu();
      break;
    case STATE_UTIL_RUN:
      updateUtilRun();
      break;
    default:
      break;
  }

  delay(16);
}
