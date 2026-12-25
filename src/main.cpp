#include <M5Cardputer.h>
#include <AudioOutput.h>
#include <ESP8266SAM.h>
#include <Preferences.h>
#include <vector>

// Bridge audio: invia il PCM di ESP8266SAM direttamente a M5.Speaker
// (compatibile con il codec ES8311 del Cardputer-ADV).
class AudioOutputM5Speaker : public AudioOutput {
 public:
  AudioOutputM5Speaker(m5::Speaker_Class* m5sound, uint8_t virtual_ch = 0)
      : _m5sound(m5sound), _virtual_ch(virtual_ch) {}

  virtual bool SetRate(int hz) override {
    _rate = (hz > 0) ? (uint32_t)hz : 22050;
    return true;
  }

  virtual bool SetBitsPerSample(int b) override {
    (void)b;
    return true;
  }

  virtual bool SetChannels(int c) override {
    (void)c;
    return true;
  }

  virtual bool begin() override {
    _buf_pos = 0;
    return true;
  }

  virtual bool ConsumeSample(int16_t sample[2]) override {
    if (_buf_pos >= BUF_LEN) {
      flushBuffer();
    }
    _buffers[_buf_idx][_buf_pos++] = sample[0];
    return true;
  }

  void flushBuffer() {
    if (_buf_pos > 0) {
      while (_m5sound->isPlaying(_virtual_ch) >= 2) {
        delay(1);
      }
      _m5sound->playRaw(_buffers[_buf_idx], _buf_pos, _rate, false, 1, _virtual_ch);
      _buf_idx = (_buf_idx + 1) % 3;
      _buf_pos = 0;
    }
  }

  void waitDone() {
    flushBuffer();
    while (_m5sound->isPlaying(_virtual_ch) > 0) {
      delay(1);
    }
  }

  virtual bool stop() override {
    waitDone();
    _m5sound->stop(_virtual_ch);
    return true;
  }

 private:
  m5::Speaker_Class* _m5sound;
  uint8_t _virtual_ch;
  uint32_t _rate = 22050;
  static constexpr size_t BUF_LEN = 512;
  int16_t _buffers[3][BUF_LEN];
  size_t _buf_pos = 0;
  uint8_t _buf_idx = 0;
};

struct VoicePreset {
  const char* name;
  uint8_t speed;
  uint8_t pitch;
  uint8_t mouth;
  uint8_t throat;
};

static const VoicePreset VOICES[] = {
    {"SAM",   72, 64, 128, 128},
    {"ROBOT", 92, 60, 190, 190},
    {"ELF",   72, 64, 110, 160},
    {"OLD",   82, 32, 145, 145},
    {"ET",   100, 64, 150, 200},
};
static constexpr size_t NUM_VOICES = sizeof(VOICES) / sizeof(VOICES[0]);

struct SpeedPreset {
  const char* label;
  uint8_t raw; // in SAM: valore piu' basso = parlato piu' veloce
};

static const SpeedPreset SPEED_PRESETS[] = {
    {"AUTO",        0},
    {"MOLTO LENTA", 115},
    {"LENTA",       95},
    {"CALMA",       82},
    {"NORMALE",     72},
    {"SVELTA",      60},
    {"VELOCE",      50},
    {"TURBO",       42},
};
static constexpr size_t NUM_SPEEDS = sizeof(SPEED_PRESETS) / sizeof(SPEED_PRESETS[0]);

struct TimeoutOption {
  const char* label;
  uint32_t ms; // 0 = mai
};

static const TimeoutOption SCREEN_TIMEOUTS[] = {
    {"MAI", 0},
    {"15s", 15000UL},
    {"30s", 30000UL},
    {"60s", 60000UL},
    {"2m",  120000UL},
    {"5m",  300000UL},
};
static constexpr size_t NUM_TIMEOUTS = sizeof(SCREEN_TIMEOUTS) / sizeof(SCREEN_TIMEOUTS[0]);

struct LedColor {
  const char* name;
  uint8_t r;
  uint8_t g;
  uint8_t b;
};

static const LedColor LED_IDLE_COLORS[] = {
    {"VERDE",    0, 40,  0},
    {"BLU",      0,  0, 45},
    {"CIANO",    0, 32, 36},
    {"GIALLO",  40, 35,  0},
    {"VIOLA",   32,  0, 45},
    {"ARANCIO", 45, 16,  0},
    {"ROSSO",   45,  0,  0},
    {"BIANCO",  30, 30, 30},
    {"SPENTO",   0,  0,  0},
};
static constexpr size_t NUM_LED_IDLE = sizeof(LED_IDLE_COLORS) / sizeof(LED_IDLE_COLORS[0]);

static const LedColor LED_SPEAK_COLORS[] = {
    {"ROSSO",   45,  0,  0},
    {"ARANCIO", 45, 16,  0},
    {"GIALLO",  40, 35,  0},
    {"VERDE",    0, 40,  0},
    {"CIANO",    0, 32, 36},
    {"BLU",      0,  0, 45},
    {"VIOLA",   32,  0, 45},
    {"BIANCO",  30, 30, 30},
};
static constexpr size_t NUM_LED_SPEAK = sizeof(LED_SPEAK_COLORS) / sizeof(LED_SPEAK_COLORS[0]);

