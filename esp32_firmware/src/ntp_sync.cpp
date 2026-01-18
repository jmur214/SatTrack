/**
 * @file ntp_sync.cpp
 * @brief NTP time synchronization implementation
 */

#include "ntp_sync.h"
#include "config.h"
#include "debug.h"
#include <Arduino.h>
#include <sys/time.h>

NTPSync::NTPSync() : _synced(false), _last_sync_time(0) {}

void NTPSync::begin() {
  // Configure time with NTP servers
  configTime(GMT_OFFSET_SEC, DAYLIGHT_OFFSET_SEC, NTP_SERVER_1, NTP_SERVER_2,
             NTP_SERVER_3);
}

bool NTPSync::sync(uint32_t timeout_ms) {
  Serial.println("Syncing time from NTP...");

  uint32_t start_time = millis();
  time_t now = 0;
  struct tm timeinfo = {0};

  while (now < 1000000000) { // Reasonable minimum timestamp (2001)
    time(&now);
    localtime_r(&now, &timeinfo);

    if (millis() - start_time > timeout_ms) {
      Serial.println("NTP sync timeout");
      return false;
    }

    delay(100);
  }

  _synced = true;
  _last_sync_time = now;

  char time_str[32];
  strftime(time_str, sizeof(time_str), "%Y-%m-%d %H:%M:%S", &timeinfo);
  Serial.printf("Time synced: %s (Unix: %lu)\n", time_str, (unsigned long)now);

  return true;
}

uint32_t NTPSync::getUnixTime() {
  time_t now;
  time(&now);
  return (uint32_t)now;
}

void NTPSync::getFormattedTime(char *buffer, size_t buffer_size,
                               const char *format) {
  time_t now;
  struct tm timeinfo;

  time(&now);
  localtime_r(&now, &timeinfo);
  strftime(buffer, buffer_size, format, &timeinfo);
}

bool NTPSync::isSynced() { return _synced; }
