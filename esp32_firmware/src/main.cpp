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

// Cached TLE data
struct CachedTLE {
  TLEData data;
  OrbitalElements elements;
  bool valid;
  uint32_t fetchTime;
} cachedTLEs[3];

// Forward declarations
void handleUpdateRequest();
void handleTimeRequest();
void handleTLERequest(const char *sat_id);
void handleGeoRequest();
void handleLocationUpdate(double lat, double lon, double alt);
void handleWifiSSID(const char *ssid);
void handleWifiPass(const char *pass);
void handleScanRequest();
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

  // Connect to Wi-Fi
  USBSerial.println("Connecting to Wi-Fi...");
  wifiConnected = wifiManager.connect(g_wifiSSID.c_str(), g_wifiPass.c_str());

  if (wifiConnected) {
    USBSerial.println("Wi-Fi connected!");

    // Initialize and sync NTP
    ntpSync.begin();
    timeSynced = ntpSync.sync(NTP_SYNC_TIMEOUT_MS);

    if (timeSynced) {
      USBSerial.println("Time synchronized!");
      USBSerial.printf("Current time: %lu\n", ntpSync.getUnixTime());
    } else {
      USBSerial.println("Time sync failed!");
    }
  } else {
    USBSerial.println("Wi-Fi connection failed!");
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
 * @brief Send predicted passes to Flipper
 */
void sendPassPredictions() {
  uint32_t currentTime = ntpSync.getUnixTime();

  USBSerial.printf("Predicting passes for location: %.4f, %.4f, %.1f\n",
                   observerLocation.latitude, observerLocation.longitude,
                   observerLocation.altitude);

  // Collect all passes from all satellites
  SatellitePass allPasses[MAX_PREDICTED_PASSES * 3];
  int totalPasses = 0;

  for (int i = 0; i < 3 && totalPasses < MAX_PREDICTED_PASSES * 3; i++) {
    if (!cachedTLEs[i].valid)
      continue;

    SatellitePass passes[MAX_PREDICTED_PASSES];
    int count = predictPasses(cachedTLEs[i].elements,
                              DEFAULT_SATELLITES[i].id, // Use ID (no spaces)
                              observerLocation, currentTime, 24,
                              10.0, // 24 hours ahead, min 10° elevation
                              passes, MAX_PREDICTED_PASSES);

    for (int j = 0; j < count && totalPasses < MAX_PREDICTED_PASSES * 3; j++) {
      allPasses[totalPasses++] = passes[j];
    }
  }

  // Sort passes by AOS time (simple bubble sort)
  for (int i = 0; i < totalPasses - 1; i++) {
    for (int j = 0; j < totalPasses - i - 1; j++) {
      if (allPasses[j].aosTime > allPasses[j + 1].aosTime) {
        SatellitePass temp = allPasses[j];
        allPasses[j] = allPasses[j + 1];
        allPasses[j + 1] = temp;
      }
    }
  }

  // Send passes to Flipper (limit to first 10)
  int passesToSend = min(totalPasses, 10);

  USBSerial.printf("Sending %d passes to Flipper\n", passesToSend);

  // Send pass data
  for (int i = 0; i < passesToSend; i++) {
    SatellitePass &pass = allPasses[i];

    // Format: PASS <name> <aos_time> <los_time> <max_el> <aos_az> <los_az>
    char buf[128];
    snprintf(buf, sizeof(buf), "PASS %s %lu %lu %.1f %.1f %.1f", pass.satName,
             (unsigned long)pass.aosTime, (unsigned long)pass.losTime,
             pass.maxElevation, pass.aosAzimuth, pass.losAzimuth);

    Serial1.println(buf);
    USBSerial.println(buf);
    delay(10);
  }

  // Send number of passes
  Serial1.printf("PASSES %d\n", passesToSend);
}

/**
 * @brief Handle REQ UPDATE command
 *
 * Fetches TLEs, calculates passes, and sends predictions
 */
void handleUpdateRequest() {
  USBSerial.println("Handling UPDATE request...");

  // Check Wi-Fi
  if (!wifiManager.isConnected()) {
    USBSerial.println("Wi-Fi not connected");
    uartProtocol.sendError(503, "WiFi not connected");
    return;
  }

  // Sync time first
  if (!ntpSync.isSynced()) {
    if (!ntpSync.sync(5000)) {
      uartProtocol.sendError(408, "NTP sync timeout");
      return;
    }
  }

  // Send current time
  uint32_t unix_time = ntpSync.getUnixTime();
  uartProtocol.sendTime(unix_time);

  // Fetch TLEs and parse orbital elements
  for (size_t i = 0; i < DEFAULT_SATELLITE_COUNT && i < 3; i++) {
    const SatelliteConfig &sat = DEFAULT_SATELLITES[i];

    USBSerial.printf("Fetching TLE for %s...\n", sat.name);

    TLEData tle;
    if (tleFetcher.fetchFromEndpoint(sat.tle_endpoint, sat.id, &tle)) {
      cachedTLEs[i].data = tle;
      cachedTLEs[i].fetchTime = unix_time;

      // Parse TLE into orbital elements
      if (parseTLE(tle.line1.c_str(), tle.line2.c_str(),
                   cachedTLEs[i].elements)) {
        cachedTLEs[i].valid = true;
        USBSerial.printf("Parsed TLE for %s successfully\n", sat.name);

        // Also send TLE to Flipper
        uartProtocol.sendTLE(sat.id, tle.line1.c_str(), tle.line2.c_str());
      } else {
        cachedTLEs[i].valid = false;
        USBSerial.printf("Failed to parse TLE for %s\n", sat.name);
      }
    } else {
      USBSerial.printf("Failed to fetch TLE for %s: %s\n", sat.name,
                       tleFetcher.getLastError().c_str());
      cachedTLEs[i].valid = false;
    }

    delay(100); // Small delay between requests
  }

  // Calculate and send pass predictions
  sendPassPredictions();

  uartProtocol.sendDone();
  USBSerial.println("UPDATE complete");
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
  g_wifiPass = String(pass);
  USBSerial.println("Updated Wi-Fi Password");

  // Attempt reconnect with new credentials
  USBSerial.println("Reconnecting with new credentials...");
  wifiManager.disconnect();
  wifiConnected = wifiManager.connect(g_wifiSSID.c_str(), g_wifiPass.c_str());

  if (wifiConnected) {
    USBSerial.println("Wi-Fi Connected!");
    // Sync NTP time if connected
    ntpSync.begin();
    ntpSync.sync(NTP_SYNC_TIMEOUT_MS);
  } else {
    USBSerial.println("Wi-Fi Connection Failed!");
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
