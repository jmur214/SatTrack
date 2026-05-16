/**
 * @file main.cpp
 * @brief SatTrack ESP32-S2 Wi-Fi Board Firmware
 *
 * This firmware runs on the Flipper Zero Wi-Fi Dev Board and provides:
 * - Wi-Fi connectivity
 * - NTP time synchronization
 * - TLE data fetching from CelesTrak
 * - SGP4 satellite pass prediction
 * - UART communication with Flipper Zero
 */

#include <Arduino.h>
#include <USB.h>
#include <USBCDC.h>

// ESP32-S2 USB CDC Serial - global instance (used by debug.h via extern)
USBCDC USBSerial;

// Now include our headers that use debug.h
#include "config.h"
#include "debug.h"
#include "ntp_sync.h"
#include "sgp4_predictor.h"
#include "tle_fetcher.h"
#include "uart_protocol.h"
#include "wifi_manager.h"

// Global instances
WiFiManager wifiManager;
NTPSync ntpSync;
TLEFetcher tleFetcher;
UARTProtocol uartProtocol(Serial1);

// State
bool wifiConnected = false;
bool timeSynced = false;

// Observer location (default to Chicago - will be updated from Flipper)
ObserverLocation observerLocation = {41.8781, -87.6298, 180.0};

// Wi-Fi Credentials (runtime configurable)
String g_wifiSSID = WIFI_SSID;
String g_wifiPass = WIFI_PASSWORD;

// Cached TLE data. Sized to match Flipper's SATTRACK_MAX_SATELLITES so we can
// hold one entry per requested sat in the SAT_LIST.
#define ESP32_MAX_SATS 16
struct CachedTLE {
  TLEData data;
  OrbitalElements elements;
  bool valid;
  uint32_t fetchTime;
  uint32_t noradId;        // What we fetched + the label used on the wire.
} cachedTLEs[ESP32_MAX_SATS];

// Active sat list from the Flipper. If satListCount == 0 we fall back to
// DEFAULT_SATELLITES so the firmware still works on a fresh boot.
uint32_t g_satList[ESP32_MAX_SATS];
uint8_t g_satListCount = 0;

// Forward declarations
void handleUpdateRequest();
void handleTimeRequest();
void handleTLERequest(const char *sat_id);
void handleGeoRequest();
void handleLocationUpdate(double lat, double lon, double alt);
void handleWifiSSID(const char *ssid);
void handleWifiPass(const char *pass);
void handleScanRequest();
void handleSatList(const char *args);
void sendPassPredictions();

void setup() {
  // Initialize USB and debug serial
  USB.begin();
  USBSerial.begin(115200);
  delay(2000); // Wait for USB to enumerate

  USBSerial.println();
  USBSerial.println("================================");
  USBSerial.println("SatTrack ESP32-S2 Firmware v2.0");
  USBSerial.println("With SGP4 Pass Prediction");
  USBSerial.println("================================");

  // Initialize cached TLEs
  for (int i = 0; i < 3; i++) {
    cachedTLEs[i].valid = false;
    cachedTLEs[i].fetchTime = 0;
  }

  // Initialize UART for Flipper communication
  uartProtocol.begin(UART_BAUD_RATE, UART_RX_PIN, UART_TX_PIN);

  // Set up protocol callbacks
  uartProtocol.onUpdateRequest(handleUpdateRequest);
  uartProtocol.onTimeRequest(handleTimeRequest);
  uartProtocol.onTLERequest(handleTLERequest);
  uartProtocol.onGeoRequest(handleGeoRequest);
  uartProtocol.onLocationUpdate(handleLocationUpdate);
  uartProtocol.onWifiSSID(handleWifiSSID);
  uartProtocol.onWifiPass(handleWifiPass);
  uartProtocol.onScanRequest(handleScanRequest);
  uartProtocol.onSatList(handleSatList);

  // If config.h still has the placeholder credentials, skip the 30-second
  // initial connection attempt entirely — the Flipper will push real
  // credentials over UART on the first sync. Otherwise try the baked-in
  // creds with a shorter timeout so UART processing isn't blocked for long.
  bool have_baked_creds = (strcmp(WIFI_SSID, "YOUR_SSID_HERE") != 0);
  if (have_baked_creds) {
    USBSerial.println("Trying baked-in Wi-Fi credentials...");
    wifiConnected = wifiManager.connect(g_wifiSSID.c_str(), g_wifiPass.c_str(),
                                        8000);
    if (wifiConnected) {
      USBSerial.println("Wi-Fi connected!");
      ntpSync.begin();
      timeSynced = ntpSync.sync(NTP_SYNC_TIMEOUT_MS);
      if (timeSynced) {
        USBSerial.printf("Time synchronized: %lu\n", ntpSync.getUnixTime());
      } else {
        USBSerial.println("Time sync failed; will retry on demand");
      }
    } else {
      USBSerial.println("Baked-in creds failed; waiting for UART config");
    }
  } else {
    USBSerial.println("No baked-in Wi-Fi creds; waiting for UART config");
  }

  USBSerial.println("Setup complete. Waiting for commands...");
}

