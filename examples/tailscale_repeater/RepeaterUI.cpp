#include "RepeaterUI.h"
#include "target.h"
#include "meck_tailscale.h"
#include "presets.h"
#include "storage.h"
#include "board_hw.h"

// The keyboard driver prints every key to the serial monitor. This device's admin
// password is typed here, so in this build those lines go nowhere.
namespace {
struct NoSerial {
  template <class... A> void printf(A...) {}
  void println(const char*) {}
} noSerial;
}
#pragma push_macro("Serial")
#undef Serial
#define Serial noSerial
#include "TCA8418Keyboard.h"
#pragma pop_macro("Serial")

extern MyMesh the_mesh;
static TCA8418Keyboard keyboard(I2C_ADDR_KEYBOARD, &Wire);


static const int X = 6, LINE = 15, ROW = 34, TOP = 40, SROW = 25, STOP = 26, BUTTON_Y = 284;
static const int PRESETS_SHOWN = 7;
enum { S_NAME, S_PASSWORD, S_PRESET,
#ifdef HW_ANTENNA_SWITCH
       S_ANTENNA,
#endif
       S_REPEAT, S_4G, S_ADVERT, S_HIBERNATE, S_POWEROFF, S_BACK, S_COUNT };

void applyPreset(int i) {
  RepeaterPreset p = presetAt(i);
  NodePrefs* n = the_mesh.getNodePrefs();
  n->freq = p.freq; n->bw = p.bw; n->sf = p.sf; n->cr = p.cr; n->tx_power_dbm = p.tx_power;
  if (p.path_hash_size > 0) n->path_hash_mode = p.path_hash_size - 1;
  radio_set_params(n->freq, n->bw, n->sf, n->cr);
  radio_set_tx_power(n->tx_power_dbm);
}

int RepeaterUI::matchingPreset() const {
  const NodePrefs* n = the_mesh.getNodePrefs();
  for (int i = 0; i < presetCount(); i++) {
    RepeaterPreset p = presetAt(i);
    if (fabsf(p.freq - n->freq) < 0.0005f && fabsf(p.bw - n->bw) < 0.01f && p.sf == n->sf && p.cr == n->cr) return i;
  }
  return -1;
}

// The screen takes over half a second to change. The repeater keeps running meanwhile.
static void whileScreenBusy(const void*) { the_mesh.loop(); delay(1); }

void RepeaterUI::begin() {
  keyboard.begin();
  display.setBusyCallback(whileScreenBusy);
  _say[0] = 0;
  if (the_mesh.getNodePrefs()->password[0] == 0) open(SETTINGS, S_NAME);
}

static int wrap(int y, const char* s, bool show);

void RepeaterUI::message(const char* text, const char* more) {
  display.setFontStyle(1);
  display.startFrame();
  display.drawTextRawStyled(X, 140, text, display.rawFgColor());
  wrap(162, more, true);
  display.endFrame();
}

void RepeaterUI::open(Screen s, int sel) {
  _screen = s;
  _sel = sel;
  _armed = -1;
  _text[0] = 0;
  dirty();
}

// ---------------------------------------------------------------------------
static const char NOT_SAVED[] = "NOT SAVED: internal storage could not be written";

static void saveBy(const char* command, const char* value, char* say, size_t len) {
  char cmd[64], reply[160];
  snprintf(cmd, sizeof(cmd), "%s%s", command, value);
  reply[0] = 0;
  the_mesh.handleCommand(0, cmd, reply);
  if (memcmp(reply, "Err", 3) == 0) strlcpy(say, "That has a character that can't be used", len);
  else strlcpy(say, the_mesh.savedOk() ? "Saved" : NOT_SAVED, len);
  storage::backup(true);
}

void RepeaterUI::keepConfig() {
  strlcpy(_say, storage::saveConfig() ? "Saved" : NOT_SAVED, sizeof(_say));
  storage::backup(true);
}

// True the second time in a row that this row is chosen
bool RepeaterUI::confirmed(int row, const char* ask) {
  dirty();
  if (_armed == row) { _armed = -1; return true; }
  _armed = row;
  strlcpy(_say, ask, sizeof(_say));
  return false;
}

// As in Meck's UITask::shutdown(). Hibernate: deep sleep until RST.
// Full: the charger chip also cuts the battery off, until USB-C is plugged in.
void RepeaterUI::turnOff(bool full) {
  message(full ? "Powering off..." : "Hibernating...");
  storage::backup(true);
  mtsEnable(false);
  for (int i = 0; i < 200 && !mtsIsOff(); i++) { the_mesh.loop(); delay(50); }   // up to 10 s, to leave Tailscale and 4G tidily
  mtsHwModemKey(false);
  mtsHwModemPower(false);
  hwGpsOff();
  message(full ? "Powered off" : "Hibernating", full ? "Plug in USB-C to turn it on." : "Press RST to wake it.");
  radio_driver.powerOff();
  if (full) hwBatteryCutOff();
  board.powerOff();
}

