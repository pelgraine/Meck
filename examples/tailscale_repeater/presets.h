#pragma once
#include <stdint.h>

// Meck's radio presets (companion_radio/ui-new/RadioPresets.h). They are read
// through here because that file comes with the companion's own NodePrefs.
struct RepeaterPreset {
  const char* name;
  float freq, bw;
  uint8_t sf, cr, tx_power, path_hash_size;
};
int presetCount();
RepeaterPreset presetAt(int i);
