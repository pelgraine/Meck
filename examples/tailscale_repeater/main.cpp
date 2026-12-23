// A MeshCore repeater on the T-Deck Max or T-Deck Pro 4G that can be managed from
// anywhere over Tailscale, on the board's own 4G. The repeater itself is simple_repeater's MyMesh.
#include <Arduino.h>
#include <Mesh.h>
#include <SPIFFS.h>
#include "MyMesh.h"
#include "RepeaterUI.h"
#include "board_hw.h"
#include "meck_tailscale.h"
#include "presets.h"
#include "storage.h"

StdRNG fast_rng;
SimpleMeshTables tables;
MyMesh the_mesh(board, radio_driver, *new ArduinoMillis(), fast_rng, rtc_clock, tables);
static RepeaterUI ui;

static char knownPassword[sizeof(NodePrefs::password)];
static bool advertSent, clockGood;
static unsigned long rebootAt;

void setup() {
  Serial.begin(115200);
  delay(100);
  board.begin();

  hwTouchBegin();
  hwDisplayPins();
  display.begin();
  ui.message("Starting");
  if (!radio_init()) {
    ui.message("The LoRa radio did not start");
    for (;;) delay(1000);
  }
  fast_rng.begin(radio_get_rng_seed());

  // This repeater has its own identity file, so a Meck companion's stays as it was
  if (!SPIFFS.begin(false)) ui.message("Preparing storage", "The first time, this can take 2 minutes.");
  bool stored = storage::begin();
  if (!stored) ui.message("Internal storage did not open", "Settings will not be kept.");
  storage::beginCard();
  storage::loadConfig();
  hwAntenna(storage::config.external_antenna);
  IdentityStore store(SPIFFS, "/identity");
  if (!store.load(REPEATER_IDENTITY, the_mesh.self_id)) {
    int tries = 0;
    do {
      the_mesh.self_id = radio_new_identity();
    } while ((the_mesh.self_id.pub_key[0] == 0x00 || the_mesh.self_id.pub_key[0] == 0xFF) && ++tries < 10);  // reserved
    store.save(REPEATER_IDENTITY, the_mesh.self_id);
  }
  Serial.print("Repeater ID: ");
  mesh::Utils::printHex(Serial, the_mesh.self_id.pub_key, PUB_KEY_SIZE);
  Serial.println();

  // Radio noise for the admin page's login cookies, by way of a key that is thrown away
  uint8_t noise[PRV_KEY_SIZE];
  mesh::LocalIdentity spare = radio_new_identity();
  mtsAdminSeed(noise, spare.writeTo(noise, sizeof(noise)));

  sensors.begin();
  // sensors.begin() opens the GPS on Serial1, which is the modem's serial port here.
  // The GPS goes back to Serial2, as in the companion's main.cpp.
  Serial1.end();
  Serial2.end();
  Serial2.begin(GPS_BAUDRATE, SERIAL_8N1, GPS_RX_PIN, GPS_TX_PIN);
  bool first = !SPIFFS.exists("/com_prefs");
  the_mesh.begin(&SPIFFS);
  if (first) {
    the_mesh.getNodePrefs()->advert_interval = 0;
    the_mesh.updateAdvertTimer();
    for (int i = 0; i < presetCount(); i++) {
      if (strcmp(presetAt(i).name, DEFAULT_PRESET) == 0) applyPreset(i);
    }
  }
  if (!the_mesh.getNodePrefs()->gps_enabled) hwGpsOff();
  strlcpy(knownPassword, the_mesh.getNodePrefs()->password, sizeof(knownPassword));

  ui.begin();
  mtsEnable(!storage::config.modem_off);
  mtsStart();
  if (storage::restored()) mtsNote("Settings and identity came back from the SD card");
}

