/**
 * @file sat_catalog.h
 * @brief Curated satellite catalog with display names + radio frequencies.
 *
 * Phase D ships the picker UI; Phases E/F consume the frequency/mode fields
 * for Doppler display + sub-GHz listening.
 */

#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
  SatRadioModeNone = 0,
  SatRadioModeFM,   // FM voice / FM repeater (AO-91, SO-50, ISS voice)
  SatRadioModeSSB,  // Linear transponder SSB (AO-7 etc.)
  SatRadioModeAFSK, // APRS digipeater (ISS digi at 145.825)
  SatRadioModeAPT,  // NOAA weather image broadcast
} SatRadioMode;

typedef struct {
  const char *group;     // "Stations" / "Weather" / "Amateur" / "Science"
  const char *display;   // Pretty name for the UI
  uint32_t norad_id;     // Catalog number — primary key in our system
  uint32_t downlink_hz;  // 0 if no useful downlink
  uint32_t uplink_hz;    // 0 if no useful uplink
  SatRadioMode mode;
} CatalogEntry;

extern const CatalogEntry SATTRACK_CATALOG[];
extern const uint8_t SATTRACK_CATALOG_COUNT;

// Look up a catalog entry by NORAD ID. Returns NULL if not in the catalog.
const CatalogEntry *sat_catalog_lookup(uint32_t norad_id);

#ifdef __cplusplus
}
#endif
