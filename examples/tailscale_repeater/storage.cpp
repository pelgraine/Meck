#include <Arduino.h>
#include <SPIFFS.h>
#include <SD.h>
#include "target.h"
#include "storage.h"

extern SPIClass displaySpi;

namespace storage {

Config config = { 0, 0 };

static const char CONFIG_FILE[] = "/repeater_cfg";
static const char IDENTITY_FILE[] = "/identity/" REPEATER_IDENTITY ".id";
static const char FOLDER[] = "/meck-repeater";       // on the card. A Meck companion uses /meshcore
static const struct { const char* file; const char* name; } FILES[] = {
  { IDENTITY_FILE, "identity.id" },
  { "/com_prefs",  "settings.bin" },
  { CONFIG_FILE,   "device.bin" },
  { "/regions2",   "regions.bin" },
  { "/s_contacts", "admins.bin" },
};
static const int COUNT = sizeof(FILES) / sizeof(FILES[0]);

static bool card, cardFailed, cameBack, keepCard;   // keepCard: putting files back failed, so the copy stays as it is
static uint32_t copied = 0;

static String onCard(int i) { return String(FOLDER) + "/" + FILES[i].name; }

bool begin() {
  return SPIFFS.begin(false) || SPIFFS.begin(true);
}

static uint32_t hashFile(fs::FS& fs, const char* path, uint32_t h, bool* there = nullptr) {
  File f = fs.exists(path) ? fs.open(path, "r") : File();
  if (there) *there = (bool)f;
  h = (h ^ (f ? 1 : 0)) * 16777619u;
  uint8_t b[128];
  while (f) {
    int n = f.read(b, sizeof(b));
    if (n <= 0) break;
    for (int i = 0; i < n; i++) h = (h ^ b[i]) * 16777619u;
  }
  if (f) f.close();
  return h;
}

static bool sameFile(fs::FS& a, const char* pa, fs::FS& b, const char* pb) {
  bool ta, tb;
  uint32_t ha = hashFile(a, pa, 2166136261u, &ta), hb = hashFile(b, pb, 2166136261u, &tb);
  return ta && tb && ha == hb;
}

// Copies to a temporary name, checks it, then gives it its real name
static bool copy(fs::FS& from, const char* src, fs::FS& to, const char* dst) {
  File in = from.open(src, "r");
  if (!in) return false;
  String tmp = String(dst) + ".t";
  File out = to.open(tmp.c_str(), "w", true);
  if (!out) { in.close(); return false; }
  uint8_t b[128];
  bool ok = true;
  for (int n; ok && (n = in.read(b, sizeof(b))) > 0;) ok = out.write(b, n) == (size_t)n;
  in.close();
  out.close();
  ok = ok && sameFile(from, src, to, tmp.c_str());
  if (ok) {
    if (to.exists(dst)) to.remove(dst);
    ok = to.rename(tmp.c_str(), dst);
  }
  if (!ok) to.remove(tmp.c_str());
  return ok;
}

void beginCard() {
  // The screen, the radio and the card share their wires: only one may be selected
  pinMode(SDCARD_CS, OUTPUT);
  digitalWrite(SDCARD_CS, HIGH);
  digitalWrite(PIN_DISPLAY_CS, HIGH);
  digitalWrite(P_LORA_NSS, HIGH);
  delay(100);
  for (int i = 0; i < 3 && !card; i++) {
    if (i) { digitalWrite(SDCARD_CS, HIGH); delay(250); }
    card = SD.begin(SDCARD_CS, displaySpi, 4000000);
  }
  if (!card) return;

  if (!SPIFFS.exists(IDENTITY_FILE) && SD.exists(onCard(0).c_str())) {
    bool ok = true;
    // The identity last: it is what says the files are all back
    for (int i = COUNT - 1; i >= 0; i--) {
      if (SD.exists(onCard(i).c_str())) ok = copy(SD, onCard(i).c_str(), SPIFFS, FILES[i].file) && ok;
      if (!ok) break;
    }
    cameBack = ok;
    keepCard = !ok;
  }
  digitalWrite(SDCARD_CS, HIGH);
}

void loadConfig() {
  File f = SPIFFS.exists(CONFIG_FILE) ? SPIFFS.open(CONFIG_FILE, "r") : File();
  uint8_t b[4];
  if (f && f.read(b, 4) == 4 && b[0] == 'R' && b[1] == 1) {
    config.external_antenna = b[2] == 1;
    config.modem_off = b[3] == 1;
  }
  if (f) f.close();
}

bool saveConfig() {
  uint8_t b[4] = { 'R', 1, config.external_antenna, config.modem_off }, r[4] = { 0 };
  File f = SPIFFS.open(CONFIG_FILE, "w", true);
  if (!f) return false;
  f.write(b, 4);
  f.close();
  f = SPIFFS.open(CONFIG_FILE, "r");
  bool ok = f && f.read(r, 4) == 4 && memcmp(b, r, 4) == 0;
  if (f) f.close();
  return ok;
}

void backup(bool now) {
  static unsigned long looked = 0;
  if (!card || keepCard || (!now && millis() - looked < 30000)) return;
  looked = millis();
  // Nothing to keep until the repeater has been set up
  if (!SPIFFS.exists("/com_prefs")) return;

  uint32_t h = 2166136261u;
  for (int i = 0; i < COUNT; i++) h = hashFile(SPIFFS, FILES[i].file, h);
  if (h == copied) return;

  bool ok = SD.exists(FOLDER) || SD.mkdir(FOLDER);
  for (int i = 0; ok && i < COUNT; i++) {
    if (!SPIFFS.exists(FILES[i].file)) continue;
    String to = onCard(i);
    if (!sameFile(SPIFFS, FILES[i].file, SD, to.c_str())) ok = copy(SPIFFS, FILES[i].file, SD, to.c_str());
  }
  digitalWrite(SDCARD_CS, HIGH);
  cardFailed = !ok;
  if (ok) copied = h;
}

const char* cardText() {
  return !card ? "No card" : keepCard ? "RESTORE FAILED" : cardFailed ? "BACKUP FAILED" : copied ? "Backed up" : "Card ready";
}
bool restored() { return cameBack; }

}