void loop() {
  uartProtocol.processCommands();

  // Periodic Wi-Fi health check. Retries every 30s whether we were ever
  // connected or not, so a transient AP outage at boot doesn't lock us out.
  static uint32_t lastWifiCheck = 0;
  uint32_t now = millis();
  if (now - lastWifiCheck >= 30000) {
    lastWifiCheck = now;
    if (wifiManager.isConnected()) {
      wifiConnected = true;
    } else {
      USBSerial.println("Wi-Fi not connected; attempting reconnect...");
      wifiConnected = wifiManager.connect(g_wifiSSID.c_str(),
                                          g_wifiPass.c_str(), 10000);
      if (wifiConnected && !timeSynced) {
        ntpSync.begin();
        timeSynced = ntpSync.sync(NTP_SYNC_TIMEOUT_MS);
      }
    }
  }

  delay(10);
}

/**
 * @brief Send predicted passes to Flipper. Iterates whatever's currently in
 *        cachedTLEs[] — populated by handleUpdateRequest from g_satList or
 *        DEFAULT_SATELLITES depending on whether SAT_LIST was received.
 */
void sendPassPredictions() {
  uint32_t currentTime = ntpSync.getUnixTime();
  int satCount = (g_satListCount > 0) ? g_satListCount : 3;

  USBSerial.printf("Predicting passes for location: %.4f, %.4f, %.1f\n",
                   observerLocation.latitude, observerLocation.longitude,
                   observerLocation.altitude);

  // 160-entry pass buffer is ~5.7 KB and overflows the Arduino main task's
  // stack — heap-allocate instead.
  const int allCap = MAX_PREDICTED_PASSES * ESP32_MAX_SATS;
  SatellitePass *allPasses = (SatellitePass *)malloc(sizeof(SatellitePass) *
                                                     allCap);
  if (!allPasses) {
    USBSerial.println("Out of memory allocating pass buffer");
    uartProtocol.sendError(500, "OOM");
    return;
  }
  int totalPasses = 0;

  for (int i = 0; i < satCount && totalPasses < allCap; i++) {
    if (!cachedTLEs[i].valid)
      continue;

    char satLabel[12];
    snprintf(satLabel, sizeof(satLabel), "%lu",
             (unsigned long)cachedTLEs[i].noradId);

    SatellitePass passes[MAX_PREDICTED_PASSES];
    int count = predictPasses(cachedTLEs[i].elements, satLabel,
                              observerLocation, currentTime, 24, 10.0, passes,
                              MAX_PREDICTED_PASSES);

    for (int j = 0; j < count && totalPasses < allCap; j++) {
      allPasses[totalPasses++] = passes[j];
    }
  }

  // Sort by AOS time so the Flipper sees them in chronological order.
  for (int i = 0; i < totalPasses - 1; i++) {
    for (int j = 0; j < totalPasses - i - 1; j++) {
      if (allPasses[j].aosTime > allPasses[j + 1].aosTime) {
        SatellitePass temp = allPasses[j];
        allPasses[j] = allPasses[j + 1];
        allPasses[j + 1] = temp;
      }
    }
  }

  int passesToSend = min(totalPasses, 10);
  USBSerial.printf("Sending %d passes to Flipper\n", passesToSend);

  for (int i = 0; i < passesToSend; i++) {
    SatellitePass &pass = allPasses[i];
    char buf[128];
    snprintf(buf, sizeof(buf), "PASS %s %lu %lu %.1f %.1f %.1f", pass.satName,
             (unsigned long)pass.aosTime, (unsigned long)pass.losTime,
             pass.maxElevation, pass.aosAzimuth, pass.losAzimuth);

    Serial1.println(buf);
    USBSerial.println(buf);
    delay(10);
  }

  Serial1.printf("PASSES %d\n", passesToSend);
  free(allPasses);
}

/**
 * @brief Handle REQ UPDATE command
 *
 * Fetches TLEs, calculates passes, and sends predictions
 */
