#pragma once

#ifndef LORAGOTCHI_WATER_EDITION
#define LORAGOTCHI_WATER_EDITION 0
#endif

#ifndef LORAGOTCHI_AIR_EDITION
#define LORAGOTCHI_AIR_EDITION 0
#endif

// Meck Land build (meck_max_ble_land): LoRagotchi-DX's Land edition plus
// Meck's own Sunflower (555), Cactus (556) and Pet Rock (557).
#ifndef LORAGOTCHI_LAND_EDITION
#define LORAGOTCHI_LAND_EDITION 0
#endif
#if (LORAGOTCHI_AIR_EDITION + LORAGOTCHI_WATER_EDITION + LORAGOTCHI_LAND_EDITION) > 1
#error Select one habitat edition
#endif
#define LORAGOTCHI_SPECIES_EDITION (LORAGOTCHI_WATER_EDITION || LORAGOTCHI_AIR_EDITION || LORAGOTCHI_LAND_EDITION)

// Product source candidate, separate from MeshCore FIRMWARE_VERSION.
// No GitHub release or hardware acceptance is implied.
#ifndef LORAGOTCHI_PRODUCT_VERSION
#define LORAGOTCHI_PRODUCT_VERSION "v1.1.0"
#endif

#if LORAGOTCHI_LAND_EDITION
#define LORAGOTCHI_EDITION_NAME "LAND"
#elif LORAGOTCHI_AIR_EDITION
#define LORAGOTCHI_EDITION_NAME "AIR"
#elif LORAGOTCHI_WATER_EDITION
#define LORAGOTCHI_EDITION_NAME "WATER"
#else
#define LORAGOTCHI_EDITION_NAME "DX"
#endif