void RepeaterUI::choose() {
  NodePrefs* n = the_mesh.getNodePrefs();
  switch (_screen) {
    case SETTINGS:
      if (_armed != _sel) _armed = -1;
      _say[0] = 0;
      switch (_sel) {
        case S_NAME:     open(EDIT_NAME); strlcpy(_text, n->node_name, sizeof(_text)); break;
        case S_PASSWORD: open(EDIT_PASSWORD); break;
        case S_PRESET:   open(PRESETS, max(0, matchingPreset())); break;
#ifdef HW_ANTENNA_SWITCH
        case S_ANTENNA:
          if (!storage::config.external_antenna
              && !confirmed(S_ANTENNA, "Attach the external antenna first, then choose this again.")) break;
          storage::config.external_antenna ^= 1;
          hwAntenna(storage::config.external_antenna);
          keepConfig();
          dirty();
          break;
#endif
        case S_4G:
          if (!storage::config.modem_off
              && !confirmed(S_4G, "This stops the admin page too. Choose this again to turn it off.")) break;
          storage::config.modem_off ^= 1;
          mtsEnable(!storage::config.modem_off);
          keepConfig();
          dirty();
          break;
        case S_HIBERNATE: if (confirmed(S_HIBERNATE, "RST wakes it. Choose this again to hibernate.")) turnOff(false); break;
        case S_POWEROFF:  if (confirmed(S_POWEROFF, "USB-C turns it on. Choose this again to power off.")) turnOff(true); break;
        case S_REPEAT:   saveBy("set repeat ", n->disable_fwd ? "on" : "off", _say, sizeof(_say)); dirty(); break;
        case S_ADVERT:   the_mesh.sendSelfAdvertisement(500); strcpy(_say, "Advert sent"); dirty(); break;
        case S_BACK:     open(HOME); break;
      }
      break;
    case EDIT_NAME:
      if (_text[0] == 0) break;
      saveBy("set name ", _text, _say, sizeof(_say));
      open(SETTINGS, S_PASSWORD);
      break;
    case EDIT_PASSWORD:
      if (_text[0] == 0) break;
      saveBy("password ", _text, _say, sizeof(_say));
      memset(_text, 0, sizeof(_text));
      open(SETTINGS, S_PRESET);
      break;
    case PRESETS:
      applyPreset(_sel);
      the_mesh.savePrefs();
      strlcpy(_say, the_mesh.savedOk() ? "Saved" : NOT_SAVED, sizeof(_say));
      storage::backup(true);
      open(SETTINGS, S_PRESET + 1);
      break;
    default: break;
  }
}

void RepeaterUI::key(char c) {
  if (_screen == EDIT_NAME || _screen == EDIT_PASSWORD) {
    size_t n = strlen(_text), most = _screen == EDIT_NAME ? sizeof(NodePrefs::node_name) - 1 : sizeof(NodePrefs::password) - 1;
    if (c == '\b' && keyboard.wasShiftConsumed()) { memset(_text, 0, sizeof(_text)); open(SETTINGS, _screen == EDIT_NAME ? S_NAME : S_PASSWORD); return; }
    if (c == '\b') { if (n) _text[n - 1] = 0; }
    else if (c == '\r') { choose(); return; }
    else if (c >= ' ' && c < 127 && n < most) { _text[n] = c; _text[n + 1] = 0; }
    else return;
    dirty();
    return;
  }
  c = tolower(c);
  if (_screen == HOME) {
    if (c == 's' || c == '\r') { _say[0] = 0; open(SETTINGS); }
    return;
  }
  if (c != '\r' && _armed >= 0) { _armed = -1; _say[0] = 0; }
  int count = _screen == SETTINGS ? S_COUNT : presetCount();
  if (c == 'w') { _sel = (_sel + count - 1) % count; dirty(); }
  else if (c == 's') { _sel = (_sel + 1) % count; dirty(); }
  else if (c == '\r') choose();
  else if (c == 'q' || c == '\b') { if (_screen == PRESETS) open(SETTINGS, S_PRESET); else open(HOME); }
}

static int firstShown(int sel) { return constrain(sel - PRESETS_SHOWN / 2, 0, presetCount() - PRESETS_SHOWN); }

