/**
 * @file wifi_manager.h
 * @brief Wi-Fi connection management
 */

#pragma once

#include <Arduino.h>
#include <WiFi.h>

class WiFiManager {
public:
  WiFiManager();

  /**
   * @brief Initialize Wi-Fi with configured credentials
   * @return true if connected successfully
   */
  bool begin();

  /**
   * @brief Connect to Wi-Fi network
   * @param ssid Network SSID
   * @param password Network password
   * @param timeout_ms Connection timeout in milliseconds
   * @return true if connected
   */
  bool connect(const char *ssid, const char *password,
               uint32_t timeout_ms = 30000);

  /**
   * @brief Disconnect from Wi-Fi
   */
  void disconnect();

  /**
   * @brief Check if connected to Wi-Fi
   * @return true if connected
   */
  bool isConnected();

  /**
   * @brief Get signal strength
   * @return RSSI in dBm
   */
  int getRSSI();

  /**
   * @brief Get IP address
   * @return IP address string
   */
  String getIP();

  /**
   * @brief Scan for available networks
   * @param ssids Array to store SSIDs
   * @param rssis Array to store RSSIs
   * @param max_results Maximum number of results
   * @return Number of networks found
   */
  int scanNetworks(String *ssids, int32_t *rssis, int max_results);

private:
  bool _connected;
  String _ssid;
};