static void run(uint32_t timestamp, char* command, char* reply) {
  reply[0] = 0;
  if (memcmp(command, "reboot", 6) == 0) {     // answered first, then done
    strcpy(reply, "OK - restarting");
    rebootAt = millis() + 2000;
  } else {
    the_mesh.handleCommand(timestamp, command, reply);
    bool saves = memcmp(command, "set ", 4) == 0 || memcmp(command, "password ", 9) == 0;
    if (saves && (memcmp(reply, "OK", 2) == 0 || memcmp(reply, "password now", 12) == 0) && !the_mesh.savedOk()) strcpy(reply, "NOT SAVED: internal storage could not be written");
  }
}

bool mtsLine(char* line) {
  char reply[512];
  run(0, line, reply);
  if (reply[0] && (line[0] || memcmp(reply, "OK", 2) == 0)) { Serial.print("  -> "); Serial.println(reply); }
  return true;
}

static bool samePassword(const char* a, const char* b) {
  char x[sizeof(NodePrefs::password)] = {0}, y[sizeof(NodePrefs::password)] = {0};
  strlcpy(x, a, sizeof(x));
  strlcpy(y, b, sizeof(y));
  uint8_t diff = strlen(a) != strlen(b);
  for (size_t i = 0; i < sizeof(x); i++) diff |= x[i] ^ y[i];
  return diff == 0;
}

static void answerPage() {
  mts_ask_t kind;
  char *in, *out;
  size_t len;
  if (!mtsAsked(&kind, &in, &out, &len)) return;
  const char* password = the_mesh.getNodePrefs()->password;
  if (kind == MTS_ASK_LOGIN) {
    strcpy(out, password[0] == 0 ? "unset" : samePassword(in, password) ? "yes" : "no");
  } else if (kind == MTS_ASK_STATUS) {
    if (the_mesh.writeStatus(out, len) == 0) out[0] = 0;
  } else if (strstr(in, "get prv.key")) {
    strcpy(out, "The private key is only shown over USB");
  } else {
    // A time of 0 would mean "typed over USB", which allows more
    run(max((uint32_t)1, rtc_clock.getCurrentTime()), in, out);
  }
  mtsAnswered();
}

static void keepClock() {
  // However the clock was changed, the neighbours' "heard ago" should not jump with it
  static uint32_t lastTime = 0;
  static unsigned long lastAt = 0;
  if (millis() - lastAt >= 1000) {
    uint32_t t = rtc_clock.getCurrentTime();
    int32_t jump = (int32_t)(t - lastTime) - (int32_t)((millis() - lastAt) / 1000);
    if (lastTime && (jump > 5 || jump < -5)) the_mesh.clockMoved(jump);
    lastTime = t;
    lastAt = millis();
  }

  uint32_t now = mtsNewTime();
  if (now == 0) return;
  int32_t off = (int32_t)(now - rtc_clock.getCurrentTime());
  if (off > 2 || off < -2) rtc_clock.setCurrentTime(now);
  clockGood = true;
}

void loop() {
  mtsSerial();
  answerPage();
  the_mesh.loop();
  sensors.loop();
  rtc_clock.tick();
  keepClock();
  storage::backup(false);
  ui.loop();

  static unsigned long batteryAt = 0;
  if (batteryAt == 0 || millis() - batteryAt >= 5000) {
    batteryAt = millis();
    mtsSetBattery(board.getBattMilliVolts(), board.getAvgCurrent());
  }

  const char* password = the_mesh.getNodePrefs()->password;
  if (strcmp(password, knownPassword) != 0) {
    strlcpy(knownPassword, password, sizeof(knownPassword));
    mtsLogout();
  }

  // The first advert waits until the repeater is set up and has the right time,
  // or 3 minutes if there is no internet
  if (!advertSent && password[0] && (clockGood || millis() > 180000)) {
    advertSent = true;
    the_mesh.sendSelfAdvertisement(16000);
  }

  if (rebootAt && (long)(millis() - rebootAt) >= 0) board.reboot();
  delay(1);
}