void RepeaterUI::tap(int x, int y) {
  if (_screen == HOME) {
    if (y >= BUTTON_Y - 4) { _say[0] = 0; open(SETTINGS); }
  } else if (_screen == SETTINGS || _screen == PRESETS) {
    int top = _screen == SETTINGS ? STOP : TOP, row = (y - top) / (_screen == SETTINGS ? SROW : ROW);
    if (y < top || row >= (_screen == SETTINGS ? (int)S_COUNT : PRESETS_SHOWN)) return;
    _sel = _screen == SETTINGS ? row : firstShown(_sel) + row;
    choose();
  }
}

// ---------------------------------------------------------------------------
static int wrap(int y, const char* s, bool show) {
  char line[64];
  while (*s) {
    int n = 0, space = 0;
    while (s[n] && n < (int)sizeof(line) - 1) {
      line[n] = s[n];
      line[n + 1] = 0;
      if (n > 0 && display.measureTextRawStyled(line) > 240 - 2 * X) break;
      if (s[n] == ' ') space = n;
      n++;
    }
    if (s[n] && space) n = space;
    line[n] = 0;
    if (show) display.drawTextRawStyled(X, y, line, display.rawFgColor());
    s += n;
    while (*s == ' ') s++;
    y += LINE;
  }
  return y;
}

// One line, cut short with dots if it is too wide
static void fitted(int x, int y, const char* s, int width) {
  char t[48];
  strlcpy(t, s, sizeof(t));
  size_t n = strlen(t);
  while (n > 3 && display.measureTextRawStyled(t) > width) strcpy(t + --n - 2, "..");
  display.drawTextRawStyled(x, y, t, display.rawFgColor());
}

static void box(int y, int h, bool selected) {
  display.drawRoundRectShadedRaw(X, y, 240 - 2 * X, h, 6, selected ? 3 : 1, 0, display.rawFgColor());
}

void RepeaterUI::drawHeader() {
  const uint16_t fg = display.rawFgColor();
  char t[24];
  snprintf(t, sizeof(t), "%d%%", board.getBatteryPercent());
  int right = 240 - X - display.measureTextRawStyled(t);
  display.drawTextRawStyled(right, 6, t, fg);
  uint32_t now = rtc_clock.getCurrentTime();
  int zone;
  bool local = mtsTimeZone(&zone);
  if (local) now += zone * 60;
  snprintf(t, sizeof(t), "%02lu:%02lu%s", (unsigned long)(now / 3600 % 24), (unsigned long)(now / 60 % 60), local ? "" : " UTC");
  right -= 10 + display.measureTextRawStyled(t);
  display.drawTextRawStyled(right, 6, t, fg);
  fitted(X, 6, the_mesh.getNodeName(), right - X - 8);
}

void RepeaterUI::drawHome() {
  static mts_status_t st;
  mtsStatus(&st);
  const uint16_t fg = display.rawFgColor();
  NodePrefs* n = the_mesh.getNodePrefs();
  drawHeader();

  int y = 28;
  if (n->password[0] == 0) y = wrap(y, "Set the admin password in Settings. Nobody can log in until then.", true);
  y = wrap(y, st.address[0] ? "With Tailscale on, open:" : st.heading, true);
  if (st.address[0]) {
    display.drawTextRawBody(X, y + 15, st.address, fg);
    y += 23;
  }
  if (st.link[0]) y = wrap(y, st.link, true);
  y += 4;

  char v[48];
  auto row = [&](const char* name, const char* value) {
    display.drawTextRawStyled(X, y, name, fg);
    fitted(88, y, value, 240 - 88 - X);
    y += LINE;
  };
  row("Repeating", n->disable_fwd ? "OFF" : "On");
  snprintf(v, sizeof(v), "%.3f SF%d BW%g", n->freq, n->sf, n->bw);
  row("Radio", v);
  snprintf(v, sizeof(v), "%lu heard, %lu sent", (unsigned long)radio_driver.getPacketsRecv(), (unsigned long)radio_driver.getPacketsSent());
  row("Packets", v);
  snprintf(v, sizeof(v), "%d", the_mesh.neighbourCount());
  row("Neighbours", v);
  row("SD card", storage::cardText());
  // The other figures are on the admin page. That leaves room for the messages.
  const char* sent = "";
  for (int i = 0; i < MTS_ROWS; i++) {
    const char* name = st.row[i].name;
    if (strcmp(name, "Drops") == 0 || strcmp(name, "Page loads") == 0) continue;
    if (strcmp(name, "Sent") == 0) { sent = st.row[i].value; continue; }
    if (strcmp(name, "Received") == 0) {
      snprintf(v, sizeof(v), "%s out, %s in", sent, st.row[i].value);
      row("Data", v);
    } else {
      row(name, st.row[i].value);
    }
  }
  y += 4;

  // As many of the latest messages as fit above the button
  int first = st.notes, room = BUTTON_Y - 4 - y;
  while (first > 0) {
    int h = wrap(0, st.note[first - 1], false);
    if (h > room) break;
    room -= h;
    first--;
  }
  for (int i = first; i < st.notes; i++) y = wrap(y, st.note[i], true);

  box(BUTTON_Y, 30, true);
  display.drawTextRawStyled((240 - display.measureTextRawStyled("Settings")) / 2, BUTTON_Y + 9, "Settings", fg);
}