enum MenuItem : int {
  MI_VOICE = 0,
  MI_SPEED,
  MI_VOLUME,
  MI_BRIGHT,
  MI_LANG,
  MI_TIMEOUT,
  MI_ROT,
  MI_LED_ON,
  MI_LED_IDLE,
  MI_LED_SPEAK,
  MI_TEST,
  MI_CLOSE,
  MI_COUNT
};

static constexpr uint8_t LED_PIN = 21; // RGB LED integrato su StampS3 / StampS3A
static constexpr int VISIBLE_MENU_ROWS = 8;
static constexpr size_t MAX_INPUT_LEN = 95; // 5 righe x 19 caratteri su 240x135
static constexpr uint16_t COLOR_HEADER = 0x096B;
static constexpr uint16_t COLOR_SELECT = 0x1B8F;

AudioOutputM5Speaker speakerOut(&M5Cardputer.Speaker, 0);
Preferences prefs;

String inputText = "";
String lastText = "ciao";
bool italianMode = true;
size_t voiceIdx = 0;
size_t speedIdx = 0;    // 0 = AUTO (usa velocita' del preset voce)
int volPct = 70;        // 10% - 100% a scatti di 10
int brightnessPct = 50; // 10% - 100% a scatti di 10
size_t timeoutIdx = 3;  // 60s di default
uint8_t displayRot = 0; // 0 = orizzontale su questa build Cardputer-ADV
bool ledEnabled = true;
size_t ledIdleIdx = 0;  // VERDE
size_t ledSpeakIdx = 0; // ROSSO

bool menuOpen = false;
int menuIdx = 0;
int menuScroll = 0;
bool screenOff = false;
unsigned long lastActivityMs = 0;
unsigned long ledPreviewUntilMs = 0;
int lastBatt = -2;
unsigned long lastBattCheckMs = 0;

bool prevOpt = false;
bool prevEsc = false;
bool prevUp = false;
bool prevDown = false;
bool prevLeft = false;
bool prevRight = false;
bool prevVolUp = false;
bool prevVolDown = false;
bool prevVoice = false;
bool prevRot = false;
bool prevDelFn = false;
bool prevDel = false;
bool prevTab = false;
bool prevEnter = false;
bool wakeKeyHeld = false;
bool syncAfterSpeak = false;

static uint8_t pctToRaw(int pct) {
  if (pct < 0) pct = 0;
  if (pct > 100) pct = 100;
  return (uint8_t)((pct * 255) / 100);
}

static void applyLedRaw(uint8_t r, uint8_t g, uint8_t b) {
  neopixelWrite(LED_PIN, r, g, b);
}

static void updateLed(bool speaking) {
  if (!ledEnabled || screenOff) {
    applyLedRaw(0, 0, 0);
    return;
  }
  if (speaking) {
    const LedColor& c = LED_SPEAK_COLORS[ledSpeakIdx];
    applyLedRaw(c.r, c.g, c.b);
  } else {
    const LedColor& c = LED_IDLE_COLORS[ledIdleIdx];
    applyLedRaw(c.r, c.g, c.b);
  }
}

static int readBatteryPct() {
  int batt = M5.Power.getBatteryLevel();
  if (batt > 100) batt = 100;
  if (batt < 0) return -1;
  return batt;
}

static void saveSettings() {
  if (prefs.begin("cardtts", false)) {
    prefs.putInt("voice", (int)voiceIdx);
    prefs.putInt("speed", (int)speedIdx);
    prefs.putInt("vol", volPct);
    prefs.putInt("bright", brightnessPct);
    prefs.putBool("it", italianMode);
    prefs.putInt("tout", (int)timeoutIdx);
    prefs.putInt("rot", (int)displayRot);
    prefs.putBool("ledon", ledEnabled);
    prefs.putInt("ledid", (int)ledIdleIdx);
    prefs.putInt("ledsp", (int)ledSpeakIdx);
    prefs.end();
  }
}

static bool loadSettings() {
  bool hasSavedRot = false;
  if (prefs.begin("cardtts", true)) {
    int v = prefs.getInt("voice", (int)voiceIdx);
    if (v >= 0 && v < (int)NUM_VOICES) voiceIdx = (size_t)v;

    int sp = prefs.getInt("speed", (int)speedIdx);
    if (sp >= 0 && sp < (int)NUM_SPEEDS) speedIdx = (size_t)sp;

    int vl = prefs.getInt("vol", volPct);
    if (vl >= 10 && vl <= 100) volPct = (vl / 10) * 10;

    int br = prefs.getInt("bright", brightnessPct);
    if (br >= 10 && br <= 100) brightnessPct = (br / 10) * 10;

    italianMode = prefs.getBool("it", italianMode);

    int t = prefs.getInt("tout", (int)timeoutIdx);
    if (t >= 0 && t < (int)NUM_TIMEOUTS) timeoutIdx = (size_t)t;

    int r = prefs.getInt("rot", -1);
    if (r >= 0 && r <= 3) {
      displayRot = (uint8_t)r;
      hasSavedRot = true;
    }

    ledEnabled = prefs.getBool("ledon", ledEnabled);

    int li = prefs.getInt("ledid", (int)ledIdleIdx);
    if (li >= 0 && li < (int)NUM_LED_IDLE) ledIdleIdx = (size_t)li;

    int ls = prefs.getInt("ledsp", (int)ledSpeakIdx);
    if (ls >= 0 && ls < (int)NUM_LED_SPEAK) ledSpeakIdx = (size_t)ls;

    prefs.end();
  }
  return hasSavedRot;
}

