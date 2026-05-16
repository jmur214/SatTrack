/**
 * @file wifi_manager.cpp
 * @brief Wi-Fi connection management implementation
 */

#include "wifi_manager.h"
#include "config.h"
#include "debug.h"
#include <Arduino.h>

WiFiManager::WiFiManager() : _connected(false) {}

bool WiFiManager::begin() {
  return connect(WIFI_SSID, WIFI_PASSWORD, WIFI_CONNECT_TIMEOUT_MS);
}

bool WiFiManager::connect(const char *ssid, const char *password,
                          uint32_t timeout_ms) {
  Serial.printf("Connecting to WiFi: %s\n", ssid);

  _ssid = ssid;
  WiFi.mode(WIFI_STA);
  WiFi.begin(ssid, password);

  uint32_t start_time = millis();

  while (WiFi.status() != WL_CONNECTED) {
    if (millis() - start_time > timeout_ms) {
      Serial.println("WiFi connection timeout");
      _connected = false;
      return false;
    }
    delay(500);
    Serial.print(".");
  }

  Serial.println();
  Serial.printf("Connected! IP: %s\n", WiFi.localIP().toString().c_str());
  Serial.printf("RSSI: %d dBm\n", WiFi.RSSI());

  _connected = true;
  return true;
}

void WiFiManager::disconnect() {
  WiFi.disconnect(true);
  _connected = false;
}

bool WiFiManager::isConnected() {
  _connected = (WiFi.status() == WL_CONNECTED);
  return _connected;
}

int WiFiManager::getRSSI() { return WiFi.RSSI(); }

String WiFiManager::getIP() { return WiFi.localIP().toString(); }

int WiFiManager::scanNetworks(String *ssids, int32_t *rssis, int max_results) {
  WiFi.mode(WIFI_STA);
  WiFi.disconnect();
  delay(100);
  int n = WiFi.scanNetworks();

  if (n <= 0) {
    return 0;
  }

  int count = min(n, max_results);

  for (int i = 0; i < count; i++) {
    ssids[i] = WiFi.SSID(i);
    rssis[i] = WiFi.RSSI(i);
  }

  WiFi.scanDelete();

  return count;
}