void RepeaterUI::drawSettings() {
  const uint16_t fg = display.rawFgColor();
  NodePrefs* n = the_mesh.getNodePrefs();
  drawHeader();
  int p = matchingPreset();
  static const char* const name[S_COUNT] = { "Name", "Admin password", "Radio",
#ifdef HW_ANTENNA_SWITCH
                                             "Antenna",
#endif
                                             "Repeating", "4G",
                                             "Send an advert", "Hibernate", "Power off", "Back" };
  const char* value[S_COUNT] = { n->node_name, n->password[0] ? "Set" : "NOT SET", p < 0 ? "custom" : presetAt(p).name,
#ifdef HW_ANTENNA_SWITCH
                                 storage::config.external_antenna ? "External" : "Internal",
#endif
                                 n->disable_fwd ? "OFF" : "On", storage::config.modem_off ? "OFF" : "On", "", "", "", "" };
  for (int i = 0; i < S_COUNT; i++) {
    int y = STOP + i * SROW;
    box(y, SROW - 2, i == _sel);
    display.drawTextRawStyled(X + 8, y + 6, name[i], fg);
    int x = X + 8 + display.measureTextRawStyled(name[i]) + 10;
    int w = min(display.measureTextRawStyled(value[i]), (int16_t)(240 - X - 8 - x));
    if (value[i][0]) fitted(240 - X - 8 - w, y + 6, value[i], w);
  }
  int y = STOP + S_COUNT * SROW + 3;
  if (_say[0]) y = wrap(y, _say, true);
  else if (n->password[0] == 0) wrap(y, "To start, give it a name and an admin password.", true);
}

void RepeaterUI::drawEdit() {
  const uint16_t fg = display.rawFgColor();
  bool name = _screen == EDIT_NAME;
  drawHeader();
  int y = wrap(TOP, name ? "Name, up to 31 characters" : "New admin password, up to 15 characters", true) + 6;
  box(y, 34, true);
  char t[40];
  snprintf(t, sizeof(t), "%s_", _text);
  const char* s = t;     // the end is what is being typed
  while (display.measureTextRawBody(s) > 240 - 2 * X - 16) s++;
  display.drawTextRawBody(X + 8, y + 23, s, fg);
  y = wrap(y + 46, "Enter: save", true);
  wrap(y, "Shift + Backspace: leave it as it was", true);
}

void RepeaterUI::drawPresets() {
  const uint16_t fg = display.rawFgColor();
  drawHeader();
  int first = firstShown(_sel);
  for (int i = 0; i < PRESETS_SHOWN; i++) {
    int y = TOP + i * ROW;
    RepeaterPreset p = presetAt(first + i);
    char t[32];
    snprintf(t, sizeof(t), "%.3f", p.freq);
    int w = display.measureTextRawStyled(t);
    box(y, ROW - 4, first + i == _sel);
    display.drawTextRawStyled(240 - X - 8 - w, y + 9, t, fg);
    fitted(X + 8, y + 9, p.name, 240 - 2 * X - 24 - w);
  }
  wrap(TOP + PRESETS_SHOWN * ROW + 4, "W and S: move. Enter: choose. Q: back", true);
}

void RepeaterUI::draw() {
  display.startFrame();
  switch (_screen) {
    case HOME:     drawHome(); break;
    case SETTINGS: drawSettings(); break;
    case PRESETS:  drawPresets(); break;
    default:       drawEdit(); break;
  }
  display.endFrame();
}

void RepeaterUI::loop() {
  for (int i = 0; i < 10; i++) {
    char c = keyboard.readKey();
    if (c) key(c);
  }

  if (millis() - _touchAt >= 30) {
    _touchAt = millis();
    int16_t x, y;
    if (hwTouched(&x, &y)) {
      if (!_touching && millis() - _lifted > 150) { _touching = true; tap(x, y); }
      if (_touching) _lifted = millis();
    } else if (_touching && millis() - _lifted > 150) {
      _touching = false;
    }
  }

  if (mtsChanged() && _screen == HOME) _dirty = true;
  if (_screen == HOME && millis() - _drawnAt >= 60000) _dirty = true;
  // While typing, wait for a short pause: the screen is slow
  bool typing = _screen == EDIT_NAME || _screen == EDIT_PASSWORD;
  if (_dirty && (!typing || millis() - _changedAt >= 200)) {
    _dirty = false;
    draw();
    _drawnAt = millis();
  }
}
