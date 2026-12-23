#pragma once
#include <stdint.h>

// Internal storage, and a copy of the repeater's files on the SD card
namespace storage {
  struct Config { uint8_t external_antenna, modem_off; };   // things simple_repeater has no setting for
  extern Config config;

  bool begin();              // opens internal storage, formatting it if it can't be read
  void beginCard();          // looks for a card. Puts the files back if internal storage has no identity
  void loadConfig();
  bool saveConfig();         // true only if it reads back the same
  void backup(bool now);     // copies to the card if anything changed. Not now: looks every 30 seconds
  const char* cardText();    // for the screen
  bool restored();           // files came back from the card at this start
}
