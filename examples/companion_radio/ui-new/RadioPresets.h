#pragma once

#include <string.h>
#include "../NodePrefs.h"

// ---------------------------------------------------------------------------
// Radio presets — shared between SettingsScreen (UI) and MyMesh (Serial CLI)
//
// Names, order, radio settings and path hash sizes are MeshCore's community
// list, as served at https://api.meshcore.nz/api/v1/config
// ("suggested_radio_settings", read 16 Dec 2026). That list has no TX power:
// Meck uses 22 dBm, the most the radio can do, and 10 dBm for the 433 MHz
// presets, where the European limit is 10 mW ERP. The European 868 presets are
// all in 869.4-869.65 MHz, where it is 500 mW ERP with a 10% duty cycle.
// ---------------------------------------------------------------------------

struct RadioPreset {
  const char* name;
  float freq;
  float bw;
  uint8_t sf;
  uint8_t cr;
  uint8_t tx_power;
  uint8_t path_hash_size;   // bytes per hop (1-3); 0 = not listed, leave the device's setting alone
};

static const RadioPreset RADIO_PRESETS[] = {
  { "Australia",                 915.800f, 250.0f, 10, 5, 22, 2 },
  { "Australia (Narrow)",        916.575f,  62.5f,  7, 7, 22, 2 },
  { "Australia (Mid)",           915.075f, 125.0f,  9, 5, 22, 2 },
  { "Australia: SA, WA",         923.125f,  62.5f,  8, 8, 22, 2 },
  { "Australia: QLD",            923.125f,  62.5f,  8, 5, 22, 2 },
  { "Brazil",                    923.125f,  62.5f,  8, 8, 22, 0 },
  { "Canada",                    910.525f,  62.5f,  7, 5, 22, 3 },
  { "Costa Rica",                910.525f, 125.0f, 11, 5, 22, 0 },
  { "EU/UK (Narrow)",            869.618f,  62.5f,  8, 8, 22, 0 },
  { "EU/UK (Deprecated)",        869.525f, 250.0f, 11, 5, 22, 0 },
  { "Czech Republic (Narrow)",   869.432f,  62.5f,  7, 5, 22, 2 },
  { "EU 433MHz (Long Range)",    433.650f, 250.0f, 11, 5, 10, 0 },
  { "EU 433MHz (Narrow)",        433.650f,  62.5f,  8, 8, 10, 0 },
  { "Hungary",                   869.618f,  62.5f,  7, 5, 22, 2 },
  { "Netherlands",               869.618f,  62.5f,  7, 5, 22, 0 },
  { "Netherlands (Limburg)",     869.618f,  62.5f,  8, 8, 22, 2 },
  { "New Zealand (Narrow)",      917.375f,  62.5f,  7, 5, 22, 2 },
  { "New Zealand (Gisborne)",    917.375f, 250.0f, 11, 5, 22, 1 },
  { "Portugal 433",              433.375f,  62.5f,  9, 6, 10, 2 },
  { "Portugal 868",              869.618f,  62.5f,  7, 6, 22, 2 },
  { "Slovakia",                  869.618f,  62.5f,  7, 5, 22, 2 },
  { "Switzerland",               869.618f,  62.5f,  8, 8, 22, 0 },
  { "Thailand",                  921.000f,  62.5f,  7, 5, 22, 0 },
  { "USA",                       910.525f,  62.5f,  7, 5, 22, 0 },
  { "USA - Southern California", 927.875f,  62.5f,  7, 5, 22, 3 },
  { "Vietnam (Narrow)",          920.250f,  62.5f,  8, 5, 22, 0 },
  { "Vietnam (Deprecated)",      920.250f, 250.0f, 11, 5, 22, 0 },
};
#define NUM_RADIO_PRESETS (sizeof(RADIO_PRESETS) / sizeof(RADIO_PRESETS[0]))

// Copies a preset into the device's settings and remembers its name. The
// caller saves them and applies them to the radio.
static inline void setPrefsFromPreset(NodePrefs& prefs, const RadioPreset& p) {
  prefs.freq = p.freq;
  prefs.bw = p.bw;
  prefs.sf = p.sf;
  prefs.cr = p.cr;
  prefs.tx_power_dbm = p.tx_power;
  if (p.path_hash_size > 0) prefs.path_hash_mode = p.path_hash_size - 1;   // stored as 0-2
  strncpy(prefs.radio_preset, p.name, sizeof(prefs.radio_preset) - 1);
  prefs.radio_preset[sizeof(prefs.radio_preset) - 1] = '\0';
}

// Index of the preset last picked on this device, or -1 if none was, or if its
// name is no longer in the list. The radio settings may have changed since, so
// the caller checks that they still match.
static inline int pickedPresetIndex(const NodePrefs& prefs) {
  if (prefs.radio_preset[0] == '\0') return -1;
  for (int i = 0; i < (int)NUM_RADIO_PRESETS; i++) {
    if (strcmp(RADIO_PRESETS[i].name, prefs.radio_preset) == 0) return i;
  }
  return -1;
}