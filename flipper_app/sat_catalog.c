/**
 * @file sat_catalog.c
 * @brief Curated satellite catalog data.
 *
 * Frequencies are nominal centre frequencies; Doppler shift is applied in
 * the live UI (Phase E). NOAA APT downlinks at 137 MHz are below the CC1101
 * tuning floor so we predict them but can't listen on-device.
 */

#include "sat_catalog.h"

#include <stddef.h>

const CatalogEntry SATTRACK_CATALOG[] = {
    // Stations
    {"Stations", "ISS", 25544, 437800000u, 145990000u, SatRadioModeFM},
    {"Stations", "Tiangong", 48274, 0u, 0u, SatRadioModeNone},

    // Weather (137 MHz APT — out of CC1101 range, prediction-only)
    {"Weather", "NOAA-15", 25338, 137620000u, 0u, SatRadioModeAPT},
    {"Weather", "NOAA-18", 28654, 137912500u, 0u, SatRadioModeAPT},
    {"Weather", "NOAA-19", 33591, 137100000u, 0u, SatRadioModeAPT},
    {"Weather", "METEOR-M 2", 40069, 137100000u, 0u, SatRadioModeAPT},

    // Amateur radio FM birds — within CC1101's 387–464 MHz range
    {"Amateur", "AO-91", 43017, 435250000u, 145960000u, SatRadioModeFM},
    {"Amateur", "AO-92", 43137, 435350000u, 145880000u, SatRadioModeFM},
    {"Amateur", "SO-50", 27607, 436795000u, 145850000u, SatRadioModeFM},
    {"Amateur", "AO-27", 22825, 436795000u, 145850000u, SatRadioModeFM},
    {"Amateur", "PO-101", 43678, 435900000u, 437500000u, SatRadioModeFM},

    // Science / general interest
    {"Science", "Hubble", 20580, 0u, 0u, SatRadioModeNone},
    {"Science", "Landsat 9", 49260, 0u, 0u, SatRadioModeNone},
};

const uint8_t SATTRACK_CATALOG_COUNT =
    (uint8_t)(sizeof(SATTRACK_CATALOG) / sizeof(SATTRACK_CATALOG[0]));

const CatalogEntry *sat_catalog_lookup(uint32_t norad_id) {
  for (uint8_t i = 0; i < SATTRACK_CATALOG_COUNT; i++) {
    if (SATTRACK_CATALOG[i].norad_id == norad_id) {
      return &SATTRACK_CATALOG[i];
    }
  }
  return NULL;
}
