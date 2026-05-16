/**
 * @file uart_protocol.cpp
 * @brief UART communication protocol implementation
 */

#include "uart_protocol.h"
#include "debug.h"
#include <Arduino.h>
#include <cstring>

UARTProtocol::UARTProtocol(HardwareSerial &serial)
    : _serial(serial), _rxBufferPos(0), _onUpdate(nullptr), _onTLE(nullptr),
      _onTime(nullptr), _onGeo(nullptr), _onLocation(nullptr),
      _onWifiSSID(nullptr), _onWifiPass(nullptr), _onScan(nullptr),
      _onSatList(nullptr) {
  memset(_rxBuffer, 0, sizeof(_rxBuffer));
}

void UARTProtocol::begin(uint32_t baud_rate, int rx_pin, int tx_pin) {
  _serial.begin(baud_rate, SERIAL_8N1, rx_pin, tx_pin);
  Serial.printf("UART initialized: %lu baud, RX=%d, TX=%d\n", baud_rate, rx_pin,
                tx_pin);
}

bool UARTProtocol::processCommands() {
  bool processed = false;

  while (_serial.available()) {
    char c = _serial.read();

    if (c == '\n') {
      _rxBuffer[_rxBufferPos] = '\0';

      // Strip trailing CR
      if (_rxBufferPos > 0 && _rxBuffer[_rxBufferPos - 1] == '\r') {
        _rxBuffer[_rxBufferPos - 1] = '\0';
      }

      if (_rxBufferPos > 0) {
        processLine(_rxBuffer);
        processed = true;
      }

      _rxBufferPos = 0;
    } else if (c != '\r') {
      if (_rxBufferPos < (int)sizeof(_rxBuffer) - 1) {
        _rxBuffer[_rxBufferPos++] = c;
      }
    }
  }

  return processed;
}

void UARTProtocol::processLine(const char *line) {
  // Redact password lines so the cleartext doesn't end up in the USB log.
  if (strncmp(line, "WIFI_PASS ", 10) == 0) {
    Serial.println("UART RX: WIFI_PASS <redacted>");
  } else {
    Serial.printf("UART RX: %s\n", line);
  }

  if (strncmp(line, "REQ UPDATE", 10) == 0) {
    if (_onUpdate) {
      _onUpdate();
    }
  } else if (strncmp(line, "REQ TIME", 8) == 0) {
    if (_onTime) {
      _onTime();
    }
  } else if (strncmp(line, "REQ TLE ", 8) == 0) {
    const char *sat_id = line + 8;
    if (_onTLE && strlen(sat_id) > 0) {
      _onTLE(sat_id);
    }
  } else if (strncmp(line, "REQ GEO", 7) == 0) {
    if (_onGeo) {
      _onGeo();
    }
  } else if (strncmp(line, "REQ SCAN", 8) == 0) {
    if (_onScan) {
      _onScan();
    }
  } else if (strncmp(line, "SAT_LIST", 8) == 0) {
    const char *args = line + 8;
    while (*args == ' ') args++; // Skip the leading space(s).
    if (_onSatList) {
      _onSatList(args);
    }
    sendAck();
  } else if (strncmp(line, "WIFI_SSID ", 10) == 0) {
    if (_onWifiSSID) {
      _onWifiSSID(line + 10);
    }
    Serial.printf("WiFi SSID config received: %s\n", line + 10);
    sendAck();
  } else if (strncmp(line, "WIFI_PASS ", 10) == 0) {
    if (_onWifiPass) {
      _onWifiPass(line + 10);
    }
    Serial.println("WiFi password config received");
    sendAck();
  } else if (strncmp(line, "LOC ", 4) == 0) {
    if (_onLocation) {
      float lat, lon, alt;
      if (sscanf(line + 4, "%f %f %f", &lat, &lon, &alt) >= 3) {
        _onLocation((double)lat, (double)lon, (double)alt);
        Serial.printf("Location updated: %.4f, %.4f, %.1f\n", lat, lon, alt);
      }
    }
    sendAck();
  } else {
    Serial.printf("Unknown command: %s\n", line);
  }
}

void UARTProtocol::sendTime(uint32_t unix_time) {
  _serial.printf("TIME %lu\r\n", (unsigned long)unix_time);
  Serial.printf("UART TX: TIME %lu\n", (unsigned long)unix_time);
}

void UARTProtocol::sendTLE(const char *sat_id, const char *line1,
                           const char *line2) {
  _serial.printf("TLE %s %s\r\n", sat_id, line1);
  _serial.printf("TLE2 %s %s\r\n", sat_id, line2);
  Serial.printf("UART TX: TLE %s\n", sat_id);
}

void UARTProtocol::sendTLE(const TLEData &tle) {
  sendTLE(tle.satellite_id.c_str(), tle.line1.c_str(), tle.line2.c_str());
}

void UARTProtocol::sendDone() {
  _serial.println("DONE\r");
  Serial.println("UART TX: DONE");
}

void UARTProtocol::sendError(uint16_t code, const char *message) {
  _serial.printf("ERR %u %s\r\n", code, message);
  Serial.printf("UART TX: ERR %u %s\n", code, message);
}

void UARTProtocol::sendAck() { _serial.println("ACK\r"); }

void UARTProtocol::sendLocation(float lat, float lon, float accuracy) {
  _serial.printf("LOC %.6f %.6f %.1f\r\n", lat, lon, accuracy);
  Serial.printf("UART TX: LOC %.6f %.6f %.1f\n", lat, lon, accuracy);
}

void UARTProtocol::sendNetwork(const char *ssid, int32_t rssi) {
  _serial.printf("NET %d %s\r\n", (int)rssi, ssid);
  Serial.printf("UART TX: NET %d %s\n", (int)rssi, ssid);
}

void UARTProtocol::onUpdateRequest(void (*callback)(void)) {
  _onUpdate = callback;
}

void UARTProtocol::onTLERequest(void (*callback)(const char *)) {
  _onTLE = callback;
}

void UARTProtocol::onTimeRequest(void (*callback)(void)) { _onTime = callback; }

void UARTProtocol::onGeoRequest(void (*callback)(void)) { _onGeo = callback; }

void UARTProtocol::onLocationUpdate(void (*callback)(double, double, double)) {
  _onLocation = callback;
}

void UARTProtocol::onWifiSSID(void (*callback)(const char *)) {
  _onWifiSSID = callback;
}

void UARTProtocol::onWifiPass(void (*callback)(const char *)) {
  _onWifiPass = callback;
}

void UARTProtocol::onScanRequest(void (*callback)(void)) { _onScan = callback; }

void UARTProtocol::onSatList(void (*callback)(const char *)) {
  _onSatList = callback;
}
