/**
 * @file uart_protocol.h
 * @brief UART communication protocol with Flipper Zero
 */

#pragma once

#include "tle_fetcher.h"
#include <Arduino.h>

class UARTProtocol {
public:
  UARTProtocol(HardwareSerial &serial);

  /**
   * @brief Initialize UART communication
   * @param baud_rate Baud rate
   * @param rx_pin RX pin number
   * @param tx_pin TX pin number
   */
  void begin(uint32_t baud_rate, int rx_pin, int tx_pin);

  /**
   * @brief Process incoming commands
   * @return true if a command was processed
   */
  bool processCommands();

  /**
   * @brief Send TIME message
   * @param unix_time Unix timestamp
   */
  void sendTime(uint32_t unix_time);

  /**
   * @brief Send TLE data
   * @param sat_id Satellite identifier
   * @param line1 TLE line 1
   * @param line2 TLE line 2
   */
  void sendTLE(const char *sat_id, const char *line1, const char *line2);

  /**
   * @brief Send TLE data from struct
   * @param tle TLE data structure
   */
  void sendTLE(const TLEData &tle);

  /**
   * @brief Send DONE message
   */
  void sendDone();

  /**
   * @brief Send ERR message
   * @param code Error code
   * @param message Error message
   */
  void sendError(uint16_t code, const char *message);

  /**
   * @brief Send ACK message
   */
  void sendAck();

  /**
   * @brief Send LOC message (Phase 2)
   * @param lat Latitude
   * @param lon Longitude
   * @param accuracy Accuracy in meters
   */
  void sendLocation(float lat, float lon, float accuracy);

  /**
   * @brief Send found network
   * @param ssid Network SSID
   * @param rssi Signal strength
   */
  void sendNetwork(const char *ssid, int32_t rssi);

  /**
   * @brief Set callback for update request
   * @param callback Function to call when REQ UPDATE received
   */
  void onUpdateRequest(void (*callback)(void));

  /**
   * @brief Set callback for TLE request
   * @param callback Function to call when REQ TLE received
   */
  void onTLERequest(void (*callback)(const char *sat_id));

  /**
   * @brief Set callback for time request
   * @param callback Function to call when REQ TIME received
   */
  void onTimeRequest(void (*callback)(void));

  /**
   * @brief Set callback for geolocation request (Phase 2)
   * @param callback Function to call when REQ GEO received
   */
  void onGeoRequest(void (*callback)(void));

  /**
   * @brief Set callback for location update (LOC)
   * @param callback Function to call when LOC received
   */
  void onLocationUpdate(void (*callback)(double lat, double lon, double alt));

  /**
   * @brief Set callback for Wi-Fi SSID configuration
   * @param callback Function to call when WIFI_SSID received
   */
  void onWifiSSID(void (*callback)(const char *ssid));

  /**
   * @brief Set callback for Wi-Fi password configuration
   * @param callback Function to call when WIFI_PASS received
   */
  void onWifiPass(void (*callback)(const char *password));

  /**
   * @brief Set callback for Wi-Fi scan request
   * @param callback Function to call when REQ SCAN is received
   */
  void onScanRequest(void (*callback)(void));

  /**
   * @brief Set callback for SAT_LIST command. Args is the space-separated
   *        NORAD-ID string (without the "SAT_LIST" prefix), e.g. "25544 43017".
   * @param callback Function to call when SAT_LIST is received
   */
  void onSatList(void (*callback)(const char *args));

private:
  HardwareSerial &_serial;
  char _rxBuffer[256];
  int _rxBufferPos;

  void (*_onUpdate)(void);
  void (*_onTLE)(const char *);
  void (*_onTime)(void);
  void (*_onGeo)(void);
  void (*_onLocation)(double, double, double);
  void (*_onWifiSSID)(const char *);
  void (*_onWifiPass)(const char *);
  void (*_onScan)(void);
  void (*_onSatList)(const char *);

  void processLine(const char *line);
};