void handleUpdateRequest() {
  USBSerial.println("Handling UPDATE request...");

  // Wi-Fi might still be propagating from the WIFI_PASS handler — give it
  // one focused attempt here before we bail out. 25s lines up with the
  // Flipper's 60s sync window.
  if (!wifiManager.isConnected()) {
    USBSerial.println("Wi-Fi not connected; attempting reconnect for UPDATE");
    if (g_wifiSSID.length() == 0 || g_wifiPass.length() == 0 ||
        g_wifiSSID == String("YOUR_SSID_HERE")) {
      uartProtocol.sendError(503, "No WiFi credentials");
      return;
    }
    wifiConnected = wifiManager.connect(g_wifiSSID.c_str(),
                                        g_wifiPass.c_str(), 25000);
    if (!wifiConnected) {
      uartProtocol.sendError(503, "WiFi connect failed");
      return;
    }
    USBSerial.println("Wi-Fi connected on demand");
    ntpSync.begin();
    ntpSync.sync(NTP_SYNC_TIMEOUT_MS);
  }

  // Sync time first
  if (!ntpSync.isSynced()) {
    if (!ntpSync.sync(5000)) {
      uartProtocol.sendError(408, "NTP sync timeout");
      return;
    }
  }

  uint32_t unix_time = ntpSync.getUnixTime();
  uartProtocol.sendTime(unix_time);

  // Build the working list of sats to fetch: the Flipper's SAT_LIST if we
  // received one, otherwise the legacy DEFAULT_SATELLITES.
  uint32_t fetchList[ESP32_MAX_SATS];
  int fetchCount = 0;
  if (g_satListCount > 0) {
    for (int i = 0; i < g_satListCount && fetchCount < ESP32_MAX_SATS; i++) {
      fetchList[fetchCount++] = g_satList[i];
    }
  } else {
    for (size_t i = 0; i < DEFAULT_SATELLITE_COUNT && fetchCount < ESP32_MAX_SATS;
         i++) {
      fetchList[fetchCount++] = DEFAULT_SATELLITES[i].norad_id;
    }
  }

  // Invalidate the cache slots we're about to repopulate.
  for (int i = 0; i < fetchCount; i++) {
    cachedTLEs[i].valid = false;
    cachedTLEs[i].noradId = fetchList[i];
  }

  for (int i = 0; i < fetchCount; i++) {
    uint32_t norad = fetchList[i];
    char idLabel[12];
    snprintf(idLabel, sizeof(idLabel), "%lu", (unsigned long)norad);

    USBSerial.printf("Fetching TLE for NORAD %s...\n", idLabel);

    TLEData tle;
    if (tleFetcher.fetchByNoradId(norad, &tle)) {
      cachedTLEs[i].data = tle;
      cachedTLEs[i].fetchTime = unix_time;
      if (parseTLE(tle.line1.c_str(), tle.line2.c_str(),
                   cachedTLEs[i].elements)) {
        cachedTLEs[i].valid = true;
        USBSerial.printf("Parsed TLE for %s OK\n", idLabel);
        uartProtocol.sendTLE(idLabel, tle.line1.c_str(), tle.line2.c_str());
      } else {
        USBSerial.printf("Failed to parse TLE for %s\n", idLabel);
      }
    } else {
      USBSerial.printf("Failed to fetch TLE for %s: %s\n", idLabel,
                       tleFetcher.getLastError().c_str());
    }
    delay(100);
  }

  sendPassPredictions();
  uartProtocol.sendDone();
  USBSerial.println("UPDATE complete");
}

void handleSatList(const char *args) {
  g_satListCount = 0;
  const char *p = args;
  while (*p && g_satListCount < ESP32_MAX_SATS) {
    while (*p == ' ') p++;
    if (!*p) break;
    char *endp = nullptr;
    unsigned long val = strtoul(p, &endp, 10);
    if (endp == p) break; // not a number
    if (val > 0 && val < 1000000UL) {
      g_satList[g_satListCount++] = (uint32_t)val;
    }
    p = endp;
  }
  USBSerial.printf("SAT_LIST received: %u sats\n", g_satListCount);
}

/**
 * @brief Handle REQ TIME command
 */
void handleTimeRequest() {
  USBSerial.println("Handling TIME request...");

  if (!wifiManager.isConnected()) {
    uartProtocol.sendError(503, "WiFi not connected");
    return;
  }

  if (!ntpSync.isSynced()) {
    if (!ntpSync.sync(5000)) {
      uartProtocol.sendError(408, "NTP sync timeout");
      return;
    }
  }

  uartProtocol.sendTime(ntpSync.getUnixTime());
  uartProtocol.sendDone();
}

/**
 * @brief Handle REQ TLE command for specific satellite
 */
