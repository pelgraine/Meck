#pragma once
#include <stdint.h>

// What differs between the T-Deck Max and the T-Deck Pro 4G
#if defined(LilyGo_TDeck_Pro_Max)
  #define HW_ANTENNA_SWITCH 1      // internal or external LoRa antenna
#endif

void hwTouchBegin();
bool hwTouched(int16_t* x, int16_t* y);
void hwDisplayPins();              // before display.begin()
void hwAntenna(bool external);
void hwGpsOff();
void hwBatteryCutOff();            // full power off: call just before board.powerOff()
