#include <Arduino.h>
#include "target.h"
#include "board_hw.h"
#include "meck_tailscale.h"

int  mtsHwRead(void)                     { return Serial.available() ? Serial.read() : -1; }
void mtsHwWrite(const char* s, size_t n) { Serial.write((const uint8_t*)s, n); }

#if defined(LilyGo_TDeck_Pro_Max)
// ---------------------------------------------------------------------------
// T-Deck Max: most of these are on the XL9555 expander
// ---------------------------------------------------------------------------
#include "HynTouch.h"
#include "HynTouchBoard.h"

// Touch reset is on the XL9555, as in the companion's main.cpp
static bool touchWrite(uint32_t id, bool value, void*) {
  if (!XL9555_GPIO_IS((int)id)) return false;
  board.xl9555_digitalWrite(XL9555_GPIO_TO_PIN(id), value);
  return true;
}
static bool touchRead(uint32_t id, int* out, void*) {
  if (!out || !XL9555_GPIO_IS((int)id)) return false;
  *out = board.xl9555_digitalRead(XL9555_GPIO_TO_PIN(id)) ? 1 : 0;
  return true;
}

void hwTouchBegin() {
  board.touchReset();
  hyn_touch_set_virtual_gpio_callbacks(touchWrite, touchRead, nullptr);
  HynTouchConfig touch = hyn_touch_default_config();
  hyn_touch_init_with_config(&touch);
}
bool hwTouched(int16_t* x, int16_t* y) { return hyn_touch_get_point(x, y, 1) > 0; }
void hwDisplayPins() {}

void hwAntenna(bool external) {
  if (external) board.loraAntennaExternal();
  else          board.loraAntennaInternal();
}
void hwGpsOff() { board.gpsPowerOff(); }

void hwBatteryCutOff() {
  Wire.beginTransmission(I2C_ADDR_SY6970);
  Wire.write(0x09);
  Wire.endTransmission(false);
  if (Wire.requestFrom((uint8_t)I2C_ADDR_SY6970, (uint8_t)1) != 1) return;
  uint8_t reg09 = Wire.read();
  Wire.beginTransmission(I2C_ADDR_SY6970);
  Wire.write(0x09);
  Wire.write(reg09 | 0x20);   // BATFET_DIS
  Wire.endTransmission();
}

void mtsHwModemPower(bool on) { board.xl9555_digitalWrite(XL_PIN_6609_EN, on); }
void mtsHwModemKey(bool on)   { board.xl9555_digitalWrite(XL_PIN_PWRKEY_EN, on); }

#else
// ---------------------------------------------------------------------------
// T-Deck Pro 4G: direct pins. Sequences as in Meck's main.cpp, UITask::shutdown()
// and ModemManager. NOT TESTED on a T-Deck Pro.
// ---------------------------------------------------------------------------
#include "TouchInput.h"
static TouchInput touch(&Wire);

void hwTouchBegin() { touch.begin(CST328_PIN_INT); }
bool hwTouched(int16_t* x, int16_t* y) { return touch.getPoint(*x, *y); }

void hwDisplayPins() {
  pinMode(PIN_DISPLAY_RST, OUTPUT);
  digitalWrite(PIN_DISPLAY_RST, HIGH);
  pinMode(CST328_PIN_RST, OUTPUT);
  digitalWrite(CST328_PIN_RST, HIGH);
  delay(20);
  digitalWrite(CST328_PIN_RST, LOW);
  delay(80);
  digitalWrite(CST328_PIN_RST, HIGH);
  delay(20);
}

void hwAntenna(bool) {}
void hwGpsOff() { digitalWrite(PIN_GPS_EN, !GPS_EN_ACTIVE); }

void hwBatteryCutOff() {
  Wire.beginTransmission(I2C_ADDR_BQ25896);
  Wire.write(0x09);
  Wire.endTransmission(false);
  if (Wire.requestFrom((uint8_t)I2C_ADDR_BQ25896, (uint8_t)1) != 1) return;
  uint8_t reg09 = Wire.read();
  Wire.beginTransmission(I2C_ADDR_BQ25896);
  Wire.write(0x09);
  Wire.write(reg09 | 0x08);   // BATFET_DLY first
  Wire.endTransmission();
  Wire.beginTransmission(I2C_ADDR_BQ25896);
  Wire.write(0x09);
  Wire.write(reg09 | 0x28);   // then BATFET_DIS, which must be the last write
  Wire.endTransmission();
}

void mtsHwModemPower(bool on) {
  pinMode(MODEM_POWER_EN, OUTPUT);
  digitalWrite(MODEM_POWER_EN, on);
  if (!on) return;
  delay(500);
  pinMode(MODEM_RST, OUTPUT);
  digitalWrite(MODEM_RST, LOW);
  delay(200);
  digitalWrite(MODEM_RST, HIGH);
}
void mtsHwModemKey(bool on) {
  pinMode(MODEM_PWRKEY, OUTPUT);
  digitalWrite(MODEM_PWRKEY, on);
}
#endif