void handleTLERequest(const char *sat_id) {
  USBSerial.printf("Handling TLE request for: %s\n", sat_id);

  if (!wifiManager.isConnected()) {
    uartProtocol.sendError(503, "WiFi not connected");
    return;
  }

  // Find satellite in config
  const SatelliteConfig *sat = nullptr;
  for (size_t i = 0; i < DEFAULT_SATELLITE_COUNT; i++) {
    if (strcmp(DEFAULT_SATELLITES[i].id, sat_id) == 0) {
      sat = &DEFAULT_SATELLITES[i];
      break;
    }
  }

  if (sat == nullptr) {
    // Try fetching by NORAD ID if sat_id looks like a number
    uint32_t norad_id = strtoul(sat_id, nullptr, 10);
    if (norad_id > 0) {
      TLEData tle;
      if (tleFetcher.fetchByNoradId(norad_id, &tle)) {
        uartProtocol.sendTLE(sat_id, tle.line1.c_str(), tle.line2.c_str());
        uartProtocol.sendDone();
        return;
      }
    }

    uartProtocol.sendError(404, "Satellite not found");
    return;
  }

  TLEData tle;
  if (tleFetcher.fetchFromEndpoint(sat->tle_endpoint, sat->id, &tle)) {
    uartProtocol.sendTLE(sat->id, tle.line1.c_str(), tle.line2.c_str());
    uartProtocol.sendDone();
  } else {
    uartProtocol.sendError(500, tleFetcher.getLastError().c_str());
  }
}

/**
 * @brief Handle REQ GEO command (Phase 2)
 */
void handleGeoRequest() {
  USBSerial.println("Handling GEO request...");

#if FEATURE_WIFI_GEOLOCATION
  // Phase 2: Wi-Fi geolocation
  if (!wifiManager.isConnected()) {
    uartProtocol.sendError(503, "WiFi not connected");
    return;
  }

  // Scan networks
  String bssids[10];
  int32_t rssis[10];
  int count = wifiManager.scanNetworks(bssids, rssis, 10);

  if (count == 0) {
    uartProtocol.sendError(404, "No networks found");
    return;
  }

  // TODO: Call geolocation API with scan results
  uartProtocol.sendError(501, "Geolocation API not configured");
#else
  // Phase 2 not enabled
  uartProtocol.sendError(501, "Geolocation not enabled");
#endif
}

/**
 * @brief Handle LOC command
 */
void handleLocationUpdate(double lat, double lon, double alt) {
  observerLocation.latitude = lat;
  observerLocation.longitude = lon;
  observerLocation.altitude = alt;
  USBSerial.printf("Updated location to: %.4f, %.4f, %.1f\n", lat, lon, alt);
}

void handleWifiSSID(const char *ssid) {
  g_wifiSSID = String(ssid);
  USBSerial.printf("Updated Wi-Fi SSID: %s\n", ssid);
}

void handleWifiPass(const char *pass) {
  // Skip the disconnect/reconnect dance when nothing changed. That cycle
  // would otherwise block UART processing for several seconds on every
  // sync and could leave Wi-Fi briefly down at exactly the moment the
  // Flipper sends REQ UPDATE.
  if (wifiManager.isConnected() && g_wifiPass == String(pass)) {
    USBSerial.println("Wi-Fi creds unchanged; staying connected");
    return;
  }

  g_wifiPass = String(pass);
  USBSerial.println("Updated Wi-Fi Password; reconnecting...");
  wifiManager.disconnect();
  // 25s — long enough for slow APs / busy networks, short enough that we
  // don't strand the user if creds are wrong.
  wifiConnected = wifiManager.connect(g_wifiSSID.c_str(), g_wifiPass.c_str(),
                                      25000);

  if (wifiConnected) {
    USBSerial.println("Wi-Fi Connected!");
    ntpSync.begin();
    ntpSync.sync(NTP_SYNC_TIMEOUT_MS);
  } else {
    USBSerial.println("Wi-Fi Connection Failed");
  }
}

void handleScanRequest() {
  USBSerial.println("Handling SCAN request...");

  // Scan can be done even if not connected, but mode must be STA (WiFiManager
  // sets it)

  String ssids[15];
  int32_t rssis[15];

  // Limit to 15 to avoid memory issues if any
  int count = wifiManager.scanNetworks(ssids, rssis, 15);

  USBSerial.printf("Scanned %d networks\n", count);

  for (int i = 0; i < count; i++) {
    if (ssids[i].length() == 0)
      continue;
    uartProtocol.sendNetwork(ssids[i].c_str(), rssis[i]);
    delay(20);
  }

  uartProtocol.sendDone();
}
