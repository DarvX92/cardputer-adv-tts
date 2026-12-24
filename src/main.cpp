#include <M5Cardputer.h>
#include <AudioOutput.h>
#include <ESP8266SAM.h>

// Custom audio output bridge: routes ESP8266SAM PCM straight to M5.Speaker
// (works on both classic Cardputer and Cardputer-ADV ES8311 codec).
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

static constexpr size_t MAX_INPUT_LEN = 95; // 5 lines x 19 chars on 240x135 display
static constexpr uint16_t COLOR_HEADER = 0x096B;

AudioOutputM5Speaker speakerOut(&M5Cardputer.Speaker, 0);

String inputText = "";
String lastText = "ciao";
bool italianMode = true;
size_t voiceIdx = 0;
uint8_t volume = 180;

static bool isVowel(char c) {
  return c == 'A' || c == 'E' || c == 'I' || c == 'O' || c == 'U';
}

static bool isWordBreak(char c) {
  return c == '\0' || c == ' ' || c == ',' || c == '.' || c == '!' || c == '?';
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

// Simple rule-based converter from Italian text to SAM phoneme codes
static String italianToSamPhonemes(const String& raw) {
  String s;
  s.reserve(raw.length());
  for (size_t i = 0; i < raw.length(); ++i) {
    char c = raw[i];
    if (c == '\'') continue; // merge elisions (c'e -> ce, l'amico -> lamico)
    if (c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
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

    // Collapse double consonants, keeping soft cc / gg
    if (c == next && !isVowel(c)) {
      if ((c == 'C' || c == 'G') && (next2 == 'E' || next2 == 'I')) {
        out += (c == 'C') ? "TCH" : "DJ";
        i++; // skip second c/g
        if (next2 == 'I' && i + 2 < n && isVowel(s[i + 2])) i++;
        continue;
      }
      continue;
    }

    // Trigraphs / Digraphs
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
      continue;
    }

    if (c == 'G' && next == 'N') {
      out += "NIY";
      if (next2 == 'I') i += 2;
      else i++;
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

    // Soft vs hard C and G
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

    // Single letters
    switch (c) {
      case 'A': out += "AA"; break;
      case 'E': out += "EH"; break;
      case 'I': out += "IY"; break;
      case 'O': out += "OH"; break;
      case 'U':
        if ((next == 'A' || next == 'E' || next == 'O') && !isWordBreak(next2)) {
          out += 'W';
        } else {
          out += "UW";
        }
        break;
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

static void drawUI(bool speaking) {
  auto& d = M5Cardputer.Display;
  d.fillScreen(TFT_BLACK);

  // Header
  d.fillRect(0, 0, 240, 22, speaking ? TFT_MAROON : COLOR_HEADER);
  d.setTextSize(1);
  d.setTextColor(TFT_WHITE, speaking ? TFT_MAROON : COLOR_HEADER);
  d.setCursor(6, 7);
  d.printf("%s | %s | V:%d%%",
           italianMode ? "IT" : "EN",
           VOICES[voiceIdx].name,
           (int)((volume * 100) / 255));
  d.setCursor(192, 7);
  d.print(speaking ? "PARLO" : "PRONTO");

  // Input box (19 chars x 5 lines at textSize 2)
  d.drawRect(2, 25, 236, 84, speaking ? TFT_ORANGE : TFT_DARKGREY);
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
    d.setCursor(6, 28 + (int)(row * 16));
    d.print(withCursor.substring(start, end));
  }

  // Footer hints
  d.setTextSize(1);
  d.setTextColor(TFT_LIGHTGREY, TFT_BLACK);
  d.setCursor(4, 113);
  d.print("Enter:Parla Tab:IT/EN Fn+Del:Pulisci");
  d.setCursor(4, 124);
  d.print("Fn+;/ . :Vol  Fn+,:Voce  (vuoto=rip)");
}

static void speakText(const String& text) {
  if (text.length() == 0) return;

  String payload = italianMode ? italianToSamPhonemes(text) : toUpperClean(text);
  if (payload.length() == 0) return;

  drawUI(true);

  M5Cardputer.Speaker.setVolume(volume);
  ESP8266SAM sam;
  const VoicePreset& vp = VOICES[voiceIdx];
  sam.SetSpeed(vp.speed);
  sam.SetPitch(vp.pitch);
  sam.SetMouth(vp.mouth);
  sam.SetThroat(vp.throat);
  sam.SetPhonetic(italianMode);

  sam.Say(&speakerOut, payload.c_str());
  speakerOut.waitDone();

  drawUI(false);
}

void setup() {
  auto cfg = M5.config();
  M5Cardputer.begin(cfg, true);
  M5Cardputer.Display.setRotation(1);
  M5Cardputer.Speaker.begin();
  M5Cardputer.Speaker.setVolume(volume);
  drawUI(false);
}

void loop() {
  M5Cardputer.update();

  if (M5Cardputer.Keyboard.isChange() && M5Cardputer.Keyboard.isPressed()) {
    auto status = M5Cardputer.Keyboard.keysState();
    bool needRedraw = false;

    if (status.fn) {
      if (status.del) {
        inputText = "";
        needRedraw = true;
      }
      for (auto c : status.word) {
        if (c == ';') {
          volume = (volume <= 235) ? (uint8_t)(volume + 20) : 255;
          M5Cardputer.Speaker.setVolume(volume);
          needRedraw = true;
        } else if (c == '.') {
          volume = (volume >= 40) ? (uint8_t)(volume - 20) : 20;
          M5Cardputer.Speaker.setVolume(volume);
          needRedraw = true;
        } else if (c == ',') {
          voiceIdx = (voiceIdx + 1) % NUM_VOICES;
          needRedraw = true;
        }
      }
    } else {
      if (status.tab) {
        italianMode = !italianMode;
        needRedraw = true;
      }
      if (status.del && inputText.length() > 0) {
        inputText.remove(inputText.length() - 1);
        needRedraw = true;
      }
      for (auto c : status.word) {
        if (c >= 32 && c <= 126 && inputText.length() < MAX_INPUT_LEN) {
          inputText += c;
          needRedraw = true;
        }
      }
      if (status.enter) {
        if (inputText.length() > 0) {
          lastText = inputText;
          String toSay = inputText;
          inputText = "";
          speakText(toSay);
          return;
        } else if (lastText.length() > 0) {
          speakText(lastText);
          return;
        }
      }
    }

    if (needRedraw) {
      drawUI(false);
    }
  }

  delay(10);
}
