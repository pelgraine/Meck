#include <Arduino.h>
#include "../companion_radio/ui-new/RadioPresets.h"
#include "presets.h"

int presetCount() { return NUM_RADIO_PRESETS; }
RepeaterPreset presetAt(int i) {
  const RadioPreset& p = RADIO_PRESETS[i];
  return { p.name, p.freq, p.bw, p.sf, p.cr, p.tx_power, p.path_hash_size };
}
