/**
 * @file config.h
 * @brief ESP32 firmware configuration
 */

#pragma once

#include <stdint.h>

// ============================================================================
// Wi-Fi Configuration
// ============================================================================
// IMPORTANT: Update these with your network credentials before flashing
#define WIFI_SSID "YOUR_SSID_HERE"
#define WIFI_PASSWORD "YOUR_PASSWORD_HERE"

// Connection timeout in milliseconds
#define WIFI_CONNECT_TIMEOUT_MS 30000

// ============================================================================
// TLE Data Sources
// ============================================================================
// CelesTrak API endpoint
#define TLE_API_HOST "celestrak.org"
#define TLE_API_PORT 443

// Individual satellite TLE endpoints
#define TLE_ENDPOINT_ISS "/NORAD/elements/gp.php?CATNR=25544&FORMAT=TLE"
#define TLE_ENDPOINT_TIANGONG "/NORAD/elements/gp.php?CATNR=48274&FORMAT=TLE"
#define TLE_ENDPOINT_HST "/NORAD/elements/gp.php?CATNR=20580&FORMAT=TLE"

// Group endpoint for space stations
#define TLE_ENDPOINT_STATIONS "/NORAD/elements/gp.php?GROUP=stations&FORMAT=TLE"

// HTTP timeout in milliseconds
#define HTTP_TIMEOUT_MS 15000

// ============================================================================
// NTP Configuration
// ============================================================================
#define NTP_SERVER_1 "pool.ntp.org"
#define NTP_SERVER_2 "time.nist.gov"
#define NTP_SERVER_3 "time.google.com"
#define NTP_SYNC_TIMEOUT_MS 10000

// GMT offset and DST (adjust for your timezone)
// For UTC, keep both at 0
#define GMT_OFFSET_SEC 0
#define DAYLIGHT_OFFSET_SEC 0

// ============================================================================
// UART Configuration
// ============================================================================
#define UART_BAUD_RATE 115200
#define UART_RX_PIN 44
#define UART_TX_PIN 43

// Buffer sizes
#define UART_RX_BUFFER_SIZE 256
#define UART_TX_BUFFER_SIZE 512

// ============================================================================
// Phase 2: Geolocation Configuration (Disabled by Default)
// ============================================================================
#define FEATURE_WIFI_GEOLOCATION 0 // Set to 1 to enable

#if FEATURE_WIFI_GEOLOCATION
// Geolocation API (placeholder - requires API key)
#define GEOLOCATION_API_HOST "www.googleapis.com"
#define GEOLOCATION_API_ENDPOINT "/geolocation/v1/geolocate"
#define GEOLOCATION_API_KEY "" // Add your API key here
#endif

// ============================================================================
// Satellite Configuration
// ============================================================================
typedef struct {
  const char *id;           // Short identifier
  const char *name;         // Display name
  uint32_t norad_id;        // NORAD catalog number
  const char *tle_endpoint; // API endpoint for this satellite
} SatelliteConfig;

// Default satellites to track
static const SatelliteConfig DEFAULT_SATELLITES[] = {
    {"ISS", "Intl Space Station", 25544, TLE_ENDPOINT_ISS},
    {"TIANGONG", "Tiangong", 48274, TLE_ENDPOINT_TIANGONG},
    {"HST", "Hubble Space Tel", 20580, TLE_ENDPOINT_HST},
};

#define DEFAULT_SATELLITE_COUNT                                                \
  (sizeof(DEFAULT_SATELLITES) / sizeof(DEFAULT_SATELLITES[0]))