static bool isVowel(char c) {
  return c == 'A' || c == 'E' || c == 'I' || c == 'O' || c == 'U';
}

static bool isWordBreak(char c) {
  return c == '\0' || c == ' ' || c == '\t' || c == ',' || c == ';' ||
         c == ':' || c == '-' || c == '.' || c == '!' || c == '?';
}

static String toUpperClean(const String& raw) {
  String s;
  s.reserve(raw.length());
  for (size_t i = 0; i < raw.length(); ++i) {
    char c = raw[i];
    if (c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
    if (c == '!') c = '.';
    s += c;
  }
  s.trim();
  return s;
}

// Convertitore semplice italiano -> fonemi SAM
// Usa l'apostrofo dopo vocale a fine parola come accento (es. perche', citta', c'e').
static String italianToSamPhonemes(const String& raw) {
  String s;
  s.reserve(raw.length());
  for (size_t i = 0; i < raw.length(); ++i) {
    char c = raw[i];
    if (c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
    if (c == '\'') {
      char prev = (s.length() > 0) ? s[s.length() - 1] : '\0';
      char nxt = (i + 1 < raw.length()) ? raw[i + 1] : '\0';
      if (isVowel(prev) && isWordBreak(nxt)) {
        s += '^';
      }
      continue;
    }
    s += c;
  }

  String out;
  out.reserve(s.length() * 2 + 16);
  const size_t n = s.length();

  for (size_t i = 0; i < n && out.length() < 235; ++i) {
    char c = s[i];
    char next = (i + 1 < n) ? s[i + 1] : '\0';
    char next2 = (i + 2 < n) ? s[i + 2] : '\0';

    if (c == ' ' || c == '\t') {
      if (out.length() > 0 && out[out.length() - 1] != ' ') out += ' ';
      continue;
    }
    if (c == ',' || c == ';' || c == ':' || c == '-') {
      out += ", ";
      continue;
    }
    if (c == '.' || c == '!' || c == '?') {
      out += (c == '!') ? '.' : c;
      out += ' ';
      continue;
    }
    if (c >= '0' && c <= '9') {
      static const char* const DIGITS[10] = {
          "TSEHROH", "UWNOH", "DUWEH", "TREH", "KWAATROH",
          "CHIYNKWEH", "SEHIY", "SEHTEH", "OHTOH", "NOHVEH"};
      out += DIGITS[c - '0'];
      out += ' ';
      continue;
    }

    // Consonanti doppie (mantiene cc / gg dolci)
    if (c == next && !isVowel(c)) {
      if ((c == 'C' || c == 'G') && (next2 == 'E' || next2 == 'I')) {
        out += (c == 'C') ? "TCH" : "DJ";
        i++;
        if (next2 == 'I' && i + 2 < n && isVowel(s[i + 2])) i++;
        continue;
      }
      continue;
    }

    // Trigrammi / Digrammi
    if (c == 'S' && next == 'C') {
      if (next2 == 'H') {
        out += "SK";
        i += 2;
        continue;
      }
      if (next2 == 'E' || next2 == 'I') {
        out += "SH";
        i++;
        if (next2 == 'I' && i + 2 < n && isVowel(s[i + 2])) i++;
        continue;
      }
      out += "SK";
      i++;
      continue;
    }

    if (c == 'G' && next == 'L' && next2 == 'I') {
      out += "LIY";
      i += 2;
      if (i + 1 < n && s[i + 1] == '^') {
        out += '4';
        i++;
      }
      continue;
    }

    if (c == 'G' && next == 'N') {
      out += "NIY";
      if (next2 == 'I') {
        i += 2;
        if (i + 1 < n && s[i + 1] == '^') {
          out += '4';
          i++;
        }
      } else {
        i++;
      }
      continue;
    }

    if (c == 'C' && next == 'H') {
      out += 'K';
      i++;
      continue;
    }

    if (c == 'G' && next == 'H') {
      out += 'G';
      i++;
      continue;
    }

    if (c == 'Q' && next == 'U') {
      out += "KW";
      i++;
      continue;
    }

    // C e G dolci o dure
    if (c == 'C') {
      if (next == 'E' || next == 'I') {
        out += "CH";
        if (next == 'I' && isVowel(next2)) i++;
      } else {
        out += 'K';
      }
      continue;
    }

    if (c == 'G') {
      if (next == 'E' || next == 'I') {
        out += 'J';
        if (next == 'I' && isVowel(next2)) i++;
      } else {
        out += 'G';
      }
      continue;
    }

    // Singole lettere e vocali accentate (^ -> stress 4 in SAM)
    switch (c) {
      case 'A':
        out += "AA";
        if (next == '^') { out += '4'; i++; }
        break;
      case 'E':
        out += "EH";
        if (next == '^') { out += '4'; i++; }
        break;
      case 'I':
        out += "IY";
        if (next == '^') { out += '4'; i++; }
        break;
      case 'O':
        out += "OH";
        if (next == '^') { out += '4'; i++; }
        break;
      case 'U':
        if (next == '^') {
          out += "UW4";
          i++;
        } else if ((next == 'A' || next == 'E' || next == 'O') && !isWordBreak(next2)) {
          out += 'W';
        } else {
          out += "UW";
        }
        break;
      case '^': break;
      case 'H': break;
      case 'Q': out += 'K'; break;
      case 'X': out += "KS"; break;
      case 'Y': out += "IY"; break;
      case 'Z': out += "TS"; break;
      case 'B': case 'D': case 'F': case 'J': case 'K': case 'L':
      case 'M': case 'N': case 'P': case 'R': case 'S': case 'T':
      case 'V': case 'W':
        out += c;
        break;
      default:
        break;
    }
  }

  out.trim();
  return out;
}

static void drawHeader(bool speaking, int batt) {
  auto& d = M5Cardputer.Display;
  uint16_t bg = speaking ? TFT_MAROON : COLOR_HEADER;
  int h = menuOpen ? 19 : 22;
  int ty = menuOpen ? 6 : 7;

  d.fillRect(0, 0, 240, h, bg);
  d.setTextSize(1);
  d.setTextColor(TFT_WHITE, bg);
  d.setCursor(4, ty);

  if (menuOpen) {
    d.printf("OPZIONI %d/%d", menuIdx + 1, MI_COUNT);
    d.setCursor(speaking ? 204 : 198, ty);
    if (speaking) {
      d.print("PARLO");
    } else if (batt >= 0) {
      d.printf("B:%d%%", batt);
    } else {
      d.print("B:--");
    }
  } else {
    if (batt >= 0) {
      d.printf("%s | %s | V:%d%% | B:%d%%",
               italianMode ? "IT" : "EN",
               VOICES[voiceIdx].name,
               volPct,
               batt);
    } else {
      d.printf("%s | %s | V:%d%% | B:--",
               italianMode ? "IT" : "EN",
               VOICES[voiceIdx].name,
               volPct);
    }
    d.setCursor(speaking ? 204 : 198, ty);
    d.print(speaking ? "PARLO" : "PRONTO");
  }
}

static void drawMenu(bool speaking) {
  auto& d = M5Cardputer.Display;
  d.setTextWrap(false);
  d.fillScreen(TFT_BLACK);

  if (menuIdx < menuScroll) {
    menuScroll = menuIdx;
  } else if (menuIdx >= menuScroll + VISIBLE_MENU_ROWS) {
    menuScroll = menuIdx - VISIBLE_MENU_ROWS + 1;
  }

  int batt = readBatteryPct();
  lastBatt = batt;
  drawHeader(speaking, batt);

  static const char* const LABELS[MI_COUNT] = {
      "Voce",
      "Velocita",
      "Volume",
      "Luminosita",
      "Lingua",
      "Schermo",
      "Rotazione",
      "LED stato",
      "LED standby",
      "LED parla",
      "Test voce",
      "Chiudi menu",
  };

  d.setTextSize(1);
  for (int row = 0; row < VISIBLE_MENU_ROWS; ++row) {
    int i = menuScroll + row;
    if (i >= MI_COUNT) break;

    int y = 21 + row * 11;
    bool sel = (i == menuIdx);
    bool isLedSub = (i == MI_LED_IDLE || i == MI_LED_SPEAK);
    uint16_t bg = sel ? COLOR_SELECT : TFT_BLACK;
    d.fillRect(2, y, 232, 11, bg);

    uint16_t labelColor = sel ? TFT_WHITE : (isLedSub && !ledEnabled ? TFT_DARKGREY : TFT_LIGHTGREY);
    uint16_t valColor = sel ? TFT_YELLOW : (isLedSub && !ledEnabled ? TFT_DARKGREY : TFT_GREENYELLOW);

    d.setTextColor(labelColor, bg);
    d.setCursor(6, y + 2);
    d.print(sel ? "> " : "  ");
    d.print(LABELS[i]);

    String val = "";
    switch (i) {
      case MI_VOICE:
        val = String("< ") + VOICES[voiceIdx].name + " >";
        break;
      case MI_SPEED:
        val = String("< ") + SPEED_PRESETS[speedIdx].label + " >";
        break;
      case MI_VOLUME:
        val = "< " + String(volPct) + "% >";
        break;
      case MI_BRIGHT:
        val = "< " + String(brightnessPct) + "% >";
        break;
      case MI_LANG:
        val = String("< ") + (italianMode ? "IT" : "EN") + " >";
        break;
      case MI_TIMEOUT:
        val = String("< ") + SCREEN_TIMEOUTS[timeoutIdx].label + " >";
        break;
      case MI_ROT:
        val = "< " + String((int)displayRot) + " >";
        break;
      case MI_LED_ON:
        val = String("< ") + (ledEnabled ? "ON" : "OFF") + " >";
        break;
      case MI_LED_IDLE:
        val = String("< ") + LED_IDLE_COLORS[ledIdleIdx].name + " >";
        break;
      case MI_LED_SPEAK:
        val = String("< ") + LED_SPEAK_COLORS[ledSpeakIdx].name + " >";
        break;
      case MI_TEST:
        val = "[Ent / G0]";
        break;
      case MI_CLOSE:
        val = "[Opt / Esc]";
        break;
    }

    d.setTextColor(valColor, bg);
    d.setCursor(116, y + 2);
    d.print(val);
  }

  // Barra di scorrimento laterale
  int trackH = VISIBLE_MENU_ROWS * 11; // 88 px
  int maxScroll = MI_COUNT - VISIBLE_MENU_ROWS;
  if (maxScroll > 0) {
    d.fillRect(236, 21, 2, trackH, 0x2104);
    int thumbH = (trackH * VISIBLE_MENU_ROWS) / MI_COUNT;
    int thumbY = 21 + ((trackH - thumbH) * menuScroll) / maxScroll;
    d.fillRect(236, thumbY, 2, thumbH, TFT_CYAN);
  }

  d.drawFastHLine(0, 113, 240, TFT_DARKGREY);
  d.setTextColor(TFT_LIGHTGREY, TFT_BLACK);
  d.setCursor(4, 120);
  d.print("Su/Giu:; .  Mod:, /  Esci:Opt/Esc");
}

static void drawUI(bool speaking) {
  auto& d = M5Cardputer.Display;
  d.setTextWrap(false);
  d.fillScreen(TFT_BLACK);

  int batt = readBatteryPct();
  lastBatt = batt;
  drawHeader(speaking, batt);

  // Box testo (19 caratteri x 5 righe a textSize 2)
  d.drawRect(2, 24, 236, 86, speaking ? TFT_ORANGE : TFT_DARKGREY);
  d.setTextSize(2);
  d.setTextColor(TFT_GREENYELLOW, TFT_BLACK);

  String shown = (inputText.length() > 0) ? inputText : lastText;
  bool isPlaceholder = (inputText.length() == 0);
  if (isPlaceholder) {
    d.setTextColor(TFT_DARKGREY, TFT_BLACK);
  }

  constexpr size_t COLS = 19;
  String withCursor = isPlaceholder ? shown : (shown + "_");
  for (size_t row = 0; row < 5; ++row) {
    size_t start = row * COLS;
    if (start >= withCursor.length()) break;
    size_t end = start + COLS;
    if (end > withCursor.length()) end = withCursor.length();
    d.setCursor(6, 27 + (int)(row * 16));
    d.print(withCursor.substring(start, end));
  }

  // Footer compatto (max 38 caratteri per riga su 240px)
  d.setTextSize(1);
  d.setTextColor(TFT_LIGHTGREY, TFT_BLACK);
  d.setCursor(4, 113);
  d.print("Ent/G0:Parla  Opt:Menu  Tab:IT/EN");
  d.setCursor(4, 124);
  d.print("a'=accento  Fn+;/.:Vol  Fn+,:Voce");
}

static void drawCurrentView(bool speaking) {
  if (menuOpen) {
    drawMenu(speaking);
  } else {
    drawUI(speaking);
  }
}

static void wakeScreen() {
  if (!screenOff) return;
  screenOff = false;
  M5Cardputer.Display.wakeup();
  M5Cardputer.Display.setBrightness(pctToRaw(brightnessPct));
  lastActivityMs = millis();
  lastBatt = readBatteryPct();
  updateLed(false);
  drawCurrentView(false);
}

static void sleepScreen() {
  if (screenOff) return;
  screenOff = true;
  ledPreviewUntilMs = 0;
  M5Cardputer.Display.setBrightness(0);
  M5Cardputer.Display.sleep();
  updateLed(false);
}

static void speakText(const String& text) {
  if (text.length() == 0) return;

  String payload = italianMode ? italianToSamPhonemes(text) : toUpperClean(text);
  if (payload.length() == 0) return;

  if (screenOff) {
    wakeScreen();
  }
  ledPreviewUntilMs = 0;
  updateLed(true);
  drawCurrentView(true);

  M5Cardputer.Speaker.setVolume(pctToRaw(volPct));
  ESP8266SAM sam;
  const VoicePreset& vp = VOICES[voiceIdx];
  uint8_t effSpeed = (speedIdx == 0) ? vp.speed : SPEED_PRESETS[speedIdx].raw;
  sam.SetSpeed(effSpeed);
  sam.SetPitch(vp.pitch);
  sam.SetMouth(vp.mouth);
  sam.SetThroat(vp.throat);
  sam.SetPhonetic(italianMode);

  sam.Say(&speakerOut, payload.c_str());
  speakerOut.waitDone();

  M5Cardputer.update();
  lastActivityMs = millis();
  updateLed(false);
  drawCurrentView(false);
}

static void triggerSpeakFromInput() {
  if (inputText.length() > 0) {
    lastText = inputText;
    String toSay = inputText;
    inputText = "";
    speakText(toSay);
  } else if (lastText.length() > 0) {
    speakText(lastText);
  }
  syncAfterSpeak = true;
}

static void adjustMenuItem(int item, int delta) {
  bool changed = false;
  switch (item) {
    case MI_VOICE:
      voiceIdx = (size_t)(((int)voiceIdx + delta + (int)NUM_VOICES) % (int)NUM_VOICES);
      changed = true;
      break;
    case MI_SPEED:
      speedIdx = (size_t)(((int)speedIdx + delta + (int)NUM_SPEEDS) % (int)NUM_SPEEDS);
      changed = true;
      break;
    case MI_VOLUME: {
      int nextVol = volPct + delta * 10;
      if (nextVol < 10) nextVol = 10;
      if (nextVol > 100) nextVol = 100;
      if (nextVol != volPct) {
        volPct = nextVol;
        M5Cardputer.Speaker.setVolume(pctToRaw(volPct));
        changed = true;
      }
      break;
    }
    case MI_BRIGHT: {
      int nextBr = brightnessPct + delta * 10;
      if (nextBr < 10) nextBr = 10;
      if (nextBr > 100) nextBr = 100;
      if (nextBr != brightnessPct) {
        brightnessPct = nextBr;
        M5Cardputer.Display.setBrightness(pctToRaw(brightnessPct));
        changed = true;
      }
      break;
    }
    case MI_LANG:
      italianMode = !italianMode;
      changed = true;
      break;
    case MI_TIMEOUT:
      timeoutIdx = (size_t)(((int)timeoutIdx + delta + (int)NUM_TIMEOUTS) % (int)NUM_TIMEOUTS);
      changed = true;
      break;
    case MI_ROT:
      displayRot = (uint8_t)(((int)displayRot + delta + 4) & 3);
      M5Cardputer.Display.setRotation(displayRot);
      changed = true;
      break;
    case MI_LED_ON:
      ledEnabled = !ledEnabled;
      ledPreviewUntilMs = 0;
      updateLed(false);
      changed = true;
      break;
    case MI_LED_IDLE:
      ledIdleIdx = (size_t)(((int)ledIdleIdx + delta + (int)NUM_LED_IDLE) % (int)NUM_LED_IDLE);
      ledPreviewUntilMs = 0;
      updateLed(false);
      changed = true;
      break;
    case MI_LED_SPEAK:
      ledSpeakIdx = (size_t)(((int)ledSpeakIdx + delta + (int)NUM_LED_SPEAK) % (int)NUM_LED_SPEAK);
      if (ledEnabled && !screenOff) {
        const LedColor& c = LED_SPEAK_COLORS[ledSpeakIdx];
        applyLedRaw(c.r, c.g, c.b);
        ledPreviewUntilMs = millis() + 800UL;
      }
      changed = true;
      break;
    default:
      break;
  }

  if (changed) {
    saveSettings();
    drawMenu(false);
  }
}

static void closeMenu() {
  menuOpen = false;
  ledPreviewUntilMs = 0;
  updateLed(false);
  drawUI(false);
}

static void activateMenuItem(int item) {
  if (item == MI_TEST) {
    String sample = (lastText.length() > 0) ? lastText : String("ciao");
    speakText(sample);
    syncAfterSpeak = true;
  } else if (item == MI_CLOSE) {
    closeMenu();
  } else {
    adjustMenuItem(item, +1);
  }
}

// Controlla un tasto tramite key list fisica, status.word e codici USB HID
static bool hasKeyIn(const std::vector<char>& word,
                     const std::vector<uint8_t>& hid,
                     char c1, char c2,
                     uint8_t hid1, uint8_t hid2 = 0) {
  if (M5Cardputer.Keyboard.isKeyPressed(c1) ||
      M5Cardputer.Keyboard.isKeyPressed(c2)) {
    return true;
  }
  for (auto c : word) {
    if (c == c1 || c == c2) return true;
  }
  for (auto hk : hid) {
    if (hk == hid1 || (hid2 != 0 && hk == hid2)) return true;
  }
  return false;
}

static bool hasHidKey(const std::vector<uint8_t>& hid, uint8_t code) {
  for (auto hk : hid) {
    if (hk == code) return true;
  }
  return false;
}

static bool hasChar(const std::vector<char>& word, char ch) {
  for (auto c : word) {
    if (c == ch) return true;
  }
  return false;
}

void setup() {
  auto cfg = M5.config();
  M5Cardputer.begin(cfg, true);

  bool hasSavedRot = loadSettings();
  M5Cardputer.Display.setRotation(displayRot);
  if (!hasSavedRot && M5Cardputer.Display.width() < M5Cardputer.Display.height()) {
    displayRot = (displayRot + 1) & 3;
    M5Cardputer.Display.setRotation(displayRot);
  }
  M5Cardputer.Display.setTextWrap(false);
  M5Cardputer.Display.setBrightness(pctToRaw(brightnessPct));

  M5Cardputer.Speaker.begin();
  M5Cardputer.Speaker.setVolume(pctToRaw(volPct));

  updateLed(false);
  drawUI(false);
  lastActivityMs = millis();
  lastBattCheckMs = lastActivityMs;
}

void loop() {
  M5Cardputer.update();
  unsigned long now = millis();

  // Fine anteprima colore LED "parla"
  if (ledPreviewUntilMs != 0 && (long)(now - ledPreviewUntilMs) >= 0) {
    ledPreviewUntilMs = 0;
    updateLed(false);
  }

  // Risincronizza lo stato dei tasti dopo la lettura vocale
  if (syncAfterSpeak) {
    auto st = M5Cardputer.Keyboard.keysState();
    bool isDel = st.del || hasHidKey(st.hid_keys, 0x2A) || hasHidKey(st.hid_keys, 0x4C) ||
                 hasChar(st.word, '\b') || hasChar(st.word, 0x7F);
    prevOpt = st.opt;
    prevEsc = hasHidKey(st.hid_keys, 0x29) || hasChar(st.word, '`') || hasChar(st.word, '~');
    prevUp = hasKeyIn(st.word, st.hid_keys, ';', ':', 0x33, 0x52);
    prevDown = hasKeyIn(st.word, st.hid_keys, '.', '>', 0x37, 0x51);
    prevLeft = hasKeyIn(st.word, st.hid_keys, ',', '<', 0x36, 0x50);
    prevRight = hasKeyIn(st.word, st.hid_keys, '/', '?', 0x38, 0x4F);
    prevVolUp = st.fn && prevUp;
    prevVolDown = st.fn && prevDown;
    prevVoice = st.fn && prevLeft;
    prevRot = st.fn && hasKeyIn(st.word, st.hid_keys, 'r', 'R', 0x15, 0x00);
    prevDelFn = st.fn && isDel;
    prevDel = !st.fn && isDel;
    prevTab = !st.fn && st.tab;
    prevEnter = !st.fn && st.enter;
    syncAfterSpeak = false;
    delay(10);
    return;
  }

  // Pulsante hardware G0 (BTN 0 in alto a destra sullo StampS3A)
  if (M5Cardputer.BtnA.wasPressed()) {
    if (screenOff) {
      wakeScreen();
      if (lastText.length() > 0) {
        speakText(lastText);
      }
      syncAfterSpeak = true;
      return;
    }
    lastActivityMs = now;
    if (menuOpen) {
      activateMenuItem(menuIdx);
    } else {
      triggerSpeakFromInput();
    }
    return;
  }

  if (M5Cardputer.Keyboard.isChange()) {
    auto status = M5Cardputer.Keyboard.keysState();

    bool isDel = status.del || hasHidKey(status.hid_keys, 0x2A) ||
                 hasHidKey(status.hid_keys, 0x4C) ||
                 hasChar(status.word, '\b') || hasChar(status.word, 0x7F);

    bool curOpt = status.opt;
    bool curEsc = hasHidKey(status.hid_keys, 0x29) ||
                  hasChar(status.word, '`') || hasChar(status.word, '~');
    bool curUp = hasKeyIn(status.word, status.hid_keys, ';', ':', 0x33, 0x52);
    bool curDown = hasKeyIn(status.word, status.hid_keys, '.', '>', 0x37, 0x51);
    bool curLeft = hasKeyIn(status.word, status.hid_keys, ',', '<', 0x36, 0x50);
    bool curRight = hasKeyIn(status.word, status.hid_keys, '/', '?', 0x38, 0x4F);

    bool curDelFn = status.fn && isDel;
    bool curVolUp = status.fn && curUp;
    bool curVolDown = status.fn && curDown;
    bool curVoice = status.fn && curLeft;
    bool curRot = status.fn && hasKeyIn(status.word, status.hid_keys, 'r', 'R', 0x15, 0x00);

    bool curDel = !status.fn && isDel;
    bool curTab = !status.fn && status.tab;
    bool curEnter = !status.fn && status.enter;
    bool anyPressed = M5Cardputer.Keyboard.isPressed();

    // Ignora il rilascio del tasto usato per riaccendere lo schermo
    if (wakeKeyHeld) {
      if (!anyPressed) wakeKeyHeld = false;
      prevOpt = curOpt;
      prevEsc = curEsc;
      prevUp = curUp;
      prevDown = curDown;
      prevLeft = curLeft;
      prevRight = curRight;
      prevVolUp = curVolUp;
      prevVolDown = curVolDown;
      prevVoice = curVoice;
      prevRot = curRot;
      prevDelFn = curDelFn;
      prevDel = curDel;
      prevTab = curTab;
      prevEnter = curEnter;
      delay(10);
      return;
    }

    // Se lo schermo e' spento: OK ripete l'ultima frase, qualunque altro tasto riaccende soltanto
    if (screenOff) {
      bool wakeWithEnter = (curEnter && !prevEnter);
      prevOpt = curOpt;
      prevEsc = curEsc;
      prevUp = curUp;
      prevDown = curDown;
      prevLeft = curLeft;
      prevRight = curRight;
      prevVolUp = curVolUp;
      prevVolDown = curVolDown;
      prevVoice = curVoice;
      prevRot = curRot;
      prevDelFn = curDelFn;
      prevDel = curDel;
      prevTab = curTab;
      prevEnter = curEnter;

      if (wakeWithEnter) {
        wakeScreen();
        if (lastText.length() > 0) {
          speakText(lastText);
        }
        syncAfterSpeak = true;
        return;
      }
      if (anyPressed) {
        wakeScreen();
        wakeKeyHeld = true;
        return;
      }
      delay(10);
      return;
    }

    if (anyPressed) {
      lastActivityMs = now;
    }

    bool cleanOptEdge = curOpt && !prevOpt && !status.fn && !status.ctrl &&
                        !status.alt && status.word.empty();

    bool needRedraw = false;
    bool shouldSpeak = false;
    bool shouldActivateMenu = false;

    if (menuOpen) {
      if (cleanOptEdge || (curEsc && !prevEsc)) {
        closeMenu();
        prevOpt = curOpt;
        prevEsc = curEsc;
        prevUp = curUp;
        prevDown = curDown;
        prevLeft = curLeft;
        prevRight = curRight;
        prevVolUp = curVolUp;
        prevVolDown = curVolDown;
        prevVoice = curVoice;
        prevRot = curRot;
        prevDelFn = curDelFn;
        prevDel = curDel;
        prevTab = curTab;
        prevEnter = curEnter;
        delay(10);
        return;
      } else if (curUp && !prevUp) {
        menuIdx = (menuIdx + MI_COUNT - 1) % MI_COUNT;
        needRedraw = true;
      } else if (curDown && !prevDown) {
        menuIdx = (menuIdx + 1) % MI_COUNT;
        needRedraw = true;
      } else if (curLeft && !prevLeft) {
        adjustMenuItem(menuIdx, -1);
      } else if (curRight && !prevRight) {
        adjustMenuItem(menuIdx, +1);
      } else if (curEnter && !prevEnter) {
        shouldActivateMenu = true;
      }
    } else {
      if (cleanOptEdge) {
        menuOpen = true;
        needRedraw = true;
      } else if (status.fn) {
        if (curDelFn && !prevDelFn) {
          inputText = "";
          needRedraw = true;
        }
        if (curVolUp && !prevVolUp && volPct < 100) {
          volPct += 10;
          M5Cardputer.Speaker.setVolume(pctToRaw(volPct));
          saveSettings();
          needRedraw = true;
        }
        if (curVolDown && !prevVolDown && volPct > 10) {
          volPct -= 10;
          M5Cardputer.Speaker.setVolume(pctToRaw(volPct));
          saveSettings();
          needRedraw = true;
        }
        if (curVoice && !prevVoice) {
          voiceIdx = (voiceIdx + 1) % NUM_VOICES;
          saveSettings();
          needRedraw = true;
        }
        if (curRot && !prevRot) {
          displayRot = (displayRot + 1) & 3;
          M5Cardputer.Display.setRotation(displayRot);
          saveSettings();
          needRedraw = true;
        }
      } else {
        if (curTab && !prevTab) {
          italianMode = !italianMode;
          saveSettings();
          needRedraw = true;
        }
        if (curDel && !prevDel && inputText.length() > 0) {
          inputText.remove(inputText.length() - 1);
          needRedraw = true;
        }
        for (auto c : status.word) {
          if (c >= 32 && c <= 126 && inputText.length() < MAX_INPUT_LEN) {
            inputText += c;
            needRedraw = true;
          }
        }
        if (curEnter && !prevEnter) {
          shouldSpeak = true;
        }
      }
    }

    prevOpt = curOpt;
    prevEsc = curEsc;
    prevUp = curUp;
    prevDown = curDown;
    prevLeft = curLeft;
    prevRight = curRight;
    prevVolUp = curVolUp;
    prevVolDown = curVolDown;
    prevVoice = curVoice;
    prevRot = curRot;
    prevDelFn = curDelFn;
    prevDel = curDel;
    prevTab = curTab;
    prevEnter = curEnter;

    if (shouldActivateMenu) {
      activateMenuItem(menuIdx);
      return;
    }

    if (shouldSpeak) {
      triggerSpeakFromInput();
      return;
    }

    if (needRedraw) {
      drawCurrentView(false);
    }
  }

  // Cooldown spegnimento schermo (spegne anche il LED)
  uint32_t toutMs = SCREEN_TIMEOUTS[timeoutIdx].ms;
  if (!screenOff && toutMs > 0 && (now - lastActivityMs >= toutMs)) {
    sleepScreen();
  }

  // Aggiorna la % batteria nella barra superiore ogni 15s (solo a schermo acceso)
  if (!screenOff && (now - lastBattCheckMs >= 15000UL)) {
    lastBattCheckMs = now;
    int batt = readBatteryPct();
    if (batt != lastBatt) {
      lastBatt = batt;
      drawHeader(false, batt);
    }
  }

  delay(10);
}
